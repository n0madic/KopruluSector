/*
 * kp_convert package (native/kp_convert/kp_package.c, kp_apk_sign.c; ADR 0031): the files a package of each platform
 * carries, the signing key and micro-ecc's deterministic signature, an APK's v2 signature made and checked (and broken by a changed
 * byte), the repack put into an APK and an IPA as stored entries with the old entries where they were, and what the
 * command refuses. Built with KP_ENCODERS only (the host's tools, CMakeLists.txt); elsewhere its tests skip. The
 * signature is checked by Android's own verifier (apksigner) by hand: tools/release.sh runs it over the release's APK.
 */
#include "kp_test.h"

#ifdef KP_ENCODERS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "ioapi.h"
#include "unzip.h"
#include "zip.h"

#include "kp_apk_sign.h"
#include "kp_fs.h"
#include "kp_package.h"
#include "kp_sha256.h"
#include "uECC.h"

#define MIB 1048576u

static uint8_t pattern(size_t k, int seed)
{
	return (uint8_t)((k * 131 + (k >> 8) * 7 + (size_t)seed * 29 + 3) & 0xff);
}

static void join(KpT *T, char *out, size_t size, const char *dir, const char *name)
{
	snprintf(out, size, "%s/%s", dir, name);
	(void)T;
}

/* A file of n bytes of the pattern seed gives. */
static void write_pattern(KpT *T, const char *path, size_t n, int seed)
{
	uint8_t *b = (uint8_t *)malloc(n ? n : 1);
	char err[256];
	size_t k;
	if (!b) kp_t_skip(T, "out of memory");
	for (k = 0; k < n; k++) b[k] = pattern(k, seed);
	kp_t_eq(T, kp_fs_write(path, b, n, err, sizeof err), 0, "%s: %s", path, err);
	free(b);
}

/* A zip of stored entries (count of them, names[k] of sizes[k] bytes of pattern k). */
static void make_zip(KpT *T, const char *path, const char *const *names, const size_t *sizes, int count)
{
	zipFile z = zipOpen64(path, APPEND_STATUS_CREATE);
	zip_fileinfo info;
	int k;
	memset(&info, 0, sizeof info);
	info.tmz_date.tm_year = 2026;
	info.tmz_date.tm_mday = 1;
	kp_t_ok(T, z != NULL, "%s is made", path);
	for (k = 0; k < count; k++) {
		size_t at, n = sizes[k];
		uint8_t *b = (uint8_t *)malloc(n ? n : 1);
		if (!b) kp_t_skip(T, "out of memory");
		for (at = 0; at < n; at++) b[at] = pattern(at, k);
		kp_t_eq(T, zipOpenNewFileInZip64(z, names[k], &info, NULL, 0, NULL, 0, NULL, 0, 0, 0), ZIP_OK, "%s starts", names[k]);
		kp_t_eq(T, zipWriteInFileInZip(z, b, (unsigned)n), ZIP_OK, "%s is written", names[k]);
		kp_t_eq(T, zipCloseFileInZip(z), ZIP_OK, "%s ends", names[k]);
		free(b);
	}
	kp_t_eq(T, zipClose(z, NULL), ZIP_OK, "the zip is closed");
}

/* An entry's bytes (released at the end), its method and size; NULL when the archive has none of that name. The
 * entry's CRC is checked by closing it. */
static uint8_t *entry(KpT *T, const char *path, const char *name, size_t *size, int *method)
{
	unzFile u = unzOpen64(path);
	unz_file_info64 info;
	uint8_t *b;
	size_t got = 0;
	int n;
	kp_t_ok(T, u != NULL, "%s opens as a zip", path);
	if (unzLocateFile(u, name, 1) != UNZ_OK) {
		unzClose(u);
		return NULL;
	}
	kp_t_eq(T, unzGetCurrentFileInfo64(u, &info, NULL, 0, NULL, 0, NULL, 0), UNZ_OK, "%s's info", name);
	*size = (size_t)info.uncompressed_size;
	if (method) *method = (int)info.compression_method;
	b = (uint8_t *)malloc(*size + 1);
	if (!b) kp_t_skip(T, "out of memory");
	kp_t_defer(T, free, b);
	kp_t_eq(T, unzOpenCurrentFile(u), UNZ_OK, "%s opens", name);
	while (got < *size && (n = unzReadCurrentFile(u, b + got, (unsigned)(*size - got))) > 0) got += (size_t)n;
	kp_t_eq(T, (int64_t)got, (int64_t)*size, "%s is read whole", name);
	kp_t_eq(T, unzCloseCurrentFile(u), UNZ_OK, "%s's CRC", name);
	unzClose(u);
	return b;
}

static int entry_is_pattern(KpT *T, const char *path, const char *name, size_t size, int seed)
{
	size_t got = 0, k;
	int method = -1;
	uint8_t *b = entry(T, path, name, &got, &method);
	if (!b || got != size || method != 0) return 0;
	for (k = 0; k < size; k++)
		if (b[k] != pattern(k, seed)) return 0;
	return 1;
}

/* Where the central directory starts, by the end record (an archive without a comment). */
static uint32_t cd_offset(KpT *T, const char *path)
{
	uint8_t tail[22];
	uint64_t size;
	FILE *f;
	kp_t_eq(T, kp_fs_size(path, &size), 0, "%s's size", path);
	f = fopen(path, "rb");
	kp_t_ok(T, f && kp_fs_seek(f, size - 22) == 0 && fread(tail, 1, 22, f) == 22, "%s's end record", path);
	fclose(f);
	return (uint32_t)tail[16] | (uint32_t)tail[17] << 8 | (uint32_t)tail[18] << 16 | (uint32_t)tail[19] << 24;
}

static int same_prefix(KpT *T, const char *a, const char *b, uint64_t n)
{
	uint8_t *x = (uint8_t *)malloc(MIB), *y = (uint8_t *)malloc(MIB);
	FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
	int same = x && y && fa && fb;
	if (!x || !y) kp_t_skip(T, "out of memory");
	while (same && n > 0) {
		size_t take = n < MIB ? (size_t)n : MIB;
		same = fread(x, 1, take, fa) == take && fread(y, 1, take, fb) == take && memcmp(x, y, take) == 0;
		n -= take;
	}
	if (fa) fclose(fa);
	if (fb) fclose(fb);
	free(x);
	free(y);
	return same;
}

static int files_equal(KpT *T, const char *a, const char *b)
{
	uint64_t sa, sb;
	return kp_fs_size(a, &sa) == 0 && kp_fs_size(b, &sb) == 0 && sa == sb && same_prefix(T, a, b, sa);
}

/* A copy of a file. */
static void copy_to(KpT *T, const char *from, const char *to)
{
	char err[256];
	size_t size = 0;
	uint8_t *b = kp_fs_read(from, &size, err, sizeof err);
	kp_t_ok(T, b != NULL, "%s is read: %s", from, err);
	kp_t_eq(T, kp_fs_write(to, b, size, err, sizeof err), 0, "%s: %s", to, err);
	free(b);
}

/* --- the choice --- */

static const char *const ALL[] = {
	"core", "music", "protoss-protoss01", "terran-terran01", "zerg-zerg01", "cinematics", "cinematics-hd2", "hd", "hd2", "hd2-astc",
	"hd2-etc2", "ui-hd", "ui-hd2", "portraits", "locale-dede", "locale-ruru", NULL,
};

/* A repack folder of the groups named (without their prefix and suffix), plus a file the player does not read. */
static const char *make_repack(KpT *T, const char *const *groups, const char *skip)
{
	const char *dir = kp_t_temp_dir(T, NULL);
	char path[KP_T_PATH], name[96];
	int k;
	for (k = 0; groups[k]; k++) {
		if (skip && strcmp(groups[k], skip) == 0) continue;
		snprintf(name, sizeof name, "koprulu-%s.mpq", groups[k]);
		join(T, path, sizeof path, dir, name);
		write_pattern(T, path, 100 + (size_t)k, k);
	}
	join(T, path, sizeof path, dir, "other.mpq");
	write_pattern(T, path, 10, 0);
	return dir;
}

/* Whether the chosen names are exactly those of the comma separated list (the groups without prefix and suffix). */
static void chose(KpT *T, char **names, int count, const char *csv, const char *what)
{
	char list[512];
	char *token;
	int expected = 0, k;
	snprintf(list, sizeof list, "%s", csv);
	for (token = strtok(list, ","); token; token = strtok(NULL, ",")) {
		char name[96];
		int found = 0;
		snprintf(name, sizeof name, "koprulu-%s.mpq", token);
		for (k = 0; k < count; k++) found |= strcmp(names[k], name) == 0;
		kp_t_ok(T, found, "%s: %s is in", what, name);
		expected++;
	}
	kp_t_eq(T, count, expected, "%s: how many", what);
}

static char **select_for(KpT *T, const char *dir, KpPackagePlatform p, const char *blocks, const char *cine, const char *locales, int *count)
{
	KpPackageSelect s;
	char err[256];
	char **names;
	memset(&s, 0, sizeof s);
	s.platform = p;
	s.blocks = blocks;
	s.cinematics = cine;
	s.locales = locales;
	names = kp_package_select(dir, &s, count, NULL, 0, err, sizeof err);
	kp_t_ok(T, names != NULL, "the choice: %s", err);
	return names;
}

static void select_follows_the_platform(KpT *T)
{
	const char *dir = make_repack(T, ALL, NULL);
	static const char *const PHONE = "core,music,protoss-protoss01,terran-terran01,zerg-zerg01,locale-dede,locale-ruru,ui-hd2,portraits";
	char expected[512];
	int n;
	char **names = select_for(T, dir, KP_PACKAGE_ANDROID, NULL, NULL, NULL, &n);
	snprintf(expected, sizeof expected, "%s,hd2-astc,cinematics-hd2", PHONE);
	chose(T, names, n, expected, "android");
	kp_package_free(names, n);
	names = select_for(T, dir, KP_PACKAGE_IOS, NULL, NULL, NULL, &n);
	chose(T, names, n, expected, "ios");
	kp_package_free(names, n);
	names = select_for(T, dir, KP_PACKAGE_ANDROID, "etc2", NULL, NULL, &n);
	snprintf(expected, sizeof expected, "%s,hd2-etc2,cinematics-hd2", PHONE);
	chose(T, names, n, expected, "android etc2");
	kp_package_free(names, n);
	names = select_for(T, dir, KP_PACKAGE_IOS_SIM, NULL, NULL, NULL, &n); /* the Simulator's context takes no ASTC */
	chose(T, names, n, expected, "ios-sim");
	kp_package_free(names, n);
	names = select_for(T, dir, KP_PACKAGE_WEB, NULL, NULL, NULL, &n);
	snprintf(expected, sizeof expected, "%s,hd2,cinematics-hd2", PHONE);
	chose(T, names, n, expected, "web");
	kp_package_free(names, n);
}

static void select_follows_the_cinematics_and_the_languages(KpT *T)
{
	const char *dir = make_repack(T, ALL, NULL);
	static const char *const BASE = "core,music,protoss-protoss01,terran-terran01,zerg-zerg01,hd2-astc,ui-hd2,portraits";
	char expected[512];
	int n;
	char **names = select_for(T, dir, KP_PACKAGE_ANDROID, NULL, "sd", "none", &n);
	snprintf(expected, sizeof expected, "%s,cinematics", BASE);
	chose(T, names, n, expected, "sd, no language");
	kp_package_free(names, n);
	names = select_for(T, dir, KP_PACKAGE_ANDROID, NULL, "none", "ruRU", &n);
	snprintf(expected, sizeof expected, "%s,locale-ruru", BASE);
	chose(T, names, n, expected, "none, ruRU");
	kp_package_free(names, n);
	names = select_for(T, dir, KP_PACKAGE_ANDROID, NULL, "both", "DEde, ruRU", &n);
	snprintf(expected, sizeof expected, "%s,cinematics,cinematics-hd2,locale-ruru,locale-dede", BASE);
	chose(T, names, n, expected, "both, two languages");
	kp_package_free(names, n);
	names = select_for(T, dir, KP_PACKAGE_ANDROID, NULL, "hd2", "ruru,dede", &n);
	snprintf(expected, sizeof expected, "%s,cinematics-hd2,locale-ruru,locale-dede", BASE);
	chose(T, names, n, expected, "hd2, languages by commas");
	kp_package_free(names, n);
}

static void select_leaves_out_what_the_repack_lacks(KpT *T)
{
	char err[256];
	int n;
	KpPackageSelect s;
	char **names;
	const char *dir = make_repack(T, ALL, "hd2-astc"); /* no HD set of the phone: no interface and no portraits either */
	names = select_for(T, dir, KP_PACKAGE_ANDROID, NULL, NULL, NULL, &n);
	chose(T, names, n, "core,music,protoss-protoss01,terran-terran01,zerg-zerg01,cinematics-hd2,locale-dede,locale-ruru", "no HD set");
	kp_package_free(names, n);
	dir = make_repack(T, ALL, "cinematics-hd2"); /* auto takes the SD movies then */
	names = select_for(T, dir, KP_PACKAGE_ANDROID, NULL, NULL, "none", &n);
	chose(T, names, n, "core,music,protoss-protoss01,terran-terran01,zerg-zerg01,cinematics,hd2-astc,ui-hd2,portraits", "no HD movies");
	kp_package_free(names, n);
	memset(&s, 0, sizeof s);
	s.platform = KP_PACKAGE_ANDROID;
	s.cinematics = "hd2";
	kp_t_ok(T, kp_package_select(dir, &s, &n, NULL, 0, err, sizeof err) == NULL && strstr(err, "cinematics-hd2") != NULL,
		"a set asked for that is not there is refused: %s", err);
}

static void select_refuses_what_it_cannot_make(KpT *T)
{
	static const char *const NO_CORE[] = { "music", "hd2-astc", NULL };
	char err[256];
	int n;
	KpPackageSelect s;
	const char *dir = make_repack(T, ALL, NULL);
	memset(&s, 0, sizeof s);
	s.platform = KP_PACKAGE_ANDROID;
	s.locales = "frFR";
	kp_t_ok(T, kp_package_select(dir, &s, &n, NULL, 0, err, sizeof err) == NULL && strstr(err, "koprulu-locale-frfr.mpq") != NULL,
		"a language the repack lacks: %s", err);
	s.locales = NULL;
	s.cinematics = "dvd";
	kp_t_ok(T, kp_package_select(dir, &s, &n, NULL, 0, err, sizeof err) == NULL && strstr(err, "dvd") != NULL, "an unknown set: %s", err);
	s.cinematics = NULL;
	s.blocks = "pvrtc";
	kp_t_ok(T, kp_package_select(dir, &s, &n, NULL, 0, err, sizeof err) == NULL && strstr(err, "pvrtc") != NULL, "unknown blocks: %s", err);
	s.blocks = NULL;
	dir = make_repack(T, NO_CORE, NULL);
	kp_t_ok(T, kp_package_select(dir, &s, &n, NULL, 0, err, sizeof err) == NULL && strstr(err, "koprulu-core.mpq") != NULL,
		"no core: %s", err);
}

static void repack_folder_is_where_the_core_is(KpT *T)
{
	const char *dir = kp_t_temp_dir(T, NULL);
	char sub[KP_T_PATH], path[KP_T_PATH], found[KP_T_PATH];
	kp_t_ok(T, kp_package_repack_folder(dir, found, sizeof found) != 0, "an empty folder holds none");
	join(T, sub, sizeof sub, dir, "generated");
	kp_t_eq(T, kp_t_mkdir(sub), 0, NULL);
	join(T, sub, sizeof sub, dir, "generated/repack");
	kp_t_eq(T, kp_t_mkdir(sub), 0, NULL);
	join(T, path, sizeof path, sub, "koprulu-core.mpq");
	write_pattern(T, path, 5, 0);
	kp_t_eq(T, kp_package_repack_folder(dir, found, sizeof found), 0, "generated/repack under the folder");
	kp_t_eq_str(T, found, sub, "the folder is that");
	join(T, path, sizeof path, dir, "koprulu-core.mpq");
	write_pattern(T, path, 5, 0);
	kp_t_eq(T, kp_package_repack_folder(dir, found, sizeof found), 0, "the folder itself first");
	kp_t_eq_str(T, found, dir, "the folder is itself");
}

/* --- the key and the signature --- */

static void ecdsa_signs_the_same_way_everywhere(KpT *T)
{
	/* the private key and message of RFC 6979 A.2.5 (P-256, SHA-256, "sample"). micro-ecc's nonce is its own (it reads the
	 * HMAC-DRBG's bytes as a little endian number, not as bits2int does), so r and s are not the RFC's, but they are valid
	 * (python's cryptography verified these) and the same on every host the converter runs on, all little endian: the
	 * certificate, which Android takes for the signer's identity, is the same at every run, on every host. */
	static const char *const SECRET = "c9afa9d845ba75166b5c215767b1d6934e50c3db36e89b127b8a622b120f6721";
	static const char *const UX = "60fed4ba255a9d31c961eb74c6356d68c049b8923b61fa6ce669622e60f29fb6";
	static const char *const UY = "7903fe1008b8bc99a41ae9e95628bc64f2f1b20c2d7e9f5177a3c294d4462299";
	static const char *const R = "a8e9a5e4a1ac9d43afd3865d82b72fe9dd71f8b42f587add422b9946f35bde13";
	static const char *const S = "7292763ada696a73b0c62f9b0fb14ee20c5a8e0815cf538007d5fdc6ab00c2d0";
	KpApkKey key;
	uint8_t secret[32], digest[32], sig[64], again[64], want[64];
	kp_t_eq(T, kp_hex_decode(SECRET, secret, 32), 0, NULL);
	kp_t_eq(T, kp_apk_key_from_secret(&key, secret), 0, "the key");
	kp_hex_decode(UX, want, 32);
	kp_hex_decode(UY, want + 32, 32);
	kp_t_ok(T, memcmp(key.pub, want, 64) == 0, "the public key is the RFC's");
	kp_sha256("sample", 6, digest);
	kp_t_eq(T, kp_apk_ecdsa_sign(&key, digest, sig), 0, "signed");
	kp_t_ok(T, uECC_verify(key.pub, digest, 32, sig, uECC_secp256r1()), "the signature verifies");
	kp_hex_decode(R, want, 32);
	kp_hex_decode(S, want + 32, 32);
	kp_t_ok(T, memcmp(sig, want, 64) == 0, "r and s are those of the pinned run");
	kp_t_eq(T, kp_apk_ecdsa_sign(&key, digest, again), 0, NULL);
	kp_t_ok(T, memcmp(sig, again, 64) == 0, "the same signature again");
	digest[0] ^= 1;
	kp_t_ok(T, !uECC_verify(key.pub, digest, 32, sig, uECC_secp256r1()), "another digest does not verify");
	memset(secret, 0, sizeof secret);
	kp_t_ok(T, kp_apk_key_from_secret(&key, secret) != 0, "zero is no private key");
}

static void key_file_is_made_once_and_kept(KpT *T)
{
	const char *dir = kp_t_temp_dir(T, NULL);
	char path[KP_T_PATH], err[256];
	KpApkKey a, b;
	int created = -1;
	size_t size = 0;
	uint8_t *text;
	join(T, path, sizeof path, dir, "koprulu-android.key");
	kp_t_eq(T, kp_apk_key_load(path, &a, &created, err, sizeof err), 0, "made: %s", err);
	kp_t_eq(T, created, 1, "it was made");
	kp_t_eq(T, kp_apk_key_load(path, &b, &created, err, sizeof err), 0, "read: %s", err);
	kp_t_eq(T, created, 0, "it was there");
	kp_t_ok(T, memcmp(&a, &b, sizeof a) == 0, "the same key");
	text = kp_fs_read(path, &size, err, sizeof err);
	kp_t_ok(T, text && strncmp((const char *)text, "koprulu-android-key 1\n", 22) == 0 && size == 22 + 65, "the file's form");
	free(text);
#ifndef _WIN32
	{
		struct stat st;
		kp_t_ok(T, stat(path, &st) == 0 && (st.st_mode & 077) == 0, "the file is its owner's alone");
	}
#endif
	kp_t_eq(T, kp_fs_write(path, "not a key\n", 10, err, sizeof err), 0, NULL);
	kp_t_ok(T, kp_apk_key_load(path, &b, &created, err, sizeof err) != 0 && strstr(err, "no key") != NULL, "a file that is no key: %s", err);
}

/* --- an APK --- */

static const char *const APK_NAMES[] = { "AndroidManifest.xml", "classes.dex", "lib/arm64-v8a/libx.so", "res/a.png" };
#define APK_ENTRIES 4

/* An unsigned APK-shaped zip: a small manifest, a classes.dex over two chunks, a library, a picture. */
static void make_apk(KpT *T, const char *path)
{
	size_t sizes[APK_ENTRIES] = { 300, 2 * MIB + 1234, 4096, 70000 };
	make_zip(T, path, APK_NAMES, sizes, APK_ENTRIES);
}

static KpApkKey test_key(KpT *T, int seed)
{
	KpApkKey key;
	uint8_t secret[32];
	int k;
	for (k = 0; k < 32; k++) secret[k] = (uint8_t)(0x11 * seed + k + 1);
	kp_t_eq(T, kp_apk_key_from_secret(&key, secret), 0, "a test key");
	return key;
}

static void flip(KpT *T, const char *path, uint64_t at)
{
	FILE *f = fopen(path, "r+b");
	int c = EOF, read = f && kp_fs_seek(f, at) == 0 && (c = fgetc(f)) != EOF;
	kp_t_ok(T, read, "a byte of %s read", path);
	if (!read) {
		if (f) fclose(f);
		return;
	}
	kp_t_ok(T, kp_fs_seek(f, at) == 0 && fputc(c ^ 1, f) != EOF && fclose(f) == 0, "a byte of %s flipped", path);
}

static void apk_signature_is_made_and_checked(KpT *T)
{
	const char *dir = kp_t_temp_dir(T, NULL);
	char plain[KP_T_PATH], signed_apk[KP_T_PATH], again[KP_T_PATH], err[256], bad[KP_T_PATH];
	KpApkKey key = test_key(T, 1);
	uint8_t pub[64];
	uint32_t cd;
	join(T, plain, sizeof plain, dir, "plain.apk");
	join(T, signed_apk, sizeof signed_apk, dir, "signed.apk");
	join(T, again, sizeof again, dir, "again.apk");
	join(T, bad, sizeof bad, dir, "bad.apk");
	make_apk(T, plain);
	cd = cd_offset(T, plain);
	kp_t_ok(T, kp_apk_verify(plain, NULL, 2, err, sizeof err) != 0 && strstr(err, "no signing block") != NULL, "nothing signed yet: %s", err);
	kp_t_eq(T, kp_apk_unsign(plain, err, sizeof err), 0, "an unsigned APK has no block to take out");
	copy_to(T, plain, signed_apk);
	copy_to(T, plain, again);
	copy_to(T, plain, bad);
	kp_t_eq(T, kp_apk_sign(signed_apk, &key, 3, err, sizeof err), 0, "signed: %s", err);
	kp_t_eq(T, kp_apk_sign(again, &key, 1, err, sizeof err), 0, "signed by one worker: %s", err);
	kp_t_ok(T, files_equal(T, signed_apk, again), "the same file whatever the workers");
	{
		size_t size = 0;
		uint8_t *bytes = kp_fs_read(signed_apk, &size, err, sizeof err), digest[32];
		char hex[65];
		kp_t_ok(T, bytes != NULL, "%s", err);
		kp_sha256(bytes, size, digest);
		kp_sha256_hex(digest, hex);
		free(bytes);
		kp_t_eq_str(T, hex, "b3bfd083621205915417d68b7374b8b8723dc2231ae5c482aafdc635f06a27cd", "the signed APK's digest: the same bytes on every host");
	}
	kp_t_eq(T, kp_apk_verify(signed_apk, pub, 2, err, sizeof err), 0, "checked: %s", err);
	kp_t_ok(T, memcmp(pub, key.pub, 64) == 0, "the signer's key");
	kp_t_ok(T, same_prefix(T, plain, signed_apk, cd), "the entries are where they were");
	kp_t_ok(T, entry_is_pattern(T, signed_apk, "classes.dex", 2 * MIB + 1234, 1), "an entry is read through the signed archive");
	kp_t_ok(T, kp_apk_sign(signed_apk, &key, 2, err, sizeof err) != 0 && strstr(err, "signed already") != NULL,
		"a signed APK is not signed twice: %s", err);
	/* the block taken out leaves the archive as it was, and signing again gives the same file */
	kp_t_eq(T, kp_apk_unsign(signed_apk, err, sizeof err), 1, "the block is taken out: %s", err);
	kp_t_ok(T, files_equal(T, plain, signed_apk), "the archive is as it was");
	kp_t_eq(T, kp_apk_sign(signed_apk, &key, 2, err, sizeof err), 0, "%s", err);
	kp_t_ok(T, files_equal(T, signed_apk, again), "signed again, the same file");
	/* a changed byte: of an entry, of the central directory, of the signature */
	flip(T, bad, 100);
	kp_t_ok(T, kp_apk_sign(bad, &key, 1, err, sizeof err) == 0, "signed with a changed entry");
	kp_t_eq(T, kp_apk_verify(bad, NULL, 1, err, sizeof err), 0, "a signature made after the change holds: %s", err);
	flip(T, signed_apk, 1000);
	kp_t_ok(T, kp_apk_verify(signed_apk, NULL, 2, err, sizeof err) != 0 && strstr(err, "changed") != NULL, "a changed entry: %s", err);
	flip(T, signed_apk, 1000);
	kp_t_eq(T, kp_apk_verify(signed_apk, NULL, 2, err, sizeof err), 0, "the byte back: %s", err);
	flip(T, signed_apk, 2 * MIB + 5000);
	kp_t_ok(T, kp_apk_verify(signed_apk, NULL, 2, err, sizeof err) != 0, "a changed byte in the second chunk");
	flip(T, signed_apk, 2 * MIB + 5000);
	{
		uint64_t size;
		kp_t_eq(T, kp_fs_size(signed_apk, &size), 0, NULL);
		flip(T, signed_apk, size - 60); /* the central directory's last entry */
		kp_t_ok(T, kp_apk_verify(signed_apk, NULL, 2, err, sizeof err) != 0, "a changed central directory: %s", err);
	}
}

static void package_puts_the_repack_into_an_apk(KpT *T)
{
	static const char *const GROUPS[] = { "core", "music", "hd2-astc", "hd2-etc2", "cinematics", NULL };
	const char *dir = kp_t_temp_dir(T, NULL);
	const char *repack = make_repack(T, GROUPS, NULL);
	char plain[KP_T_PATH], empty[KP_T_PATH], out[KP_T_PATH], keyfile[KP_T_PATH], err[256], name[128];
	KpApkKey signer = test_key(T, 2), made;
	KpPackageConfig c;
	KpPackageReport rep;
	uint8_t pub[64];
	uint32_t cd;
	int created;
	join(T, plain, sizeof plain, dir, "plain.apk");
	join(T, empty, sizeof empty, dir, "koprulu-test-android.apk");
	join(T, keyfile, sizeof keyfile, dir, "own.key");
	make_apk(T, plain);
	cd = cd_offset(T, plain);
	copy_to(T, plain, empty);
	kp_t_eq(T, kp_apk_sign(empty, &signer, 2, err, sizeof err), 0, "the release's signature: %s", err);
	memset(&c, 0, sizeof c);
	c.package = empty;
	c.repack = repack;
	c.key = keyfile;
	c.select.platform = KP_PACKAGE_ANDROID;
	c.select.locales = "none";
	c.threads = 2;
	kp_t_eq(T, kp_package_write(&c, &rep, err, sizeof err), 0, "packaged: %s", err);
	snprintf(out, sizeof out, "%s/koprulu-test-android-with-data.apk", dir);
	kp_t_eq_str(T, rep.out, out, "the default name");
	kp_t_eq(T, rep.files, 4, "the core, the music, the HD set of the phone and the SD movies (auto)");
	kp_t_ok(T, rep.signed_apk && rep.key_created, "signed with a new key");
	kp_t_ok(T, strstr(rep.summary, "hd2-astc") != NULL, "said: %s", rep.summary);
	kp_t_eq(T, kp_apk_key_load(keyfile, &made, &created, err, sizeof err), 0, NULL);
	kp_t_eq(T, kp_apk_verify(out, pub, 2, err, sizeof err), 0, "checked: %s", err);
	kp_t_ok(T, memcmp(pub, made.pub, 64) == 0 && memcmp(pub, signer.pub, 64) != 0, "the new key signs, not the release's");
	kp_t_ok(T, same_prefix(T, plain, out, cd), "the old entries are where they were");
	kp_t_ok(T, entry_is_pattern(T, out, "classes.dex", 2 * MIB + 1234, 1), "an old entry");
	snprintf(name, sizeof name, "%s/koprulu-core.mpq", repack);
	{
		size_t size = 0;
		int method = -1;
		uint8_t *got = entry(T, out, "assets/generated/repack/koprulu-core.mpq", &size, &method);
		uint8_t *want = kp_fs_read(name, &size, err, sizeof err);
		kp_t_ok(T, got && want && size == 100 && memcmp(got, want, size) == 0 && method == 0, "the core, stored, as it is");
		free(want);
	}
	{
		size_t size;
		kp_t_ok(T, entry(T, out, "assets/generated/repack/koprulu-hd2-astc.mpq", &size, NULL) != NULL, "the HD set");
		kp_t_ok(T, entry(T, out, "assets/generated/repack/koprulu-hd2-etc2.mpq", &size, NULL) == NULL, "the other blocks are left out");
		kp_t_ok(T, entry(T, out, "assets/generated/repack/other.mpq", &size, NULL) == NULL, "so is a file that is no group");
	}
	/* a package that holds the repack is not packaged again, and the failed run leaves nothing but the result of the first */
	c.package = out;
	c.out = NULL;
	kp_t_ok(T, kp_package_write(&c, &rep, err, sizeof err) != 0 && strstr(err, "already holds") != NULL, "twice: %s", err);
	{
		char again[KP_T_PATH];
		uint64_t size;
		snprintf(again, sizeof again, "%s/koprulu-test-android-with-data-with-data.apk.part", dir);
		kp_t_ok(T, kp_fs_size(again, &size) != 0, "no half package is left");
	}
	/* a second run with the key made: no new key */
	c.package = empty;
	c.out = out;
	kp_t_eq(T, kp_package_write(&c, &rep, err, sizeof err), 0, "over its own result: %s", err);
	kp_t_ok(T, !rep.key_created, "the key is the first run's");
}

static void package_puts_the_repack_into_an_ipa(KpT *T)
{
	static const char *const GROUPS[] = { "core", "music", "hd2-astc", "hd2-etc2", NULL };
	static const char *const NAMES[] = { "Payload/", "Payload/Koprulu.app/Info.plist", "Payload/Koprulu.app/koprulu", "Payload/Koprulu.app/data/fonts/a.ttf" };
	size_t sizes[4] = { 0, 200, 3000, 400 };
	const char *dir = kp_t_temp_dir(T, NULL);
	const char *repack = make_repack(T, GROUPS, NULL);
	char ipa[KP_T_PATH], out[KP_T_PATH], err[256];
	KpPackageConfig c;
	KpPackageReport rep;
	size_t size = 0;
	int method = -1;
	join(T, ipa, sizeof ipa, dir, "koprulu.ipa");
	join(T, out, sizeof out, dir, "koprulu-ios.ipa");
	make_zip(T, ipa, NAMES, sizes, 4);
	memset(&c, 0, sizeof c);
	c.package = ipa;
	c.out = out;
	c.repack = repack;
	c.select.platform = KP_PACKAGE_IOS;
	kp_t_eq(T, kp_package_write(&c, &rep, err, sizeof err), 0, "packaged: %s", err);
	kp_t_eq(T, rep.files, 3, "the core, the music and the ASTC set");
	kp_t_ok(T, !rep.signed_apk && !rep.key_created, "an IPA is not signed here, and no key is made");
	kp_t_ok(T, entry(T, out, "Payload/Koprulu.app/data/generated/repack/koprulu-core.mpq", &size, &method) != NULL && method == 0 && size == 100,
		"the core inside the app's data, stored");
	kp_t_ok(T, entry(T, out, "Payload/Koprulu.app/data/generated/repack/koprulu-hd2-astc.mpq", &size, NULL) != NULL, "the ASTC set");
	kp_t_ok(T, entry_is_pattern(T, out, "Payload/Koprulu.app/koprulu", 3000, 2), "the program as it was");
	c.select.platform = KP_PACKAGE_IOS_SIM;
	kp_t_eq(T, kp_package_write(&c, &rep, err, sizeof err), 0, "for the Simulator: %s", err);
	kp_t_ok(T, entry(T, out, "Payload/Koprulu.app/data/generated/repack/koprulu-hd2-etc2.mpq", &size, NULL) != NULL, "the Simulator's set is ETC2");
}

static void package_refuses_what_is_not_its_package(KpT *T)
{
	static const char *const V1[] = { "AndroidManifest.xml", "META-INF/CERT.SF" };
	static const char *const NO_APP[] = { "a.txt" };
	static const char *const GROUPS[] = { "core", NULL };
	size_t sizes[2] = { 10, 20 };
	const char *dir = kp_t_temp_dir(T, NULL);
	const char *repack = make_repack(T, GROUPS, NULL);
	char path[KP_T_PATH], out[KP_T_PATH], err[256], key[KP_T_PATH];
	KpPackageConfig c;
	KpPackageReport rep;
	memset(&c, 0, sizeof c);
	c.repack = repack;
	join(T, out, sizeof out, dir, "out.bin");
	c.out = out;
	join(T, path, sizeof path, dir, "v1.apk");
	make_zip(T, path, V1, sizes, 2);
	c.package = path;
	c.select.platform = KP_PACKAGE_ANDROID;
	join(T, key, sizeof key, dir, "k.key");
	c.key = key;
	kp_t_ok(T, kp_package_write(&c, &rep, err, sizeof err) != 0 && strstr(err, "v1") != NULL, "a v1 signature: %s", err);
	join(T, path, sizeof path, dir, "noapp.ipa");
	make_zip(T, path, NO_APP, sizes, 1);
	c.package = path;
	c.select.platform = KP_PACKAGE_IOS;
	kp_t_ok(T, kp_package_write(&c, &rep, err, sizeof err) != 0 && strstr(err, "Info.plist") != NULL, "an IPA without an app: %s", err);
	c.select.platform = KP_PACKAGE_ANDROID;
	kp_t_ok(T, kp_package_write(&c, &rep, err, sizeof err) != 0 && strstr(err, "iOS") != NULL, "an IPA for Android: %s", err);
	c.select.platform = KP_PACKAGE_WEB;
	kp_t_ok(T, kp_package_write(&c, &rep, err, sizeof err) != 0, "the web has no package");
	join(T, path, sizeof path, dir, "text.apk");
	write_pattern(T, path, 5000, 1);
	c.package = path;
	c.select.platform = KP_PACKAGE_ANDROID;
	kp_t_ok(T, kp_package_write(&c, &rep, err, sizeof err) != 0 && strstr(err, "no zip archive") != NULL, "a file that is no zip: %s", err);
	{
		/* the signing functions find the archive's end themselves: a file with no end record, long enough to hold one or
		 * too short, is refused with that reason, not read as if a record were there */
		KpApkKey signer = test_key(T, 1);
		kp_t_ok(T, kp_apk_unsign(path, err, sizeof err) < 0 && strstr(err, "end record") != NULL, "no end record to unsign: %s", err);
		kp_t_ok(T, kp_apk_sign(path, &signer, 1, err, sizeof err) != 0 && strstr(err, "end record") != NULL, "no end record to sign: %s", err);
		kp_t_ok(T, kp_apk_verify(path, NULL, 1, err, sizeof err) != 0 && strstr(err, "end record") != NULL, "no end record to check: %s", err);
		join(T, path, sizeof path, dir, "short.apk");
		write_pattern(T, path, 10, 1);
		kp_t_ok(T, kp_apk_unsign(path, err, sizeof err) < 0 && strstr(err, "end record") != NULL, "a file shorter than an end record: %s", err);
	}
	join(T, path, sizeof path, dir, "missing.apk");
	c.package = path;
	kp_t_ok(T, kp_package_write(&c, &rep, err, sizeof err) != 0, "no package at all: %s", err);
	{
		uint64_t size;
		kp_t_ok(T, kp_fs_size(out, &size) != 0, "nothing was written");
	}
}

static void package_refuses_over_4_gb(KpT *T)
{
#ifdef _WIN32
	kp_t_skip(T, "no sparse files here");
#else
	static const char *const GROUPS[] = { "core", "music", NULL };
	const char *dir = kp_t_temp_dir(T, NULL);
	const char *repack = make_repack(T, GROUPS, NULL);
	char music[KP_T_PATH], apk[KP_T_PATH], err[256], key[KP_T_PATH];
	KpPackageConfig c;
	KpPackageReport rep;
	FILE *f;
	join(T, music, sizeof music, repack, "koprulu-music.mpq");
	f = fopen(music, "wb");
	kp_t_ok(T, f != NULL && kp_fs_truncate(f, 5ull << 30) == 0 && fclose(f) == 0, "a file of 5 GiB (a hole)");
	join(T, apk, sizeof apk, dir, "a.apk");
	make_apk(T, apk);
	memset(&c, 0, sizeof c);
	c.package = apk;
	c.repack = repack;
	join(T, key, sizeof key, dir, "k.key");
	c.key = key;
	c.select.platform = KP_PACKAGE_ANDROID;
	kp_t_ok(T, kp_package_write(&c, &rep, err, sizeof err) != 0 && strstr(err, "4 GB") != NULL, "too much: %s", err);
	remove(music);
#endif
}

#else
#define SKIPPED(name) \
	static void name(KpT *T) { kp_t_skip(T, "built without KP_ENCODERS"); }
SKIPPED(select_follows_the_platform)
SKIPPED(select_follows_the_cinematics_and_the_languages)
SKIPPED(select_leaves_out_what_the_repack_lacks)
SKIPPED(select_refuses_what_it_cannot_make)
SKIPPED(repack_folder_is_where_the_core_is)
SKIPPED(ecdsa_signs_the_same_way_everywhere)
SKIPPED(key_file_is_made_once_and_kept)
SKIPPED(apk_signature_is_made_and_checked)
SKIPPED(package_puts_the_repack_into_an_apk)
SKIPPED(package_puts_the_repack_into_an_ipa)
SKIPPED(package_refuses_what_is_not_its_package)
SKIPPED(package_refuses_over_4_gb)
#endif

static const KpTest TESTS[] = {
	{ "select_follows_the_platform", select_follows_the_platform, 0 },
	{ "select_follows_the_cinematics_and_the_languages", select_follows_the_cinematics_and_the_languages, 0 },
	{ "select_leaves_out_what_the_repack_lacks", select_leaves_out_what_the_repack_lacks, 0 },
	{ "select_refuses_what_it_cannot_make", select_refuses_what_it_cannot_make, 0 },
	{ "repack_folder_is_where_the_core_is", repack_folder_is_where_the_core_is, 0 },
	{ "ecdsa_signs_the_same_way_everywhere", ecdsa_signs_the_same_way_everywhere, 0 },
	{ "key_file_is_made_once_and_kept", key_file_is_made_once_and_kept, 0 },
	{ "apk_signature_is_made_and_checked", apk_signature_is_made_and_checked, 0 },
	{ "package_puts_the_repack_into_an_apk", package_puts_the_repack_into_an_apk, 0 },
	{ "package_puts_the_repack_into_an_ipa", package_puts_the_repack_into_an_ipa, 0 },
	{ "package_refuses_what_is_not_its_package", package_refuses_what_is_not_its_package, 0 },
	{ "package_refuses_over_4_gb", package_refuses_over_4_gb, 0 },
};

KP_SUITE(kp_suite_package, "test_package", TESTS);
