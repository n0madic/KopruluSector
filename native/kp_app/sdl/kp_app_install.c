/*
 * The player's StarCraft install, found when nothing names it (ADR 0029): a release build carries no original data, and a
 * double-clicked program has no --data. The folder chosen before (install.txt in the profile's folder) and the
 * platform's usual folders are tried (kp_install.h), then the player is asked to choose the folder, once, and it is
 * remembered. Only a game played by a person on a desktop asks: a script, a check and a hidden window keep their error,
 * and a phone's or the web's data is in the bundle.
 */
#include "kp_app.h"

#include <stdio.h>
#include <string.h>

#include "kp_install.h"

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

/* A game a person plays: not a script, a check, a screenshot or a hidden window (those keep their error). */
static int interactive(const KpApp *a)
{
	const KpAppFlags *f = &a->flags;
	return !f->headless && !a->script && !f->autotest && !f->screenshot[0] && !f->bench_frames && !f->cine_check[0] &&
		!kp_flow_dev_checks(f) && !kp_flow_scripted(f);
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

static int read_remembered(KpApp *a, char *out, size_t size)
{
	char path[1200];
	size_t n = 0;
	char *text;
	int ok;
	kp_app_pref_path(a, INSTALL_FILE, path, sizeof path);
	if ((text = (char *)SDL_LoadFile(path, &n)) == NULL) return 0;
	ok = kp_install_parse(text, n, out, size);
	SDL_free(text);
	return ok;
}

static void remember(KpApp *a, const char *dir)
{
	char path[1200];
	kp_app_pref_path(a, INSTALL_FILE, path, sizeof path);
	if (!SDL_SaveFile(path, dir, strlen(dir))) SDL_Log("install: %s not kept: %s", path, SDL_GetError());
}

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
	have = read_remembered(a, remembered, sizeof remembered);
	make_env(&env, home, sizeof home);
	how = kp_install_find(&env, have ? remembered : NULL, probe, NULL, found, sizeof found);
	if (how == KP_INSTALL_NOT_FOUND) {
		SDL_Log("install: none in the usual folders%s: asking for the folder", have ? " nor the one chosen before" : "");
		if (!ask_for_folder(a, found, sizeof found)) return -1;
	}
	kp_app_add_res_dir(&a->flags, found);
	SDL_Log("install: %s%s", found, how == KP_INSTALL_REMEMBERED ? " (chosen before)" : how == KP_INSTALL_STANDARD ? " (a usual folder)" : " (chosen)");
	if (!(have && strcmp(remembered, found) == 0)) remember(a, found);
	return 1;
}

#else

int kp_app_find_install(KpApp *a)
{
	(void)a;
	return 0; /* the data is in the bundle (a phone's, the web's) */
}

#endif
