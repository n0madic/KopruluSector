#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "kp_serve.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "kp_fs.h"
#include "kp_work.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET KpSock;
#define KP_NO_SOCK INVALID_SOCKET
#define sock_close closesocket
#define sock_poll WSAPoll
#define seek64 _fseeki64
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
typedef int KpSock;
#define KP_NO_SOCK (-1)
#define sock_close close
#define sock_poll poll
#define seek64 fseeko
#endif

#define PATH 1024
#define HEAD_MAX 8192       /* a request's head: the line and the headers */
#define WORKERS 16          /* connections answered at once: the page asks for several ranges together */
#define LISTEN_BACKLOG 64
#define POLL_MS 100         /* how long a worker waits for a connection before it looks at the stop */
#define IO_TIMEOUT_MS 15000 /* a client that sends or reads nothing for this long is let go */
#define CHUNK 262144
#define SIZES_NAME "generated/repack/"

/* --- the pure parts --- */

static int name_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

/* Whether s starts with prefix (letters of the prefix in lower case) in any case. */
static int prefix_nocase(const char *s, const char *prefix)
{
	for (; *prefix; s++, prefix++) {
		if (((unsigned char)*s | 0x20) != (unsigned char)*prefix) return 0;
	}
	return 1;
}

int kp_serve_target(const char *url, KpServeTarget *target)
{
	char path[KP_SERVE_NAME];
	size_t n = 0, k, seg = 0;
	const char *name;
	memset(target, 0, sizeof *target);
	if (url == NULL || url[0] != '/') return -1;
	while (url[n] && url[n] != '?' && url[n] != '#') n++;
	if (n >= sizeof path) return -1;
	memcpy(path, url, n);
	path[n] = 0;
	/* the segments: letters, digits and "._-", none empty (but the root's) or starting with a dot */
	for (k = 1; k <= n; k++) {
		if (path[k] == '/' || path[k] == 0) {
			if (n == 1) break;
			if (k == seg + 1) return -1;                  /* an empty segment ("//", or a closing "/") */
			if (path[seg + 1] == '.') return -1;          /* "..", ".git", a hidden file */
			if (path[k - 1] == '.') return -1;            /* a trailing dot: Windows reads "generated." as "generated" */
			seg = k;
		} else if (!name_char(path[k])) {
			return -1;
		}
	}
	if (strcmp(path, KP_SERVE_SIZES_URL) == 0) {
		target->kind = KP_SERVE_SIZES;
		return 0;
	}
	if (strncmp(path, KP_SERVE_REPACK_URL, strlen(KP_SERVE_REPACK_URL)) == 0) {
		name = path + strlen(KP_SERVE_REPACK_URL);
		n = strlen(name);
		if (strchr(name, '/') || strncmp(name, "koprulu-", 8) != 0 || n <= 12 || strcmp(name + n - 4, ".mpq") != 0) return -1;
		target->kind = KP_SERVE_REPACK;
		snprintf(target->name, sizeof target->name, "%s", name);
		return 0;
	}
	/* the repack's names only: in whatever case the path spells it (macOS and Windows folders do not tell the cases apart) */
	if (prefix_nocase(path, "/generated") && (path[10] == '/' || path[10] == 0)) return -1;
	target->kind = KP_SERVE_PLAYER;
	snprintf(target->name, sizeof target->name, "%s", strcmp(path, "/") == 0 ? "index.html" : path + 1);
	return 0;
}

/* A decimal number at *p (at most 19 digits, so it fits): 1 and *p past it, or 0 when there is none. */
static int number(const char **p, uint64_t *out)
{
	const char *s = *p;
	uint64_t v = 0;
	int digits = 0;
	while (*s >= '0' && *s <= '9' && digits < 19) {
		v = v * 10 + (uint64_t)(*s - '0');
		s++;
		digits++;
	}
	if (!digits || (*s >= '0' && *s <= '9')) return 0;
	*p = s;
	*out = v;
	return 1;
}

int kp_serve_range(const char *header, uint64_t size, uint64_t *start, uint64_t *end)
{
	const char *p = header;
	uint64_t first = 0, last = 0;
	int has_first, has_last;
	if (p == NULL) return 0;
	while (*p == ' ') p++;
	if (strncmp(p, "bytes=", 6) != 0) return 0;
	p += 6;
	has_first = number(&p, &first);
	if (*p != '-') return 0;
	p++;
	has_last = number(&p, &last);
	while (*p == ' ') p++;
	if (*p != 0 || (!has_first && !has_last)) return 0; /* a list of ranges, or a syntax the server ignores */
	if (size == 0) return 0;
	if (!has_first) { /* the last N bytes */
		if (last == 0) return -1;
		*start = last >= size ? 0 : size - last;
		*end = size - 1;
		return 1;
	}
	if (has_last && last < first) return 0; /* not a range at all, whatever the size */
	if (first >= size) return -1;
	*start = first;
	*end = !has_last || last >= size ? size - 1 : last;
	return 1;
}

static int ends_with(const char *s, const char *tail)
{
	size_t n = strlen(s), t = strlen(tail);
	return n >= t && strcmp(s + n - t, tail) == 0;
}

const char *kp_serve_mime(const char *name)
{
	if (ends_with(name, ".html")) return "text/html; charset=utf-8";
	if (ends_with(name, ".js")) return "text/javascript; charset=utf-8";
	if (ends_with(name, ".wasm")) return "application/wasm"; /* streaming compilation wants exactly this */
	if (ends_with(name, ".txt")) return "text/plain; charset=utf-8";
	if (ends_with(name, ".json")) return "application/json";
	if (ends_with(name, ".png")) return "image/png";
	if (ends_with(name, ".ico")) return "image/x-icon";
	return "application/octet-stream";
}

int kp_serve_host_ok(const char *host)
{
	size_t n, k;
	if (host == NULL) return 1;
	while (*host == ' ') host++;
	n = strlen(host);
	while (n > 0 && host[n - 1] == ' ') n--;
	if (n == 0) return 1;
	if (host[0] == '[') { /* an IPv6 address: [::1] or [::1]:8793 */
		for (k = 1; k < n && host[k] != ']'; k++) {
			if (!((host[k] >= '0' && host[k] <= '9') || (host[k] >= 'a' && host[k] <= 'f') || (host[k] >= 'A' && host[k] <= 'F') ||
				host[k] == ':' || host[k] == '.')) return 0;
		}
		return k < n && k > 1 && (k + 1 == n || host[k + 1] == ':');
	}
	for (k = 0; k < n && host[k] != ':'; k++) {}
	if (k == 0) return 0;
	if (!(k == 9 && strncmp(host, "localhost", 9) == 0)) { /* else an IPv4 address */
		size_t dots = 0, j;
		for (j = 0; j < k; j++) {
			if (host[j] == '.') dots++;
			else if (host[j] < '0' || host[j] > '9') return 0;
		}
		if (dots != 3) return 0;
	}
	for (k = k < n ? k + 1 : k; k < n; k++) {
		if (host[k] < '0' || host[k] > '9') return 0;
	}
	return 1;
}

static int has_name(const char *const *names, int count, const char *name)
{
	int k;
	for (k = 0; k < count; k++) {
		if (strcmp(names[k], name) == 0) return 1;
	}
	return 0;
}

typedef struct {
	char *text;
	size_t length, capacity;
	int failed;
} Text;

static void add_group(Text *t, const char *const *names, const uint64_t *sizes, int count, const char *name)
{
	char line[KP_SERVE_NAME + 64];
	int k, n;
	for (k = 0; k < count; k++) {
		if (strcmp(names[k], name) == 0) break;
	}
	if (k == count || t->failed) return;
	n = snprintf(line, sizeof line, SIZES_NAME "%s %llu\n", name, (unsigned long long)sizes[k]);
	if (n < 0 || (size_t)n >= sizeof line) {
		t->failed = 1;
		return;
	}
	if (t->length + (size_t)n + 1 > t->capacity) {
		size_t capacity = t->capacity ? t->capacity * 2 : 1024;
		char *grown;
		while (capacity < t->length + (size_t)n + 1) capacity *= 2;
		if (!(grown = (char *)realloc(t->text, capacity))) {
			t->failed = 1;
			return;
		}
		t->text = grown;
		t->capacity = capacity;
	}
	memcpy(t->text + t->length, line, (size_t)n + 1);
	t->length += (size_t)n;
}

char *kp_serve_sizes(const char *const *names, const uint64_t *sizes, int count, size_t *size)
{
	Text t;
	int hd = has_name(names, count, "koprulu-hd2.mpq");
	memset(&t, 0, sizeof t);
	/* the cinematics' set: HD2's where the repack has it, else the SD one (tools/product.sh's "auto") */
	add_group(&t, names, sizes, count,
		has_name(names, count, "koprulu-cinematics-hd2.mpq") ? "koprulu-cinematics-hd2.mpq" : "koprulu-cinematics.mpq");
	if (hd) {
		add_group(&t, names, sizes, count, "koprulu-hd2.mpq");
		add_group(&t, names, sizes, count, "koprulu-ui-hd2.mpq");
		add_group(&t, names, sizes, count, "koprulu-portraits.mpq");
	}
	if (t.failed) {
		free(t.text);
		return NULL;
	}
	if (!t.text && !(t.text = (char *)calloc(1, 1))) return NULL;
	if (size) *size = t.length;
	return t.text;
}

/* --- the sockets --- */

struct KpServer {
	KpSock listener;
	int port;
	char player[PATH], repack[PATH];
	void (*log)(void *ctx, const char *line);
	void *log_ctx;
	KpWorkLock *lock;
	int stop; /* under lock */
};

/* A client's text for the log: a control character becomes '?', so that none reaches the terminal. */
static void printable(char *out, size_t size, const char *text)
{
	size_t k;
	for (k = 0; text[k] && k + 1 < size; k++) {
		unsigned char ch = (unsigned char)text[k];
		out[k] = ch < 0x20 || ch == 0x7f ? '?' : (char)ch;
	}
	out[k] = 0;
}

static void say(KpServer *s, const char *what, const char *url, int code)
{
	char line[HEAD_MAX / 4], method[16], shown[KP_SERVE_NAME * 2];
	if (!s->log) return;
	printable(method, sizeof method, what);
	printable(shown, sizeof shown, url);
	snprintf(line, sizeof line, "%s %s: %d", method, shown, code);
	s->log(s->log_ctx, line);
}

static int send_all(KpSock c, const void *data, size_t size)
{
	const char *p = (const char *)data;
	while (size > 0) {
		int n = (int)send(c, p, size > CHUNK ? CHUNK : (int)size, 0);
		if (n <= 0) return -1;
		p += n;
		size -= (size_t)n;
	}
	return 0;
}

static void send_status(KpServer *s, KpSock c, int code, const char *reason, const char *what, const char *url, int head_only)
{
	char out[512];
	size_t body = strlen(reason) + 1;
	int n = snprintf(out, sizeof out,
		"HTTP/1.1 %d %s\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: %u\r\nConnection: close\r\n"
		"Cache-Control: no-cache\r\nX-Content-Type-Options: nosniff\r\n\r\n%s",
		code, reason, (unsigned)body, head_only ? "" : reason);
	if (n > 0 && (size_t)n < sizeof out) {
		if (!head_only) out[n++] = '\n';
		(void)send_all(c, out, (size_t)n);
	}
	say(s, what, url, code);
}

/* The value of a header (the name with its colon), trimmed: 1, 0 when the head has none, -1 when the value does not fit. */
static int header_value(const char *head, const char *name, char *out, size_t size)
{
	size_t len = strlen(name);
	const char *line = strstr(head, "\r\n");
	while (line) {
		const char *end;
		size_t k;
		line += 2;
		if (line[0] == '\r') return 0; /* the head's end */
		end = strstr(line, "\r\n");
		if (!end) return 0;
		for (k = 0; k < len && line[k] && ((line[k] | 0x20) == (name[k] | 0x20)); k++) {}
		if (k == len) {
			const char *v = line + len, *e = end;
			while (v < e && (*v == ' ' || *v == '\t')) v++;
			while (e > v && (e[-1] == ' ' || e[-1] == '\t')) e--;
			if ((size_t)(e - v) >= size) return -1;
			memcpy(out, v, (size_t)(e - v));
			out[e - v] = 0;
			return 1;
		}
		line = end;
	}
	return 0;
}

/* The request's head, read up to its blank line: its length, or -1. The whole head has one timeout, not each piece: a
 * client that sends a byte now and then does not keep a worker. */
static int read_head(KpSock c, char *buf, size_t size)
{
	size_t have = 0;
	double until = kp_work_seconds() + IO_TIMEOUT_MS / 1000.0;
	while (have + 1 < size && kp_work_seconds() < until) {
		int n = (int)recv(c, buf + have, (int)(size - 1 - have), 0);
		if (n <= 0) return -1;
		have += (size_t)n;
		buf[have] = 0;
		if (strstr(buf, "\r\n\r\n")) return (int)have;
	}
	return -1;
}

/* A regular file's size: 0, or -1 for what is no file. */
static int file_size(const char *path, uint64_t *size)
{
#ifdef _WIN32
	struct _stat64 st;
	if (_stat64(path, &st) != 0 || !(st.st_mode & _S_IFREG)) return -1;
#else
	struct stat st;
	if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
#endif
	*size = (uint64_t)st.st_size;
	return 0;
}

char *kp_serve_folder_sizes(const char *folder, int *groups, size_t *size, char *err, size_t err_size)
{
	char path[PATH];
	int count = 0, k, kept = 0;
	char **found = kp_fs_list(folder, ".mpq", &count, err, err_size);
	const char **names;
	uint64_t *sizes;
	char *text = NULL;
	if (!found) return NULL;
	names = (const char **)calloc((size_t)count + 1, sizeof *names);
	sizes = (uint64_t *)calloc((size_t)count + 1, sizeof *sizes);
	if (names && sizes) {
		for (k = 0; k < count; k++) {
			snprintf(path, sizeof path, "%s/%s", folder, found[k]);
			if (strncmp(found[k], "koprulu", 7) == 0 && file_size(path, &sizes[kept]) == 0) names[kept++] = found[k];
		}
		text = kp_serve_sizes(names, sizes, kept, size);
	}
	if (!text) snprintf(err, err_size, "out of memory");
	if (groups) *groups = kept;
	free(names);
	free(sizes);
	for (k = 0; k < count; k++) free(found[k]);
	free(found);
	return text;
}

static void send_sizes(KpServer *s, KpSock c, const char *url, int head_only)
{
	char err[256], head[256];
	size_t length = 0;
	char *text = kp_serve_folder_sizes(s->repack, NULL, &length, err, sizeof err);
	int n;
	if (!text) { /* the reason names a folder of this machine: it stays here */
		send_status(s, c, 500, "the repack folder cannot be read", "GET", url, head_only);
		return;
	}
	n = snprintf(head, sizeof head,
		"HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: %u\r\nConnection: close\r\n"
		"Cache-Control: no-cache\r\nX-Content-Type-Options: nosniff\r\n\r\n", (unsigned)length);
	if (send_all(c, head, (size_t)n) == 0 && !head_only) (void)send_all(c, text, length);
	free(text);
}

static void send_file(KpServer *s, KpSock c, const KpServeTarget *t, const char *range, const char *url, int head_only)
{
	char path[PATH], head[768], *buf;
	uint64_t size = 0, start = 0, end = 0;
	int ranged, n, code;
	FILE *f;
	snprintf(path, sizeof path, "%s/%s", t->kind == KP_SERVE_REPACK ? s->repack : s->player, t->name);
	if (file_size(path, &size) != 0 || !(f = fopen(path, "rb"))) {
		send_status(s, c, 404, "not found", "GET", url, head_only);
		return;
	}
	ranged = kp_serve_range(range, size, &start, &end);
	if (ranged < 0) {
		n = snprintf(head, sizeof head,
			"HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */%llu\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
			(unsigned long long)size);
		(void)send_all(c, head, (size_t)n);
		say(s, "GET", url, 416);
		fclose(f);
		return;
	}
	if (!ranged) {
		start = 0;
		end = size ? size - 1 : 0;
	}
	code = ranged ? 206 : 200;
	n = snprintf(head, sizeof head, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\nContent-Length: %llu\r\n", code,
		ranged ? "Partial Content" : "OK", kp_serve_mime(t->name), (unsigned long long)(size ? end - start + 1 : 0));
	if (ranged) {
		n += snprintf(head + n, sizeof head - (size_t)n, "Content-Range: bytes %llu-%llu/%llu\r\n", (unsigned long long)start,
			(unsigned long long)end, (unsigned long long)size);
	}
	n += snprintf(head + n, sizeof head - (size_t)n, "Connection: close\r\nCache-Control: no-cache\r\nX-Content-Type-Options: nosniff\r\n\r\n");
	if (send_all(c, head, (size_t)n) != 0 || head_only || size == 0) {
		fclose(f);
		return;
	}
	if (seek64(f, (long long)start, SEEK_SET) != 0 || !(buf = (char *)malloc(CHUNK))) {
		fclose(f);
		return; /* the head is out: the connection just ends short */
	}
	{
		uint64_t left = end - start + 1;
		while (left > 0) {
			size_t take = left > CHUNK ? CHUNK : (size_t)left, got = fread(buf, 1, take, f);
			if (got == 0 || send_all(c, buf, got) != 0) break;
			left -= got;
		}
	}
	free(buf);
	fclose(f);
}

static void handle(KpServer *s, KpSock c)
{
	char head[HEAD_MAX], method[8], url[KP_SERVE_NAME * 2], version[16], host[160], range[160];
	KpServeTarget target;
	int head_only, found;
	if (read_head(c, head, sizeof head) < 0) return;
	if (sscanf(head, "%7s %511s %15s", method, url, version) != 3 || strncmp(version, "HTTP/1.", 7) != 0) {
		send_status(s, c, 400, "bad request", "?", "", 0);
		return;
	}
	head_only = strcmp(method, "HEAD") == 0;
	if (!head_only && strcmp(method, "GET") != 0) {
		send_status(s, c, 405, "only GET and HEAD", method, url, 0);
		return;
	}
	/* a Host too long for its buffer is refused, not skipped: a name may be 253 characters, and a page of another site
	 * could use one to read the repack (DNS rebinding) */
	found = header_value(head, "Host:", host, sizeof host);
	if (found < 0 || (found > 0 && !kp_serve_host_ok(host))) {
		send_status(s, c, 403, "the address is not one of this machine's", method, url, head_only);
		return;
	}
	if (kp_serve_target(url, &target) != 0) {
		send_status(s, c, 404, "not found", method, url, head_only);
		return;
	}
	if (header_value(head, "Range:", range, sizeof range) <= 0) range[0] = 0; /* none, or too long to be a range we serve */
	if (target.kind == KP_SERVE_SIZES) send_sizes(s, c, url, head_only);
	else send_file(s, c, &target, range, url, head_only);
}

static int stopped(KpServer *s)
{
	int r;
	kp_work_lock(s->lock);
	r = s->stop;
	kp_work_unlock(s->lock);
	return r;
}

static void set_blocking(KpSock c, int blocking)
{
#ifdef _WIN32
	u_long mode = blocking ? 0 : 1;
	ioctlsocket(c, FIONBIO, &mode);
#else
	int flags = fcntl(c, F_GETFL, 0);
	if (flags >= 0) fcntl(c, F_SETFL, blocking ? flags & ~O_NONBLOCK : flags | O_NONBLOCK);
#endif
}

static void set_timeouts(KpSock c)
{
#ifdef _WIN32
	DWORD ms = IO_TIMEOUT_MS;
	setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof ms);
	setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, (const char *)&ms, sizeof ms);
#else
	struct timeval tv;
	tv.tv_sec = IO_TIMEOUT_MS / 1000;
	tv.tv_usec = 0;
	setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
}

static void worker(void *ctx, int job)
{
	KpServer *s = (KpServer *)ctx;
	(void)job;
	while (!stopped(s)) {
		struct pollfd p;
		KpSock c;
		memset(&p, 0, sizeof p);
		p.fd = s->listener;
		p.events = POLLIN;
		if (sock_poll(&p, 1, POLL_MS) <= 0 || !(p.revents & POLLIN)) continue;
		if ((c = accept(s->listener, NULL, NULL)) == KP_NO_SOCK) continue; /* another worker took it */
		set_blocking(c, 1); /* an accepted socket may inherit the listener's non-blocking mode */
		set_timeouts(c);
		handle(s, c);
		sock_close(c);
	}
}

KpServer *kp_serve_start(const KpServeConfig *config, char *err, size_t err_size)
{
	KpServer *s;
	struct sockaddr_in addr;
	socklen_t len = sizeof addr;
	const char *host = config->host && config->host[0] ? config->host : "127.0.0.1";
	if (!(s = (KpServer *)calloc(1, sizeof *s))) {
		snprintf(err, err_size, "out of memory");
		return NULL;
	}
	s->listener = KP_NO_SOCK;
	snprintf(s->player, sizeof s->player, "%s", config->player);
	snprintf(s->repack, sizeof s->repack, "%s", config->repack);
	s->log = config->log;
	s->log_ctx = config->log_ctx;
	s->lock = kp_work_lock_new();
	if (!s->lock) {
		snprintf(err, err_size, "out of memory");
		kp_serve_free(s);
		return NULL;
	}
#ifdef _WIN32
	{
		WSADATA wsa;
		if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
			snprintf(err, err_size, "Winsock does not start");
			kp_work_lock_free(s->lock);
			free(s);
			return NULL;
		}
	}
#else
	signal(SIGPIPE, SIG_IGN); /* a page that goes away mid-answer must not end the program */
#endif
	memset(&addr, 0, sizeof addr);
	addr.sin_family = AF_INET;
	addr.sin_port = htons((unsigned short)config->port);
	if (strcmp(host, "localhost") == 0) host = "127.0.0.1";
	if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
		snprintf(err, err_size, "%s is no IPv4 address (an address such as 127.0.0.1 or 0.0.0.0)", host);
		kp_serve_free(s);
		return NULL;
	}
	if ((s->listener = socket(AF_INET, SOCK_STREAM, 0)) == KP_NO_SOCK) {
		snprintf(err, err_size, "no socket");
		kp_serve_free(s);
		return NULL;
	}
#ifndef _WIN32
	{
		int one = 1; /* a restart finds its port again (Windows' option would let another program share it) */
		setsockopt(s->listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	}
#endif
	if (bind(s->listener, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(s->listener, LISTEN_BACKLOG) != 0) {
		snprintf(err, err_size, "%s:%d cannot be listened on (is another server using the port? --port N picks another)", host,
			config->port);
		kp_serve_free(s);
		return NULL;
	}
	if (getsockname(s->listener, (struct sockaddr *)&addr, &len) == 0) s->port = (int)ntohs(addr.sin_port);
	set_blocking(s->listener, 0);
	return s;
}

int kp_serve_port(const KpServer *s) { return s->port; }

void kp_serve_run(KpServer *s) { kp_work_run(worker, s, WORKERS, WORKERS); }

void kp_serve_stop(KpServer *s)
{
	kp_work_lock(s->lock);
	s->stop = 1;
	kp_work_unlock(s->lock);
}

void kp_serve_free(KpServer *s)
{
	if (!s) return;
	if (s->listener != KP_NO_SOCK) sock_close(s->listener);
#ifdef _WIN32
	WSACleanup();
#endif
	kp_work_lock_free(s->lock);
	free(s);
}
