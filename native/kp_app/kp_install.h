/*
 * Where a desktop build looks for the player's StarCraft install when nothing names it (ADR 0029): the folder the player
 * chose before and the platform's usual folders, each judged by a probe the caller gives (kp_res_detect in the program,
 * a table in the tests). Pure: no files are read here, so the order and the fallbacks are tested without an install.
 */
#ifndef KP_INSTALL_H
#define KP_INSTALL_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KP_INSTALL_PATH 1100 /* a folder's path, with its NUL */

typedef enum {
	KP_INSTALL_OS_MACOS,
	KP_INSTALL_OS_WINDOWS,
	KP_INSTALL_OS_LINUX,
} KpInstallOs;

/* What the usual folders are made from; a NULL or empty member leaves out the folders that need it (the Windows ones
 * fall back to the default drive's). */
typedef struct {
	KpInstallOs os;
	const char *home;              /* the user's home folder */
	const char *program_files;     /* Windows: %ProgramFiles% */
	const char *program_files_x86; /* Windows: %ProgramFiles(x86)%, where Battle.net and the 1.17 installers put the game */
} KpInstallEnv;

typedef enum {
	KP_INSTALL_NOT_FOUND,
	KP_INSTALL_REMEMBERED, /* the folder chosen before */
	KP_INSTALL_STANDARD,   /* one of the platform's usual folders */
} KpInstallHow;

/* 1 when the folder holds data the game reads (an install or a repack). */
typedef int (*KpInstallProbe)(void *ctx, const char *dir);

/* The usual folders in the order they are tried: the index-th one into out, 1; 0 past the last. */
int kp_install_standard(const KpInstallEnv *env, int index, char *out, size_t size);

/* The folder a remembered-folder file names: its first line without the line end and the spaces around it, into out. 1,
 * or 0 for an empty or too long line. */
int kp_install_parse(const char *text, size_t size, char *out, size_t out_size);

/* The folder to read from: the remembered one (NULL or empty: none) if the probe accepts it, else the first usual
 * folder it accepts. The path goes to out; NOT_FOUND leaves out empty. */
KpInstallHow kp_install_find(const KpInstallEnv *env, const char *remembered, KpInstallProbe probe, void *ctx, char *out,
	size_t size);

#ifdef __cplusplus
}
#endif

#endif
