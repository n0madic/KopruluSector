/*
 * The product's entry (plan phase S, stage S5; ADR 0012): SDL's main callbacks (SDL_MAIN_USE_CALLBACKS, which the web
 * and iOS need) over one KpApp: the window with its GL context (GLES 3.0 / WebGL2 on the phones and the web, GL 4.1
 * core on macOS, 3.3 core on Windows and Linux) or, on the desktops with --gfx gpu, its SDL_GPU device (ADR 0028), the
 * audio, the data, then each frame the flow, the drawing and the development checks.
 *
 *   koprulu [--data DIR] [--mission NAME [--play]] [--map PATH [--map-template NAME] [--seats N]]
 *           [--scale-mode auto|integer|sharp] [--fog off|original|smooth]
 *           [--water on|off] [--world-only]
 *           [--autotest [N]] [--screenshot PATH [--after SECONDS] [--camera X,Y]] [--bench-frames N]
 *           [--frame-cap HZ]
 *           [--no-vsync] [--gfx auto|gl|gpu] [--gfx-debug] [--window WxH]
 *           [--font original|vector|auto] [--vector-font PATH] [--vector-size F]
 *           [--graphics original|hd2|hd|auto] [--hd-budget MB] [--hd-decode] [--lighting on|off]
 *           [--cine-check DIR] [--headless] [--locale LOC] [--speech LOC]
 *           [--script FILE --script-out DIR] [--script-live FIFO --script-out DIR]
 *           [--lan-port PORT] [--lan-map BASE:HOSTS:SELF] [--lan-host NAME[:PORT]]
 *           [--watch NAME[:PORT]] [--watch-delay SECONDS] [--watch-port PORT]
 */
#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "kp_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#ifdef SDL_PLATFORM_MACOS
#include <CoreFoundation/CoreFoundation.h>
#endif

#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
#define KP_AUTOPAUSE 1 /* mobile devices pause without the focus */
#define KP_CONSOLE_EDGES 1 /* the minimap and the card under the thumbs */
#else
#define KP_AUTOPAUSE 0
#define KP_CONSOLE_EDGES 0
#endif

#if defined(__EMSCRIPTEN__) || defined(SDL_PLATFORM_IOS)
#define KP_DISPLAY_LOOP 1 /* the display calls SDL_AppIterate */
#endif
#define KP_FRAME_SLACK_S 0.002 /* a display's beat a little early still draws: a timer's limit would lose a whole frame */
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS) || defined(__EMSCRIPTEN__)
#define KP_WINDOW_HIDES 0 /* a phone's or a page's window is the screen: --headless means nothing there */
#else
#define KP_WINDOW_HIDES 1
#define KP_EXIT_CODES 1 /* a script's run ends the program with its code (kp_app.h's KP_SCRIPT_EXIT_*) */
#endif

typedef struct {
	KpApp app;
	int loaded;   /* the data loaded (the web waits for its files first) */
	int starting; /* start_data is running: a question it asks turns the run loop, and iOS's display calls SDL_AppIterate in it */
	int ready;    /* the flow started too (the web fetches its languages' groups first) */
	int failed;
	int code;     /* the exit code a script's refusal leaves (KP_SCRIPT_EXIT_*), 0 none */
	double next_frame; /* when the frame limit lets the next frame be shown */
	char error[512];
	KpGfxApi api;      /* the drawing's API as the start set it (its GL attributes), again for a renderer's switch */
} Main;

/* Whether a folder holds the converter's output (generated/: the HD art, the console's pieces, the repack). */
static int has_generated(const char *dir)
{
	char probe[600];
	SDL_PathInfo info;
	snprintf(probe, sizeof probe, "%s/generated", dir);
	return SDL_GetPathInfo(probe, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

void kp_app_add_res_dir(KpAppFlags *f, const char *dir)
{
	if (f->res_dir_count < KP_APP_RES_DIRS) snprintf(f->res_dirs[f->res_dir_count++], sizeof f->res_dirs[0], "%s", dir);
	else SDL_Log("data: %s: more than %d folders of original data", dir, KP_APP_RES_DIRS);
}

/* --data DIR: the original data's when it holds a repack or an install (kp_res_detect), the converted data's root when
 * it holds generated/ (the first such folder; a bundle's data/ is both); else the converted data's root, whose missing
 * files the start reports. */
static void data_dir(KpAppFlags *f, const char *dir)
{
	int original = kp_res_detect(dir, NULL) != KP_RES_SOURCE_NONE;
	if (original) kp_app_add_res_dir(f, dir);
	if (!f->data[0] && (!original || has_generated(dir))) snprintf(f->data, sizeof f->data, "%s", dir);
}

static void usage_flags(KpAppFlags *f, int argc, char **argv)
{
	int k, window_given = 0;
	memset(f, 0, sizeof *f);
	f->fog = 1;
	f->console_edges = KP_CONSOLE_EDGES;
	f->vsync = 1;
	f->scale_mode = KP_SCALE_AUTO;
	f->font_mode = f->graphics = f->fog_style = f->water = f->lighting = f->renderer = KP_VIDEO_AUTO;
	f->vector_size = 1.0;
	f->watch_delay = -1; /* KP_WATCH_DELAY_SECONDS */
	f->win_w = KP_APP_WINDOW_W;
	f->win_h = KP_APP_WINDOW_H;
	f->fullscreen = KP_VIDEO_AUTO;
	for (k = 1; k < argc; k++) {
		const char *s = argv[k], *next = k + 1 < argc ? argv[k + 1] : NULL;
		if (strcmp(s, "--data") == 0 && next) data_dir(f, argv[++k]);
		else if (strcmp(s, "--res-log") == 0 && next) snprintf(f->res_log, sizeof f->res_log, "%s", argv[++k]);
		else if (strcmp(s, "--mission") == 0 && next) snprintf(f->mission, sizeof f->mission, "%s", argv[++k]);
		else if (strcmp(s, "--play") == 0) f->play = 1;
		else if (strcmp(s, "--map") == 0 && next) snprintf(f->map, sizeof f->map, "%s", argv[++k]);
		else if (strcmp(s, "--map-template") == 0 && next) snprintf(f->map_template, sizeof f->map_template, "%s", argv[++k]);
		else if (strcmp(s, "--seats") == 0 && next) f->seats = atoi(argv[++k]);
		else if (strcmp(s, "--lan-port") == 0 && next) f->lan_port = atoi(argv[++k]);
		else if (strcmp(s, "--lan-map") == 0 && next) snprintf(f->lan_map, sizeof f->lan_map, "%s", argv[++k]);
		else if (strcmp(s, "--lan-host") == 0 && next) {
			/* refused, not cut: a cut name or port would join another host */
			if (strlen(argv[++k]) < sizeof f->lan_host) snprintf(f->lan_host, sizeof f->lan_host, "%s", argv[k]);
			else SDL_Log("koprulu: --lan-host: an address of %u bytes, at most %u: ignored", (unsigned)strlen(argv[k]),
				(unsigned)(sizeof f->lan_host - 1));
		}
		else if (strcmp(s, "--watch") == 0 && next) {
			if (strlen(argv[++k]) < sizeof f->watch) snprintf(f->watch, sizeof f->watch, "%s", argv[k]);
			else SDL_Log("koprulu: --watch: an address of %u bytes, at most %u: ignored", (unsigned)strlen(argv[k]),
				(unsigned)(sizeof f->watch - 1));
		}
		else if (strcmp(s, "--watch-delay") == 0 && next) f->watch_delay = atof(argv[++k]);
		else if (strcmp(s, "--watch-port") == 0 && next) {
			int port = atoi(argv[++k]);
			if (strcmp(argv[k], "off") == 0) f->watch_port = -1; /* the hosted games served to no viewer */
			else if (port > 0 && port <= 0xffff) f->watch_port = port;
			else SDL_Log("koprulu: --watch-port %s: not a port nor off, %u kept", argv[k], (unsigned)KP_WATCH_PORT);
		}
		else if (strcmp(s, "--console") == 0 && next) {
			const char *m = argv[++k];
			f->console_edges = strcmp(m, "edges") == 0 ? 1 : strcmp(m, "ornaments") == 0 ? 0 : KP_CONSOLE_EDGES;
		} else if (strcmp(s, "--fog") == 0 && next) { /* off, or the fog's style */
			const char *m = argv[++k];
			f->fog = strcmp(m, "off") != 0;
			if (strcmp(m, "original") == 0) f->fog_style = KP_FOG_ORIGINAL;
			else if (strcmp(m, "smooth") == 0) f->fog_style = KP_FOG_SMOOTH;
			if (f->fog_style != KP_VIDEO_AUTO) f->video_given |= KP_VIDEO_GIVEN_FOG;
		} else if (strcmp(s, "--water") == 0 && next) {
			f->water = strcmp(argv[++k], "off") != 0 ? KP_WATER_ANIMATED : KP_WATER_STILL;
			f->video_given |= KP_VIDEO_GIVEN_WATER;
		}
		else if (strcmp(s, "--world-only") == 0) f->world_only = 1;
		else if (strcmp(s, "--no-vsync") == 0) f->vsync = 0;
		else if (strcmp(s, "--gfx") == 0 && next) {
			const char *m = argv[++k];
			f->renderer = strcmp(m, "gl") == 0 ? KP_RENDERER_GL : strcmp(m, "gpu") == 0 ? KP_RENDERER_GPU : KP_VIDEO_AUTO;
			f->video_given |= KP_VIDEO_GIVEN_RENDERER;
		}
		else if (strcmp(s, "--gfx-debug") == 0) f->gfx_debug = 1;
		else if (strcmp(s, "--headless") == 0) f->headless = KP_WINDOW_HIDES;
		else if (strcmp(s, "--script") == 0 && next) snprintf(f->script, sizeof f->script, "%s", argv[++k]);
		else if (strcmp(s, "--script-out") == 0 && next) snprintf(f->script_out, sizeof f->script_out, "%s", argv[++k]);
		else if (strcmp(s, "--script-live") == 0 && next) snprintf(f->script_live, sizeof f->script_live, "%s", argv[++k]);
		else if (strcmp(s, "--autotest") == 0) {
			f->autotest = 1;
			if (next && next[0] != '-') f->autotest_count = atoi(argv[++k]);
		} else if (strcmp(s, "--screenshot") == 0 && next) snprintf(f->screenshot, sizeof f->screenshot, "%s", argv[++k]);
		else if (strcmp(s, "--cinematics") == 0 && next) snprintf(f->cinematics, sizeof f->cinematics, "%s", argv[++k]);
		else if (strcmp(s, "--subtitles") == 0 && next) snprintf(f->subtitles, sizeof f->subtitles, "%s", argv[++k]);
		else if (strcmp(s, "--cine-check") == 0 && next) snprintf(f->cine_check, sizeof f->cine_check, "%s", argv[++k]);
		else if (strcmp(s, "--cine-play") == 0 && next) snprintf(f->cine_play, sizeof f->cine_play, "%s", argv[++k]);
		else if (strcmp(s, "--after") == 0 && next) f->screenshot_after = atof(argv[++k]);
		else if (strcmp(s, "--camera") == 0 && next) f->camera = sscanf(argv[++k], "%d,%d", &f->camera_x, &f->camera_y) == 2;
		else if (strcmp(s, "--bench-frames") == 0 && next) f->bench_frames = atoi(argv[++k]);
		else if (strcmp(s, "--frame-cap") == 0 && next) f->frame_cap = atoi(argv[++k]);
		else if (strcmp(s, "--window") == 0 && next) window_given = sscanf(argv[++k], "%dx%d", &f->win_w, &f->win_h) == 2;
		else if (strcmp(s, "--fullscreen") == 0) f->fullscreen = 1;
		else if (strcmp(s, "--locale") == 0 && next) snprintf(f->locale, sizeof f->locale, "%s", argv[++k]);
		else if (strcmp(s, "--speech") == 0 && next) snprintf(f->speech, sizeof f->speech, "%s", argv[++k]);
		else if (strcmp(s, "--vector-font") == 0 && next) snprintf(f->vector_font, sizeof f->vector_font, "%s", argv[++k]);
		else if (strcmp(s, "--vector-size") == 0 && next) f->vector_size = atof(argv[++k]);
		else if (strcmp(s, "--font") == 0 && next) {
			const char *m = argv[++k];
			f->font_mode = strcmp(m, "original") == 0 ? KP_VTEXT_ORIGINAL : strcmp(m, "vector") == 0 ? KP_VTEXT_VECTOR
				: KP_VIDEO_AUTO;
			f->video_given |= KP_VIDEO_GIVEN_FONT;
		} else if (strcmp(s, "--graphics") == 0 && next) {
			const char *m = argv[++k];
			f->graphics = strcmp(m, "original") == 0 ? KP_GRAPHICS_ORIGINAL : strcmp(m, "hd2") == 0 ? KP_GRAPHICS_HD2
				: strcmp(m, "hd") == 0 ? KP_GRAPHICS_HD : KP_VIDEO_AUTO;
			f->video_given |= KP_VIDEO_GIVEN_GRAPHICS;
		} else if (strcmp(s, "--hd-budget") == 0 && next) {
			f->hd_budget = atoi(argv[++k]);
		} else if (strcmp(s, "--hd-decode") == 0) {
			f->hd_decode = 1;
		} else if (strcmp(s, "--lighting") == 0 && next) {
			const char *m = argv[++k];
			f->lighting = strcmp(m, "on") == 0 ? KP_LIGHTING_ON : strcmp(m, "off") == 0 ? KP_LIGHTING_OFF : KP_VIDEO_AUTO;
			f->video_given |= KP_VIDEO_GIVEN_LIGHTING;
		} else if (strcmp(s, "--scale-mode") == 0 && next) {
			const char *m = argv[++k];
			f->scale_mode = strcmp(m, "integer") == 0 ? KP_SCALE_INTEGER : strcmp(m, "sharp") == 0 ? KP_SCALE_SHARP
				: KP_SCALE_AUTO;
		} else if (strncmp(s, "--", 2) == 0) {
			/* said, not refused: a removed flag (a check that is a script now) or one without its value would
			 * otherwise start a plain game with nothing saying why */
			SDL_Log("koprulu: %s: no such flag, or no value after it: ignored", s);
		}
	}
	/* a size asked for is a window's, whatever the profile keeps; with --fullscreen the one to go back to */
	if (window_given && f->fullscreen == KP_VIDEO_AUTO) f->fullscreen = 0;
}

/* What the flags imply once a script's header is in them. */
static void final_flags(KpAppFlags *f)
{
	/* The checks compare pixels, not pacing; with vsync Cocoa's swap waits on the display link, which stops while the
	 * display sleeps, and an unattended run would block in SDL_GL_SwapWindow forever. A hidden window has no display to
	 * wait for either, and a script's waits count frames. */
	if (f->headless || kp_flow_dev_checks(f) || kp_flow_scripted(f)) f->vsync = 0;
	/* the checks compare the canvas's and the window's pixels with the original's indices: the bitmap text, the world's
	 * indexed art, its fog and still water (the profile's video options are not theirs: video_from_profile) */
	if (f->autotest || f->index_video) {
		if (!(f->video_given & KP_VIDEO_GIVEN_FONT)) f->font_mode = KP_VTEXT_ORIGINAL;
		if (!(f->video_given & KP_VIDEO_GIVEN_GRAPHICS)) f->graphics = KP_GRAPHICS_ORIGINAL;
		f->fog_style = KP_FOG_ORIGINAL;
		f->water = KP_WATER_STILL;
	}
}

/* The converted data's root: --data, else the working directory when it holds generated/, else the program's own
 * directory's data/ (a bundle). Android reads the APK's assets and the web its preloaded /data. Without --data's
 * original data, the root's own (a bundle's koprulu.mpq), else the converter's repack under it (generated/repack-single,
 * else generated/repack: a working tree's); Android's is its repack read in place from the APK (kp_app_res_open). */
static void data_root(KpAppFlags *f)
{
#if !defined(SDL_PLATFORM_ANDROID)
	char dir[sizeof f->data + 32];
#if defined(__EMSCRIPTEN__)
	if (!f->data[0]) snprintf(f->data, sizeof f->data, "/data");
#else
	const char *base;
	if (!f->data[0] && has_generated(".")) {
		snprintf(f->data, sizeof f->data, ".");
	} else if (!f->data[0] && (base = SDL_GetBasePath()) != NULL) {
		snprintf(f->data, sizeof f->data, "%sdata", base);
	}
#endif
	/* the root itself when it is a source, else its repack (kp_data_dir) */
	if (!f->res_dir_count && f->data[0] && kp_data_dir(f->data, dir, sizeof dir)) kp_app_add_res_dir(f, dir);
#else
	(void)f;
#endif
}

/* The drawable and its safe area: a phone's window lies under its status and navigation bars (Android's edge to edge),
 * whose pixels a game leaves black; the picture's rectangle for the screen drawn last. */
static void window_size(KpApp *a)
{
	int w, h, pw, ph;
	SDL_Rect safe;
	SDL_GetWindowSize(a->window, &w, &h);
	SDL_GetWindowSizeInPixels(a->window, &pw, &ph);
#ifdef KP_WINDOW_FULLSCREEN
	if (a->fullscreen != a->fullscreen_wanted && kp_app_wall() - a->fullscreen_since > KP_APP_FULLSCREEN_WAIT) {
		SDL_Log("window: %s asked for, the system did not change it", a->fullscreen_wanted ? "full screen" : "a window");
		a->fullscreen_wanted = a->fullscreen; /* no window manager, a locked screen */
	}
	/* as SDL keeps it for itself, with no public getter (window->floating); not while a change is under way, whose size
	 * may come before its state (X11) */
	if (a->fullscreen == a->fullscreen_wanted
		&& !(SDL_GetWindowFlags(a->window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED))) {
		SDL_GetWindowPosition(a->window, &a->windowed.x, &a->windowed.y);
		a->windowed.w = w;
		a->windowed.h = h;
	}
#endif
	a->flow.screen.full_w = pw > 0 ? pw : 1;
	a->flow.screen.full_h = ph > 0 ? ph : 1;
	a->density = w > 0 ? (float)pw / (float)w : 1.0f;
	a->flow.screen.safe_w = a->flow.screen.full_w;
	a->flow.screen.safe_h = a->flow.screen.full_h;
	a->flow.screen.safe_x = a->flow.screen.safe_y = 0;
	if (SDL_GetWindowSafeArea(a->window, &safe) && safe.w > 0 && safe.h > 0) {
		int32_t x0 = (int32_t)((float)safe.x * a->density + 0.5f), y0 = (int32_t)((float)safe.y * a->density + 0.5f);
		int32_t x1 = (int32_t)((float)(safe.x + safe.w) * a->density + 0.5f);
		int32_t y1 = (int32_t)((float)(safe.y + safe.h) * a->density + 0.5f);
		if (x0 < 0) x0 = 0;
		if (y0 < 0) y0 = 0;
		if (x1 > a->flow.screen.full_w) x1 = a->flow.screen.full_w;
		if (y1 > a->flow.screen.full_h) y1 = a->flow.screen.full_h;
		if (x1 > x0 && y1 > y0) {
			a->flow.screen.safe_w = x1 - x0;
			a->flow.screen.safe_h = y1 - y0;
			a->flow.screen.safe_x = x0;
			a->flow.screen.safe_y = a->flow.screen.full_h - y1;
		}
	}
	kp_flow_picture(&a->flow);
}

/* The system's preferred languages as "ru_RU,en_US" (ADR 0016: the glue's first language when the profile has none). */
static void system_locales(KpAppFlags *f)
{
	int count = 0, k;
	size_t n = 0;
	SDL_Locale **list = SDL_GetPreferredLocales(&count);
	f->system_locales[0] = 0;
	for (k = 0; list != NULL && k < count; k++) {
		int w = snprintf(f->system_locales + n, sizeof f->system_locales - n, "%s%s%s%s", n ? "," : "", list[k]->language,
			list[k]->country ? "_" : "", list[k]->country ? list[k]->country : "");
		if (w < 0 || (size_t)w >= sizeof f->system_locales - n) {
			f->system_locales[n] = 0; /* the ones that fit */
			break;
		}
		n += (size_t)w;
	}
	SDL_free(list);
	SDL_Log("languages: the system's %s", f->system_locales[0] ? f->system_locales : "(none)");
}

/* The data, the sound and the movies */
static int start_data(Main *m)
{
	KpApp *a = &m->app;
	system_locales(&a->flags);
	if (kp_app_find_install(a) < 0) { /* the player quit the question about the install (said there): no error to show */
		m->error[0] = 0;
		return -1;
	}
	if (kp_app_res_open(a, m->error, sizeof m->error) != 0 || kp_app_load_data(a, m->error, sizeof m->error) != 0) return -1;
	kp_audio_init(&a->audio);
	kp_app_cine_open(a);
	return 0;
}

/* The flow over the data (its languages' files there), the developer's tools, --cine-play's movies */
static int start_flow(Main *m)
{
	KpApp *a = &m->app;
	if (kp_app_flow_init(a, m->error, sizeof m->error) != 0) return -1;
	kp_flow_fullscreen(&a->flow, a->fullscreen, 0);
	if (kp_dev_init(a) != 0) return -1;
	if (a->flags.cine_play[0]) { /* the numbers of --cine-play, played before the first screen */
		int ids[KP_CINE_RUN_QUEUE], n = 0;
		const char *p = a->flags.cine_play;
		while (*p) {
			char *end;
			long v = strtol(p, &end, 10);
			if (end == p) break;
			if (n == KP_CINE_RUN_QUEUE) {
				SDL_Log("cinematics: --cine-play %s: only the first %d", a->flags.cine_play, KP_CINE_RUN_QUEUE);
				break;
			}
			ids[n++] = (int)v;
			p = *end == ',' ? end + 1 : end;
		}
		if (!kp_flow_cinematics(&a->flow, ids, n)) SDL_Log("cinematics: --cine-play %s: nothing to play", a->flags.cine_play);
	}
	return 0;
}

#if defined(SDL_PLATFORM_LINUX) && !defined(SDL_PLATFORM_ANDROID)
/* The window's icon from the staged data (tools/product.sh linux; the other platforms take their bundle's or
 * executable's): without the file the desktop's default stays. */
static void window_icon(KpApp *a)
{
	size_t size;
	uint8_t *png = kp_app_read(a, "generated/icon/icon-256.png", &size);
	SDL_Surface *icon = png ? SDL_LoadPNG_IO(SDL_IOFromConstMem(png, size), true) : NULL;
	if (icon) {
		if (!SDL_SetWindowIcon(a->window, icon)) SDL_Log("SDL_SetWindowIcon: %s", SDL_GetError());
		SDL_DestroySurface(icon);
	} else if (png) {
		SDL_Log("window icon: %s", SDL_GetError());
	}
	free(png);
}
#endif

#if !defined(SDL_PLATFORM_ANDROID) && !defined(SDL_PLATFORM_IOS) && !defined(__EMSCRIPTEN__)
/* The desktop GL core context of GLSL version glsl (KP_GFX_GLSL_*) asked of SDL: 4.1 forward compatible, as macOS
 * gives it. */
static void gl_core(KpGfxApi *api, int glsl)
{
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, glsl / 100);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, glsl / 10 % 10);
	if (glsl >= KP_GFX_GLSL_41) SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
	api->glsl_version = glsl;
}
#endif

/* A window's place, kept while it is made again for another API (the renderer switched, ADR 0028): its state (fullscreen,
 * maximized) and its position and size without them, which SDL goes back to when it leaves them. */
typedef struct {
	int x, y, w, h;
	SDL_WindowFlags state;
} WindowPlace;

#ifdef SDL_PLATFORM_MACOS
/* AppKit's word that the window's full screen animation begins (Will) or is over (Did), whoever asked for it: the game,
 * the green button, the menu. SDL tells only of its end. */
static void space_animated(CFNotificationCenterRef center, void *app, CFNotificationName name, const void *window,
	CFDictionaryRef info)
{
	(void)center;
	(void)window;
	(void)info;
	((KpApp *)app)->fullscreen_animated = CFStringHasPrefix(name, CFSTR("NSWindowWill")) ? kp_app_wall() : 0;
}

/* Hears them for the window (not: for none) through CoreFoundation, whose local center is AppKit's default one. */
static void watch_space(KpApp *a, int on)
{
	const CFStringRef names[4] = { CFSTR("NSWindowWillEnterFullScreenNotification"),
		CFSTR("NSWindowDidEnterFullScreenNotification"), CFSTR("NSWindowWillExitFullScreenNotification"),
		CFSTR("NSWindowDidExitFullScreenNotification") };
	CFNotificationCenterRef center = CFNotificationCenterGetLocalCenter();
	void *window = on ? SDL_GetPointerProperty(SDL_GetWindowProperties(a->window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL)
		: NULL;
	int k;
	CFNotificationCenterRemoveEveryObserver(center, a);
	a->fullscreen_animated = 0;
	for (k = 0; window && k < 4; k++) {
		CFNotificationCenterAddObserver(center, a, space_animated, names[k], window,
			CFNotificationSuspensionBehaviorDeliverImmediately);
	}
}
#endif

static void destroy_window(KpApp *a)
{
#ifdef SDL_PLATFORM_MACOS
	watch_space(a, 0);
#endif
	SDL_DestroyWindow(a->window);
	a->window = NULL;
}

/* The window (extra: SDL_WINDOW_OPENGL for GL), hidden for --headless; on the phones fullscreen. In the place of the
 * window before it (NULL: the start's, the flags' size, full screen where the flags or the profile want it). */
static int make_window(KpApp *a, SDL_WindowFlags extra, const WindowPlace *place)
{
	SDL_WindowFlags flags = extra | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#ifdef KP_WINDOW_FULLSCREEN
	/* made hidden in its windowed place, then shown full screen: a window made with SDL_WINDOW_FULLSCREEN is first a
	 * window of the display's size, which SDL on macOS (3.4.18) goes back to when it leaves the full screen */
	int full = place ? (place->state & SDL_WINDOW_FULLSCREEN) != 0 : a->fullscreen_start;
	if (full) flags |= SDL_WINDOW_HIDDEN;
#endif
#ifdef __EMSCRIPTEN__
	flags |= SDL_WINDOW_FILL_DOCUMENT; /* the page's whole window */
#endif
	/* still the same drawing and readback: the display does not fit a hidden window to its screen, so a run's size is
	 * the one asked for */
	if (a->flags.headless) flags |= SDL_WINDOW_HIDDEN;
	if (place) {
		SDL_PropertiesID p = SDL_CreateProperties();
		if (p) {
			SDL_SetStringProperty(p, SDL_PROP_WINDOW_CREATE_TITLE_STRING, KP_APP_TITLE);
			SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_X_NUMBER, place->x);
			SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_Y_NUMBER, place->y);
			SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, place->w);
			SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, place->h);
			SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER,
				(Sint64)(flags | (place->state & ~SDL_WINDOW_FULLSCREEN)));
			a->window = SDL_CreateWindowWithProperties(p);
			SDL_DestroyProperties(p);
		}
	} else {
		a->window = SDL_CreateWindow(KP_APP_TITLE, a->flags.win_w, a->flags.win_h, flags);
	}
	if (!a->window) {
		SDL_Log("SDL_CreateWindow: %s", SDL_GetError());
		return -1;
	}
#ifdef SDL_PLATFORM_MACOS
	watch_space(a, 1);
#endif
#if defined(SDL_PLATFORM_LINUX) && !defined(SDL_PLATFORM_ANDROID)
	window_icon(a);
#endif
#ifdef KP_WINDOW_FULLSCREEN
	if (full) { /* hidden, SDL keeps the full screen for the show */
		if (!SDL_SetWindowFullscreen(a->window, true)) SDL_Log("SDL_SetWindowFullscreen: %s", SDL_GetError());
		SDL_ShowWindow(a->window);
	}
#endif
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
	/* the phones' immersive mode: no status and navigation bars (a swipe from the edge shows them for a while), the
	 * picture up to the cutouts (the safe area keeps the panels off them) */
	if (!SDL_SetWindowFullscreen(a->window, true)) SDL_Log("SDL_SetWindowFullscreen: %s", SDL_GetError());
#endif
	return 0;
}

/* kp_gfx over the window's API: made at the start, the one kept attached again after a renderer's switch. */
static int gfx_over(KpApp *a, const KpGfxApi *api)
{
	char err[512];
	if (a->gfx ? kp_gfx_attach(a->gfx, api, err, sizeof err) == 0 : (a->gfx = kp_gfx_new(api, err, sizeof err)) != NULL) {
		return 0;
	}
	SDL_Log("%s", err);
	return -1;
}

/* The drawing started (again): its swap interval and the log's line of its API. */
static void gfx_started(KpApp *a)
{
	kp_gfx_vsync(a->gfx, a->flags.vsync);
	SDL_Log("%s%s, %s", a->gpu ? "" : "GL ", kp_gfx_version(a->gfx), SDL_GetPlatform());
}

/* The drawing on GL: the window (in place, else NULL) with its context, kp_gfx over it; 0, else -1 with nothing left
 * made. */
static int gl_start(KpApp *a, KpGfxApi *api, const WindowPlace *place)
{
	if (make_window(a, SDL_WINDOW_OPENGL, place) != 0) return -1;
	a->gl = SDL_GL_CreateContext(a->window);
#if !defined(SDL_PLATFORM_ANDROID) && !defined(SDL_PLATFORM_IOS) && !defined(__EMSCRIPTEN__) && !defined(SDL_PLATFORM_MACOS)
	if (!a->gl) { /* a driver without 3.3 core (Wine over macOS's GL): 4.1 core, forward compatible */
		SDL_Log("GL 3.3 core: %s; trying 4.1 core", SDL_GetError());
		gl_core(api, KP_GFX_GLSL_41);
		a->gl = SDL_GL_CreateContext(a->window);
	}
#endif
	if (a->gl) {
		api->backend = KP_GFX_BACKEND_GL;
		api->gpu_device = NULL;
		api->window = a->window;
		if (gfx_over(a, api) == 0) return 0;
		SDL_GL_DestroyContext(a->gl);
		a->gl = NULL;
	} else {
		SDL_Log("SDL_GL_CreateContext: %s", SDL_GetError());
	}
	destroy_window(a);
	return -1;
}

#ifdef KP_WINDOW_FULLSCREEN
void kp_app_ask_fullscreen(KpApp *a, int on)
{
	if (a->flags.headless) return;
	a->fullscreen_wanted = on != 0;
	a->fullscreen_since = kp_app_wall();
	a->fullscreen_asked = 1;
}

/* The full screen asked for: the desktop's own size in a window without borders (no display mode set). The window's event
 * says when it is there: at once, or after the system's animation (macOS's Space). */
static void take_fullscreen(KpApp *a)
{
	a->fullscreen_asked = a->fullscreen_start = 0;
	if (!SDL_SetWindowFullscreen(a->window, a->fullscreen_wanted)) {
		SDL_Log("SDL_SetWindowFullscreen: %s", SDL_GetError());
		a->fullscreen_wanted = a->fullscreen;
	}
}

/* The window went full screen or left it (its event), asked by the game or by the system's own button. Full screen keeps
 * the mouse (SDL lets it go with the focus): on a second display's side the edge would not scroll. On macOS it takes the
 * focus back too: as the window's Space comes up the system may put another application in front (seen: Finder), and the
 * Dock then leaves that Space for the other's window. */
static void fullscreen_changed(Main *m, int on)
{
	KpApp *a = &m->app;
	int start = a->fullscreen_start && on;
	a->fullscreen_start = 0;
	a->fullscreen = a->fullscreen_wanted = on;
	/* the checks and scripts give their own input: the desk's mouse stays free */
	SDL_SetWindowMouseGrab(a->window, on && !a->flags.autotest && !a->script);
	SDL_Log("window: %s", on ? "full screen" : "a window");
#ifdef SDL_PLATFORM_MACOS
	if (on && !a->flags.autotest && !a->script && !(SDL_GetWindowFlags(a->window) & SDL_WINDOW_INPUT_FOCUS)) {
		SDL_Log("window: full screen without the focus, raised");
		SDL_RaiseWindow(a->window);
	}
#endif
	if (m->ready) kp_flow_fullscreen(&a->flow, on, !start);
}
#endif

#ifdef KP_GFX_GPU
/* The renderer --gfx auto takes on this platform where the oracles and the benchmarks showed SDL_GPU's parity on real
 * hardware (ADR 0028 decision 7, stage S9.6): Metal on macOS; GL on the other desktops until measured there. */
#ifdef SDL_PLATFORM_MACOS
#define KP_GFX_GPU_DEFAULT 1
#define KP_GFX_GPU_HARDWARE_ONLY "" /* Metal has no software device */
#define KP_GFX_GPU_HARDWARE_SWITCH ""
#else
#define KP_GFX_GPU_DEFAULT 0
#define KP_GFX_GPU_HARDWARE_ONLY " (a hardware Vulkan device wanted: software Vulkan only under --gfx gpu)"
#define KP_GFX_GPU_HARDWARE_SWITCH " (a hardware Vulkan device wanted: the video options never take a software one)"
#endif

/* The drawing on SDL_GPU (ADR 0028): its device (Metal on macOS, Vulkan elsewhere: named, as SDL would try D3D12
 * before Vulkan; a software Vulkan device only where software is, a given --gfx gpu: kp_flow_software_gpu), the window
 * (in place, else NULL) without GL claimed by it, kp_gfx over it. 0, else -1 with nothing left made: GL draws. */
static int gpu_start(KpApp *a, KpGfxApi *api, const WindowPlace *place, int software)
{
	SDL_PropertiesID p = SDL_CreateProperties();
	if (!p) return -1;
#ifdef SDL_PLATFORM_MACOS
	SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN, true);
	SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_METALLIB_BOOLEAN, true); /* built offline, else the MSL */
#else
	SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
	SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_REQUIRE_HARDWARE_ACCELERATION_BOOLEAN, !software);
#endif
	SDL_SetStringProperty(p, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, KP_GFX_GPU_DRIVER);
	SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, a->flags.gfx_debug != 0);
	a->gpu = SDL_CreateGPUDeviceWithProperties(p);
	SDL_DestroyProperties(p);
	if (!a->gpu) {
		/* a switch the start's --gfx gpu would have allowed software for: the dialog's choice is why */
		SDL_Log("SDL_GPU: no device: %s%s", SDL_GetError(), software ? "" : a->gpu_software ? KP_GFX_GPU_HARDWARE_SWITCH :
			KP_GFX_GPU_HARDWARE_ONLY);
		return -1;
	}
	if (make_window(a, 0, place) == 0 && SDL_ClaimWindowForGPUDevice(a->gpu, a->window)) {
		api->backend = KP_GFX_BACKEND_GPU;
		api->gpu_device = a->gpu;
		api->window = a->window;
		if (gfx_over(a, api) == 0) return 0;
		SDL_ReleaseWindowFromGPUDevice(a->gpu, a->window);
	} else if (a->window) {
		SDL_Log("SDL_ClaimWindowForGPUDevice: %s", SDL_GetError());
	}
	/* a window SDL_GPU had takes no GL context: GL gets a new one */
	if (a->window) destroy_window(a);
	SDL_DestroyGPUDevice(a->gpu);
	a->gpu = NULL;
	api->backend = KP_GFX_BACKEND_GL;
	api->gpu_device = api->window = NULL;
	return -1;
}

/* Whether a renderer setting (KP_RENDERER_*, KP_VIDEO_AUTO) draws with SDL_GPU. */
static int wants_gpu(int renderer) { return renderer == KP_RENDERER_GPU || (renderer == KP_VIDEO_AUTO && KP_GFX_GPU_DEFAULT); }

/* The drawing's API let go, kp_gfx kept (detached first): GL's context, or SDL_GPU's claim and device, then the window,
 * its place kept for the next. */
static void gfx_stop(KpApp *a, WindowPlace *place)
{
	window_size(a); /* its place of now, unless it is full screen or maximized */
	if (a->windowed.w > 0) {
		place->x = a->windowed.x;
		place->y = a->windowed.y;
		place->w = a->windowed.w;
		place->h = a->windowed.h;
	} else { /* full screen or maximized since its start: the start's size, on the display it is on */
		place->x = place->y = (int)SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetDisplayForWindow(a->window));
		place->w = a->flags.win_w;
		place->h = a->flags.win_h;
	}
	place->state = SDL_GetWindowFlags(a->window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED);
	if (a->fullscreen_asked) { /* the same OK's: the new window made so, not changed after */
		place->state &= ~SDL_WINDOW_FULLSCREEN;
		if (a->fullscreen_wanted) place->state |= SDL_WINDOW_FULLSCREEN;
	}
	a->fullscreen_wanted = (place->state & SDL_WINDOW_FULLSCREEN) != 0;
	a->fullscreen_start = a->fullscreen_wanted && !a->fullscreen_asked; /* as it was: no change of the player's */
	a->fullscreen_since = kp_app_wall();
	a->fullscreen_asked = 0;
	kp_gfx_detach(a->gfx);
	if (a->gl) SDL_GL_DestroyContext(a->gl);
	a->gl = NULL;
	if (a->gpu) {
		SDL_ReleaseWindowFromGPUDevice(a->gpu, a->window);
		SDL_DestroyGPUDevice(a->gpu);
		a->gpu = NULL;
	}
	destroy_window(a);
}

/* The renderer the video options' OK kept, taken between two frames (ADR 0028). Where it names the other API, kp_gfx's
 * backend goes, the window is made again for that API in the same place (SDL turns no Metal or Vulkan window back into
 * a GL one), and the art goes up again as after a lost context, the world's loaded again (the new API may take other HD
 * blocks). The setting the drawing started for, asked again, does nothing (a device that failed is not tried at each
 * OK); a device that does not start leaves the API before drawing, as at the start, and the dialog's choice never takes
 * a software Vulkan device (kp_flow_software_gpu). -1: neither API draws any more (m->error).
 * TODO: the switch to and from Vulkan run on real hardware (Windows, Linux): only Metal and GL have been switched. */
static int switch_renderer(Main *m)
{
	KpApp *a = &m->app;
	WindowPlace place;
	int gpu = wants_gpu(a->renderer_wanted), ok;
	double t0 = kp_app_wall();
	a->renderer_asked = 0;
	if (a->renderer_wanted == a->renderer_started) return 0;
	a->renderer_started = a->renderer_wanted;
	if (gpu == (a->gpu != NULL)) return 0; /* Auto and the platform's API, or a GPU that failed and GL chosen */
	gfx_stop(a, &place);
	SDL_Log("gfx: the renderer switched to %s (the window %dx%d%s%s)", gpu ? KP_GFX_GPU_NAME : "OpenGL", place.w, place.h,
		(place.state & SDL_WINDOW_FULLSCREEN) ? ", fullscreen" : "",
		(place.state & SDL_WINDOW_MAXIMIZED) ? ", maximized" : "");
	ok = gpu ? gpu_start(a, &m->api, &place, 0) == 0 : gl_start(a, &m->api, &place) == 0;
	if (!ok) {
		SDL_Log("%s: not started, %s draws again", gpu ? "SDL_GPU" : "GL", gpu ? "GL" : "SDL_GPU");
		ok = gpu ? gl_start(a, &m->api, &place) == 0 : gpu_start(a, &m->api, &place, a->gpu_software) == 0;
	}
	if (!ok) {
		snprintf(m->error, sizeof m->error, "Neither OpenGL nor %s draws after the renderer's switch.", KP_GFX_GPU_NAME);
		return -1;
	}
	gfx_started(a);
#ifdef KP_WINDOW_FULLSCREEN
	/* full screen left with the same OK: the new window never was, so no event of its says so; else its own event says
	 * when it is there again */
	if (a->fullscreen && !a->fullscreen_wanted) fullscreen_changed(m, 0);
	a->fullscreen = 0;
#endif
	/* the new window's picture and the new API's options first: the world's art is chosen by them (art_wanted) */
	window_size(a);
	a->flow.video.available = a->flow.host.video_available(a, a->flow.view.ui);
	if (a->world.active) {
		kp_world_reload_art(a, 1); /* the HD interface's art and a movie's too */
	} else {
		kp_hd_ui_lost(a);
		kp_app_cine_lost(a);
	}
	SDL_GetWindowPosition(a->window, &place.x, &place.y);
	SDL_GetWindowSize(a->window, &place.w, &place.h);
	SDL_Log("gfx: the renderer switched in %.0f ms (the window %dx%d at %d,%d)", (kp_app_wall() - t0) * 1000, place.w,
		place.h, place.x, place.y);
	return 0;
}
#endif

SDL_AppResult SDL_AppInit(void **appstate, int argc, char **argv)
{
	Main *m = (Main *)calloc(1, sizeof *m);
	KpApp *a;
	KpGfxApi *api;
	char err[512];
#ifdef KP_WINDOW_FULLSCREEN
	KpVideoSettings kept;
#endif
#ifdef KP_GFX_GPU
	int renderer;
#endif
	if (!m) return SDL_APP_FAILURE;
	*appstate = m;
	a = &m->app;
	api = &m->api;
	kp_smk_set_video(&kp_webm_smk_video); /* the KPW1 movies (Remastered's WebM in an SMK's place) */
	usage_flags(&a->flags, argc, argv);
	data_root(&a->flags);
	/* a script's header sets flags (its mission, the originals' options and video), so it is read before they are
	 * final; a bad script or flag stops the run before any window (a phone's script is in the data: kp_app_read) */
	if ((kp_flow_scripted(&a->flags) || a->flags.script_out[0]) && kp_app_script_load(a, err, sizeof err) != 0) {
		kp_dev_line("script: %s", err);
		m->code = KP_SCRIPT_EXIT_REFUSED;
		return SDL_APP_FAILURE;
	}
	final_flags(&a->flags);
	SDL_SetAppMetadata(KP_APP_TITLE, KP_APP_VERSION, KP_APP_ID);
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
	/* "auto" shows no soft keyboard once the system lists any keyboard device (a phone's virtual or paired one) */
	SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "1");
	SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1"); /* the back gesture is Escape's (kp_app_input.c) */
#endif
	/* the fingers go to the touch layer (ADR 0014), not as a synthetic mouse */
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
	/* the mixer plays to no device at the device's pace; the environment's SDL_AUDIO_DRIVER wins (disk: a run's sound) */
	if (a->flags.headless) SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS)) {
		SDL_Log("SDL_Init: %s", SDL_GetError());
		return SDL_APP_FAILURE;
	}
#ifndef __EMSCRIPTEN__
	if (a->script) { /* a script's profile is its own (made by kp_app_script_begin): SDL_GetPrefPath would make the
	                  * player's directory */
		kp_app_script_pref(a, a->pref, sizeof a->pref);
	} else {
		char *pref = SDL_GetPrefPath(KP_APP_NAME, KP_APP_NAME);
		snprintf(a->pref, sizeof a->pref, "%s", pref ? pref : "./");
		SDL_free(pref);
		/* the checks' (--headless) lines stay on stderr: nobody reads a file of them */
		if (!a->flags.headless) kp_app_log_open(a->pref);
	}
#endif
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS) || defined(__EMSCRIPTEN__)
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
	api->gles = 1;
#elif defined(SDL_PLATFORM_MACOS)
	gl_core(api, KP_GFX_GLSL_41);
#else
	gl_core(api, KP_GFX_GLSL_33);
#endif
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
	SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
#ifdef KP_WINDOW_FULLSCREEN
	kp_app_profile_video(a, &kept);
	a->fullscreen_start = a->fullscreen_wanted = kp_flow_starts_fullscreen(&a->flags, kept.fullscreen);
	a->fullscreen_since = kp_app_wall();
#endif
#ifdef KP_GFX_GPU
	/* the profile's renderer (a script's its own) under --gfx; the checks keep the flag's, as their other options */
	renderer = a->flags.renderer;
	if (!(a->flags.video_given & KP_VIDEO_GIVEN_RENDERER) && !kp_flow_dev_checks(&a->flags)) {
		renderer = kept.renderer;
	}
	a->renderer_started = renderer;
	a->gpu_software = kp_flow_software_gpu(&a->flags);
	if (wants_gpu(renderer) && gpu_start(a, api, NULL, a->gpu_software) != 0) SDL_Log("SDL_GPU: not started, GL draws");
#else
	if (a->flags.renderer == KP_RENDERER_GPU) SDL_Log("SDL_GPU: not in this build (ADR 0028), GL draws");
#endif
	if (!a->gfx && gl_start(a, api, NULL) != 0) return SDL_APP_FAILURE;
	gfx_started(a);
	if (a->flags.headless) { /* tools/ci.sh checks this line */
		SDL_Log("headless: window %s, sound driver %s", (SDL_GetWindowFlags(a->window) & SDL_WINDOW_HIDDEN) ? "hidden" : "shown",
			SDL_GetCurrentAudioDriver());
	}
#ifdef __EMSCRIPTEN__
	/* the preferences live in IndexedDB: mounted, then read back before the profile loads */
	EM_ASM(
		FS.mkdir('/prefs');
		FS.mount(IDBFS, {}, '/prefs');
		Module.kp_synced = 0;
		FS.syncfs(true, function(err) { Module.kp_synced = 1; if (err) console.error('syncfs: ' + err); });
		/* a lost WebGL context (the tab in the background, the GPU process restarted): restorable once its default
		   is prevented; kp_context 1 lost, 2 restored */
		Module.kp_context = 0;
		Module.canvas.addEventListener('webglcontextlost', function(e) { e.preventDefault(); Module.kp_context = 1; }, false);
		Module.canvas.addEventListener('webglcontextrestored', function() { Module.kp_context = 2; }, false);
	);
	snprintf(a->pref, sizeof a->pref, "/prefs/");
#endif
	if (kp_app_script_begin(a, err, sizeof err) != 0) {
		kp_dev_line("script: %s", err);
		m->code = KP_SCRIPT_EXIT_REFUSED;
		return SDL_APP_FAILURE;
	}
	a->started = kp_app_wall();
	window_size(a);
	kp_input_init(a);
	return SDL_APP_CONTINUE;
}

/* kp_gfx's resources made again in a restored context and the world's CPU copies uploaded (the canvas, cursor, fog and
 * palette go up on their own). A reset that fails leaves kp_gfx without a backend: nothing is drawn any more. */
static int restore_context(KpApp *a)
{
	char err[256];
	if (kp_gfx_reset(a->gfx, err, sizeof err) != 0) {
		SDL_Log("%s (nothing is drawn any more)", err);
		return -1;
	}
	kp_world_upload(a);
	/* a new context may take other blocks */
	a->flow.video.available = a->flow.host.video_available(a, a->flow.view.ui);
	kp_hd_ui_lost(a);
	kp_app_cine_lost(a);
	SDL_Log("gfx: the context was restored");
	return 0;
}

#ifdef __EMSCRIPTEN__
/* While WebGL's context is lost nothing is drawn (the game goes on); once the browser restores it, the resources are
 * made again (kp_context 3: the restore failed, nothing more is drawn). */
static int context_lost(KpApp *a)
{
	int state = EM_ASM_INT(return Module.kp_context | 0;);
	if (state == 1 || state == 3) return 1;
	if (state == 2) {
		if (restore_context(a) != 0) {
			EM_ASM(Module.kp_context = 3;);
			return 1;
		}
		EM_ASM(Module.kp_context = 0;);
	}
	return 0;
}
#else
/* Back from the background (the phones), the context is checked: one that lost kp_gfx's objects is made current
 * again, or made anew when it is gone, and the resources come back as on the web. While no context can be made,
 * nothing is drawn and the next frame tries again. */
static int context_lost(KpApp *a)
{
	if (!a->recheck_context) return 0;
	if (a->gpu || (a->gl && !kp_gfx_lost(a->gfx))) { /* SDL_GPU has no context to lose (ADR 0028) */
		a->recheck_context = 0;
		return 0;
	}
	if (!a->gl || !SDL_GL_MakeCurrent(a->window, a->gl)) {
		int first = a->gl != NULL;
		if (first) {
			SDL_Log("gfx: the context is gone after the background");
			SDL_GL_DestroyContext(a->gl);
		}
		if (!(a->gl = SDL_GL_CreateContext(a->window))) {
			if (first) SDL_Log("SDL_GL_CreateContext: %s (tried again each frame)", SDL_GetError());
			return 1;
		}
	} else {
		SDL_Log("gfx: the context lost its objects in the background");
	}
	a->recheck_context = 0;
	if (restore_context(a) == 0) kp_gfx_vsync(a->gfx, a->flags.vsync); /* a new context's swap interval */
	return 0;
}
#endif

/* The textures kp_gfx could not make in the frames before, logged (each pass without its texture shows nothing). */
static void gfx_failures(KpApp *a)
{
	char msg[256];
	int n = a->gfx ? kp_gfx_take_failures(a->gfx, msg, sizeof msg) : 0;
	if (n > 1) SDL_Log("%s (and %d more)", msg, n - 1);
	else if (n == 1) SDL_Log("%s", msg);
}

/* The frame limit (kp_flow_frame_cap) on the loops the display drives (the web's requestAnimationFrame, iOS's display
 * link): their extra iterations return at once, 1 here, and a frame's work ends before the display's next beat. */
static int frame_skipped(Main *m)
{
#ifdef KP_DISPLAY_LOOP
	int cap = kp_flow_frame_cap(&m->app.flow);
	double now = kp_app_wall(), period;
	if (cap <= 0) return 0;
	if (now + KP_FRAME_SLACK_S < m->next_frame) return 1;
	period = 1.0 / cap;
	m->next_frame = m->next_frame + period > now ? m->next_frame + period : now + period;
#else
	(void)m;
#endif
	return 0;
}

/* The frame shown. SDL's own loop (Android, the desktops) runs as the swap lets it: under a limit it sleeps here, so a
 * tick's longer frame and the next short one are shown a period apart (sleeping before the frame's work would show them
 * unevenly). A frame late starts the grid again. */
static void present(Main *m)
{
#ifndef KP_DISPLAY_LOOP
	int cap = kp_flow_frame_cap(&m->app.flow);
	if (cap > 0) {
		double now = kp_app_wall(), period = 1.0 / cap;
		if (now < m->next_frame) SDL_DelayNS((Uint64)((m->next_frame - now) * 1e9));
		m->next_frame = m->next_frame + period > now ? m->next_frame + period : now + period;
	}
#endif
#ifdef SDL_PLATFORM_MACOS
	/* the window animated to its Space or back is off the screen: Metal's vsync would hold the frame, and with it the
	 * program, for a second in which the system finds it does not respond (a change AppKit gave up has no Did) */
	if (m->app.gpu && m->app.fullscreen_animated > 0) {
		if (kp_app_wall() - m->app.fullscreen_animated < KP_APP_FULLSCREEN_WAIT) {
			kp_gfx_skip(m->app.gfx);
			return;
		}
		m->app.fullscreen_animated = 0;
	}
#endif
	if (!kp_gfx_present(m->app.gfx)) m->app.presents_missed++;
}

/* The start's failure: said (a script's refusal, a message box where someone can close it); the program ends */
static SDL_AppResult start_failed(Main *m)
{
	KpApp *a = &m->app;
	m->failed = 1;
	if (!m->error[0]) { /* the player's own answer (start_data): not a failure */
		SDL_Log("koprulu: no StarCraft install chosen");
		return SDL_APP_SUCCESS;
	}
	SDL_Log("%s", m->error);
	if (a->script) { /* its mission is checked here, against the loaded list */
		kp_dev_line("script: %s", m->error);
		m->code = KP_SCRIPT_EXIT_REFUSED;
	}
	/* nobody is there to close it: the run would wait forever */
	if (!a->flags.headless) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, KP_APP_TITLE, m->error, a->window);
	return SDL_APP_FAILURE;
}

SDL_AppResult SDL_AppIterate(void *appstate)
{
	Main *m = (Main *)appstate;
	KpApp *a = &m->app;
	if (m->starting) return SDL_APP_CONTINUE; /* the question about the install (kp_app_find_install) is open: no frame yet */
	if (!m->ready && !m->failed) {
#ifdef __EMSCRIPTEN__
		if (!EM_ASM_INT(return Module.kp_synced;)) return SDL_APP_CONTINUE;
#endif
		if (!m->loaded) {
			int failed;
			m->loaded = 1;
			m->starting = 1;
			failed = start_data(m);
			m->starting = 0;
			if (failed != 0) return start_failed(m);
		}
		if (!kp_app_flow_languages(a)) { /* the web fetches the start's language: asked again on the next frame */
			kp_app_groups_frame(a);
			return SDL_APP_CONTINUE;
		}
		m->ready = 1;
		if (start_flow(m) != 0) return start_failed(m);
	}
#ifdef KP_GFX_GPU
	/* the renderer the video options' OK kept: before the frame's flow and drawing (a frame's resources are one API's) */
	if (a->renderer_asked && switch_renderer(m) != 0) {
		SDL_Log("%s", m->error);
		kp_app_script_stop(a, m->error);
		if (!a->flags.headless) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, KP_APP_TITLE, m->error, NULL);
		return SDL_APP_FAILURE;
	}
#endif
#ifdef KP_WINDOW_FULLSCREEN
	if (a->fullscreen_asked) take_fullscreen(a); /* a renderer's switch made its new window so already */
#endif
	if (frame_skipped(m)) return SDL_APP_CONTINUE;
	kp_app_clock_frame(a);
	kp_app_groups_frame(a);
	window_size(a);
	kp_input_frame(a);
	gfx_failures(a);
	if (kp_app_cine_active(a)) { /* a movie: the flow and the world wait */
		if (context_lost(a)) { /* the movie goes on unseen (its sound and its decoder) until a context draws it */
			kp_app_cine_frame(a, 0);
			return a->quit ? SDL_APP_SUCCESS : SDL_APP_CONTINUE;
		}
		kp_app_cine_frame(a, 1);
		kp_dev_frame(a);
		present(m);
		return a->quit ? SDL_APP_SUCCESS : SDL_APP_CONTINUE;
	}
	if (context_lost(a)) {
		kp_app_flow_frame(a);
		return a->quit ? SDL_APP_SUCCESS : SDL_APP_CONTINUE;
	}
	{
		double t0 = kp_app_wall(), t1, t2;
		kp_app_flow_frame(a);
		if (a->quit) return SDL_APP_SUCCESS; /* the program ends: the scene the flow left is not shown */
		t1 = kp_app_wall();
		if (kp_app_cine_active(a)) kp_app_cine_frame(a, 1); /* a movie the flow began: its frame, not the scene it left */
		else kp_world_draw(a);
		t2 = kp_app_wall();
		kp_dev_timing(a, (t1 - t0) * 1000, (t2 - t1) * 1000);
	}
	kp_dev_frame(a);
	kp_input_text_sync(a, 0);
	present(m);
	return a->quit ? SDL_APP_SUCCESS : SDL_APP_CONTINUE;
}

static void window_event(KpApp *a, int event)
{
	/* a network game's clock runs on: the other seats' turns do not wait for this window (the original pauses only a
	 * single player's game) */
	if (a->flow.game.session && !a->flow.net.game) {
		kp_clock_on_window(&a->flow.game.session->clock, event, KP_AUTOPAUSE);
	}
	if (event == KP_WINDOW_FOCUS_LOST || event == KP_WINDOW_FOCUS_GAINED) kp_input_focus(a, event == KP_WINDOW_FOCUS_GAINED);
	/* without a pause menu of its own the product ends the autopause when the focus returns */
	if (KP_AUTOPAUSE && event == KP_WINDOW_FOCUS_GAINED && a->flow.game.session && a->flow.view.hud_on) kp_session_resume(a->flow.game.session);
}

SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *e)
{
	Main *m = (Main *)appstate;
	KpApp *a = &m->app;
	switch (e->type) {
	case SDL_EVENT_QUIT:
		kp_app_script_stop(a, "the window was closed");
		return SDL_APP_SUCCESS;
	/* a script's input is its own: a focus lost would cancel its fingers and its mouse's capture */
	case SDL_EVENT_WINDOW_FOCUS_LOST:
		if (!a->script) window_event(a, KP_WINDOW_FOCUS_LOST);
		break;
	case SDL_EVENT_WINDOW_FOCUS_GAINED:
		if (!a->script) window_event(a, KP_WINDOW_FOCUS_GAINED);
		break;
	/* TODO: a phone's autopause in the background ends a script's waits by their time (the phones' runs:
	 * docs/phase-script.md, Open) */
	case SDL_EVENT_WINDOW_MINIMIZED:
	case SDL_EVENT_DID_ENTER_BACKGROUND:
		window_event(a, KP_WINDOW_ICONIFIED);
		break;
	case SDL_EVENT_WINDOW_RESTORED:
		window_event(a, KP_WINDOW_DEICONIFIED);
		break;
#ifdef KP_WINDOW_FULLSCREEN
	case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
	case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: /* not the window's before a renderer's switch */
		if (a->window && e->window.windowID == SDL_GetWindowID(a->window)) {
			fullscreen_changed(m, e->type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN);
		}
		break;
#endif
	case SDL_EVENT_DID_ENTER_FOREGROUND:
		a->recheck_context = 1;
		window_event(a, KP_WINDOW_DEICONIFIED);
		break;
	default:
		/* the checks and scripts give their own input: the desk's mouse over the window would scroll their views */
		if (m->ready && !m->failed && !a->flags.autotest && !a->script) {
			kp_input_event(a, e);
			if (e->type == SDL_EVENT_KEY_DOWN) kp_input_key_text(a, &e->key); /* its character without text input */
		}
		break;
	}
	return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void *appstate, SDL_AppResult result)
{
	Main *m = (Main *)appstate;
	int code;
	(void)result;
	if (!m) return;
	code = kp_app_script_end(&m->app, m->code != 0);
	if (m->code) code = m->code;
	kp_app_cine_free(&m->app);
	kp_dev_free(&m->app);
	kp_app_flow_free(&m->app);
	kp_hd_ui_free(&m->app);
	kp_app_data_free(&m->app);
	free(m->app.web_sizes);
	kp_app_groups_free(&m->app);
	kp_audio_free(&m->app.audio);
	kp_app_res_close(&m->app); /* after the audio: the music's stream reads through it */
	kp_gfx_free(m->app.gfx);
	if (m->app.gl) SDL_GL_DestroyContext(m->app.gl);
	if (m->app.gpu) { /* kp_gfx's objects first, then the claim, the device, the window */
		SDL_ReleaseWindowFromGPUDevice(m->app.gpu, m->app.window);
		SDL_DestroyGPUDevice(m->app.gpu);
	}
	if (m->app.window) destroy_window(&m->app);
	kp_app_log_close();
	free(m);
#ifdef KP_EXIT_CODES
	/* SDL's own end gives 0 or 1: a script's code needs the exit here, once SDL is shut down */
	if (code != KP_SCRIPT_EXIT_PASSED) {
		SDL_Quit();
		exit(code);
	}
#else
	(void)code;
#endif
}
