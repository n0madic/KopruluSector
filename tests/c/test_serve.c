/*
 * kp_convert's web server (native/kp_convert/kp_serve.c; ADR 0030): what a URL names, a Range header, the Host check and
 * the groups' sizes file, then the sockets: a server on a free port answering a client in the same process with the
 * player's files, ranges, the made sizes file and the refusals. Built with KP_ENCODERS only (the host's tools,
 * CMakeLists.txt); elsewhere its tests skip.
 */
#include "kp_test.h"

#ifdef KP_ENCODERS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kp_fs.h"
#include "kp_serve.h"
#include "kp_work.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Sock;
#define NO_SOCK INVALID_SOCKET
#define sock_close closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int Sock;
#define NO_SOCK (-1)
#define sock_close close
#endif

static void target_names_what_is_served(KpT *T)
{
	KpServeTarget t;
	kp_t_eq(T, kp_serve_target("/", &t), 0, NULL);
	kp_t_ok(T, t.kind == KP_SERVE_PLAYER && strcmp(t.name, "index.html") == 0, "the root is the page");
	kp_t_eq(T, kp_serve_target("/koprulu.js?x=1#top", &t), 0, NULL);
	kp_t_ok(T, t.kind == KP_SERVE_PLAYER && strcmp(t.name, "koprulu.js") == 0, "the query and the fragment are cut");
	kp_t_eq(T, kp_serve_target("/LICENSES/SDL3.txt", &t), 0, NULL);
	kp_t_ok(T, t.kind == KP_SERVE_PLAYER && strcmp(t.name, "LICENSES/SDL3.txt") == 0, "a file in a folder of the player");
	kp_t_eq(T, kp_serve_target("/generated/repack/koprulu-core.mpq", &t), 0, NULL);
	kp_t_ok(T, t.kind == KP_SERVE_REPACK && strcmp(t.name, "koprulu-core.mpq") == 0, "a group");
	kp_t_eq(T, kp_serve_target("/generated/web_sizes.txt", &t), 0, NULL);
	kp_t_eq(T, t.kind, KP_SERVE_SIZES, "the made file");
}

static void target_refuses_the_rest(KpT *T)
{
	static const char *const BAD[] = {
		"", "x", "/../a", "/a/../b", "/./a", "/.git/config", "//a", "/a//b", "/a/", "/%2e%2e/a", "/a b", "/a\\b",
		"/generated", "/generated/", "/generated/koprulu-core.mpq", "/generated/repack/", "/generated/repack/other.mpq",
		"/generated/repack/koprulu.mpq", "/generated/repack/koprulu-.mpq", "/generated/repack/koprulu-core.txt",
		"/generated/repack/sub/koprulu-core.mpq", "/generated/repack/.koprulu-core.mpq", "/generated/web_sizes.txt/x",
		/* the repack folder's other spellings: a case-blind or a dot-blind folder (macOS, Windows) reads them as "generated" */
		"/GENERATED/koprulu.mpq", "/Generated/repack/koprulu-core.mpq", "/generated./koprulu.mpq", "/generated./repack/koprulu-core.mpq",
		"/index.html.", "/a./b",
	};
	KpServeTarget t;
	size_t k;
	kp_t_ok(T, kp_serve_target(NULL, &t) != 0, "no URL");
	for (k = 0; k < sizeof BAD / sizeof BAD[0]; k++) kp_t_ok(T, kp_serve_target(BAD[k], &t) != 0, "\"%s\" is refused", BAD[k]);
}

static void range_cuts_the_file(KpT *T)
{
	uint64_t a = 99, b = 99;
	kp_t_eq(T, kp_serve_range("bytes=0-9", 100, &a, &b), 1, NULL);
	kp_t_ok(T, a == 0 && b == 9, "first-last");
	kp_t_eq(T, kp_serve_range("bytes=90-", 100, &a, &b), 1, NULL);
	kp_t_ok(T, a == 90 && b == 99, "first-");
	kp_t_eq(T, kp_serve_range("bytes=90-200", 100, &a, &b), 1, NULL);
	kp_t_ok(T, a == 90 && b == 99, "a last past the end is the end");
	kp_t_eq(T, kp_serve_range("bytes=-10", 100, &a, &b), 1, NULL);
	kp_t_ok(T, a == 90 && b == 99, "the last bytes");
	kp_t_eq(T, kp_serve_range("bytes=-200", 100, &a, &b), 1, NULL);
	kp_t_ok(T, a == 0 && b == 99, "more last bytes than the file has: all of it");
	kp_t_eq(T, kp_serve_range(" bytes=5-5 ", 100, &a, &b), 1, NULL);
	kp_t_ok(T, a == 5 && b == 5, "one byte, spaces around");
	kp_t_eq(T, kp_serve_range("bytes=0-99999999999999999", 100, &a, &b), 1, "a big last");
	kp_t_eq(T, kp_serve_range("bytes=-0", 100, &a, &b), -1, "no last bytes");
	kp_t_eq(T, kp_serve_range("bytes=100-", 100, &a, &b), -1, "first at the end");
	kp_t_eq(T, kp_serve_range("bytes=150-160", 100, &a, &b), -1, "past the end");
}

static void range_ignores_what_it_does_not_serve(KpT *T)
{
	static const char *const IGNORED[] = {
		"", "items=0-5", "bytes=0-5,7-9", "bytes=5-2", "bytes=-", "bytes=a-b", "bytes=1", "bytes=1-2x", "bytes=99999999999999999999-",
		"bytes=200-100", /* no range at all, though it begins past the end */
	};
	uint64_t a, b;
	size_t k;
	kp_t_eq(T, kp_serve_range(NULL, 100, &a, &b), 0, "no header");
	for (k = 0; k < sizeof IGNORED / sizeof IGNORED[0]; k++) kp_t_eq(T, kp_serve_range(IGNORED[k], 100, &a, &b), 0, "\"%s\"", IGNORED[k]);
	kp_t_eq(T, kp_serve_range("bytes=0-5", 0, &a, &b), 0, "an empty file has no range");
}

static void host_is_an_address_not_a_name(KpT *T)
{
	static const char *const OK[] = {
		"127.0.0.1:8793", "127.0.0.1", "localhost", "localhost:80", "[::1]:8793", "[::1]", "192.168.1.20:8793", "",
	};
	static const char *const BAD[] = {
		"evil.example.com", "evil.example.com:8793", "127.0.0.1.evil.com", "1.2.3", "localhost.evil.com", ":80", "127.0.0.1:abc",
		"[::1", "[]", "[evil]", "127.0.0.1:80x",
	};
	size_t k;
	kp_t_ok(T, kp_serve_host_ok(NULL), "no Host header (HTTP/1.0)");
	for (k = 0; k < sizeof OK / sizeof OK[0]; k++) kp_t_ok(T, kp_serve_host_ok(OK[k]), "\"%s\" is answered", OK[k]);
	for (k = 0; k < sizeof BAD / sizeof BAD[0]; k++) kp_t_ok(T, !kp_serve_host_ok(BAD[k]), "\"%s\" is refused", BAD[k]);
}

static char *sizes_of(const char *const *names, const uint64_t *sizes, int count)
{
	size_t n = 0;
	char *text = kp_serve_sizes(names, sizes, count, &n);
	return text && strlen(text) == n ? text : NULL; /* NUL terminated, n its length */
}

static void sizes_name_the_ranged_groups(KpT *T)
{
	static const char *const ALL[] = { "koprulu-cinematics-hd2.mpq", "koprulu-cinematics.mpq", "koprulu-core.mpq", "koprulu-hd2-astc.mpq",
		"koprulu-hd2.mpq", "koprulu-locale-ruru.mpq", "koprulu-portraits.mpq", "koprulu-ui-hd2.mpq", "koprulu-zerg-zerg01.mpq" };
	static const uint64_t ALL_SIZES[] = { 500, 400, 100, 600, 300, 200, 250, 150, 50 };
	static const char *const SD[] = { "koprulu-cinematics.mpq", "koprulu-core.mpq", "koprulu-portraits.mpq", "koprulu-ui-hd2.mpq" };
	static const uint64_t SD_SIZES[] = { 400, 100, 250, 150 };
	static const char *const NO_UI[] = { "koprulu-core.mpq", "koprulu-hd2.mpq", "koprulu-portraits.mpq" };
	static const uint64_t NO_UI_SIZES[] = { 100, 300, 250 };
	static const char *const CORE[] = { "koprulu-core.mpq" };
	static const uint64_t CORE_SIZES[] = { 100 };
	char *text = sizes_of(ALL, ALL_SIZES, 9);
	kp_t_ok(T, text != NULL, NULL);
	kp_t_eq_str(T, text,
		"generated/repack/koprulu-cinematics-hd2.mpq 500\ngenerated/repack/koprulu-hd2.mpq 300\n"
		"generated/repack/koprulu-ui-hd2.mpq 150\ngenerated/repack/koprulu-portraits.mpq 250\n",
		"HD2's movies, art, interface and portraits: the core, the phones' set and the languages are fetched whole, not listed");
	free(text);
	text = sizes_of(SD, SD_SIZES, 4);
	kp_t_eq_str(T, text, "generated/repack/koprulu-cinematics.mpq 400\n", "the SD movies; the HD art's groups wait for the HD art itself");
	free(text);
	text = sizes_of(NO_UI, NO_UI_SIZES, 3);
	kp_t_eq_str(T, text, "generated/repack/koprulu-hd2.mpq 300\ngenerated/repack/koprulu-portraits.mpq 250\n", "no interface group, none listed");
	free(text);
	text = sizes_of(CORE, CORE_SIZES, 1);
	kp_t_eq_str(T, text, "", "a repack of the core alone: an empty file");
	free(text);
	text = sizes_of(CORE, CORE_SIZES, 0);
	kp_t_eq_str(T, text, "", "no groups");
	free(text);
}

static void mime_by_the_names_end(KpT *T)
{
	kp_t_eq_str(T, kp_serve_mime("index.html"), "text/html; charset=utf-8", NULL);
	kp_t_eq_str(T, kp_serve_mime("koprulu.js"), "text/javascript; charset=utf-8", NULL);
	kp_t_eq_str(T, kp_serve_mime("koprulu.wasm"), "application/wasm", "streaming compilation needs it");
	kp_t_eq_str(T, kp_serve_mime("koprulu-core.mpq"), "application/octet-stream", NULL);
	kp_t_eq_str(T, kp_serve_mime("README.txt"), "text/plain; charset=utf-8", NULL);
}

/* --- the sockets --- */

#define CORE_SIZE 700000 /* more than the server's chunk (262144), twice over */
#define REPLY_MAX 2000000
#define REQUESTS 15

typedef struct {
	const char *request; /* the whole request */
	char *reply;         /* what came back until the server closed (malloc'd) */
	size_t size;
} Exchange;

typedef struct {
	KpServer *server;
	Exchange ex[REQUESTS];
	int count;
} Session;

static uint8_t pattern(size_t i) { return (uint8_t)((i * 31 + 7) & 255); }

static void ask(Session *s, int port, const char *request)
{
	Exchange *e = &s->ex[s->count++];
	struct sockaddr_in addr;
	Sock c = socket(AF_INET, SOCK_STREAM, 0);
	e->request = request;
	e->reply = (char *)calloc(1, REPLY_MAX);
	e->size = 0;
	if (c == NO_SOCK || !e->reply) return;
	memset(&addr, 0, sizeof addr);
	addr.sin_family = AF_INET;
	addr.sin_port = htons((unsigned short)port);
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
	if (connect(c, (struct sockaddr *)&addr, sizeof addr) == 0 && send(c, request, (int)strlen(request), 0) > 0) {
		for (;;) {
			int n = (int)recv(c, e->reply + e->size, (int)(REPLY_MAX - e->size), 0);
			if (n <= 0) break;
			e->size += (size_t)n;
		}
	}
	sock_close(c);
}

static void client_and_server(void *ctx, int job)
{
	Session *s = (Session *)ctx;
	char long_host[400] = "GET / HTTP/1.1\r\nHost: "; /* a name of 190 letters: valid DNS, longer than the server's Host buffer */
	size_t at = strlen(long_host);
	int port;
	if (job == 0) {
		kp_serve_run(s->server);
		return;
	}
	memset(long_host + at, 'a', 190);
	strcpy(long_host + at + 190, ".evil.example.com\r\n\r\n");
	port = kp_serve_port(s->server);
	ask(s, port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
	ask(s, port, "HEAD / HTTP/1.1\r\nHost: localhost:8793\r\n\r\n");
	ask(s, port, "GET /generated/repack/koprulu-core.mpq HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
	ask(s, port, "GET /generated/repack/koprulu-core.mpq HTTP/1.1\r\nhost: 127.0.0.1\r\nRANGE: bytes=262140-262159\r\n\r\n");
	ask(s, port, "GET /generated/repack/koprulu-core.mpq HTTP/1.1\r\nHost: 127.0.0.1\r\nRange: bytes=-5\r\n\r\n");
	ask(s, port, "GET /generated/repack/koprulu-core.mpq HTTP/1.1\r\nHost: 127.0.0.1\r\nRange: bytes=800000-\r\n\r\n");
	ask(s, port, "GET /generated/web_sizes.txt HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
	ask(s, port, "GET /generated/repack/other.mpq HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
	ask(s, port, "GET /../secret.txt HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
	ask(s, port, "GET /LICENSES HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"); /* a folder */
	ask(s, port, "GET / HTTP/1.1\r\nHost: evil.example.com\r\n\r\n");
	ask(s, port, "POST / HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
	ask(s, port, "nonsense\r\n\r\n");
	ask(s, port, "GET /koprulu.wasm HTTP/1.0\r\n\r\n"); /* no Host: HTTP/1.0 */
	ask(s, port, long_host);
	kp_serve_stop(s->server);
}

static int status_of(const Exchange *e) { return e->size > 12 ? atoi(e->reply + 9) : -1; }

/* The body after the head's blank line; *length its bytes */
static const char *body_of(const Exchange *e, size_t *length)
{
	const char *at = NULL;
	size_t k;
	for (k = 0; k + 3 < e->size && !at; k++) {
		if (memcmp(e->reply + k, "\r\n\r\n", 4) == 0) at = e->reply + k + 4;
	}
	*length = at ? e->size - (size_t)(at - e->reply) : 0;
	return at;
}

static int head_has(const Exchange *e, const char *text)
{
	size_t length = 0, head;
	const char *body = body_of(e, &length);
	char *copy;
	int found;
	head = body ? (size_t)(body - e->reply) : e->size;
	copy = (char *)malloc(head + 1);
	if (!copy) return 0;
	memcpy(copy, e->reply, head);
	copy[head] = 0;
	found = strstr(copy, text) != NULL;
	free(copy);
	return found;
}

static void write_file(KpT *T, const char *dir, const char *name, const void *data, size_t size)
{
	char path[KP_T_PATH], err[256];
	snprintf(path, sizeof path, "%s/%s", dir, name);
	kp_t_eq(T, kp_fs_write(path, data, size, err, sizeof err), 0, "%s", err);
}

static void server_answers_the_page_and_the_repack(KpT *T)
{
	const char *dir = kp_t_temp_dir(T, NULL);
	char player[KP_T_PATH], repack[KP_T_PATH], path[KP_T_PATH], err[256];
	uint8_t *core = (uint8_t *)malloc(CORE_SIZE);
	KpServeConfig config;
	Session session;
	const Exchange *e;
	const char *body;
	size_t length = 0, k;
	int bad = 0;
	if (!core) kp_t_skip(T, "out of memory");
	for (k = 0; k < CORE_SIZE; k++) core[k] = pattern(k);
	snprintf(player, sizeof player, "%s/player", dir);
	snprintf(repack, sizeof repack, "%s/repack", dir);
	snprintf(path, sizeof path, "%s/LICENSES", player); /* a folder under the player */
	kp_t_eq(T, kp_fs_mkdirs(path, err, sizeof err), 0, "%s", err);
	kp_t_eq(T, kp_fs_mkdirs(repack, err, sizeof err), 0, "%s", err);
	write_file(T, player, "index.html", "<html>player</html>", 19);
	write_file(T, player, "koprulu.wasm", "\0asm", 4);
	write_file(T, repack, "koprulu-core.mpq", core, CORE_SIZE);
	write_file(T, repack, "koprulu-cinematics.mpq", "0123456789", 10);
	write_file(T, repack, "koprulu-hd2.mpq", "abc", 3);
	write_file(T, repack, "other.mpq", "x", 1);
	write_file(T, dir, "secret.txt", "private", 7);
	memset(&config, 0, sizeof config);
	config.player = player;
	config.repack = repack;
	config.port = 0;
	memset(&session, 0, sizeof session);
	session.server = kp_serve_start(&config, err, sizeof err);
	kp_t_ok(T, session.server != NULL, "%s", err);
	if (!session.server) kp_t_skip(T, "no socket here: %s", err);
	kp_work_run(client_and_server, &session, 2, 2);
	kp_serve_free(session.server);
	kp_t_eq(T, session.count, REQUESTS, "every request was asked");

	e = &session.ex[0]; /* the page */
	kp_t_eq(T, status_of(e), 200, "GET /");
	kp_t_ok(T, head_has(e, "Content-Type: text/html"), "its type");
	body = body_of(e, &length);
	kp_t_ok(T, body && length == 19 && memcmp(body, "<html>player</html>", 19) == 0, "its bytes");
	e = &session.ex[1];
	kp_t_eq(T, status_of(e), 200, "HEAD /");
	kp_t_ok(T, head_has(e, "Content-Length: 19"), "its length");
	body_of(e, &length);
	kp_t_eq(T, (int64_t)length, 0, "and no body");
	e = &session.ex[2]; /* the whole core, over the server's chunk */
	kp_t_eq(T, status_of(e), 200, "the whole group");
	kp_t_ok(T, head_has(e, "Accept-Ranges: bytes"), "ranges are offered");
	body = body_of(e, &length);
	kp_t_eq(T, (int64_t)length, CORE_SIZE, "all of its bytes");
	for (k = 0; body && k < length && !bad; k++) bad = (uint8_t)body[k] != pattern(k);
	kp_t_ok(T, body && !bad, "its bytes are the file's");
	e = &session.ex[3]; /* a range across a chunk's end, the headers' names in any case */
	kp_t_eq(T, status_of(e), 206, "a range");
	kp_t_ok(T, head_has(e, "Content-Range: bytes 262140-262159/700000"), "its place");
	body = body_of(e, &length);
	kp_t_eq(T, (int64_t)length, 20, "its length");
	for (k = 0, bad = 0; body && k < length; k++) bad |= (uint8_t)body[k] != pattern(262140 + k);
	kp_t_ok(T, body && !bad, "its bytes");
	e = &session.ex[4];
	kp_t_eq(T, status_of(e), 206, "the last bytes");
	body = body_of(e, &length);
	kp_t_ok(T, body && length == 5 && (uint8_t)body[0] == pattern(CORE_SIZE - 5) && (uint8_t)body[4] == pattern(CORE_SIZE - 1), "the file's end");
	e = &session.ex[5];
	kp_t_eq(T, status_of(e), 416, "a range past the end");
	kp_t_ok(T, head_has(e, "Content-Range: bytes */700000"), "says the size");
	e = &session.ex[6]; /* the made sizes file: the SD movies by their size, and the HD art the repack holds */
	kp_t_eq(T, status_of(e), 200, "the sizes file");
	body = body_of(e, &length);
	kp_t_ok(T, body && length == strlen("generated/repack/koprulu-cinematics.mpq 10\ngenerated/repack/koprulu-hd2.mpq 3\n") &&
		memcmp(body, "generated/repack/koprulu-cinematics.mpq 10\ngenerated/repack/koprulu-hd2.mpq 3\n", length) == 0, "its lines");
	kp_t_eq(T, status_of(&session.ex[7]), 404, "a file that is no koprulu group");
	kp_t_eq(T, status_of(&session.ex[8]), 404, "a way out of the player's folder");
	kp_t_eq(T, status_of(&session.ex[9]), 404, "a folder");
	kp_t_eq(T, status_of(&session.ex[10]), 403, "a Host that is a name");
	kp_t_eq(T, status_of(&session.ex[11]), 405, "a method that changes things");
	kp_t_eq(T, status_of(&session.ex[12]), 400, "no request");
	kp_t_eq(T, status_of(&session.ex[13]), 200, "HTTP/1.0 with no Host");
	body = body_of(&session.ex[13], &length);
	kp_t_ok(T, body && length == 4 && memcmp(body, "\0asm", 4) == 0, "the module's bytes");
	kp_t_ok(T, head_has(&session.ex[13], "Content-Type: application/wasm"), "its type");
	kp_t_eq(T, status_of(&session.ex[14]), 403, "a Host too long to be read is refused, not skipped");
	for (k = 0; k < REQUESTS; k++) free(session.ex[k].reply);
	free(core);
}

static void server_refuses_a_taken_port_and_a_bad_address(KpT *T)
{
	const char *dir = kp_t_temp_dir(T, NULL);
	KpServeConfig config;
	KpServer *first, *second;
	char err[256];
	memset(&config, 0, sizeof config);
	config.player = dir;
	config.repack = dir;
	first = kp_serve_start(&config, err, sizeof err);
	if (!first) kp_t_skip(T, "no socket here: %s", err);
	config.port = kp_serve_port(first);
	kp_t_ok(T, config.port > 0, "a free port was found");
	second = kp_serve_start(&config, err, sizeof err);
	kp_t_ok(T, second == NULL && strstr(err, "--port") != NULL, "the port is taken: \"%s\"", err);
	kp_serve_free(second);
	kp_serve_free(first);
	config.port = 0;
	config.host = "not-an-address";
	second = kp_serve_start(&config, err, sizeof err);
	kp_t_ok(T, second == NULL && strstr(err, "IPv4") != NULL, "a name is no address: \"%s\"", err);
	kp_serve_free(second);
}

#else
#define SKIPPED(name) \
	static void name(KpT *T) { kp_t_skip(T, "built without KP_ENCODERS"); }
SKIPPED(target_names_what_is_served)
SKIPPED(target_refuses_the_rest)
SKIPPED(range_cuts_the_file)
SKIPPED(range_ignores_what_it_does_not_serve)
SKIPPED(host_is_an_address_not_a_name)
SKIPPED(sizes_name_the_ranged_groups)
SKIPPED(mime_by_the_names_end)
SKIPPED(server_answers_the_page_and_the_repack)
SKIPPED(server_refuses_a_taken_port_and_a_bad_address)
#endif

static const KpTest TESTS[] = {
	{ "target_names_what_is_served", target_names_what_is_served, 0 },
	{ "target_refuses_the_rest", target_refuses_the_rest, 0 },
	{ "range_cuts_the_file", range_cuts_the_file, 0 },
	{ "range_ignores_what_it_does_not_serve", range_ignores_what_it_does_not_serve, 0 },
	{ "host_is_an_address_not_a_name", host_is_an_address_not_a_name, 0 },
	{ "sizes_name_the_ranged_groups", sizes_name_the_ranged_groups, 0 },
	{ "mime_by_the_names_end", mime_by_the_names_end, 0 },
	{ "server_answers_the_page_and_the_repack", server_answers_the_page_and_the_repack, 0 },
	{ "server_refuses_a_taken_port_and_a_bad_address", server_refuses_a_taken_port_and_a_bad_address, 0 },
};

KP_SUITE(kp_suite_serve, "test_serve", TESTS);
