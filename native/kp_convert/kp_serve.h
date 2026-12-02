/*
 * kp_convert's web server (ADR 0030): the release's web player is a folder of three files that holds no data, and the
 * page fetches the player's own repack from beside itself, the HD art and the cinematics by HTTP Range requests. This
 * serves that folder and the repack folder on one address, with Range, so that nothing is copied or staged:
 *   /                          the player's folder (index.html, koprulu.js, koprulu.wasm)
 *   /generated/repack/NAME     the repack folder's koprulu*.mpq
 *   /generated/web_sizes.txt   "path size" per group the page fetches by ranges, made from the repack folder
 * It listens on the loopback address unless told otherwise, answers GET and HEAD only, and refuses a request whose Host
 * is a name (a page on another site that points its name at this address could read the data otherwise). The pure parts
 * (what a URL names, a Range header, the Host check, the sizes' file) are apart from the sockets.
 */
#ifndef KP_SERVE_H
#define KP_SERVE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KP_SERVE_NAME 256
#define KP_SERVE_SIZES_URL "/generated/web_sizes.txt"
#define KP_SERVE_REPACK_URL "/generated/repack/"

typedef enum {
	KP_SERVE_PLAYER, /* a file of the player's folder */
	KP_SERVE_REPACK, /* a group of the repack folder */
	KP_SERVE_SIZES   /* the made file of the groups' sizes */
} KpServeKind;

typedef struct {
	KpServeKind kind;
	char name[KP_SERVE_NAME]; /* the file's name under its folder ("index.html", "koprulu-core.mpq"); empty for the sizes */
} KpServeTarget;

/* What a request's URL names (its query and fragment cut): 0, or -1 when it names nothing that is served: a character
 * outside letters, digits and "._-/", a segment that is empty or starts or ends with a dot, anything under "generated"
 * (in any case) but the repack's koprulu*.mpq and the sizes file, a folder; "/" is index.html. */
int kp_serve_target(const char *url, KpServeTarget *target);

/* A Range header against the file's size: 0 for no range (none, one that is not "bytes=" with one range, one the
 * server ignores: the whole file is sent), 1 with start..end (inclusive, end within the file), -1 when it lies past the
 * file (416). */
int kp_serve_range(const char *header, uint64_t size, uint64_t *start, uint64_t *end);

/* The Content-Type of a file by its name's end. */
const char *kp_serve_mime(const char *name);

/* Whether a Host header may be answered: an address (digits and dots, or a bracketed one) or localhost, with or without
 * a port; a name is not (a missing header is). */
int kp_serve_host_ok(const char *host);

/* The text of web_sizes.txt for the groups a repack folder holds (names with their sizes, any order): a line "generated/repack/NAME SIZE" for
 * each the web page fetches by ranges (the cinematics' set: HD2's, else the SD one; HD2's art, its interface and the portraits when the HD art is
 * there), as tools/product.sh web stages them. malloc'd, NUL terminated, *size its length; NULL when out of memory. */
char *kp_serve_sizes(const char *const *names, const uint64_t *sizes, int count, size_t *size);

/* kp_serve_sizes for the koprulu*.mpq files of a repack folder, the text the server answers for web_sizes.txt:
 * malloc'd, or NULL with the reason in err. *groups: how many koprulu*.mpq files the folder holds; *size: the text's
 * length (either may be NULL). */
char *kp_serve_folder_sizes(const char *folder, int *groups, size_t *size, char *err, size_t err_size);

typedef struct {
	const char *player; /* the player's folder */
	const char *repack; /* the repack's folder */
	const char *host;   /* the address to listen on (NULL: 127.0.0.1) */
	int port;           /* 0: any free port (kp_serve_port tells which) */
	void (*log)(void *ctx, const char *line); /* an answer that is no success, or NULL */
	void *log_ctx;
} KpServeConfig;

typedef struct KpServer KpServer;

/* The server listening: NULL with the reason in err. */
KpServer *kp_serve_start(const KpServeConfig *config, char *err, size_t err_size);
int kp_serve_port(const KpServer *s);
/* Answers requests on a few threads until kp_serve_stop (from another thread) is called. */
void kp_serve_run(KpServer *s);
void kp_serve_stop(KpServer *s);
void kp_serve_free(KpServer *s); /* NULL: nothing */

#ifdef __cplusplus
}
#endif

#endif
