/*
 * Where a desktop build looks for the player's install (native/kp_app/kp_install.c; ADR 0029): the usual folders of each
 * platform, the remembered folder's file, and the order the folders are tried in, over a probe that names the folders
 * that hold an install.
 */
#include "kp_test.h"

#include "kp_install.h"

#define SEEN 8

typedef struct {
	const char *accepts[3]; /* the folders the probe takes (NULL ends the list) */
	char seen[SEEN][KP_INSTALL_PATH];
	int count;
} Probe;

static int probe_fn(void *ctx, const char *dir)
{
	Probe *p = (Probe *)ctx;
	int k;
	if (p->count < SEEN) snprintf(p->seen[p->count++], KP_INSTALL_PATH, "%s", dir);
	for (k = 0; p->accepts[k] != NULL; k++) {
		if (strcmp(p->accepts[k], dir) == 0) return 1;
	}
	return 0;
}

static void folders(KpT *T, const KpInstallEnv *env, const char *const *expected, int count)
{
	char out[KP_INSTALL_PATH];
	int k;
	for (k = 0; k < count; k++) {
		kp_t_ok(T, kp_install_standard(env, k, out, sizeof out), "folder %d exists", k);
		kp_t_eq_str(T, out, expected[k], "folder %d", k);
	}
	kp_t_ok(T, !kp_install_standard(env, count, out, sizeof out), "no folder past the %d", count);
}

static void macos_folders(KpT *T)
{
	static const char *const WITH_HOME[] = { "/Applications/StarCraft", "/Users/ann/Applications/StarCraft" };
	static const char *const NO_HOME[] = { "/Applications/StarCraft" };
	KpInstallEnv env = { KP_INSTALL_OS_MACOS, "/Users/ann", NULL, NULL };
	folders(T, &env, WITH_HOME, 2);
	env.home = "";
	folders(T, &env, NO_HOME, 1);
	env.home = NULL;
	folders(T, &env, NO_HOME, 1);
}

static void windows_folders(KpT *T)
{
	static const char *const SET[] = { "D:\\Programs (x86)\\StarCraft", "D:\\Programs\\StarCraft" };
	static const char *const DEFAULTS[] = { "C:\\Program Files (x86)\\StarCraft", "C:\\Program Files\\StarCraft" };
	KpInstallEnv env = { KP_INSTALL_OS_WINDOWS, NULL, "D:\\Programs", "D:\\Programs (x86)" };
	folders(T, &env, SET, 2);
	env.program_files = env.program_files_x86 = NULL;
	folders(T, &env, DEFAULTS, 2); /* the default drive's, as a 32-bit process or a stripped environment has */
}

static void linux_folders(KpT *T)
{
	static const char *const WINE[] = { "/home/ann/.wine/drive_c/Program Files (x86)/StarCraft" };
	KpInstallEnv env = { KP_INSTALL_OS_LINUX, "/home/ann", NULL, NULL };
	folders(T, &env, WINE, 1);
	env.home = NULL;
	folders(T, &env, NULL, 0);
}

static void folder_too_long_for_the_buffer_is_left_out(KpT *T)
{
	KpInstallEnv env = { KP_INSTALL_OS_MACOS, "/Users/ann", NULL, NULL };
	char small[32], out[KP_INSTALL_PATH];
	/* "/Applications/StarCraft" (23) fits 32; the home's (33) does not: skipped, not cut */
	kp_t_ok(T, kp_install_standard(&env, 0, small, sizeof small), NULL);
	kp_t_ok(T, !kp_install_standard(&env, 1, small, sizeof small), "the long folder is not offered cut");
	kp_t_ok(T, kp_install_standard(&env, 1, out, sizeof out), NULL);
}

static void parse_takes_the_first_line_trimmed(KpT *T)
{
	char out[64];
	static const char PLAIN[] = "/Applications/StarCraft";
	static const char CRLF[] = "  C:\\Games\\StarCraft \t\r\nignored\n";
	static const char BLANK[] = "\n/second line\n";
	static const char NUL_END[] = "/a/b\0/c";
	kp_t_ok(T, kp_install_parse(PLAIN, sizeof PLAIN - 1, out, sizeof out), NULL);
	kp_t_eq_str(T, out, "/Applications/StarCraft", "plain");
	kp_t_ok(T, kp_install_parse(CRLF, sizeof CRLF - 1, out, sizeof out), NULL);
	kp_t_eq_str(T, out, "C:\\Games\\StarCraft", "the spaces and the line end dropped");
	kp_t_ok(T, !kp_install_parse(BLANK, sizeof BLANK - 1, out, sizeof out), "an empty first line is no folder");
	kp_t_ok(T, kp_install_parse(NUL_END, sizeof NUL_END - 1, out, sizeof out), NULL);
	kp_t_eq_str(T, out, "/a/b", "a NUL ends the line");
	kp_t_ok(T, !kp_install_parse("", 0, out, sizeof out), "an empty file");
	kp_t_ok(T, !kp_install_parse("   \t", 4, out, sizeof out), "only spaces");
	kp_t_ok(T, !kp_install_parse(PLAIN, sizeof PLAIN - 1, out, 10), "a line that does not fit is refused, not cut");
}

static void remembered_folder_comes_first(KpT *T)
{
	KpInstallEnv env = { KP_INSTALL_OS_MACOS, "/Users/ann", NULL, NULL };
	Probe p = { { "/Volumes/Games/StarCraft", "/Applications/StarCraft", NULL }, { { 0 } }, 0 };
	char out[KP_INSTALL_PATH];
	kp_t_eq(T, kp_install_find(&env, "/Volumes/Games/StarCraft", probe_fn, &p, out, sizeof out), KP_INSTALL_REMEMBERED, NULL);
	kp_t_eq_str(T, out, "/Volumes/Games/StarCraft", "the remembered folder");
	kp_t_eq(T, p.count, 1, "no usual folder is looked at once the remembered one holds an install");
}

static void gone_remembered_folder_falls_back_to_the_usual_ones(KpT *T)
{
	KpInstallEnv env = { KP_INSTALL_OS_MACOS, "/Users/ann", NULL, NULL };
	Probe p = { { "/Users/ann/Applications/StarCraft", NULL, NULL }, { { 0 } }, 0 };
	char out[KP_INSTALL_PATH];
	kp_t_eq(T, kp_install_find(&env, "/Volumes/Unplugged/StarCraft", probe_fn, &p, out, sizeof out), KP_INSTALL_STANDARD, NULL);
	kp_t_eq_str(T, out, "/Users/ann/Applications/StarCraft", "the second usual folder");
	kp_t_eq(T, p.count, 3, "the remembered one, then the usual ones in order");
	kp_t_eq_str(T, p.seen[0], "/Volumes/Unplugged/StarCraft", "the remembered folder first");
	kp_t_eq_str(T, p.seen[1], "/Applications/StarCraft", "then the first usual folder");
	kp_t_eq_str(T, p.seen[2], "/Users/ann/Applications/StarCraft", "then the second");
}

static void nothing_found_leaves_the_path_empty(KpT *T)
{
	KpInstallEnv env = { KP_INSTALL_OS_WINDOWS, NULL, NULL, NULL };
	Probe p = { { NULL, NULL, NULL }, { { 0 } }, 0 };
	char out[KP_INSTALL_PATH] = "stale";
	kp_t_eq(T, kp_install_find(&env, NULL, probe_fn, &p, out, sizeof out), KP_INSTALL_NOT_FOUND, NULL);
	kp_t_eq_str(T, out, "", "no stale path left in the answer");
	kp_t_eq(T, p.count, 2, "both Windows folders asked");
	kp_t_eq(T, kp_install_find(&env, "", probe_fn, &p, out, sizeof out), KP_INSTALL_NOT_FOUND, "an empty remembered folder is none");
	kp_t_eq(T, p.count, 4, "and is not asked");
}

static const KpTest TESTS[] = {
	{ "macos_folders", macos_folders, 0 },
	{ "windows_folders", windows_folders, 0 },
	{ "linux_folders", linux_folders, 0 },
	{ "folder_too_long_for_the_buffer_is_left_out", folder_too_long_for_the_buffer_is_left_out, 0 },
	{ "parse_takes_the_first_line_trimmed", parse_takes_the_first_line_trimmed, 0 },
	{ "remembered_folder_comes_first", remembered_folder_comes_first, 0 },
	{ "gone_remembered_folder_falls_back_to_the_usual_ones", gone_remembered_folder_falls_back_to_the_usual_ones, 0 },
	{ "nothing_found_leaves_the_path_empty", nothing_found_leaves_the_path_empty, 0 },
};

KP_SUITE(kp_suite_install, "test_install", TESTS);
