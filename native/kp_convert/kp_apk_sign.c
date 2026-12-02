#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64 /* the offsets of an APK over 2 GiB on a 32-bit host too */
#endif
#include "kp_apk_sign.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "kp_fs.h"
#include "kp_json.h"
#include "kp_sha256.h"
#include "kp_work.h"
#include "uECC.h"

#define EOCD_SIGNATURE 0x06054b50u
#define ZIP64_LOCATOR_SIGNATURE 0x07064b50u
#define EOCD_SIZE 22
#define COMMENT_MAX 65535
#define CHUNK 1048576u /* the digests' chunk: 1 MiB, as the scheme has it */
#define BLOCK_MAGIC "APK Sig Block 42"
#define MAGIC_SIZE 16
#define BLOCK_TRAILER (8 + MAGIC_SIZE) /* the block's size again, and the magic */
#define V2_ID 0x7109871au
#define ALGORITHM_ECDSA_SHA256 0x0201u
#define SPKI_SIZE 91
#define KEY_HEADER "koprulu-android-key 1"
#define SUBJECT "Koprulu Sector"

/* --- little endian --- */

static uint32_t rd16(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t rd32(const uint8_t *p)
{
	return rd16(p) | rd16(p + 2) << 16;
}

static uint64_t rd64(const uint8_t *p)
{
	return (uint64_t)rd32(p) | (uint64_t)rd32(p + 4) << 32;
}

static void wr32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static void put32(KpBuf *b, uint32_t v)
{
	uint8_t t[4];
	wr32(t, v);
	kp_buf_add(b, t, 4);
}

static void put64(KpBuf *b, uint64_t v)
{
	put32(b, (uint32_t)v);
	put32(b, (uint32_t)(v >> 32));
}

/* A field of the scheme: the length of part in four bytes, then part. */
static void put_field(KpBuf *b, const KpBuf *part)
{
	put32(b, (uint32_t)part->size);
	kp_buf_add(b, part->data, part->size);
}

/* --- DER --- */

/* tag, the length and content to out. */
static void der(KpBuf *out, uint8_t tag, const void *content, size_t n)
{
	kp_buf_char(out, (char)tag);
	if (n < 128) {
		kp_buf_char(out, (char)n);
	} else if (n < 256) {
		kp_buf_char(out, (char)0x81);
		kp_buf_char(out, (char)n);
	} else {
		kp_buf_char(out, (char)0x82);
		kp_buf_char(out, (char)(n >> 8));
		kp_buf_char(out, (char)n);
	}
	kp_buf_add(out, content, n);
}

static void der_part(KpBuf *out, uint8_t tag, const KpBuf *part)
{
	der(out, tag, part->data, part->size);
}

/* A big endian unsigned number of 32 bytes as an INTEGER: no leading zero but the one a set top bit needs. */
static void der_integer(KpBuf *out, const uint8_t v[32])
{
	uint8_t t[33];
	size_t skip = 0;
	while (skip < 31 && v[skip] == 0) skip++;
	t[0] = 0;
	memcpy(t + 1, v + skip, 32 - skip);
	if (t[1] & 0x80) der(out, 0x02, t, 33 - skip);
	else der(out, 0x02, t + 1, 32 - skip);
}

/* The signature's r and s (32 bytes each) as an ECDSA-Sig-Value. */
static void der_signature(KpBuf *out, const uint8_t sig[64])
{
	KpBuf body;
	kp_buf_init(&body);
	der_integer(&body, sig);
	der_integer(&body, sig + 32);
	der_part(out, 0x30, &body);
	kp_buf_free(&body);
}

/* A DER INTEGER's number in the 32 bytes at out (leading zeros dropped, short ones padded), moving s past it: 0, or -1. */
static int der_read_integer(const uint8_t **p, const uint8_t *end, uint8_t out[32])
{
	size_t n;
	if (end - *p < 2 || (*p)[0] != 0x02) return -1;
	n = (*p)[1];
	*p += 2;
	if (n == 0 || n > 33 || (size_t)(end - *p) < n) return -1;
	if (n == 33) {
		if ((*p)[0] != 0) return -1;
		(*p)++;
		n--;
	}
	memset(out, 0, 32);
	memcpy(out + (32 - n), *p, n);
	*p += n;
	return 0;
}

/* --- the key, its public part and its self-signed certificate --- */

static const uint8_t SPKI_PREFIX[] = { 0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06, 0x08,
	0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04 };
#define SPKI_PREFIX_SIZE sizeof SPKI_PREFIX
static const uint8_t SIGNATURE_ALGORITHM[] = { 0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02 }; /* ecdsa-with-SHA256 */

static void spki(const KpApkKey *key, uint8_t out[SPKI_SIZE])
{
	memcpy(out, SPKI_PREFIX, SPKI_PREFIX_SIZE);
	memcpy(out + SPKI_PREFIX_SIZE, key->pub, KP_APK_PUBLIC_SIZE);
}

/* micro-ecc's deterministic signature of the message's digest (an HMAC-DRBG over SHA-256 gives the nonce, which it reads
 * as RFC 6979 does not: a valid ECDSA signature, not RFC 6979's): the same key and message give the same signature on
 * every little endian host, so the certificate below is the same at every run. */
typedef struct {
	uECC_HashContext base;
	KpSha256 sha;
	uint8_t tmp[2 * KP_SHA256_SIZE + 64];
} HmacHash;

static void hash_init(const uECC_HashContext *c)
{
	kp_sha256_init(&((HmacHash *)c)->sha);
}

static void hash_update(const uECC_HashContext *c, const uint8_t *message, unsigned size)
{
	kp_sha256_update(&((HmacHash *)c)->sha, message, size);
}

static void hash_finish(const uECC_HashContext *c, uint8_t *result)
{
	kp_sha256_final(&((HmacHash *)c)->sha, result);
}

int kp_apk_ecdsa_sign(const KpApkKey *key, const uint8_t digest[KP_SHA256_SIZE], uint8_t sig[64])
{
	HmacHash h;
	memset(&h, 0, sizeof h);
	h.base.init_hash = hash_init;
	h.base.update_hash = hash_update;
	h.base.finish_hash = hash_finish;
	h.base.block_size = 64;
	h.base.result_size = KP_SHA256_SIZE;
	h.base.tmp = h.tmp;
	return uECC_sign_deterministic(key->secret, digest, KP_SHA256_SIZE, &h.base, sig, uECC_secp256r1()) ? 0 : -1;
}

/* The certificate's name: a Name (a sequence) of one relative name (a set) of the common name's attribute. */
static void name(KpBuf *out)
{
	static const uint8_t COMMON_NAME[] = { 0x06, 0x03, 0x55, 0x04, 0x03 };
	KpBuf attribute, entry, set;
	kp_buf_init(&attribute);
	kp_buf_init(&entry);
	kp_buf_init(&set);
	kp_buf_add(&attribute, COMMON_NAME, sizeof COMMON_NAME);
	der(&attribute, 0x0c, SUBJECT, strlen(SUBJECT));
	der_part(&entry, 0x30, &attribute);
	der_part(&set, 0x31, &entry);
	der_part(out, 0x30, &set);
	kp_buf_free(&attribute);
	kp_buf_free(&entry);
	kp_buf_free(&set);
}

/* The buffers a function works with: all made empty, all freed. */
static void bufs_init(KpBuf *b, size_t n)
{
	size_t k;
	for (k = 0; k < n; k++) kp_buf_init(&b[k]);
}

static void bufs_free(KpBuf *b, size_t n)
{
	size_t k;
	for (k = 0; k < n; k++) kp_buf_free(&b[k]);
}

/* The key's X.509 certificate, version 3, self-signed (Android takes the certificate as the signer's identity and
 * checks no chain), valid 2024 to 2049: -1 when the signature fails. */
static int certificate(const KpApkKey *key, KpBuf *cert)
{
	static const uint8_t VERSION[] = { 0xa0, 0x03, 0x02, 0x01, 0x02 }, SERIAL[] = { 0x02, 0x01, 0x01 };
	enum { ISSUER, VALIDITY, BODY, TBS, SIGNATURE, BITS, CONTENT, BUFS };
	KpBuf b[BUFS];
	uint8_t key_info[SPKI_SIZE], digest[KP_SHA256_SIZE], sig[64];
	int rc;
	bufs_init(b, BUFS);
	name(&b[ISSUER]);
	der(&b[VALIDITY], 0x17, "240101000000Z", 13);
	der(&b[VALIDITY], 0x17, "491231235959Z", 13);
	spki(key, key_info);
	kp_buf_add(&b[BODY], VERSION, sizeof VERSION);
	kp_buf_add(&b[BODY], SERIAL, sizeof SERIAL);
	kp_buf_add(&b[BODY], SIGNATURE_ALGORITHM, sizeof SIGNATURE_ALGORITHM);
	kp_buf_add(&b[BODY], b[ISSUER].data, b[ISSUER].size);
	der_part(&b[BODY], 0x30, &b[VALIDITY]);
	kp_buf_add(&b[BODY], b[ISSUER].data, b[ISSUER].size); /* the subject is the issuer */
	kp_buf_add(&b[BODY], key_info, sizeof key_info);
	der_part(&b[TBS], 0x30, &b[BODY]);
	kp_sha256(b[TBS].data, b[TBS].size, digest);
	rc = kp_apk_ecdsa_sign(key, digest, sig);
	if (rc == 0) {
		der_signature(&b[SIGNATURE], sig);
		kp_buf_char(&b[BITS], 0); /* no unused bits */
		kp_buf_add(&b[BITS], b[SIGNATURE].data, b[SIGNATURE].size);
		kp_buf_add(&b[CONTENT], b[TBS].data, b[TBS].size);
		kp_buf_add(&b[CONTENT], SIGNATURE_ALGORITHM, sizeof SIGNATURE_ALGORITHM);
		der_part(&b[CONTENT], 0x03, &b[BITS]);
		kp_buf_init(cert);
		der_part(cert, 0x30, &b[CONTENT]);
	}
	bufs_free(b, BUFS);
	return rc;
}

int kp_apk_key_from_secret(KpApkKey *key, const uint8_t secret[KP_APK_SECRET_SIZE])
{
	memcpy(key->secret, secret, KP_APK_SECRET_SIZE);
	return uECC_compute_public_key(key->secret, key->pub, uECC_secp256r1()) ? 0 : -1;
}

static int write_key_file(const char *path, const KpApkKey *key, char *err, size_t err_size)
{
	char text[128], hex[2 * KP_APK_SECRET_SIZE + 1];
	size_t k, n;
	FILE *f;
#ifndef _WIN32
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600); /* the owner's alone, whatever the umask */
	f = fd < 0 ? NULL : fdopen(fd, "wb");
	if (fd >= 0 && !f) close(fd);
#else
	f = fopen(path, "wb");
#endif
	if (!f) {
		snprintf(err, err_size, "cannot write the key %s: %s", path, strerror(errno));
		return -1;
	}
	for (k = 0; k < KP_APK_SECRET_SIZE; k++) snprintf(hex + 2 * k, 3, "%02x", key->secret[k]);
	n = (size_t)snprintf(text, sizeof text, "%s\n%s\n", KEY_HEADER, hex);
	if (fwrite(text, 1, n, f) != n || fclose(f) != 0) {
		snprintf(err, err_size, "cannot write the key %s", path);
		return -1;
	}
	return 0;
}

int kp_apk_key_load(const char *path, KpApkKey *key, int *created, char *err, size_t err_size)
{
	size_t size = 0, header = strlen(KEY_HEADER);
	uint8_t *text = kp_fs_read(path, &size, err, err_size), secret[KP_APK_SECRET_SIZE];
	*created = 0;
	if (text) {
		int ok = size >= header + 1 + 2 * KP_APK_SECRET_SIZE && memcmp(text, KEY_HEADER, header) == 0 && text[header] == '\n'
			&& kp_hex_decode((const char *)text + header + 1, secret, KP_APK_SECRET_SIZE) == 0
			&& kp_apk_key_from_secret(key, secret) == 0;
		free(text);
		if (!ok) snprintf(err, err_size, "%s is no key of kp_convert's (delete it for a new one: the APKs signed with this one then cannot be updated)", path);
		return ok ? 0 : -1;
	}
	if (err[0]) return -1; /* it exists and cannot be read */
	if (!uECC_make_key(key->pub, key->secret, uECC_secp256r1())) {
		snprintf(err, err_size, "cannot make a key: no random bytes from the system");
		return -1;
	}
	if (write_key_file(path, key, err, err_size) != 0) return -1;
	*created = 1;
	return 0;
}

/* --- the archive's end --- */

typedef struct {
	uint64_t size;      /* the file's */
	uint64_t eocd;      /* where the end record starts */
	uint64_t cd_offset; /* the central directory, which ends where the end record starts */
	uint64_t cd_size;
} Layout;

static int locate(FILE *f, uint64_t size, Layout *l, char *err, size_t err_size)
{
	static uint8_t tail[EOCD_SIZE + COMMENT_MAX];
	uint64_t from = size > sizeof tail ? size - sizeof tail : 0;
	size_t n = (size_t)(size - from), k = 0;
	int found = 0;
	if (kp_fs_seek(f, from) != 0 || fread(tail, 1, n, f) != n) {
		snprintf(err, err_size, "the archive cannot be read");
		return -1;
	}
	/* the last record whose comment ends the file, from the end: k is its place when found */
	if (n >= EOCD_SIZE) {
		for (k = n - EOCD_SIZE + 1; k-- > 0;) {
			if (rd32(tail + k) == EOCD_SIGNATURE && k + EOCD_SIZE + rd16(tail + k + 20) == n) {
				found = 1;
				break;
			}
		}
	}
	if (!found) {
		snprintf(err, err_size, "no zip archive: its end record cannot be found");
		return -1;
	}
	if (rd32(tail + k + 16) == 0xffffffffu || rd32(tail + k + 12) == 0xffffffffu || rd16(tail + k + 10) == 0xffffu
		|| (k >= 20 && rd32(tail + k - 20) == ZIP64_LOCATOR_SIGNATURE)) {
		snprintf(err, err_size, "a ZIP64 archive: an APK is not one (it stays under 4 GiB)");
		return -1;
	}
	l->size = size;
	l->eocd = from + k;
	l->cd_offset = rd32(tail + k + 16);
	l->cd_size = rd32(tail + k + 12);
	if (l->cd_offset + l->cd_size != l->eocd) {
		snprintf(err, err_size, "the archive's central directory is not followed by its end record at once");
		return -1;
	}
	return 0;
}

/* The signing block before the central directory: its size field's value (the block is that and 8 bytes), 0 when there
 * is none, -1 when it is damaged. */
static int64_t block_size(FILE *f, const Layout *l, char *err, size_t err_size)
{
	uint8_t trailer[BLOCK_TRAILER], lead[8];
	uint64_t size;
	if (l->cd_offset < BLOCK_TRAILER) return 0;
	if (kp_fs_seek(f, l->cd_offset - BLOCK_TRAILER) != 0 || fread(trailer, 1, sizeof trailer, f) != sizeof trailer) {
		snprintf(err, err_size, "the archive cannot be read");
		return -1;
	}
	if (memcmp(trailer + 8, BLOCK_MAGIC, MAGIC_SIZE) != 0) return 0;
	size = rd64(trailer);
	if (size < BLOCK_TRAILER || size + 8 > l->cd_offset) {
		snprintf(err, err_size, "the signing block's size is damaged");
		return -1;
	}
	if (kp_fs_seek(f, l->cd_offset - size - 8) != 0 || fread(lead, 1, 8, f) != 8 || rd64(lead) != size) {
		snprintf(err, err_size, "the signing block's two sizes differ");
		return -1;
	}
	return (int64_t)size;
}

/* The bytes of [from, size) of the file. */
static uint8_t *read_from(FILE *f, uint64_t from, uint64_t size, char *err, size_t err_size)
{
	size_t n = (size_t)(size - from);
	uint8_t *b = (uint8_t *)malloc(n ? n : 1);
	if (!b || kp_fs_seek(f, from) != 0 || fread(b, 1, n, f) != n) {
		free(b);
		snprintf(err, err_size, "the archive cannot be read");
		return NULL;
	}
	return b;
}

static FILE *open_archive(const char *path, const char *mode, uint64_t *size, char *err, size_t err_size)
{
	FILE *f;
	if (kp_fs_size(path, size) != 0 || !(f = fopen(path, mode))) {
		snprintf(err, err_size, "cannot open %s", path);
		return NULL;
	}
	return f;
}

int kp_apk_unsign(const char *path, char *err, size_t err_size)
{
	Layout l;
	uint64_t size, start;
	int64_t block;
	uint8_t *tail;
	size_t tail_size;
	int ok;
	FILE *f = open_archive(path, "r+b", &size, err, err_size);
	if (!f) return -1;
	if (locate(f, size, &l, err, err_size) != 0 || (block = block_size(f, &l, err, err_size)) < 0) {
		fclose(f);
		return -1;
	}
	if (block == 0) {
		fclose(f);
		return 0;
	}
	start = l.cd_offset - (uint64_t)block - 8;
	tail_size = (size_t)(size - l.cd_offset);
	if (!(tail = read_from(f, l.cd_offset, size, err, err_size))) {
		fclose(f);
		return -1;
	}
	wr32(tail + (l.eocd - l.cd_offset) + 16, (uint32_t)start); /* the central directory moves to where the block started */
	ok = kp_fs_seek(f, start) == 0 && fwrite(tail, 1, tail_size, f) == tail_size && kp_fs_truncate(f, start + tail_size) == 0;
	free(tail);
	if (fclose(f) != 0 || !ok) {
		snprintf(err, err_size, "cannot take the signing block out of %s", path);
		return -1;
	}
	return 1;
}

/* --- the digests --- */

typedef struct {
	const char *path;
	uint64_t length;  /* the entries' bytes */
	size_t chunks;
	size_t per_job;
	uint8_t *digests; /* 32 bytes a chunk */
	char *failed;     /* a job's, set by that job alone */
} Hashing;

static size_t chunk_count(uint64_t bytes)
{
	return (size_t)((bytes + CHUNK - 1) / CHUNK);
}

static void chunk_digest(const uint8_t *data, size_t size, uint8_t out[KP_SHA256_SIZE])
{
	KpSha256 s;
	uint8_t head[5];
	head[0] = 0xa5;
	wr32(head + 1, (uint32_t)size);
	kp_sha256_init(&s);
	kp_sha256_update(&s, head, sizeof head);
	kp_sha256_update(&s, data, size);
	kp_sha256_final(&s, out);
}

static void hash_job(void *ctx, int job)
{
	Hashing *h = (Hashing *)ctx;
	size_t first = (size_t)job * h->per_job, last = first + h->per_job < h->chunks ? first + h->per_job : h->chunks, k;
	FILE *f = fopen(h->path, "rb"); /* a stream of its own: the jobs read at once */
	uint8_t *buf = (uint8_t *)malloc(CHUNK);
	int ok = f && buf && kp_fs_seek(f, (uint64_t)first * CHUNK) == 0;
	for (k = first; ok && k < last; k++) {
		uint64_t at = (uint64_t)k * CHUNK;
		size_t n = (size_t)(h->length - at < CHUNK ? h->length - at : CHUNK);
		ok = fread(buf, 1, n, f) == n;
		if (ok) chunk_digest(buf, n, h->digests + k * KP_SHA256_SIZE);
	}
	if (!ok) h->failed[job] = 1;
	free(buf);
	if (f) fclose(f);
}

/* The digests of memory's chunks to out: how many. */
static size_t memory_digests(const uint8_t *data, size_t size, uint8_t *out)
{
	size_t k, count = chunk_count(size);
	for (k = 0; k < count; k++) {
		size_t at = k * CHUNK, n = size - at < CHUNK ? size - at : CHUNK;
		chunk_digest(data + at, n, out + k * KP_SHA256_SIZE);
	}
	return count;
}

/* The digest the signature is over: the chunks' digests of the entries (the file's first `entries` bytes), the central
 * directory and the end record (its offset of the central directory as it stood when the signature was made: the
 * entries' end), under the top digest's prefix. */
static int top_digest(const char *path, uint64_t entries, const uint8_t *cd, size_t cd_size, const uint8_t *eocd, size_t eocd_size,
	int threads, uint8_t top[KP_SHA256_SIZE], char *err, size_t err_size)
{
	size_t a = chunk_count(entries), b = chunk_count(cd_size), c = chunk_count(eocd_size), total = a + b + c, k;
	int jobs = threads < 1 ? 1 : threads, job, failed = 0;
	uint8_t *digests = (uint8_t *)malloc(total * KP_SHA256_SIZE), *record = (uint8_t *)malloc(eocd_size ? eocd_size : 1);
	Hashing h;
	KpSha256 s;
	uint8_t head[5];
	if (!digests || !record) {
		free(digests);
		free(record);
		snprintf(err, err_size, "out of memory");
		return -1;
	}
	if ((size_t)jobs > a) jobs = (int)(a ? a : 1);
	h.path = path;
	h.length = entries;
	h.chunks = a;
	h.per_job = a ? (a + (size_t)jobs - 1) / (size_t)jobs : 1;
	jobs = (int)(a ? (a + h.per_job - 1) / h.per_job : 1);
	h.digests = digests;
	h.failed = (char *)calloc((size_t)jobs, 1);
	if (!h.failed) {
		free(digests);
		free(record);
		snprintf(err, err_size, "out of memory");
		return -1;
	}
	kp_work_run(hash_job, &h, jobs, jobs);
	for (job = 0; job < jobs; job++) failed |= h.failed[job];
	free(h.failed);
	if (failed) {
		free(digests);
		free(record);
		snprintf(err, err_size, "cannot read the entries of %s", path);
		return -1;
	}
	memory_digests(cd, cd_size, digests + a * KP_SHA256_SIZE);
	memcpy(record, eocd, eocd_size);
	wr32(record + 16, (uint32_t)entries);
	memory_digests(record, eocd_size, digests + (a + b) * KP_SHA256_SIZE);
	head[0] = 0x5a;
	wr32(head + 1, (uint32_t)total);
	kp_sha256_init(&s);
	kp_sha256_update(&s, head, sizeof head);
	for (k = 0; k < total; k++) kp_sha256_update(&s, digests + k * KP_SHA256_SIZE, KP_SHA256_SIZE);
	kp_sha256_final(&s, top);
	free(digests);
	free(record);
	return 0;
}

/* --- the block --- */

/* The scheme's v2 signing block for the digest top, signed by key. */
static int make_block(const KpApkKey *key, const uint8_t top[KP_SHA256_SIZE], KpBuf *block, char *err, size_t err_size)
{
	enum { CERT, DIGEST_RECORD, DIGESTS, CERTS, SIGNED_DATA, SIG_DER, SIGNATURE_RECORD, SIGNATURES, SIGNER, SIGNERS, VALUE, PAIR, BUFS };
	KpBuf b[BUFS];
	uint8_t key_info[SPKI_SIZE], digest[KP_SHA256_SIZE], sig[64];
	uint64_t trailer;
	bufs_init(b, BUFS);
	if (certificate(key, &b[CERT]) != 0) {
		snprintf(err, err_size, "cannot sign the certificate");
		bufs_free(b, BUFS);
		return -1;
	}
	/* the signed data: the digests, the certificates, no additional attributes */
	put32(&b[DIGEST_RECORD], ALGORITHM_ECDSA_SHA256);
	put32(&b[DIGEST_RECORD], KP_SHA256_SIZE);
	kp_buf_add(&b[DIGEST_RECORD], top, KP_SHA256_SIZE);
	put_field(&b[DIGESTS], &b[DIGEST_RECORD]);
	put_field(&b[SIGNED_DATA], &b[DIGESTS]);
	put_field(&b[CERTS], &b[CERT]);
	put_field(&b[SIGNED_DATA], &b[CERTS]);
	put32(&b[SIGNED_DATA], 0);
	kp_sha256(b[SIGNED_DATA].data, b[SIGNED_DATA].size, digest);
	if (kp_apk_ecdsa_sign(key, digest, sig) != 0) {
		snprintf(err, err_size, "cannot sign");
		bufs_free(b, BUFS);
		return -1;
	}
	der_signature(&b[SIG_DER], sig);
	put32(&b[SIGNATURE_RECORD], ALGORITHM_ECDSA_SHA256);
	put32(&b[SIGNATURE_RECORD], (uint32_t)b[SIG_DER].size);
	kp_buf_add(&b[SIGNATURE_RECORD], b[SIG_DER].data, b[SIG_DER].size);
	put_field(&b[SIGNATURES], &b[SIGNATURE_RECORD]);
	/* the signer: its signed data, its signatures, its public key */
	put_field(&b[SIGNER], &b[SIGNED_DATA]);
	put_field(&b[SIGNER], &b[SIGNATURES]);
	spki(key, key_info);
	put32(&b[SIGNER], SPKI_SIZE);
	kp_buf_add(&b[SIGNER], key_info, sizeof key_info);
	put_field(&b[SIGNERS], &b[SIGNER]);
	put_field(&b[VALUE], &b[SIGNERS]);
	/* the pair (its size, its id, its value) in the block: the size, the pairs, the size again, the magic */
	put64(&b[PAIR], 4 + b[VALUE].size);
	put32(&b[PAIR], V2_ID);
	kp_buf_add(&b[PAIR], b[VALUE].data, b[VALUE].size);
	trailer = b[PAIR].size + BLOCK_TRAILER;
	kp_buf_init(block);
	put64(block, trailer);
	kp_buf_add(block, b[PAIR].data, b[PAIR].size);
	put64(block, trailer);
	kp_buf_add(block, BLOCK_MAGIC, MAGIC_SIZE);
	bufs_free(b, BUFS);
	return 0;
}

int kp_apk_sign(const char *path, const KpApkKey *key, int threads, char *err, size_t err_size)
{
	Layout l;
	uint64_t size;
	uint8_t *tail, top[KP_SHA256_SIZE];
	size_t tail_size;
	KpBuf block;
	int64_t had;
	int ok;
	FILE *f = open_archive(path, "rb", &size, err, err_size);
	if (!f) return -1;
	if (locate(f, size, &l, err, err_size) != 0 || (had = block_size(f, &l, err, err_size)) < 0) {
		fclose(f);
		return -1;
	}
	if (had > 0) {
		fclose(f);
		snprintf(err, err_size, "%s is signed already (kp_apk_unsign first)", path);
		return -1;
	}
	tail_size = (size_t)(size - l.cd_offset);
	tail = read_from(f, l.cd_offset, size, err, err_size);
	fclose(f);
	if (!tail) return -1;
	if (top_digest(path, l.cd_offset, tail, (size_t)l.cd_size, tail + l.cd_size, tail_size - (size_t)l.cd_size, threads, top, err, err_size) != 0
		|| make_block(key, top, &block, err, err_size) != 0) {
		free(tail);
		return -1;
	}
	/* the central directory and the end record move down the block's length: the block goes where the directory began */
	wr32(tail + l.cd_size + 16, (uint32_t)(l.cd_offset + block.size));
	f = fopen(path, "r+b");
	ok = f && kp_fs_seek(f, l.cd_offset) == 0 && fwrite(block.data, 1, block.size, f) == block.size
		&& fwrite(tail, 1, tail_size, f) == tail_size;
	if (f && fclose(f) != 0) ok = 0;
	kp_buf_free(&block);
	free(tail);
	if (!ok) {
		snprintf(err, err_size, "cannot write the signing block into %s", path);
		return -1;
	}
	return 0;
}

/* --- checking a block --- */

typedef struct {
	const uint8_t *p;
	size_t n;
} Span;

static int take32(Span *s, uint32_t *v)
{
	if (s->n < 4) return -1;
	*v = rd32(s->p);
	s->p += 4;
	s->n -= 4;
	return 0;
}

/* A field of the scheme (four bytes of length, then that many) taken from s into out. */
static int take_field(Span *s, Span *out)
{
	uint32_t n;
	if (take32(s, &n) != 0 || n > s->n) return -1;
	out->p = s->p;
	out->n = n;
	s->p += n;
	s->n -= n;
	return 0;
}

int kp_apk_verify(const char *path, uint8_t pub[KP_APK_PUBLIC_SIZE], int threads, char *err, size_t err_size)
{
	Layout l;
	uint64_t size, start;
	int64_t block;
	uint8_t *bytes = NULL, *tail = NULL, top[KP_SHA256_SIZE], digest[KP_SHA256_SIZE], sig[64], key[KP_APK_PUBLIC_SIZE];
	Span pairs, value = { NULL, 0 }, signers, signer, signed_data, signatures, signature, key_span, digests, record, data;
	uint32_t id, algorithm, digest_size, sig_size;
	uint64_t pair_size;
	const uint8_t *d, *end;
	uint8_t r[32], s[32];
	size_t tail_size;
	int found = 0, rc = -1;
	FILE *f = open_archive(path, "rb", &size, err, err_size);
	if (!f) return -1;
	if (locate(f, size, &l, err, err_size) != 0) {
		fclose(f);
		return -1;
	}
	block = block_size(f, &l, err, err_size);
	if (block == 0) snprintf(err, err_size, "%s holds no signing block", path);
	if (block <= 0) {
		fclose(f);
		return -1;
	}
	start = l.cd_offset - (uint64_t)block - 8;
	bytes = read_from(f, start, l.cd_offset, err, err_size);
	tail = bytes ? read_from(f, l.cd_offset, size, err, err_size) : NULL;
	fclose(f);
	if (!bytes || !tail) {
		free(bytes);
		free(tail);
		return -1;
	}
	tail_size = (size_t)(size - l.cd_offset);
	/* the pairs: after the size, up to the size's repeat and the magic */
	pairs.p = bytes + 8;
	pairs.n = (size_t)block - BLOCK_TRAILER;
	while (pairs.n > 0) {
		Span one;
		if (pairs.n < 8 || (pair_size = rd64(pairs.p), pair_size < 4 || pair_size > pairs.n - 8)) {
			snprintf(err, err_size, "the signing block's pairs are damaged");
			goto done;
		}
		id = rd32(pairs.p + 8);
		one.p = pairs.p + 12;
		one.n = (size_t)pair_size - 4;
		if (id == V2_ID) {
			value = one;
			found = 1;
		}
		pairs.p += 8 + pair_size;
		pairs.n -= 8 + (size_t)pair_size;
	}
	if (!found) {
		snprintf(err, err_size, "the signing block holds no v2 signature");
		goto done;
	}
	if (take_field(&value, &signers) != 0 || take_field(&signers, &signer) != 0 || take_field(&signer, &signed_data) != 0
		|| take_field(&signer, &signatures) != 0 || take_field(&signer, &key_span) != 0) {
		snprintf(err, err_size, "the v2 signature is damaged");
		goto done;
	}
	data = signed_data;
	if (take_field(&data, &digests) != 0 || take_field(&digests, &record) != 0 || take32(&record, &algorithm) != 0
		|| take32(&record, &digest_size) != 0 || algorithm != ALGORITHM_ECDSA_SHA256 || digest_size != KP_SHA256_SIZE
		|| record.n != KP_SHA256_SIZE) {
		snprintf(err, err_size, "the v2 signature's digest is not SHA-256's of an ECDSA P-256 signer");
		goto done;
	}
	if (take_field(&signatures, &signature) != 0 || take32(&signature, &algorithm) != 0 || algorithm != ALGORITHM_ECDSA_SHA256
		|| take32(&signature, &sig_size) != 0 || sig_size != signature.n || sig_size < 8) {
		snprintf(err, err_size, "the v2 signature holds no ECDSA P-256 signature");
		goto done;
	}
	d = signature.p;
	end = signature.p + signature.n;
	if (d[0] != 0x30 || (size_t)(d[1]) + 2 != signature.n || (d += 2, der_read_integer(&d, end, r) != 0)
		|| der_read_integer(&d, end, s) != 0 || d != end) {
		snprintf(err, err_size, "the v2 signature's ECDSA value is damaged");
		goto done;
	}
	memcpy(sig, r, 32);
	memcpy(sig + 32, s, 32);
	if (key_span.n != SPKI_SIZE || memcmp(key_span.p, SPKI_PREFIX, SPKI_PREFIX_SIZE) != 0) {
		snprintf(err, err_size, "the v2 signer's key is no P-256 public key");
		goto done;
	}
	memcpy(key, key_span.p + SPKI_PREFIX_SIZE, KP_APK_PUBLIC_SIZE);
	kp_sha256(signed_data.p, signed_data.n, digest);
	if (!uECC_verify(key, digest, KP_SHA256_SIZE, sig, uECC_secp256r1())) {
		snprintf(err, err_size, "the v2 signature does not match its signed data");
		goto done;
	}
	if (top_digest(path, start, tail, (size_t)l.cd_size, tail + l.cd_size, tail_size - (size_t)l.cd_size, threads, top, err, err_size) != 0) goto done;
	if (memcmp(top, record.p, KP_SHA256_SIZE) != 0) {
		snprintf(err, err_size, "the archive's digest is not the signed one: it was changed after it was signed");
		goto done;
	}
	if (pub) memcpy(pub, key, KP_APK_PUBLIC_SIZE);
	rc = 0;
done:
	free(bytes);
	free(tail);
	return rc;
}
