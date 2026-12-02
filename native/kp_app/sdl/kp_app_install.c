/*
 * The player's StarCraft install, found when nothing names it (ADR 0029): a release build carries no original data, and a
 * double-clicked program has no --data. The folder chosen before (install.txt in the profile's folder) and the
 * platform's usual folders are tried (kp_install.h), then the player is asked to choose the folder, once, and it is
 * remembered. Only a game played by a person asks: a script, a check and a hidden window keep their error. On Android a
 * player without the repack in its APK asks for the folder of the repack the same way (ADR 0031: the system's folder
 * picker, kp_app_tree.c), and so does iOS's without the repack in its bundle (the app's Documents folder first, then the
 * folder chosen before, then the document picker, ios/kp_app_folder.m); the web's data is in the page.
 */
#include "kp_app.h"

#include <stdio.h>
#include <string.h>

#include "kp_install.h"

#if !defined(__EMSCRIPTEN__)

/* A game a person plays: not a script, a check, a screenshot or a hidden window (those keep their error). */
static int interactive(const KpApp *a)
{
	const KpAppFlags *f = &a->flags;
	return !f->headless && !a->script && !f->autotest && !f->screenshot[0] && !f->bench_frames && !f->cine_check[0] &&
		!kp_flow_dev_checks(f) && !kp_flow_scripted(f);
}

#if !defined(SDL_PLATFORM_IOS) /* iOS keeps a bookmark, which its own file writes and reads (ios/kp_app_folder.m) */

/* The folder (or URI) a file of the profile's folder remembers: 1, or 0 when there is none. */
static int read_remembered(KpApp *a, const char *file, char *out, size_t size)
{
	char path[1200];
	size_t n = 0;
	char *text;
	int ok;
	kp_app_pref_path(a, file, path, sizeof path);
	if ((text = (char *)SDL_LoadFile(path, &n)) == NULL) return 0;
	ok = kp_install_parse(text, n, out, size);
	SDL_free(text);
	return ok;
}

static void remember(KpApp *a, const char *file, const char *folder)
{
	char path[1200];
	kp_app_pref_path(a, file, path, sizeof path);
	if (!SDL_SaveFile(path, folder, strlen(folder))) SDL_Log("install: %s not kept: %s", path, SDL_GetError());
}

#endif

/* 1: the player wants to choose the folder, 0: quit. */
static int ask(KpApp *a, const char *text)
{
	static const SDL_MessageBoxButtonData BUTTONS[] = {
		{ SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Quit" },
		{ SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Choose folder..." },
	};
	SDL_MessageBoxData box;
	int pressed = 0;
	memset(&box, 0, sizeof box);
	box.flags = SDL_MESSAGEBOX_INFORMATION;
	box.window = a->window;
	box.title = KP_APP_TITLE;
	box.message = text;
	box.numbuttons = 2;
	box.buttons = BUTTONS;
	return SDL_ShowMessageBox(&box, &pressed) && pressed == 1;
}

#endif

#if !defined(SDL_PLATFORM_ANDROID) && !defined(SDL_PLATFORM_IOS) && !defined(__EMSCRIPTEN__)

#define INSTALL_FILE "install.txt"
#define INSTALL_WAIT_MS 100 /* how long the wait for the folder dialog's answer sleeps */

#define TEXT_ASK                                                                                                    \
	"Koprulu Sector plays from your own copy of StarCraft: Brood War 1.17.0.1 or StarCraft: Remastered, which it "     \
	"did not find in the usual places.\n\nChoose the folder it is installed in: the one with StarCraft.exe, or with "   \
	".build.info and Data."
#define TEXT_NOT_AN_INSTALL                                                                                         \
	"That folder holds no StarCraft install the game can read.\n\nChoose the folder with StarCraft.exe and the .mpq "   \
	"archives (1.17.0.1), or StarCraft: Remastered's, the one with .build.info and Data."
#define TEXT_NO_DIALOG                                                                                              \
	"The folder dialog cannot be shown on this system (" /* SDL's reason follows */

static int probe(void *ctx, const char *dir)
{
	(void)ctx;
	return kp_res_detect(dir, NULL) != KP_RES_SOURCE_NONE;
}

/* What the usual folders are made of: the home folder without its closing separator, Windows' program folders. */
static void make_env(KpInstallEnv *env, char *home, size_t home_size)
{
	const char *folder = SDL_GetUserFolder(SDL_FOLDER_HOME);
	size_t n;
	memset(env, 0, sizeof *env);
	home[0] = 0;
	if (folder != NULL) snprintf(home, home_size, "%s", folder);
	n = strlen(home);
	while (n > 1 && (home[n - 1] == '/' || home[n - 1] == '\\')) home[--n] = 0;
	env->home = home;
#if defined(SDL_PLATFORM_MACOS)
	env->os = KP_INSTALL_OS_MACOS;
#elif defined(SDL_PLATFORM_WINDOWS)
	env->os = KP_INSTALL_OS_WINDOWS;
	env->program_files = SDL_getenv("ProgramFiles");
	env->program_files_x86 = SDL_getenv("ProgramFiles(x86)");
#else
	env->os = KP_INSTALL_OS_LINUX;
#endif
}

typedef struct {
	SDL_AtomicInt done; /* set after the rest is written: the answer may come from another thread */
	char path[KP_INSTALL_PATH];
	int failed;
} Chosen;

static void chosen_answer(void *userdata, const char *const *files, int filter)
{
	Chosen *c = (Chosen *)userdata;
	(void)filter;
	if (files == NULL) {
		SDL_Log("install: the folder dialog: %s", SDL_GetError());
		c->failed = 1;
	} else if (files[0] != NULL && strlen(files[0]) < sizeof c->path) {
		snprintf(c->path, sizeof c->path, "%s", files[0]);
	}
	SDL_SetAtomicInt(&c->done, 1);
}

/* The folder's dialog, waited for here: 1 a folder in out, 0 none chosen, -1 no dialog on this system. The wait cannot
 * end before the answer: the callback writes into this frame. */
static int choose_folder(KpApp *a, char *out, size_t size)
{
	Chosen c;
	SDL_Event e;
	int quit = 0;
	SDL_PropertiesID props = SDL_CreateProperties();
	memset(&c, 0, sizeof c);
	SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, a->window);
	SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, "Choose the StarCraft folder");
	SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFOLDER, chosen_answer, &c, props);
	SDL_DestroyProperties(props);
	while (!SDL_GetAtomicInt(&c.done)) {
		if (SDL_WaitEventTimeout(&e, INSTALL_WAIT_MS) && e.type == SDL_EVENT_QUIT) quit = 1;
	}
	if (c.failed) return -1;
	if (quit || !c.path[0] || strlen(c.path) >= size) return 0;
	snprintf(out, size, "%s", c.path);
	return 1;
}

/* Asks until a folder holds an install: 1, or 0 when the player quits or no dialog can be shown (said). */
static int ask_for_folder(KpApp *a, char *out, size_t size)
{
	const char *text = TEXT_ASK;
	for (;;) {
		int r;
		if (!ask(a, text)) return 0;
		r = choose_folder(a, out, size);
		if (r < 0) {
			char message[600];
			snprintf(message, sizeof message, TEXT_NO_DIALOG "%s).\n\nStart the game with --data FOLDER instead.", SDL_GetError());
			SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, KP_APP_TITLE, message, a->window);
			return 0;
		}
		if (r == 0) return 0;
		if (probe(NULL, out)) return 1;
		text = TEXT_NOT_AN_INSTALL;
	}
}

int kp_app_find_install(KpApp *a)
{
	char home[KP_INSTALL_PATH], remembered[KP_INSTALL_PATH], found[KP_INSTALL_PATH];
	KpInstallEnv env;
	KpInstallHow how;
	int have;
	if (a->flags.res_dir_count || !interactive(a)) return 0;
	have = read_remembered(a, INSTALL_FILE, remembered, sizeof remembered);
	make_env(&env, home, sizeof home);
	how = kp_install_find(&env, have ? remembered : NULL, probe, NULL, found, sizeof found);
	if (how == KP_INSTALL_NOT_FOUND) {
		SDL_Log("install: none in the usual folders%s: asking for the folder", have ? " nor the one chosen before" : "");
		if (!ask_for_folder(a, found, sizeof found)) return -1;
	}
	kp_app_add_res_dir(&a->flags, found);
	SDL_Log("install: %s%s", found, how == KP_INSTALL_REMEMBERED ? " (chosen before)" : how == KP_INSTALL_STANDARD ? " (a usual folder)" : " (chosen)");
	if (!(have && strcmp(remembered, found) == 0)) remember(a, INSTALL_FILE, found);
	return 1;
}

#elif defined(SDL_PLATFORM_ANDROID)

#define TREE_FILE "repack-folder.txt" /* the chosen folder's URI, in the profile's folder */

#define TEXT_ASK_TREE                                                                                               \
	"Koprulu Sector plays from a repack of your own copy of StarCraft, made on a computer with kp_convert repack "     \
	"(README.txt). The repack is not in this app.\n\nCopy the repack's folder to this phone (its own storage or an "   \
	"SD card, not a cloud drive), then choose it: the folder with koprulu-core.mpq. Android does not let an app read "  \
	"a whole storage or the Downloads folder, so put the files in a folder of their own."
#define TEXT_NOT_A_REPACK                                                                                           \
	"That folder holds no repack the game can read: there is no koprulu-core.mpq in it.\n\nChoose the folder the "     \
	"repack's files are in (kp_convert repack --for android makes it)."

int kp_app_find_install(KpApp *a)
{
	char uri[KP_INSTALL_PATH];
	const char *text = TEXT_ASK_TREE;
	if (a->flags.res_dir_count || !interactive(a) || kp_app_apk_has_repack()) return 0; /* --data, a script, the APK's */
	if (read_remembered(a, TREE_FILE, uri, sizeof uri)) {
		if (kp_app_tree_use(uri) > 0) {
			a->repack_tree = 1;
			SDL_Log("install: the repack folder chosen before");
			return 1;
		}
		SDL_Log("install: the repack folder chosen before cannot be read any more: asking for the folder");
	} else {
		SDL_Log("install: no repack in the APK nor a folder chosen: asking for the folder");
	}
	for (;;) {
		int r;
		if (!ask(a, text)) return -1;
		r = kp_app_tree_pick(uri, sizeof uri);
		if (r < 0) return -1; /* the player left the app */
		if (r == 0) continue; /* no folder chosen: the question again */
		if (kp_app_tree_use(uri) > 0) break;
		text = TEXT_NOT_A_REPACK;
	}
	remember(a, TREE_FILE, uri);
	a->repack_tree = 1;
	SDL_Log("install: the repack folder (chosen)");
	return 1;
}

#elif defined(SDL_PLATFORM_IOS)

#define FOLDER_BOOKMARK "repack-folder.bookmark" /* the chosen folder's bookmark, in the profile's folder */

#define TEXT_ASK_FOLDER                                                                                             \
	"Koprulu Sector plays from a repack of your own copy of StarCraft, made on a computer with kp_convert repack "     \
	"(README.txt). The repack is not in this app.\n\nPut the repack's folder on this device in the Files app (On My "  \
	"iPhone, Koprulu Sector, or a folder of iCloud Drive that is downloaded), then choose it: the folder with "         \
	"koprulu-core.mpq."
#define TEXT_NOT_A_REPACK                                                                                           \
	"That folder holds no repack the game can read: there is no koprulu-core.mpq in it.\n\nChoose the folder the "    \
	"repack's files are in (kp_convert repack --for ios makes it)."

/* The repack under a folder (kp_data_dir: the folder itself, or the repack in it), added as the data: 1, or 0. */
static int add_repack(KpApp *a, const char *folder, const char *how)
{
	char dir[KP_INSTALL_PATH + 40];
	if (!kp_data_dir(folder, dir, sizeof dir)) return 0;
	kp_app_add_res_dir(&a->flags, dir);
	SDL_Log("install: the repack %s: %s", how, dir);
	return 1;
}

int kp_app_find_install(KpApp *a)
{
	char path[KP_INSTALL_PATH], bookmark[1200], docs[KP_INSTALL_PATH];
	const char *folder = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
	const char *text = TEXT_ASK_FOLDER;
	size_t n;
	if (a->flags.res_dir_count || !interactive(a)) return 0; /* --data, the bundle's repack, a script */
	if (folder != NULL) { /* the Files app's "On My iPhone": file sharing puts the player's folder here */
		snprintf(docs, sizeof docs, "%s", folder);
		n = strlen(docs);
		while (n > 1 && docs[n - 1] == '/') docs[--n] = 0;
		if (add_repack(a, docs, "in the app's Documents")) return 1;
	}
	kp_app_pref_path(a, FOLDER_BOOKMARK, bookmark, sizeof bookmark);
	if (kp_app_ios_folder_resume(bookmark, path, sizeof path) > 0) {
		if (add_repack(a, path, "folder chosen before")) return 1;
		SDL_Log("install: the folder chosen before holds no repack any more: asking for the folder");
	} else {
		SDL_Log("install: no repack in the bundle nor a folder chosen: asking for the folder");
	}
	for (;;) {
		int r;
		if (!ask(a, text)) return -1;
		r = kp_app_ios_folder_pick(a->window, bookmark, path, sizeof path);
		if (r < 0) { /* no picker can be shown: asking again would never end */
			SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, KP_APP_TITLE, "The folder picker cannot be shown.", a->window);
			return -1;
		}
		if (r == 0) continue; /* none chosen: the question again */
		if (add_repack(a, path, "folder (chosen)")) return 1;
		text = TEXT_NOT_A_REPACK;
	}
}

#else

int kp_app_find_install(KpApp *a)
{
	(void)a;
	return 0; /* the data is in the page (the web's) */
}

#endif
