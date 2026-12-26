/* The interface's host (src/kp_app/kp_hud.h: the console of a game, its input and the glue's screens) and the
 * presentation's canvas and layout (src/kp_present: kp_canvas_*, kp_layout_*) over the generated data, on kp_ui's
 * functions and fields and the oracle's games (kp_t_game). The rules of held keys and modifier sides are the SDL
 * host's own (src/kp_app/sdl/kp_app_input.c): their test here is what the window's keys do in kp_ui (kp_hud_key). */
#include "kp_test_app.h"
#include "kp_test_ui.h"
#include "kp_text.h"
#include "kp_hud.h"
#include "kp_touch.h"
#include "kp_ids.h"
#include "kp_preview.h"

#include <math.h>

#define TERRAN01 "missions/terran/terran01"
#define ADDON "scenarios/terran_addon"
#define BUILD_TERRAN "scenarios/build_terran"
#define OUTCOME "scenarios/trigger_outcome"
#define TERRAN03 "missions/terran/terran03"
#define PROTOSS01 "missions/expprotoss/protoss01"

/* The window procedure's event types (kp_ui.h) the cases use. */
#define KEY_DOWN 0
#define KEY_UP 2
#define MOUSE_MOVE KP_UI_MOUSE_MOVE
#define LEFT_DOWN KP_UI_LEFT_DOWN
#define LEFT_UP KP_UI_LEFT_UP
#define LEFT_DOUBLE KP_UI_LEFT_DOUBLE
#define RIGHT_DOWN KP_UI_RIGHT_DOWN
#define RIGHT_UP KP_UI_RIGHT_UP
#define IDLE KP_UI_IDLE
#define CHAR 15
#define COMMAND 16

#define SHOWN 8 /* a control's shown flag */
#define MARINE 0
#define SCV 7
#define COMMAND_CENTER 106
#define COMSAT 107
#define SUPPLY_DEPOT 109
#define GEYSER 188
#define FLAG 215
#define PLACEMENT_GHOST 581
#define OVERLAY_A KP_UI_CANVAS_OVERLAY_A

static const char *const UI_FILES[] = { KP_T_DATA, NULL };
static const char *const CONSOLE_FILES[] = { KP_T_DATA, NULL };
static const char *const MENU_FILES[] = { KP_T_DATA, TERRAN01, NULL };
static const char *const GLUE_FILES[] = { KP_T_DATA, NULL };

static int32_t half(int32_t v) { return v >= 0 ? v / 2 : -((1 - v) / 2); } /* math.floor(v / 2) */
static int64_t max64(int64_t a, int64_t b) { return a > b ? a : b; }
static int64_t min64(int64_t a, int64_t b) { return a < b ? a : b; }

/* Whether the original data and the mission exist (the SKIP line for the first missing one); with_hud skips a test
 * without the consoles' art (kp_t_console_art: the Remastered install KP_TEST_SCR names). */
static int ready(KpT *T, const char *label, const char *mission)
{
	const char *files[3];
	files[0] = KP_T_DATA;
	files[1] = mission;
	files[2] = NULL;
	return kp_t_ready(T, label, files);
}

/* --- the interface and the console of a game over it (with_hud) --- */

static void free_interface(void *p) { kp_ui_free((KpUi *)p); }

/* An interface over the original data, released when the test ends. */
static KpUi *interface(KpT *T)
{
	char err[256];
	KpUi *ui = kp_interface_new_data(&kp_t_data(T)->ui, NULL, err, sizeof err);
	if (!ui) kp_t_fail(T, "%s", err);
	kp_t_defer(T, free_interface, ui);
	return ui;
}

typedef struct {
	KpOracleGame *og;
	KpGame *g;
	KpUi *ui;
	KpHud hud;
	KpTileset tileset;
	KpHudMap map;
} Hud;

static void free_hud(void *p)
{
	kp_hud_free(&((Hud *)p)->hud);
	kp_tileset_free(&((Hud *)p)->tileset);
	free(p);
}

/* The console of game og on a logical screen w x h (the game's first view on it), its interface
 * made at 1000 ms, over the mission's tileset; a network game's interface over net's hooks (NULL: none). */
static Hud *hud_of(KpT *T, KpOracleGame *og, int32_t w, int32_t h, KpTNetHost *net)
{
	size_t size;
	const uint8_t *console_art = kp_t_console_art(T, &size); /* skips the test before anything is made */
	Hud *H = (Hud *)calloc(1, sizeof *H);
	const KpMission *m = &og->data.mission;
	const KpData *d = kp_t_data(T);
	KpError err;
	kp_t_ok(T, H != NULL, "out of memory");
	H->og = og;
	H->g = og->g;
	H->ui = interface(T);
	kp_t_eq(T, kp_ui_set_console_art(H->ui, console_art, size), 0, "console.kpd");
	if (kp_tileset_from_files(&H->tileset, &d->files, (int)(m->tileset & 7), &err) != 0) {
		free(H);
		kp_t_fail(T, "%s", err.msg);
	}
	H->map.tileset = &H->tileset;
	H->map.palettes = &d->palettes;
	H->map.tileset_index = (int)(m->tileset % 8);
	H->map.colors = m->has_colors ? m->colors : NULL;
	if (net != NULL) kp_t_net_host(H->ui, net);
	if (kp_hud_init(&H->hud, H->ui, NULL, H->g, &H->map, 1000, w, h, 0) != 0) {
		char msg[sizeof H->ui->error];
		snprintf(msg, sizeof msg, "%s", H->ui->error);
		kp_hud_free(&H->hud);
		free(H);
		kp_t_fail(T, "%s", msg);
	}
	kp_t_defer(T, free_hud, H);
	return H;
}

static Hud *with_hud(KpT *T, KpOracleGame *og, int32_t w, int32_t h) { return hud_of(T, og, w, h, NULL); }

/* A frame's results: the view the interface moved to (moved, x, y) and whether a trigger wait ends. */
typedef struct {
	int moved, released, changed;
	int64_t x, y;
} Frame;

#define NO_CURSOR 0, 0, 0
#define CURSOR(x, y) KP_HUD_POINTER_MOUSE, (x), (y)
#define CAMERA(x, y) 1, (x), (y)
#define KEEP 0, 0, 0 /* the camera as the interface has it (none given) */

/* The camera of a 1280 x 720 game view with (x, y) near its centre, within the map's scrollable rows (the console's 12
 * tiles and the layout's extra height above the bottom). */
static void view_on(const KpGame *g, int64_t x, int64_t y, int64_t *cx, int64_t *cy)
{
	int64_t max_y = g->map_h_px - 12 * 32 - (640 - 400) + 8;
	*cx = max64(0, x - 640);
	*cy = max64(0, min64(y - 300, max_y - max_y % 8));
}

/* The console's frame: the w x h logical screen, the clock, the steps, the cursor and the camera (when given). */
static Frame frame(Hud *H, int32_t w, int32_t h, uint32_t now, int steps, int cursor, int64_t cx, int64_t cy,
	int has_camera, int64_t cam_x, int64_t cam_y)
{
	Frame f;
	int64_t x = has_camera ? cam_x : H->ui->input.screen_x, y = has_camera ? cam_y : H->ui->input.screen_y;
	f.changed = kp_hud_frame(&H->hud, w, h, now, steps, cursor, (int32_t)cx, (int32_t)cy, &x, &y, &f.moved,
		&f.released);
	f.x = x;
	f.y = y;
	return f;
}

/* An input event's results: the commands the interface queued and the view it moved to. */
typedef struct {
	int commands, moved;
	int64_t x, y;
} Input;

/* An input event at the logical point (lx, ly) with the view at (cam_x, cam_y). */
static Input input(Hud *H, int event, int64_t lx, int64_t ly, int64_t cam_x, int64_t cam_y)
{
	Input r;
	kp_hud_input(&H->hud, event, (int32_t)lx, (int32_t)ly, cam_x, cam_y);
	r.commands = kp_t_ui_take_commands(H->ui, NULL, NULL);
	r.x = r.y = 0;
	r.moved = kp_hud_take_camera(H->ui, &r.x, &r.y);
	return r;
}

/* input with the key bytes the caller gives (shift, ctrl, alt). */
static Input input_keys(Hud *H, int event, int64_t lx, int64_t ly, int64_t cam_x, int64_t cam_y, int shift, int ctrl,
	int alt)
{
	H->ui->input.keys[0] = (uint8_t)(shift != 0);
	H->ui->input.keys[1] = (uint8_t)(ctrl != 0);
	H->ui->input.keys[2] = (uint8_t)(alt != 0);
	return input(H, event, lx, ly, cam_x, cam_y);
}

/* A key typed: its press, its character and its release. */
static void type_key(KpUi *ui, uint16_t vk, uint16_t ch)
{
	kp_t_ui_input(ui, KEY_DOWN, vk, 0);
	kp_t_ui_input(ui, CHAR, ch, 0);
	kp_t_ui_input(ui, KEY_UP, vk, 0);
}

static void game_event(KpUi *ui, int64_t kind, int64_t a, int64_t b, int64_t c)
{
	kp_ui_game_event(ui, kind, a, b, c, NULL);
}

/* A game event through the host. */
static void hud_event(Hud *H, int64_t kind, int64_t a, int64_t b, int64_t c)
{
	KpEvent e;
	memset(&e, 0, sizeof e);
	e.kind = kind;
	e.a = a;
	e.b = b;
	e.c = c;
	kp_hud_event(&H->hud, &e);
}

/* The last open dialog whose BIN (lower case) is bin, or contains it (part), or -1. */
static int32_t dialog_of(const KpUi *ui, const char *bin, int part)
{
	int32_t d, found = -1;
	char name[128];
	for (d = ui->open; d >= 0; d = ui->controls[d].next) {
		kp_t_ui_bin(ui, d, name, sizeof name);
		if (part ? strstr(name, bin) != NULL : strcmp(name, bin) == 0) found = d;
	}
	return found;
}

/* A dialog's child of the ID, or -1. */
static int32_t child_of(const KpUi *ui, int32_t d, int id)
{
	int32_t c;
	for (c = ui->controls[d].child; c >= 0; c = ui->controls[c].next) {
		if (ui->controls[c].id == id) return c;
	}
	return -1;
}

static uint8_t alpha_at(const KpCanvas *c, int64_t x, int64_t y)
{
	uint8_t index, alpha;
	kp_canvas_pixel(c, (int32_t)x, (int32_t)y, &index, &alpha);
	return alpha;
}

static uint8_t index_at(const KpCanvas *c, int64_t x, int64_t y)
{
	uint8_t index, alpha;
	kp_canvas_pixel(c, (int32_t)x, (int32_t)y, &index, &alpha);
	return index;
}

/* The game view's overlay pixels (the drag box, the marker, the text lines) in a rectangle (inclusive). */
static int overlay_in(const KpCanvas *c, int64_t x0, int64_t y0, int64_t x1, int64_t y1)
{
	int64_t x, y;
	int n = 0;
	for (y = y0; y <= y1; y++) {
		for (x = x0; x <= x1; x++) n += alpha_at(c, x, y) == OVERLAY_A;
	}
	return n;
}

/* The first unit of the local player's with a sprite (alive: hp > 0 too; type >= 0: of that type). */
static int64_t own_unit(KpGame *g, int alive, int64_t type, int skip)
{
	int64_t n;
	for (n = 1; n <= KP_UNITS; n++) {
		if (g->u.sprite[n] == -1 || g->u.owner[n] != g->local_player || (alive && g->u.hp[n] <= 0)) continue;
		if (type >= 0 && g->u.type[n] != type) continue;
		if (skip-- == 0) return n;
	}
	return 0;
}

static KpOracleGame *terran01(KpT *T) { return kp_t_game(T, TERRAN01, 0, 0, NULL); }

/* oracle.runner(game) with no commands: the game's object steps from its start. */
static KpRunner *runner(KpT *T, KpGame *g)
{
	KpRunner *run = (KpRunner *)calloc(1, sizeof *run);
	kp_t_ok(T, run != NULL, "out of memory");
	kp_t_defer(T, free, run);
	kp_runner_init(run, g, kp_t_replay(T));
	return run;
}

/* --- the canvas and the layout --- */

static void free_canvas(void *p)
{
	kp_canvas_free((KpCanvas *)p);
	free(p);
}

static KpCanvas *canvas(KpT *T)
{
	KpCanvas *c = (KpCanvas *)calloc(1, sizeof *c);
	kp_t_ok(T, c != NULL, "out of memory");
	kp_canvas_init(c);
	kp_t_defer(T, free_canvas, c);
	return c;
}

/* A dialog's panel (its BIN as the dialog has it, its original rectangle, the backdrop flag). */
static void panel_of(const KpUi *ui, int32_t d, KpPanel *p)
{
	const KpUiControl *k = &ui->controls[d];
	memset(p, 0, sizeof *p);
	p->dialog = d;
	kp_oracle_ui_bin_name(ui, k->bin, 0, p->bin, sizeof p->bin);
	p->rect[0] = k->left;
	p->rect[1] = k->top;
	p->rect[2] = k->right;
	p->rect[3] = k->bottom;
	p->backdrop = (k->flags & 0x10000000u) != 0;
}

/* The canvas (ADR 0011): the classic layout of a 640 x 480 screen is the original's screen; the menu button lies
 * where the original draws it, the console art around it, the world shows through the console's top. */
static void canvas_composes_the_classic_screen(KpT *T)
{
	KpOracleUi *u;
	KpCanvas *c;
	KpPanel panel;
	const KpUiSurface *bitmap;
	int32_t d, x, y, px = 0, py = 0;
	if (!kp_t_ready(T, "test_hud.canvas_composes_the_classic_screen", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	kp_ui_font_set(u->ui, 1);
	kp_t_ok(T, kp_ui_apply_theme(u->ui, kp_oracle_race_theme(2)) == 0, "ui: no protoss GRP");
	kp_t_ok(T, kp_ui_load_console(u->ui, 2) == 0, "ui: no console art");
	d = kp_ui_create_menu_button(u->ui);
	kp_t_ok(T, d >= 0, "%s", u->ui->error);
	kp_ui_paint_dialog(u->ui, d);
	panel_of(u->ui, d, &panel);
	c = canvas(T);
	kp_t_eq(T, kp_canvas_compose(c, u->ui, 640, 480, &panel, 1, KP_LAYOUT_CLASSIC), 1, NULL);
	kp_t_eq(T, c->dirty[0], 0, NULL);
	kp_t_eq(T, c->dirty[1], 0, NULL);
	kp_t_eq(T, c->dirty[2], 640, NULL);
	kp_t_eq(T, c->dirty[3], 480, NULL);
	kp_t_ok(T, kp_canvas_place(c, d, &px, &py), "the menu button placed");
	kp_t_eq(T, px, 408, NULL);
	kp_t_eq(T, py, 388, NULL);
	bitmap = &u->ui->controls[d].bitmap;
	kp_t_ok(T, bitmap->pixels != NULL && bitmap->w == 88, "the button's bitmap");
	for (y = 0; y <= 19; y++) {
		for (x = 0; x <= 87; x += 7) {
			kp_t_eq(T, index_at(c, 408 + x, 388 + y), bitmap->pixels[y * 88 + x], "the button's pixel %d, %d", x, y);
			kp_t_eq(T, alpha_at(c, 408 + x, 388 + y), 255, NULL);
		}
	}
	kp_t_eq(T, alpha_at(c, 320, 100), 0, "above the console: the world");
	kp_t_eq(T, kp_canvas_compose(c, u->ui, 640, 480, &panel, 1, KP_LAYOUT_CLASSIC), 0,
		"an unchanged frame uploads nothing");
	kp_t_eq(T, kp_canvas_compose(c, u->ui, 1280, 480, &panel, 1, KP_LAYOUT_WIDE), 1, NULL);
	kp_t_eq(T, c->dirty[0], 0, NULL);
	kp_t_eq(T, c->dirty[1], 0, NULL);
	kp_t_eq(T, c->dirty[2], 1280, NULL);
	kp_t_eq(T, c->dirty[3], 480, NULL);
	kp_canvas_compose(c, u->ui, 1280, 480, &panel, 1, KP_LAYOUT_WIDE);
	kp_t_ok(T, kp_canvas_place(c, d, &px, &py), NULL);
	kp_t_eq(T, px, 408 + 533, "the card's group at the screen's right, past the right piece's ornament");
}

/* The frame of the item over column x (its lowest pixel with one), -1 for none. */
static int column_frame(const KpCanvas *c, int32_t x)
{
	int32_t y;
	for (y = c->h - 1; y >= 0; y--) {
		uint16_t id = c->canvas.ids[(size_t)y * (size_t)c->w + (size_t)x];
		if (id) return c->canvas.items[id].frame;
	}
	return -1;
}

/* The HD check's coverage (kp_hd_ui_count_coverage) counts an SD pixel the composite shows through its item's
 * translucent HD texels: an HD frame of 8 x 4 texels over a 4 x 2 item at scale 2, its left half opaque and its right
 * half at a quarter, shows three quarters of the SD pixel on the right; an opaque item drawn under it covers it, and so
 * does a console piece under it or under a transparent item under it (the composite puts the piece's silhouette over
 * the world in the SD pixel's place: an icon over its box over the console); a plain draw's pixel the item took is SD
 * by design, and so is the pixel under the item where the composite draws the art over it (KpUiCanvas.below: the
 * background under a picture with no HD art of its own) and the pixel of the item under it with no HD art that the item
 * took lying over it (a panel's transparent edge over the score screen's background). kp_hd_ui_alpha samples as the composite: linear, a tiled item's
 * first tile, a wireframe's parts over each other. */
static void hd_coverage_sees_through_translucent_art(KpT *T)
{
	enum { W = 4, H = 2, TW = 8, TH = 4 };
	static uint8_t pixels[W * H * 2], rgba[TW * TH * 4], opaque[TW * TH * 4], wire[KP_UI_WIRE_PARTS * 4 * 4 * 4];
	static uint16_t ids[W * H], below[W * H];
	static uint8_t plain[W * H];
	static KpUiCanvas v;
	KpHdUiCovered items[4];
	KpHdUiCoverage cov;
	KpHdUiSample tile, w;
	int32_t k;
	memset(&v, 0, sizeof v);
	memset(items, 0, sizeof items);
	for (k = 0; k < W * H; k++) {
		pixels[2 * k] = 1;
		pixels[2 * k + 1] = 255;
		ids[k] = 1;
	}
	for (k = 0; k < TW * TH; k++) {
		memset(rgba + 4 * k, 200, 3);
		rgba[4 * k + 3] = (uint8_t)(k % TW < TW / 2 ? 255 : 64);
		memset(opaque + 4 * k, 100, 4);
		opaque[4 * k + 3] = 255;
	}
	v.w = W;
	v.h = H;
	v.pixels = pixels;
	v.ids = ids;
	v.item_count = 2;
	for (k = 1; k <= 2; k++) {
		v.items[k].path = "dlgs\\test.grp";
		v.items[k].path_len = strlen(v.items[k].path);
		v.items[k].frame = k;
		v.items[k].w = W;
		v.items[k].h = H;
		items[k].state = KP_HD_UI_ITEM_DRAWN;
		items[k].image.rect[2] = W;
		items[k].image.rect[3] = H;
		items[k].image.src[2] = TW;
		items[k].image.src[3] = TH;
		items[k].image.w = TW;
		items[k].image.h = TH;
	}
	items[1].image.rgba = rgba;
	items[2].image.rgba = opaque;
	kp_hd_ui_count_coverage(&v, items, 2, &cov);
	kp_t_eq(T, (int)cov.hd, 4, "the opaque half HD");
	kp_t_eq(T, (int)cov.translucent, 4, "the SD pixel through the translucent half");
	kp_t_eq(T, strcmp(cov.translucent_paths, "dlgs\\test.grp:1"), 0, "the item named: %s", cov.translucent_paths);
	v.items[1].under = 2; /* an opaque item drawn under it first */
	kp_hd_ui_count_coverage(&v, items, 2, &cov);
	kp_t_ok(T, cov.hd == 8 && cov.translucent == 0, "covered by the item under it: %d HD, %d through", (int)cov.hd,
		(int)cov.translucent);
	/* the item under it transparent there, a console piece under that one (an icon's box over the console): the
	 * piece's silhouette over the world in the SD pixel's place */
	items[2].image.rgba = rgba;
	v.items[2].under = 3;
	v.item_count = 3;
	v.items[3] = v.items[2];
	v.items[3].under = 0;
	items[3] = items[2];
	items[3].replaces = 1;
	items[3].image.rgba = NULL;
	kp_hd_ui_count_coverage(&v, items, 2, &cov);
	kp_t_eq(T, (int)cov.translucent, 4, "the piece not counted among the items: through both");
	kp_hd_ui_count_coverage(&v, items, 3, &cov);
	kp_t_ok(T, cov.hd == 8 && cov.translucent == 0, "the console piece under the box: %d HD, %d through", (int)cov.hd,
		(int)cov.translucent);
	v.items[2].under = 0;
	items[2].image.rgba = opaque;
	v.items[1].under = 3; /* a piece right under it */
	kp_hd_ui_count_coverage(&v, items, 3, &cov);
	kp_t_ok(T, cov.hd == 8 && cov.translucent == 0, "a console piece under it: %d HD, %d through", (int)cov.hd,
		(int)cov.translucent);
	v.item_count = 2;
	v.items[1].under = 0;
	/* what lay under the translucent half known: the composite draws the art over it */
	for (k = 0; k < W * H; k++) below[k] = (uint16_t)(KP_UI_BELOW_KNOWN | 3);
	v.below = below;
	kp_hd_ui_count_coverage(&v, items, 2, &cov);
	kp_t_ok(T, cov.hd == 8 && cov.translucent == 0, "over what lay under it: %d HD, %d through", (int)cov.hd,
		(int)cov.translucent);
	below[W - 1] = 0;
	kp_hd_ui_count_coverage(&v, items, 2, &cov);
	kp_t_ok(T, cov.hd == 7 && cov.translucent == 1, "unknown under one pixel: %d HD, %d through", (int)cov.hd,
		(int)cov.translucent);
	/* the pixels the item took from the item under it: that one's own where it has no HD art, through where its
	 * translucent art lies over nothing known */
	for (k = 0; k < W * H; k++) below[k] = KP_UI_BELOW_UNDER;
	v.items[1].under = 2;
	items[2].state = KP_HD_UI_ITEM_NO_ART;
	kp_hd_ui_count_coverage(&v, items, 2, &cov);
	kp_t_ok(T, cov.hd == 8 && cov.translucent == 0, "the under item's SD by design: %d HD, %d through", (int)cov.hd,
		(int)cov.translucent);
	items[2].state = KP_HD_UI_ITEM_DRAWN;
	items[2].image.rgba = rgba;
	kp_hd_ui_count_coverage(&v, items, 2, &cov);
	kp_t_ok(T, cov.hd == 4 && cov.translucent == 4, "through both: %d HD, %d through", (int)cov.hd, (int)cov.translucent);
	for (k = 0; k < W * H; k++) below[k] = (uint16_t)(KP_UI_BELOW_UNDER | KP_UI_BELOW_KNOWN | 3);
	kp_hd_ui_count_coverage(&v, items, 2, &cov);
	kp_t_ok(T, cov.hd == 8 && cov.translucent == 0, "both over what lay under the item under it: %d HD, %d through",
		(int)cov.hd, (int)cov.translucent);
	items[2].image.rgba = opaque;
	v.items[1].under = 0;
	v.below = NULL;
	memset(plain, 0, sizeof plain);
	for (k = 0; k < W * H; k++) plain[k] = k % W >= W / 2;
	v.hd_plain = plain;
	v.hd_plain_size = sizeof plain;
	kp_hd_ui_count_coverage(&v, items, 2, &cov);
	kp_t_ok(T, cov.hd == 4 && cov.translucent == 0, "a plain draw's pixels SD by design: %d HD, %d through", (int)cov.hd,
		(int)cov.translucent);
	/* the sampling: a tile's point in the first tile, outside the image -1, a wireframe's parts over each other */
	tile = items[1].image;
	tile.tile_w = W;
	tile.tile_h = H;
	kp_t_ok(T, fabsf(kp_hd_ui_alpha(&tile, (float)(2 * W) + 0.5f, (float)H + 0.5f) - 1) < 1e-4f, "a tile's left half opaque");
	kp_t_ok(T, fabsf(kp_hd_ui_alpha(&tile, (float)(3 * W) - 0.5f, 0.5f) - 64.0f / 255) < 1e-4f, "its right half a quarter");
	kp_t_ok(T, kp_hd_ui_alpha(&items[1].image, (float)W + 1.0f, 0.5f) < 0, "outside the image");
	memset(wire, 0, sizeof wire);
	for (k = 0; k < 4 * 4 * KP_UI_WIRE_PARTS; k++) {
		int32_t layer = (k % (4 * KP_UI_WIRE_PARTS)) / 4;
		if (layer < 2) wire[4 * k + 3] = 128;
	}
	memset(&w, 0, sizeof w);
	w.rect[2] = w.rect[3] = 2;
	w.src[2] = w.src[3] = 4;
	w.rgba = wire;
	w.w = 4 * KP_UI_WIRE_PARTS;
	w.h = 4;
	w.wire = 1;
	kp_t_ok(T, fabsf(kp_hd_ui_alpha(&w, 1, 1) - (1 - (1 - 128.0f / 255) * (1 - 128.0f / 255))) < 1e-4f,
		"two parts at half: %f", (double)kp_hd_ui_alpha(&w, 1, 1));
}

/* An interface with the console's pieces of a race (console.kpd). */
static KpOracleUi *console_ui(KpT *T, int race)
{
	size_t size = 0;
	const uint8_t *art = kp_t_console_art(T, &size);
	KpOracleUi *u = kp_t_ui(T, 0);
	kp_t_eq(T, kp_ui_set_console_art(u->ui, art, size), 0, "console.kpd");
	kp_t_ok(T, kp_ui_load_console(u->ui, race) == 0, "ui: no console art");
	kp_t_ok(T, u->ui->console_pieces[KP_UI_PIECE_LEFT].cells != NULL, "the race's pieces");
	return u;
}

/* A pack of one console asset (a console's file by path) of so many frames without images: the items only name them. */
static void console_pack(KpT *T, const char *path, size_t path_len, int frames, KpHdUi *hd)
{
	uint8_t head[7] = { 2, 1, 0, 0, 0, 0, 0 }, aset[KP_HD_UI_PATH + 8], frms[KP_UI_PIECES * 18], imgs[4];
	KpKpfOut sections[4] = { { "HEAD", head, sizeof head, 0 }, { "ASET", aset, sizeof aset, 0 },
		{ "FRMS", frms, sizeof frms, 0 }, { "IMGS", imgs, sizeof imgs, 0 } };
	KpError e;
	uint8_t *file;
	size_t size;
	int k;
	memset(aset, 0, sizeof aset);
	memset(frms, 0, sizeof frms);
	memset(imgs, 0, sizeof imgs);
	memcpy(aset, path, path_len);
	head[3] = (uint8_t)frames;
	sections[2].size = (size_t)frames * 18;
	aset[KP_HD_UI_PATH + 4] = (uint8_t)frames, aset[KP_HD_UI_PATH + 6] = KP_HD_UI_CONSOLE;
	for (k = 0; k < frames; k++) frms[18 * k + 12] = KP_HD_UI_BC3;
	kp_t_eq(T, kp_kpf_build(KP_HD_UI_KIND, KP_HD_UI_SCHEMA, 0, "test", NULL, sections, 4, &file, &size), 0, "built");
	kp_t_defer(T, free, file);
	kp_t_eq(T, kp_hd_ui_open(hd, file, size, size, "ui", &e), 0, "opened");
}

/* Every screen's console is whole: on all the widths of each layout and race, along the bottom rows from the minimap's
 * block to the card's, in the original's art (SD, its pixels over the pieces) and in the HD art's (the pieces alone) with
 * no column without the console's pixels. The screenshots' seams were columns of nothing. */
static void console_pieces_close_at_every_width(KpT *T)
{
	static const int ROWS[3] = { 1, 40, 100 }; /* above the bottom: the panels' lower edge, their middle, near the wings' top */
	int race, art;
	if (!kp_t_ready(T, "test_hud.console_pieces_close_at_every_width", CONSOLE_FILES)) return;
	for (race = 0; race < 3; race++) {
		KpOracleUi *u = console_ui(T, race);
		KpHdUi hd;
		console_pack(T, u->ui->console_file->path, u->ui->console_file->path_len, KP_UI_PIECES, &hd);
		for (art = 0; art < 2; art++) {
			KpCanvas *c = canvas(T);
			int32_t w;
			if (art) {
				kp_canvas_compose(c, u->ui, KP_LAYOUT_MIN_W, 540, NULL, 0, KP_LAYOUT_WIDE);
				kp_t_eq(T, kp_ui_canvas_hd(&c->canvas, 1), 0, "the item plane");
				c->hd_ui = &hd;
			}
			for (w = KP_LAYOUT_NARROW_MIN_W; w <= 2000; w += w < 1400 ? 1 : 7) {
				int li, layouts = w < KP_LAYOUT_MIN_W ? 1 : 2;
				for (li = 0; li < layouts; li++) {
					int layout = w < KP_LAYOUT_MIN_W ? KP_LAYOUT_NARROW : li ? KP_LAYOUT_EDGES : KP_LAYOUT_WIDE;
					const KpLayoutGroup *g = c->arrangement.groups;
					int r;
					kp_canvas_compose(c, u->ui, w, 540, NULL, 0, layout);
					for (r = 0; r < 3; r++) {
						int32_t x, y = c->h - ROWS[r], holes = 0, first = -1;
						for (x = g[w < KP_LAYOUT_MIN_W ? 1 : 0].left; x < g[2].right; x++) {
							if (c->canvas.pixels[2 * ((size_t)y * (size_t)c->w + (size_t)x) + 1] == 0) {
								if (!holes++) first = x;
							}
						}
						kp_t_eq(T, holes, 0, "race %d art %d %s %d: %d columns open on row %d from %d", race, art,
							kp_layout_name(layout), (int)w, (int)holes, (int)y, (int)first);
					}
				}
			}
		}
	}
}

/* The HD items follow the pieces (ADR 0013 R4d): the left piece, its wing's tile where it ends, the centre, the right
 * wing's tile and the right piece; the frames' places are the composite's, the items only name them. A pack from before
 * the tiles (three frames) leaves the wings' repeats in the console's indexed colours, without an item. */
static void console_items_follow_the_pieces(KpT *T)
{
	KpOracleUi *u;
	KpCanvas *c;
	KpHdUi hd;
	const KpUiConsolePiece *p;
	const KpLayoutGroup *g;
	int32_t x;
	if (!kp_t_ready(T, "test_hud.console_items_follow_the_pieces", CONSOLE_FILES)) return;
	u = console_ui(T, 0);
	console_pack(T, u->ui->console_file->path, u->ui->console_file->path_len, KP_UI_PIECES, &hd);
	c = canvas(T);
	kp_canvas_compose(c, u->ui, 2000, 540, NULL, 0, KP_LAYOUT_WIDE);
	kp_t_eq(T, kp_ui_canvas_hd(&c->canvas, 1), 0, "the item plane");
	c->hd_ui = &hd;
	kp_canvas_compose(c, u->ui, 2000, 540, NULL, 0, KP_LAYOUT_WIDE);
	g = c->arrangement.groups;
	p = u->ui->console_pieces;
	kp_t_eq(T, column_frame(c, g[0].left + 10), KP_UI_PIECE_LEFT, "the left piece");
	kp_t_eq(T, column_frame(c, g[0].x + p[KP_UI_PIECE_LEFT].x + p[KP_UI_PIECE_LEFT].w + 2), KP_UI_TILE_LEFT, "past its wing, its tile");
	kp_t_eq(T, column_frame(c, g[1].left + 135), KP_UI_PIECE_CENTRE, "the centre piece");
	kp_t_eq(T, column_frame(c, g[2].x + p[KP_UI_PIECE_RIGHT].x - 2), KP_UI_TILE_RIGHT, "before the right wing, its tile");
	kp_t_eq(T, column_frame(c, g[2].right - 10), KP_UI_PIECE_RIGHT, "the right piece");
	/* a tile's item is its first repeat, repeated by the composite */
	for (x = 1; x <= c->canvas.item_count; x++) {
		const KpUiCanvasItem *it = &c->canvas.items[x];
		if (it->frame >= KP_UI_TILE_LEFT) {
			kp_t_ok(T, it->tiled && it->w == p[it->frame].period, "frame %d: tiled by its period", it->frame);
		} else if (it->frame <= KP_UI_PIECE_RIGHT && it->path == u->ui->console_file->path) {
			kp_t_eq(T, it->w, u->ui->console.w, "a piece's item is the whole console's rectangle");
		}
	}
	/* the old pack */
	console_pack(T, u->ui->console_file->path, u->ui->console_file->path_len, 3, &hd);
	kp_canvas_compose(c, u->ui, 2000, 540, NULL, 0, KP_LAYOUT_WIDE);
	kp_t_eq(T, column_frame(c, g[0].x + p[KP_UI_PIECE_LEFT].x + p[KP_UI_PIECE_LEFT].w + 2), -1, "no item for a tile it does not have");
	kp_t_eq(T, column_frame(c, g[0].left + 10), KP_UI_PIECE_LEFT, "the left piece still");
	/* an HD pack without console.kpd keeps the HD console, on the groups of the original's arrangement */
	u->ui->console_art = NULL;
	kp_t_ok(T, kp_ui_load_console(u->ui, 0) == 0, "ui: no console art");
	kp_canvas_compose(c, u->ui, 1280, 540, NULL, 0, -1);
	kp_t_eq_str(T, kp_layout_name(c->arrangement.layout), "classic", NULL);
	kp_t_eq(T, column_frame(c, g[0].left + 10), KP_UI_PIECE_LEFT, "the left group's piece without the pieces' file");
	kp_t_eq(T, column_frame(c, g[2].right - 10), KP_UI_PIECE_RIGHT, "the right group's");
}

/* The original's screen in the original's art is the original's console pixel for pixel, with the pieces loaded or not, and
 * with an HD pack that has no art for this console. */
static void console_of_the_original_screen_is_exact(KpT *T)
{
	static const char OTHER[] = "game\\other.pcx";
	int race, art;
	if (!kp_t_ready(T, "test_hud.console_of_the_original_screen_is_exact", CONSOLE_FILES)) return;
	for (race = 0; race < 3; race++) {
		KpOracleUi *u = console_ui(T, race);
		KpHdUi other;
		console_pack(T, OTHER, sizeof OTHER - 1, KP_UI_PIECES, &other);
		for (art = 0; art < 2; art++) {
			KpCanvas *c = canvas(T);
			const KpUiSurface *s = &u->ui->console;
			int32_t x, y, wrong = 0;
			if (art) {
				kp_canvas_compose(c, u->ui, 640, 480, NULL, 0, -1);
				kp_t_eq(T, kp_ui_canvas_hd(&c->canvas, 1), 0, "the item plane");
				c->hd_ui = &other;
			}
			kp_canvas_compose(c, u->ui, 640, 480, NULL, 0, -1);
			for (y = 0; y < 480; y++) {
				for (x = 0; x < 640; x++) {
					const uint8_t *px = c->canvas.pixels + 2 * ((size_t)y * 640 + (size_t)x);
					uint8_t want = s->pixels[(size_t)y * (size_t)s->w + (size_t)x];
					if (want != 0 ? px[0] != want : px[1] != 0) wrong++;
				}
			}
			kp_t_eq(T, wrong, 0, "race %d pack %d: pixels differ from its console", race, art);
		}
	}
}

/* The Terran spring stays on the original's screen, which runs it off at column 0 (the exact test above): on a wider screen
 * no group owns it, and the left block's corner holds no scrap of it past the piece's own shoulder. */
static void console_spring_stays_on_the_original_screen(KpT *T)
{
	enum { TERRAN = 1, BLOCK_TOP = 315, SPRING_TOP = 293, SPRING_RIGHT = 24, SHOULDER = 13 }; /* tconsole.pcx's rows and columns */
	KpOracleUi *u;
	KpCanvas *c;
	const KpUiSurface *s;
	const KpLayoutGroup *left;
	int32_t x, y, owned = 0, seen = 0, shown = 0;
	if (!kp_t_ready(T, "test_hud.console_spring_stays_on_the_original_screen", CONSOLE_FILES)) return;
	u = console_ui(T, TERRAN);
	s = &u->ui->console;
	c = canvas(T);
	kp_canvas_compose(c, u->ui, 960, 540, NULL, 0, KP_LAYOUT_WIDE);
	left = &c->arrangement.groups[0];
	for (y = SPRING_TOP; y < BLOCK_TOP; y++) {
		for (x = 0; x < SPRING_RIGHT; x++) {
			seen += s->pixels[(size_t)y * (size_t)s->w + (size_t)x] != 0;
			owned += u->ui->console_owners[(size_t)y * (size_t)s->w + (size_t)x] != 0;
			if (x >= SHOULDER) shown += c->canvas.pixels[2 * ((size_t)(left->y + y) * (size_t)c->w + (size_t)(left->x + x)) + 1] != 0;
		}
	}
	kp_t_ok(T, seen > 0, "the original's art has the spring");
	kp_t_eq(T, owned, 0, "owned pixels of the spring");
	kp_t_eq(T, shown, 0, "pixels of the spring past the shoulder");
	for (x = 0, seen = 0; x < 100; x++) seen += u->ui->console_owners[(size_t)BLOCK_TOP * (size_t)s->w + (size_t)x] == 1;
	kp_t_ok(T, seen > 0, "the block's first row stays the left group's");
}

/* The groups are chosen by the canvas: the pieces lay out by width, without them the original's arrangement. */
static void console_layout_depends_on_the_pieces(KpT *T)
{
	KpOracleUi *u;
	KpCanvas *c;
	if (!kp_t_ready(T, "test_hud.console_layout_depends_on_the_pieces", CONSOLE_FILES)) return;
	u = console_ui(T, 0);
	c = canvas(T);
	kp_canvas_compose(c, u->ui, 1280, 540, NULL, 0, -1);
	kp_t_eq_str(T, kp_layout_name(c->arrangement.layout), "wide", NULL);
	u->ui->console_edges = 1;
	kp_canvas_compose(c, u->ui, 1280, 540, NULL, 0, -1);
	kp_t_eq_str(T, kp_layout_name(c->arrangement.layout), "edges", NULL);
	kp_canvas_compose(c, u->ui, 560, 540, NULL, 0, -1);
	kp_t_eq_str(T, kp_layout_name(c->arrangement.layout), "narrow", NULL);
	u->ui->console_art = NULL;
	kp_t_ok(T, kp_ui_load_console(u->ui, 0) == 0, "ui: no console art");
	kp_canvas_compose(c, u->ui, 1280, 540, NULL, 0, -1);
	kp_t_eq_str(T, kp_layout_name(c->arrangement.layout), "classic", NULL);
	kp_canvas_compose(c, u->ui, 639, 540, NULL, 0, -1);
	kp_t_eq_str(T, kp_layout_name(c->arrangement.layout), "narrow original", NULL);
	kp_t_eq(T, c->arrangement.groups[2].left, c->arrangement.groups[1].right, "nothing to close a gap: the card beside the status panel");
	{ /* a file of another kind is no art */
		static const uint8_t NOT_ONE[8] = { 0 };
		kp_t_eq(T, kp_ui_set_console_art(u->ui, NOT_ONE, sizeof NOT_ONE), -1, NULL);
	}
}

/* The HD image log keys its images by a surface's pixels pointer: a destroyed dialog's bitmap is freed and the next
 * dialog's may be the same address, so its buttons came back as ghost frames in the next menu's empty slots. */
static int32_t images_on(const KpUi *ui, const uint8_t *surface)
{
	int32_t k, n = 0;
	for (k = 0; k < ui->image_log.count; k++) n += ui->image_log.images[k].surface == surface;
	return n;
}

static void destroyed_dialog_leaves_no_image(KpT *T)
{
	KpOracleUi *u;
	const uint8_t *bitmap;
	int32_t d;
	if (!kp_t_ready(T, "test_hud.destroyed_dialog_leaves_no_image", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	kp_ui_font_set(u->ui, 1);
	kp_t_ok(T, kp_ui_apply_theme(u->ui, kp_oracle_race_theme(2)) == 0, "ui: no protoss GRP");
	kp_ui_set_hd(u->ui, 1);
	d = kp_ui_create_menu_button(u->ui);
	kp_t_ok(T, d >= 0, "%s", u->ui->error);
	kp_ui_paint_dialog(u->ui, d);
	bitmap = u->ui->controls[d].bitmap.pixels;
	kp_t_ok(T, images_on(u->ui, bitmap) > 0, "the button's art is logged on the dialog's bitmap");
	kp_ui_destroy_dialog(u->ui, d);
	kp_t_eq(T, images_on(u->ui, bitmap), 0, "the freed bitmap's images went");
}

/* A wide layout's game view keeps its view coordinates, which reach into the console dialogs' original rectangles
 * (the status panel's, the minimap's, the command card's): a left press there starts the drag box (its cursor 9) as
 * anywhere else on the game view, not the hidden dialog's. */
static void wide_game_view_clicks_reach_the_game(KpT *T)
{
	/* inside statdata's {138, 388, 407, 479}, the minimap's {0, 315, 137, 479}, the card's {496, 354, 639, 479}; then
	 * a point outside every original rectangle */
	static const int32_t POINTS[4][2] = { { 250, 430 }, { 60, 400 }, { 560, 420 }, { 700, 430 } };
	Hud *H;
	Frame f;
	int k;
	if (!ready(T, "test_hud.wide_game_view_clicks_reach_the_game", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	f = frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_eq_str(T, kp_layout_name(H->hud.canvas->arrangement.layout), "wide", NULL);
	for (k = 0; k < 4; k++) {
		input(H, MOUSE_MOVE, POINTS[k][0], POINTS[k][1], f.x, f.y);
		input(H, LEFT_DOWN, POINTS[k][0], POINTS[k][1], f.x, f.y);
		kp_t_eq(T, H->ui->cursor, 9, "the drag box at %d, %d", (int)POINTS[k][0], (int)POINTS[k][1]);
		input(H, LEFT_UP, POINTS[k][0], POINTS[k][1], f.x, f.y);
	}
}

/* The dialogs over the original's game view (the resources, the leaderboard, the text box) answer the hit test 0 and
 * pass the mouse to the game: a point over one that a layout placed is the game view's, in the logical screen's
 * coordinates. The narrow layout puts the leaderboard under the resources, below its original rectangle: a box drawn
 * there was read in the leaderboard's coordinates and took the units 20 pixels above (play_4.kps on a phone's portrait
 * screen boxed four Marines of five), and a touch there was a panel's. Their own pixels are not the console's art. */
static void a_box_over_the_moved_leaderboard_is_the_game_views(KpT *T)
{
	enum { NARROW_W = 540, NARROW_H = 1151, INSIDE = 60, HALF = 8, PANEL_A = 255 }; /* HALF: under the 20-row move */
	Hud *H;
	KpGame *g;
	KpUi *ui;
	Frame f;
	int32_t lb, rs, px = 0, py = 0, rx = 0, ry = 0, lx, ly, x, y, tx = -1, ty = -1;
	int64_t a;
	int k, chosen = 0;
	if (!ready(T, "test_hud.a_box_over_the_moved_leaderboard_is_the_game_views", TERRAN01)) return;
	H = with_hud(T, terran01(T), NARROW_W, NARROW_H);
	g = H->g;
	ui = H->ui;
	frame(H, NARROW_W, NARROW_H, 1000, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_eq_str(T, kp_layout_name(H->hud.canvas->arrangement.layout), "narrow", NULL);
	lb = ui->hud.leaderboard;
	kp_t_ok(T, lb >= 0 && kp_canvas_place(H->hud.canvas, lb, &px, &py), "the leaderboard placed");
	kp_t_ok(T, py != ui->controls[lb].top, "below its original rectangle (%d, %d)", (int)py, (int)ui->controls[lb].top);
	a = own_unit(g, 1, MARINE, 0);
	kp_t_ok(T, a != 0, "a Marine");
	/* the view with the Marine inside the leaderboard's placed rectangle */
	f = frame(H, NARROW_W, NARROW_H, 1016, 0, NO_CURSOR,
		CAMERA(max64(0, g->u.x[a] - (px + INSIDE)), max64(0, g->u.y[a] - (py + INSIDE))));
	lx = (int32_t)(g->u.x[a] - f.x);
	ly = (int32_t)(g->u.y[a] - f.y);
	kp_t_ok(T, lx - HALF >= px && lx + HALF <= px + ui->controls[lb].right - ui->controls[lb].left && ly - HALF >= py
		&& ly + HALF <= py + ui->controls[lb].bottom - ui->controls[lb].top, "the box inside the leaderboard (%d, %d)",
		(int)lx, (int)ly);
	kp_t_eq(T, kp_hud_touch_target(&H->hud, lx, ly, f.x, f.y), KP_TOUCH_SELECT, "a touch there is the game view's");
	input(H, MOUSE_MOVE, lx - HALF, ly - HALF, f.x, f.y);
	input(H, LEFT_DOWN, lx - HALF, ly - HALF, f.x, f.y);
	input(H, MOUSE_MOVE, lx + HALF, ly + HALF, f.x, f.y);
	input(H, LEFT_UP, lx + HALF, ly + HALF, f.x, f.y);
	for (k = 0; k < 12; k++) chosen |= g->local_selection[k] == a;
	kp_t_ok(T, chosen, "the box takes the Marine under it");
	/* IsPointOverConsole tests the console's art alone: a press on the resources' own opaque pixels (drawn over the
	 * view) starts the box too, and a touch there is the game view's */
	f = frame(H, NARROW_W, NARROW_H, 3000, 0, NO_CURSOR, CAMERA(f.x, f.y));
	rs = ui->hud.resources;
	kp_t_ok(T, rs >= 0 && kp_canvas_place(H->hud.canvas, rs, &rx, &ry), "the resources placed");
	for (y = ry; y <= ry + ui->controls[rs].bottom - ui->controls[rs].top && tx < 0; y++) {
		for (x = rx; x <= rx + ui->controls[rs].right - ui->controls[rs].left; x++) {
			if (alpha_at(H->hud.canvas, x, y) == PANEL_A) {
				tx = x;
				ty = y;
				break;
			}
		}
	}
	kp_t_ok(T, tx >= 0, "the resources drawn");
	kp_t_ok(T, kp_hud_touch_target(&H->hud, tx, ty, f.x, f.y) != KP_TOUCH_PANEL, "a touch on them is the game view's");
	input(H, MOUSE_MOVE, tx, ty, f.x, f.y);
	input(H, LEFT_DOWN, tx, ty, f.x, f.y);
	kp_t_eq(T, ui->cursor, 9, "the drag box from the resources' pixel at %d, %d", (int)tx, (int)ty);
	input(H, LEFT_UP, tx, ty, f.x, f.y);
}

/* The SDL host's text (UTF-8) reaches the window as single-byte characters: Latin-1's code points, nothing for the
 * others, nor for a control character (a browser's Enter brings a carriage return as text too, whose WM_CHAR the key
 * gives). The window's characters land in the message line Enter opened: a carriage return would send it, the Escape
 * close it, the backspace take the 'b' back. */
static void text_reaches_the_window_as_code_points(KpT *T)
{
	Hud *H;
	int32_t edit;
	const uint8_t *text;
	if (!ready(T, "test_hud.text_reaches_the_window_as_code_points", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_ok(T, !kp_ui_edit_focused(H->ui), "no edit control has the focus before Enter");
	kp_hud_key(H->ui, 1, 0x0d, 0);
	kp_hud_key(H->ui, 0, 0x0d, 0);
	kp_t_ok(T, H->ui->hud.textbox_mode != 0, "Enter opens the message line");
	kp_t_ok(T, kp_ui_edit_focused(H->ui), "the line is typed into (the phones' soft keyboard)");
	kp_hud_text(H->ui, "a\303\251\342\202\254b\r\t\033\010");
	/* sequences cut short and a stray continuation byte: none, and the byte after each starts its own character */
	kp_hud_text(H->ui, "\303c\342\202d\200e");
	kp_t_ok(T, H->ui->hud.textbox_mode != 0, "no control character: the line stays open");
	edit = child_of(H->ui, H->ui->hud.textbox, 6);
	kp_t_ok(T, edit >= 0, "the message line's edit control");
	text = kp_ui_edit_buffer(H->ui, edit);
	kp_t_ok(T, text != NULL, "its text");
	kp_t_eq_str(T, (const char *)text, "a\303\251\342\202\254bcde", "UTF-8: a, e acute, euro, b, then c, d and e");
	kp_hud_text(H->ui, "\320\215\320\233"); /* U+040D, U+041B: low bytes Enter and Escape, in no font yet */
	kp_t_eq_str(T, (const char *)text, "a\303\251\342\202\254bcde", NULL);
	kp_t_ok(T, H->ui->hud.textbox_mode != 0, "a key's low byte is no Enter or Escape");
	kp_hud_key(H->ui, 1, 0x1b, 0);
	kp_hud_key(H->ui, 0, 0x1b, 0);
	kp_t_ok(T, H->ui->hud.textbox_mode == 0, "Escape closes the line");
	kp_t_ok(T, !kp_ui_edit_focused(H->ui), "and the focus is gone with it");
}

/* A line typed in the message line and sent: Enter, the text, Enter. */
static void send_line(Hud *H, const char *line)
{
	kp_hud_key(H->ui, 1, 0x0d, 0);
	kp_hud_key(H->ui, 0, 0x0d, 0);
	kp_hud_text(H->ui, line);
	kp_hud_key(H->ui, 1, 0x0d, 0);
	kp_hud_key(H->ui, 0, 0x0d, 0);
}

/* A replay's message line (HandleReplayChatCommand 0x480be0): "/replay show NAME" sets the board of table 0x4ef6a8
 * (ReplayShowLeaderboard 0x47fd60: kills is action 20 over unit type 230), an unknown name or word does nothing,
 * "/replay hide" clears it (0x47fe10); outside a replay the line is a single player's, discarded. */
static void replay_line_shows_and_hides_the_leaderboard(KpT *T)
{
	Hud *H;
	if (!ready(T, "test_hud.replay_line_shows_and_hides_the_leaderboard", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	send_line(H, "/replay show kills");
	kp_t_eq(T, H->g->trig.lb_action, 0, "outside a replay: nothing");
	H->g->w->replay = 1;
	send_line(H, "/replay show kills");
	kp_t_ok(T, H->g->trig.lb_action == 20 && H->g->trig.lb_type == 230, "kills: action 20 over the men (%d, %d)",
		(int)H->g->trig.lb_action, (int)H->g->trig.lb_type);
	kp_t_eq(T, H->ui->hud.textbox_mode, 0, "the line closed");
	send_line(H, "/replay show Kills");
	send_line(H, "/replay showkills");
	send_line(H, "/replay shout");
	kp_t_ok(T, H->g->trig.lb_action == 20 && H->g->trig.lb_type == 230, "a name of another case, no space, another word: "
		"the board stays");
	send_line(H, "/replay show score buildings");
	kp_t_ok(T, H->g->trig.lb_action == 21 && H->g->trig.lb_type == 2, "score buildings: action 21, type 2");
	send_line(H, "/replay hide");
	kp_t_eq(T, H->g->trig.lb_action, 0, "hide clears the board");
}

/* A replay's pick (PickUnitAtPoint 0x4bcd00): a unit is picked when the replay's vision (0x67cc84) sees its sprite,
 * or with the reveal (0x67cc88); the selection's filter (FilterSelectableUnits 0x4bc5b0) keeps the local vision. */
static void replay_picks_by_its_vision(KpT *T)
{
	Hud *H;
	KpGame *g;
	int64_t a, x, y, owner;
	if (!ready(T, "test_hud.replay_picks_by_its_vision", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	kp_t_ok(T, a != 0, "a Marine");
	if (a == 0) return;
	x = g->u.x[a];
	y = g->u.y[a];
	owner = g->u.owner[a];
	kp_t_eq(T, kp_ui_pick_unit(H->ui, (int32_t)x, (int32_t)y), a, "outside a replay: the Marine");
	g->w->replay = 1;
	g->w->local_vision = 0;
	kp_t_eq(T, kp_ui_pick_unit(H->ui, (int32_t)x, (int32_t)y), 0, "no player in the replay's vision: none");
	g->w->local_vision = (int32_t)(1 << owner);
	kp_t_eq(T, kp_ui_pick_unit(H->ui, (int32_t)x, (int32_t)y), a, "its owner in the replay's vision");
	g->w->local_vision = 0;
	g->w->replay_reveal = 1;
	kp_t_eq(T, kp_ui_pick_unit(H->ui, (int32_t)x, (int32_t)y), a, "the reveal");
}

/* A replay's console at 640 x 480 as the emulator's frames show it (terran01.rep, frames 40, 100 and 200): the
 * minimap dialog's captured background keeps nconsole.pcx's holes beside it (130..137 x 315..323: the game shows),
 * and the replay's fluff rectangle (138, 367, 358, 22) repeats the console art over the menu button's first row
 * 388 (416..479), where the races' end at 387. */
static void replay_console_keeps_its_holes_and_fluff(KpT *T)
{
	KpOracleGame *og;
	Hud *H;
	const KpCanvas *c;
	const KpUiSurface *s;
	int32_t x, holes = 0, art = 0, row = 0;
	if (!ready(T, "test_hud.replay_console_keeps_its_holes_and_fluff", TERRAN01)) return;
	og = terran01(T);
	og->g->w->replay = 1; /* before the console is made: nconsole.pcx and the replay's fluff list */
	H = with_hud(T, og, 640, 480);
	frame(H, 640, 480, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	c = H->hud.canvas;
	s = &H->ui->console;
	kp_t_ok(T, s->pixels != NULL && s->w == 640 && s->h == 480, "nconsole.pcx");
	if (s->pixels == NULL || s->w != 640 || s->h != 480) return;
	for (x = 130; x <= 137; x++) {
		if (s->pixels[315 * 640 + x] != 0) continue;
		art++;
		holes += alpha_at(c, x, 315) == 0;
	}
	kp_t_ok(T, art > 0 && holes == art, "the console's holes in the minimap's box are the game's: %d of %d", holes, art);
	for (x = 416; x <= 479; x++) {
		uint8_t v = s->pixels[388 * 640 + x];
		row += v != 0 && index_at(c, x, 388) == v;
	}
	kp_t_eq(T, row, 64, "the menu button's first row is the console's");
	kp_t_ok(T, H->ui->fluff_list == 3, "the replay's fluff list");
	kp_t_ok(T, H->ui->console_whole, "nconsole.pcx's HD art is one picture, every group's frame 0");
}

static int chars_seen;
static uint16_t char_seen;

static void see_char(KpUi *ui, KpUiEvent *e)
{
	(void)ui;
	chars_seen++;
	char_seen = e->key;
}

/* Outside an edit box a key is one hotkey, however many characters its text event brings (a layout's ligature, an IME's
 * commit); the ASCII among them keep their own (ADR 0016). */
static void one_key_is_one_hotkey(KpT *T)
{
	Hud *H;
	if (!ready(T, "test_hud.one_key_is_one_hotkey", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	H->ui->input.proc[KP_UI_CHAR] = see_char;
	chars_seen = 0;
	kp_hud_text_key(H->ui, "\321\217\321\217\321\217", 'Z');
	kp_t_eq(T, chars_seen, 1, "3 characters of one key");
	kp_t_eq(T, char_seen, 'z', NULL);
	kp_hud_text_key(H->ui, "\321\217x\321\217", 'Z');
	kp_t_eq(T, chars_seen, 3, "the key's letter once, the x");
	kp_t_eq(T, char_seen, 'x', NULL);
}

/* The SDL host gives the window a held key's press, its repeats and its release, and a modifier's release when its
 * other side is up (its key events carry the repeats and the sides), so what is left to test is what the window does
 * with them (kp_hud_key): the key's byte held through its press and repeats until its release, the modifier byte of the
 * virtual key, and a focus that goes with a key down forgets it (WM_ACTIVATEAPP: kp_ui_set_active). */
static void held_keys_reach_the_window_at_their_repeats(KpT *T)
{
	Hud *H;
	KpUi *ui;
	if (!ready(T, "test_hud.held_keys_reach_the_window_at_their_repeats", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	kp_hud_key(ui, 1, 'A', 0);
	kp_t_eq(T, ui->input.vk['A'], 1, "the press");
	kp_hud_key(ui, 1, 'A', 1);
	kp_t_eq(T, ui->input.vk['A'], 1, "a repeat");
	kp_hud_key(ui, 0, 'A', 0);
	kp_t_eq(T, ui->input.vk['A'], 0, "the release");
	kp_hud_key(ui, 1, 0x10, 0);
	kp_t_eq(T, ui->input.keys[0], 1, "Shift's byte");
	kp_t_eq(T, ui->input.vk[0x10], 1, NULL);
	kp_hud_key(ui, 0, 0x10, 0);
	kp_t_eq(T, ui->input.keys[0], 0, "Shift's release");
	kp_t_eq(T, ui->input.vk[0x10], 0, NULL);
	/* the focus goes with Shift down, and its release never comes */
	kp_hud_key(ui, 1, 0x10, 0);
	kp_ui_set_active(ui, 0);
	kp_ui_set_active(ui, 1);
	kp_t_eq(T, ui->input.keys[0], 0, "after the focus: the Shift held before it is forgotten");
	kp_t_eq(T, ui->input.vk[0x10], 0, NULL);
	kp_hud_key(ui, 1, 0x10, 0);
	kp_t_eq(T, ui->input.keys[0], 1, "a new press");
	kp_hud_key(ui, 0, 0x10, 0);
	kp_t_eq(T, ui->input.keys[0], 0, "and its release");
}

/* The window's character of a key follows its WM_KEYDOWN only when the pump translates it (no accelerator took the
 * key, no dialog closed on it: 0x6ce660), and only for the keys TranslateMessage gives a character of their own:
 * Enter's opens the message line, a letter's press brings none (the host's text does), and the Escape that closes a
 * credits screen over the line (its press: the credits dialog's handler 0x4149f0) leaves the line open, which a second
 * Escape's character closes. (No ACCL table takes one of the four keys, so a dialog closed on the press is the pump's
 * only untranslated case.) */
static void key_characters_follow_translated_keys(KpT *T)
{
	Hud *H;
	KpUi *ui;
	const char *name = NULL;
	char found[KP_UI_ESTABLISHING_NAME];
	const uint8_t *text;
	int32_t edit, credits;
	uint16_t mission;
	if (!ready(T, "test_hud.key_characters_follow_translated_keys", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	kp_hud_key(ui, 1, 0x0d, 0);
	kp_hud_key(ui, 0, 0x0d, 0);
	kp_t_ok(T, ui->hud.textbox_mode != 0, "the translated Enter's character 13 opens the message line");
	edit = child_of(ui, ui->hud.textbox, 6);
	kp_t_ok(T, edit >= 0, "the message line's edit control");
	kp_hud_key(ui, 1, 'A', 0);
	kp_hud_key(ui, 0, 'A', 0);
	text = kp_ui_edit_buffer(ui, edit);
	kp_t_eq_str(T, text ? (const char *)text : "(none)", "", "a letter's press brings no character");
	for (mission = 1; mission < 64 && name == NULL; mission++) name = kp_ui_establishing_text(ui, mission, 0, found);
	kp_t_ok(T, name != NULL, "an establishing text");
	credits = kp_ui_credits_open(ui, name);
	kp_t_ok(T, credits >= 0 && ui->open == credits, "the credits screen over the console");
	kp_hud_key(ui, 1, 0x1b, 0);
	kp_hud_key(ui, 0, 0x1b, 0);
	kp_t_ok(T, ui->credits.done && ui->open != credits, "Escape closed the credits");
	kp_t_ok(T, ui->hud.textbox_mode != 0, "no character after the key the credits closed on: the line stays open");
	kp_hud_key(ui, 1, 0x1b, 0);
	kp_hud_key(ui, 0, 0x1b, 0);
	kp_t_eq(T, ui->hud.textbox_mode, 0, "the next Escape's character closes the line");
}

/* A gesture keeps the coordinates of where it began on a wide screen: a drag the minimap holds goes on in its
 * coordinates off the panel (above the minimap: its top row, the view at the map's top), and a click on a text line
 * over the game view reaches the game (the text is not the console's art). */
static void wide_gestures_keep_their_panel(KpT *T)
{
	Hud *H;
	Frame f;
	Input r;
	const KpUiControl *k;
	int32_t minimap, px = 0, py = 0, x, y, hx = -1, hy = -1;
	if (!ready(T, "test_hud.wide_gestures_keep_their_panel", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	f = frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	minimap = dialog_of(H->ui, "rez\\minimap.bin", 0);
	kp_t_ok(T, minimap >= 0 && kp_canvas_place(H->hud.canvas, minimap, &px, &py), "the minimap placed");
	k = &H->ui->controls[minimap];
	x = px + 70 - k->left; /* the minimap image's bottom rows: the view at the map's bottom */
	y = py + 470 - k->top;
	input(H, MOUSE_MOVE, x, y, f.x, f.y);
	r = input(H, LEFT_DOWN, x, y, f.x, f.y);
	kp_t_ok(T, r.moved && r.y > 0, "the press moved the view down");
	y = py + (k->top - 30) - k->top; /* off the panel, above it */
	r = input(H, MOUSE_MOVE, x, y, f.x, r.y);
	kp_t_ok(T, r.moved, "the drag above the minimap moves the view");
	kp_t_eq(T, r.y, 0, "the drag above the minimap: its top row");
	input(H, LEFT_UP, x, y, f.x, 0);
	/* a text line over the game view: a press on one of its pixels starts the drag box */
	hud_event(H, KP_EVENT_ERROR, H->g->local_player, 1, 0);
	frame(H, 1280, 720, 1032, 0, NO_CURSOR, CAMERA(0, 0));
	for (y = 0; y < H->hud.canvas->arrangement.top && hx < 0; y++) {
		for (x = 0; x < 1280; x++) {
			if (alpha_at(H->hud.canvas, x, y) == OVERLAY_A) {
				hx = x;
				hy = y;
				break;
			}
		}
	}
	kp_t_ok(T, hx >= 0, "the error line drawn");
	input(H, MOUSE_MOVE, hx, hy, 0, 0);
	input(H, LEFT_DOWN, hx, hy, 0, 0);
	kp_t_eq(T, H->ui->cursor, 9, "the drag box from the text line's pixel");
	input(H, LEFT_UP, hx, hy, 0, 0);
}

/* The game screen's drawing after the fog (its layer's callback 0x445ea0) on the canvas: the drag box while the
 * button is down (DrawDragBox 0x4bcc40) and the command marker while it shows (DrawCommandMarker 0x418be0: the marker
 * sprite is hidden, so the world's draw list leaves it out), both gone once they end. */
static void drag(KpT *T, Hud *H, int64_t cx, int64_t cy)
{
	input(H, LEFT_DOWN, 100, 60, cx, cy);
	input(H, MOUSE_MOVE, 300, 200, cx, cy);
	frame(H, 1280, 720, 1048, 0, CURSOR(300, 200), CAMERA(cx, cy));
	kp_t_eq(T, alpha_at(H->hud.canvas, 100, 60), OVERLAY_A, "a box again");
}

static void canvas_draws_the_drag_box_and_the_command_marker(KpT *T)
{
	KpOracleGame *og;
	KpRunner *run;
	Hud *H;
	Frame f;
	const KpCanvas *c;
	uint8_t held[3];
	int64_t step;
	if (!ready(T, "test_hud.canvas_draws_the_drag_box_and_the_command_marker", TERRAN01)) return;
	og = terran01(T);
	run = runner(T, og->g);
	H = with_hud(T, og, 1280, 720);
	f = frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	c = H->hud.canvas;
	input(H, MOUSE_MOVE, 100, 60, f.x, f.y);
	input(H, LEFT_DOWN, 100, 60, f.x, f.y);
	input(H, MOUSE_MOVE, 300, 200, f.x, f.y);
	frame(H, 1280, 720, 1032, 0, CURSOR(300, 200), CAMERA(f.x, f.y));
	kp_t_eq(T, alpha_at(c, 100, 60), OVERLAY_A, "the box's corner");
	kp_t_eq(T, alpha_at(c, 200, 60), OVERLAY_A, "its top edge");
	kp_t_eq(T, alpha_at(c, 300, 130), OVERLAY_A, "its right edge");
	kp_t_eq(T, alpha_at(c, 200, 130), 0, "inside: the world");
	kp_t_eq(T, index_at(c, 300, 200), index_at(c, 100, 60), "one colour");
	input(H, LEFT_UP, 300, 200, f.x, f.y);
	frame(H, 1280, 720, 1048, 0, CURSOR(300, 200), CAMERA(f.x, f.y));
	kp_t_eq(T, overlay_in(c, 100, 60, 300, 200), 0, "the box ends with the button");
	/* the focus goes while the button is down: no release comes (OnCaptureChanged 0x43f450) */
	drag(T, H, f.x, f.y);
	kp_hud_capture_lost(&H->hud);
	frame(H, 1280, 720, 1048, 0, CURSOR(300, 200), CAMERA(f.x, f.y));
	kp_t_eq(T, overlay_in(c, 100, 60, 300, 200), 0, "the box ends with the window's mouse");
	kp_t_eq(T, H->hud.buttons, 0, "no button down");
	/* the mouse state says no button while a box is on: the game screen's draw ends it (DrawDragBox 0x4bcc40) */
	drag(T, H, f.x, f.y);
	memcpy(held, H->ui->input.keys, sizeof held);
	kp_ui_set_keys(H->ui, held[0], held[1], held[2], 0);
	frame(H, 1280, 720, 1048, 0, CURSOR(300, 200), CAMERA(f.x, f.y));
	kp_t_eq(T, overlay_in(c, 100, 60, 300, 200), 0, "the box ends with no button down");
	kp_ui_set_keys(H->ui, held[0], held[1], held[2], H->hud.buttons);
	frame(H, 1280, 720, 1048, 0, CURSOR(300, 200), CAMERA(f.x, f.y));
	kp_t_eq(T, overlay_in(c, 100, 60, 300, 200), 0, "ended, not hidden: the button again shows no box");
	input(H, LEFT_UP, 300, 200, f.x, f.y);
	/* the marker at a map point of the view (MovePlacementCursor 0x417ad0) */
	kp_mark_target(og->g, f.x + 400, f.y + 150, 0);
	frame(H, 1280, 720, 1064, 0, CURSOR(300, 200), CAMERA(f.x, f.y));
	kp_t_ok(T, overlay_in(c, 400 - 20, 150 - 16, 400 + 20, 150 + 16) > 50, "the marker drawn around its point");
	for (step = 2; step <= 40; step++) kp_runner_to(run, step); /* its animation ends (opcode 0x2d clears its byte) */
	frame(H, 1280, 720, 1080, 0, CURSOR(300, 200), CAMERA(f.x, f.y));
	kp_t_eq(T, overlay_in(c, 400 - 20, 150 - 16, 400 + 20, 150 + 16), 0, "the marker gone");
}

/* A click on a lone producer of the local player's shows its rally point (FlashRallyPoint 0x41b250 behind
 * IsRallyProducer 0x429250): the marker moves to the point (HighlightRightClickTarget 0x47fc10); a rally point on the
 * producer's own position shows nothing. */
static void click(Hud *H, int64_t px, int64_t py, int64_t cx, int64_t cy, uint32_t now)
{
	input(H, MOUSE_MOVE, px, py, cx, cy);
	input(H, LEFT_DOWN, px, py, cx, cy);
	input(H, LEFT_UP, px, py, cx, cy);
	frame(H, 1280, 720, now, 0, CURSOR(px, py), CAMERA(cx, cy));
}

static void click_on_a_producer_flashes_its_rally_point(KpT *T)
{
	KpGame *g;
	Hud *H;
	int64_t n, cc = 0, x, y, max_y, cx, cy, px, py, rx, ry;
	if (!ready(T, "test_hud.click_on_a_producer_flashes_its_rally_point", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	for (n = 1; n <= KP_UNITS && cc == 0; n++) {
		if (g->u.type[n] == COMMAND_CENTER && g->u.owner[n] == g->local_player && g->u.hp[n] > 0) cc = n;
	}
	kp_t_ok(T, cc != 0, "a command center of the local player's");
	x = g->u.x[cc];
	y = g->u.y[cc];
	max_y = g->map_h_px - 12 * 32 - (640 - 400) + 8; /* the wide view's scroll limit */
	cx = x - 400;
	cy = min64(y - 250, max_y - max_y % 8);
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(0, 0)); /* the start location's view first */
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(cx, cy));
	px = x - cx; /* the producer on the canvas */
	py = y - cy;
	rx = px + 150;
	ry = py;
	kp_t_ok(T, px > 0 && rx < 1280 && py > 0 && py < 400, "the producer and its rally point in the view");
	g->u.rally_x[cc] = x;
	g->u.rally_y[cc] = y;
	click(H, px, py, cx, cy, 1032);
	kp_t_eq(T, g->local_selection[0], cc, "the producer selected");
	kp_t_eq(T, overlay_in(H->hud.canvas, rx - 20, ry - 16, rx + 20, ry + 16), 0, "a rally point on the producer: no marker");
	g->u.rally_x[cc] = x + 150;
	g->u.rally_y[cc] = y;
	click(H, px, py, cx, cy, 1048);
	kp_t_ok(T, overlay_in(H->hud.canvas, rx - 20, ry - 16, rx + 20, ry + 16) > 50, "the marker at the rally point");
}

/* The music's toggle (40038, ToggleMusicMute 0x49ec00 into ApplyVolumeOptions 0x49ea60) silences and closes the
 * stream (CloseMusic 0x46f290), and back on plays the current track again (ResumeMusic 0x46f160); the game's end
 * stops the music (EndGame 0x443db0: StopAllSoundsAndMusic 0x49db40), so the next screen's track starts. */
enum { MUSIC = 3, MUSIC_VOLUME = 4, MUSIC_STOP = 5, SILENT = -10000 };

static int music(KpUi *ui, KpUiSoundCommand *out, int max)
{
	KpUiSoundCommand c[KP_UI_SOUND_COMMANDS];
	size_t n = kp_ui_take_sound_commands(ui, c, KP_UI_SOUND_COMMANDS), k;
	int count = 0;
	for (k = 0; k < n; k++) {
		if (c[k].channel == -1 && c[k].type >= MUSIC && c[k].type <= MUSIC_STOP && count < max) out[count++] = c[k];
	}
	return count;
}

static void music_stops_with_its_option_and_the_game(KpT *T)
{
	Hud *H;
	KpUi *ui;
	KpUiSoundCommand m[16];
	uint16_t track;
	int n;
	if (!ready(T, "test_hud.music_stops_with_its_option_and_the_game", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	ui->sound.device = 1;
	ui->sound.effects = 50;
	n = music(ui, m, 16);
	kp_t_eq(T, n, 1, "the game's track");
	kp_t_eq(T, m[0].type, MUSIC, NULL);
	track = m[0].sound;
	kp_t_ui_input(ui, COMMAND, 40038, 0);
	n = music(ui, m, 16);
	kp_t_eq(T, n, 2, "off: two commands");
	kp_t_eq(T, m[0].type, MUSIC_VOLUME, NULL);
	kp_t_eq(T, m[0].volume, SILENT, "the silence");
	kp_t_eq(T, m[1].type, MUSIC_STOP, "the stream closed");
	kp_t_ui_input(ui, COMMAND, 40038, 0);
	n = music(ui, m, 16);
	kp_t_ok(T, n >= 1 && m[0].type == MUSIC, "on: the stream opens again (the volume waits for it)");
	kp_t_eq(T, m[0].sound, track, "the same track");
	kp_ui_end_game(ui);
	n = music(ui, m, 16);
	kp_t_eq(T, n, 1, "the game's end");
	kp_t_eq(T, m[0].type, MUSIC_STOP, "stops the music");
}

/* A track whose file is not there yet (the web's music group, fetched after the interface began) plays nothing and is
 * remembered: its lengths given again, kp_ui_music_again starts it; a track stopped meanwhile stays stopped. */
static void music_whose_file_comes_later_starts_then(KpT *T)
{
	Hud *H;
	KpUi *ui;
	KpUiSoundCommand m[16];
	uint32_t lengths[KP_UI_MUSIC_TRACKS];
	uint16_t track;
	int n;
	if (!ready(T, "test_hud.music_whose_file_comes_later_starts_then", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	ui->sound.device = 1;
	n = music(ui, m, 16);
	kp_t_eq(T, n, 1, "the game's track");
	track = m[0].sound;
	kp_ui_end_game(ui);
	(void)music(ui, m, 16);
	memcpy(lengths, ui->music.length_ms, sizeof lengths);
	memset(ui->music.length_ms, 0, sizeof ui->music.length_ms);
	kp_ui_music_play(ui, track);
	kp_t_eq(T, music(ui, m, 16), 0, "no file: nothing plays");
	kp_ui_music_again(ui);
	kp_t_eq(T, music(ui, m, 16), 0, "still no file");
	memcpy(ui->music.length_ms, lengths, sizeof lengths);
	kp_ui_music_again(ui);
	n = music(ui, m, 16);
	kp_t_ok(T, n >= 1 && m[0].type == MUSIC && m[0].sound == track, "its file came: the track starts");
	kp_t_ok(T, ui->music.open && !ui->music.absent, NULL);
	kp_ui_music_again(ui);
	kp_t_eq(T, music(ui, m, 16), 0, "once");
	/* stopped while its file was not there */
	kp_ui_music_stop(ui);
	(void)music(ui, m, 16);
	memset(ui->music.length_ms, 0, sizeof ui->music.length_ms);
	kp_ui_music_play(ui, track);
	kp_ui_music_stop(ui);
	memcpy(ui->music.length_ms, lengths, sizeof lengths);
	kp_ui_music_again(ui);
	kp_t_eq(T, music(ui, m, 16), 0, "a track stopped meanwhile stays stopped");
}

/* The Center View trigger's camera pan (StartCameraPan 0x49be10) to a location by the map's bottom right corner: its
 * target, made for the original's 640 x 400 view, lies past a wider view's scroll limits; the pan reaches the view's
 * own target (the location at the view's centre, within the limits), its arrival releases the trigger's wait, and
 * after EndCameraPan 0x49be50 the keys scroll the map again. The original's view keeps the trigger's target. */
typedef struct {
	int steps, moved;
	int64_t x, y;
} Pan;

static Pan pan(KpUi *ui, int64_t tx, int64_t ty, int32_t w, int32_t h, int32_t sx, int32_t sy)
{
	Pan p;
	int k;
	memset(&p, 0, sizeof p);
	kp_ui_set_view(ui, w, h);
	kp_ui_set_screen(ui, sx, sy);
	kp_ui_take_release(ui);
	game_event(ui, KP_EVENT_CAMERA, tx, ty, KP_CAMERA_PAN);
	for (k = 1; k <= 400; k++) {
		kp_ui_update_scroll(ui, 320, 240);
		if (kp_ui_take_release(ui)) {
			p.steps = k;
			p.moved = kp_hud_take_camera(ui, &p.x, &p.y);
			return p;
		}
	}
	return p;
}

static void camera_pan_arrives_in_a_wide_view(KpT *T)
{
	Hud *H;
	KpUi *ui;
	KpGame *g;
	Pan p;
	int64_t tx, ty, bottom, left = 0, ex = 0, ey = 0;
	int k, moved;
	if (!ready(T, "test_hud.camera_pan_arrives_in_a_wide_view", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	g = H->g;
	tx = g->map_w_px - 641; /* TrigActCenterView 0x4b6350's clamp at the corner */
	ty = g->map_h_px - 401;
	p = pan(ui, tx, ty, 1280, 640, 0, 0);
	kp_t_ok(T, p.steps != 0 && p.moved, "the wide view's pan arrives and releases the trigger's wait");
	kp_t_eq(T, p.x, (g->map_w_px - 1280) - (g->map_w_px - 1280) % 8, "at the view's right limit");
	bottom = g->map_h_px - 12 * 32 - (640 - 400) + 8; /* InitScreenScroll's limit for the taller view */
	kp_t_eq(T, p.y, bottom - bottom % 8, "at the view's bottom limit");
	game_event(ui, KP_EVENT_CAMERA, 0, 0, KP_CAMERA_END); /* the trigger's next run: EndCameraPan */
	kp_t_ui_input(ui, KEY_DOWN, 0x25, 0);
	for (k = 0; k < 20; k++) kp_ui_update_scroll(ui, 320, 240);
	kp_t_ui_input(ui, KEY_UP, 0x25, 0);
	moved = kp_hud_take_camera(ui, &left, &ey);
	kp_t_ok(T, moved && left < p.x, "the keys scroll the map again");
	p = pan(ui, tx, ty, 640, 400, 0, 0);
	kp_t_ok(T, p.steps != 0 && p.moved, "the original's view's pan arrives");
	kp_t_eq(T, p.x, tx - tx % 8, "at the trigger's target");
	kp_t_eq(T, p.y, ty - ty % 8, NULL);
	/* a view whose sizes are no multiples of 8 (a browser window's), scrolled by the keys to its limits: the limits
	 * keep the original's 8-pixel grid (the pan's steps are 8 pixels or more), so the pan from there arrives too */
	game_event(ui, KP_EVENT_CAMERA, 0, 0, KP_CAMERA_END);
	kp_ui_set_view(ui, 1283, 643);
	kp_ui_set_screen(ui, 0, 0);
	kp_t_ui_input(ui, KEY_DOWN, 0x23, 0); /* End: down and left; then Page Down: down and right */
	for (k = 0; k < 400; k++) kp_ui_update_scroll(ui, 320, 240);
	kp_t_ui_input(ui, KEY_UP, 0x23, 0);
	kp_t_ui_input(ui, KEY_DOWN, 0x22, 0);
	for (k = 0; k < 400; k++) kp_ui_update_scroll(ui, 320, 240);
	kp_t_ui_input(ui, KEY_UP, 0x22, 0);
	kp_t_ok(T, kp_hud_take_camera(ui, &ex, &ey), "the keys moved the view");
	kp_t_eq(T, ex % 8, 0, "the right limit on the 8-pixel grid");
	kp_t_eq(T, ey % 8, 0, "the bottom limit on the 8-pixel grid");
	kp_t_ok(T, ex > g->map_w_px - 1283 - 8 && ey > g->map_h_px - 12 * 32 - 243 + 8 - 8, "at the limits");
	p = pan(ui, tx, ty, 1283, 643, (int32_t)ex, (int32_t)ey);
	kp_t_ok(T, p.steps != 0, "the pan from the limits arrives and releases the trigger's wait");
}

/* The rows the Down key scrolls the view in 6 calls of UpdateMapScroll from the map's top left. */
static int64_t key_scroll_rows(KpUi *ui)
{
	int64_t x = 0, y = 0;
	int k;
	kp_ui_set_screen(ui, 0, 0);
	(void)kp_hud_take_camera(ui, &x, &y);
	kp_t_ui_input(ui, KEY_DOWN, 0x28, 0);
	for (k = 0; k < 6; k++) kp_ui_update_scroll(ui, 320, 240);
	kp_t_ui_input(ui, KEY_UP, 0x28, 0);
	kp_ui_update_scroll(ui, 320, 240); /* no key, no edge: the step back at 0 */
	return kp_hud_take_camera(ui, &x, &y) ? y : 0;
}

/* UpdateMapScroll 0x49bf10 takes the options' multiplayer scroll speeds 0x6d314c, 0x6d3150 under the multiplayer byte
 * 0x672664 (the registry's m_mscroll, m_kscroll), the single player's 0x6d3134, 0x6d3138 otherwise. */
static void multiplayer_scrolls_by_its_own_speeds(KpT *T)
{
	Hud *H;
	KpUi *ui;
	int64_t fast, slow;
	if (!ready(T, "test_hud.multiplayer_scrolls_by_its_own_speeds", TERRAN01)) return;
	H = with_hud(T, terran01(T), 640, 480);
	ui = H->ui;
	kp_ui_set_view(ui, 640, 400);
	ui->key_scroll_speed = 6;
	ui->multi_key_scroll_speed = 0;
	fast = key_scroll_rows(ui);
	ui->key_scroll_speed = 0;
	slow = key_scroll_rows(ui);
	kp_t_ok(T, fast > slow && slow > 0, "a single player's game by its key speed: %d, %d", (int)fast, (int)slow);
	ui->multi_key_scroll_speed = 6;
	kp_t_eq(T, key_scroll_rows(ui), slow, "the multiplayer speed unused out of multiplayer");
	H->g->setup.multiplayer = 1;
	kp_t_eq(T, key_scroll_rows(ui), fast, "a multiplayer game by the multiplayer key speed");
	ui->multi_key_scroll_speed = 0;
	ui->key_scroll_speed = 6;
	kp_t_eq(T, key_scroll_rows(ui), slow, "the single player's unused in multiplayer");
	kp_t_ok(T, kp_ui_scroll_speed(ui, 0) == &ui->multi_mouse_scroll_speed, "the mouse's too");
	H->g->setup.multiplayer = 0;
	kp_t_ok(T, kp_ui_scroll_speed(ui, 0) == &ui->mouse_scroll_speed, "the single player's mouse speed");
}

/* The interface's pending ends of the trigger waits that a save keeps (kp_session.h's PRES): a trigger portrait's
 * milliseconds left and a camera pan's arrival; after a load replaced the game they end without releasing its waits. */
static void pending_releases_reach_the_save(KpT *T)
{
	Hud *H;
	KpUi *ui;
	KpGame *g;
	uint32_t now = 1016, ms = 0;
	int64_t marine;
	int camera = 0, portrait, released = 0, k;
	if (!ready(T, "test_hud.pending_releases_reach_the_save", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	g = H->g;
	frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(0, 0));
	portrait = kp_ui_pending_releases(ui, &ms, &camera);
	kp_t_ok(T, !portrait && !camera, "none at the start");
	for (marine = 1; marine <= KP_UNITS && g->u.sprite[marine] == -1; marine++) {
	}
	kp_t_ok(T, marine <= KP_UNITS, "a unit");
	game_event(ui, KP_EVENT_PORTRAIT, g->u.type[marine], 3000, 0); /* TrigActTalkingPortrait: the wait's end in 3 s */
	game_event(ui, KP_EVENT_CAMERA, g->map_w_px - 641, g->map_h_px - 401, KP_CAMERA_PAN);
	now += 1000;
	frame(H, 1280, 720, now, 0, NO_CURSOR, KEEP);
	portrait = kp_ui_pending_releases(ui, &ms, &camera);
	kp_t_ok(T, portrait && ms > 1900 && ms <= 2000, "the portrait's time left: %u", (unsigned)ms);
	kp_t_ok(T, camera, "the pan's arrival");
	kp_ui_game_loaded(ui); /* a load */
	portrait = kp_ui_pending_releases(ui, &ms, &camera);
	kp_t_ok(T, !portrait && !camera, "forgotten");
	for (k = 0; k < 100; k++) {
		Frame f;
		now += 100;
		f = frame(H, 1280, 720, now, 0, CURSOR(640, 360), KEEP);
		released = released || f.released;
		kp_ui_update_scroll(ui, 320, 240);
		released = released || kp_ui_take_release(ui);
	}
	kp_t_ok(T, !released, "nothing releases the loaded game's waits");
}

/* A loaded save's pending ends of its trigger waits (the save's PRES): the pan's arrival releases the wait in the load's
 * frame, the portrait's end after its milliseconds left, each once; a save made again keeps the portrait's time. */
static void a_load_restores_the_pending_releases(KpT *T)
{
	Hud *H;
	KpUi *ui;
	Frame f;
	uint32_t now = 1016, ms = 0;
	int camera = 0, k, released = 0;
	if (!ready(T, "test_hud.a_load_restores_the_pending_releases", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(0, 0));
	kp_ui_game_loaded(ui);
	kp_ui_restore_releases(ui, 0, 0, 1);
	f = frame(H, 1280, 720, now += 16, 0, NO_CURSOR, KEEP);
	kp_t_ok(T, f.released, "the pan's arrival in the load's frame");
	f = frame(H, 1280, 720, now += 16, 0, NO_CURSOR, KEEP);
	kp_t_ok(T, !f.released, "once");
	kp_ui_game_loaded(ui);
	kp_ui_restore_releases(ui, 1, 500, 0);
	kp_t_ok(T, kp_ui_pending_releases(ui, &ms, &camera) && ms <= 500 && ms > 400 && !camera,
		"a save made again keeps the portrait's time: %u", (unsigned)ms);
	f = frame(H, 1280, 720, now += 100, 0, NO_CURSOR, KEEP);
	kp_t_ok(T, !f.released, "the portrait's time not over");
	for (k = 0; k < 10; k++) {
		f = frame(H, 1280, 720, now += 100, 0, NO_CURSOR, KEEP);
		released += f.released;
	}
	kp_t_eq(T, released, 1, "the portrait's end releases the wait once");
	kp_ui_game_loaded(ui);
	kp_ui_restore_releases(ui, 1, 0, 0);
	f = frame(H, 1280, 720, now += 16, 0, NO_CURSOR, KEEP);
	kp_t_ok(T, f.released, "a portrait with no time left: at once");
	k = ui->portrait.control;
	ui->portrait.control = -1; /* no portrait whose timer could end the wait */
	kp_ui_game_loaded(ui);
	kp_ui_restore_releases(ui, 1, 500, 0);
	f = frame(H, 1280, 720, now += 16, 0, NO_CURSOR, KEEP);
	ui->portrait.control = k;
	kp_t_ok(T, f.released, "no portrait control: the wait ends at once, not never");
}

/* A load starts the resource panel's animated counts from 0, as the original's console made after the load does
 * (CreateResourceDialog 0x4a78f0), not from the game's before the load. */
static void a_load_starts_the_resource_counts(KpT *T)
{
	Hud *H;
	if (!ready(T, "test_hud.a_load_starts_the_resource_counts", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	H->ui->hud.shown_minerals = 3000;
	H->ui->hud.shown_gas = 700;
	kp_ui_game_loaded(H->ui);
	kp_t_ok(T, H->ui->hud.shown_minerals == 0 && H->ui->hud.shown_gas == 0, "from 0: %d, %d",
		(int)H->ui->hud.shown_minerals, (int)H->ui->hud.shown_gas);
}

/* The SCV's build card by its hotkeys (B, then R or S) as kp_ui's events, each press released by the frames after it
 * (SchedulePressRelease 0x4c3570). */
typedef struct {
	Hud *H;
	uint32_t now;
	int idle; /* the pump's idle event before each frame */
} Keys;

static void key_frames(Keys *k)
{
	int n;
	for (n = 0; n < 3; n++) {
		k->now += 300;
		if (k->idle) kp_t_ui_idle(k->H->ui);
		frame(k->H, 1280, 720, k->now, 0, CURSOR(600, 300), KEEP);
	}
}

static void keys(Keys *k, const uint16_t (*list)[2], int count)
{
	int n;
	for (n = 0; n < count; n++) {
		type_key(k->H->ui, list[n][0], list[n][1]);
		key_frames(k);
	}
}

static const uint16_t KEY_B[1][2] = { { 66, 98 } };
static const uint16_t KEY_M[1][2] = { { 77, 109 } };
static const uint16_t KEYS_BR[2][2] = { { 66, 98 }, { 82, 114 } };
static const uint16_t KEYS_BRR[3][2] = { { 66, 98 }, { 82, 114 }, { 82, 114 } };

/* A load during a placement (ResetPerGameState 0x444230, InitPlacementLayers 0x47d000): the placement closes with its
 * ghosts on the Geysers, and the interface leaves the mode. */
static int ghosts(KpGame *g, const int64_t *geysers, int count)
{
	const KpImages *w = g->w;
	int k, n = 0;
	for (k = 0; k < count; k++) {
		int32_t i = w->spr.images[g->u.sprite[geysers[k]]].head;
		while (i != -1) {
			n += w->img.id[i] == PLACEMENT_GHOST;
			i = w->img.next[i];
		}
	}
	return n;
}

static void a_load_ends_the_placement(KpT *T)
{
	Hud *H;
	KpGame *g;
	Keys k;
	int64_t scv, geysers[64], n;
	int count = 0;
	if (!ready(T, "test_hud.a_load_ends_the_placement", ADDON)) return;
	H = with_hud(T, kp_t_game(T, ADDON, 1, 0, NULL), 1280, 720);
	g = H->g;
	scv = own_unit(g, 0, SCV, 0);
	for (n = 1; n <= KP_UNITS; n++) {
		if (g->u.sprite[n] != -1 && g->u.type[n] == GEYSER && count < 64) geysers[count++] = n;
	}
	kp_t_ok(T, scv != 0 && count > 0, "an SCV and the Geysers");
	g->players.minerals[g->local_player] = 1000;
	kp_select_locally(g, &scv, 1);
	memset(&k, 0, sizeof k);
	k.H = H;
	k.now = 1316;
	frame(H, 1280, 720, k.now, 1, CURSOR(600, 300), CAMERA(0, 0));
	keys(&k, KEYS_BRR, 3); /* B, then R twice: the build card shows by the first R, the second starts the placement */
	kp_t_eq(T, ghosts(g, geysers, count), count, "the placement's ghosts on the Geysers");
	kp_ui_game_loaded(H->ui);
	k.now += 300;
	frame(H, 1280, 720, k.now, 0, CURSOR(600, 300), KEEP);
	kp_t_eq(T, ghosts(g, geysers, count), 0, "the load ends the placement and its ghosts");
	kp_t_ok(T, !kp_ui_game_view_active(H->ui), "and the preview");
}

/* A loaded save's view (LoadGameFromSave 0x499890's SetScreenPosition 0x40b450): the next frame's camera whatever
 * the host's was, clamped to the map and aligned to 8 pixels. */
static void a_load_places_the_saved_view(KpT *T)
{
	Hud *H;
	Frame f;
	int64_t x = 301, y = 403;
	uint32_t now = 1016;
	if (!ready(T, "test_hud.a_load_places_the_saved_view", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(0, 0));
	kp_ui_game_loaded(H->ui);
	kp_hud_place_camera(&H->hud, &x, &y);
	kp_t_ok(T, x == 296 && y == 400, "aligned to 8 pixels: %lld, %lld", (long long)x, (long long)y);
	f = frame(H, 1280, 720, now += 16, 0, NO_CURSOR, CAMERA(0, 0)); /* the host's camera still the view before */
	kp_t_ok(T, f.moved && f.x == 296 && f.y == 400, "the saved view: moved %d to %lld, %lld", f.moved, (long long)f.x,
		(long long)f.y);
	f = frame(H, 1280, 720, now += 16, 0, NO_CURSOR, CAMERA(296, 400));
	kp_t_ok(T, !f.moved && f.x == 296 && f.y == 400, "once");
	x = y = 1 << 20;
	kp_hud_place_camera(&H->hud, &x, &y);
	kp_t_ok(T, x == H->g->map_w_px - H->ui->view_w && y < H->g->map_h_px && y > 0, "clamped to the map: %lld, %lld",
		(long long)x, (long long)y);
}

static int lines_shown(const KpUi *ui)
{
	int k;
	for (k = 0; k < KP_UI_LINES; k++) {
		if (ui->lines.text[k][0] != 0) return 1;
	}
	return 0;
}

/* A load's minimap shows the loaded game at once (its console made after the load in the original), not the game before
 * it until the redraw timer: here every tile becomes seen and the minimap takes it in the load's frame. The game before's
 * text lines go with it (InitGameWorld 0x443790's ResetTextLines 0x46ae30). */
static void a_load_redraws_the_minimap(KpT *T)
{
	Hud *H;
	KpGame *g;
	KpUiMinimap *m;
	uint8_t *before;
	size_t n;
	int64_t k, hidden = (int64_t)1 << 8 | 1; /* the local player's not-explored and not-visible bits */
	uint32_t now = 1016;
	if (!ready(T, "test_hud.a_load_redraws_the_minimap", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	m = &H->ui->minimap;
	frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_ok(T, m->image != NULL, "the minimap's image");
	n = (size_t)m->w * (size_t)m->h;
	before = (uint8_t *)malloc(n);
	kp_t_ok(T, before != NULL, "out of memory");
	kp_t_defer(T, free, before);
	memcpy(before, m->image, n);
	hidden <<= g->local_player;
	for (k = 0; k < g->map_w * g->map_h; k++) g->terrain.tiles[k] &= (uint32_t)~hidden;
	g->minimap_terrain++;
	kp_ui_minimap_ping(H->ui, 64, 64, 0);
	kp_ui_lines_add(H->ui, (const uint8_t *)"before the load", 1, now + 10000, 0);
	frame(H, 1280, 720, now += 16, 0, NO_CURSOR, KEEP);
	kp_t_ok(T, lines_shown(H->ui), "a text line");
	kp_t_ok(T, memcmp(before, m->image, n) == 0, "the redraw timer has not come");
	kp_ui_game_loaded(H->ui);
	kp_t_ok(T, memcmp(before, m->image, n) != 0, "the loaded game's minimap at once");
	kp_t_ok(T, !m->pings[0].active, "without the game before's pings");
	kp_t_ok(T, !lines_shown(H->ui), "nor its text lines");
}

/* A right click on the command card's panel ends the command mode wherever the layout puts the panel (GameRightClick
 * 0x448eb0 at the card's rectangle 0x5033d0, CancelCommandMode 0x446050): a build card goes back to the selection's
 * own, then a placement ends, then the targeting. */
static void right_click(KpT *T, Keys *k, int32_t card)
{
	KpUi *ui = k->H->ui;
	const KpUiControl *b = NULL;
	int32_t c, px = 0, py = 0, x, y;
	kp_t_ok(T, kp_canvas_place(k->H->hud.canvas, card, &px, &py), "the card placed");
	/* on a shown button: an empty slot is the card dialog's own (DialogDefaultInteract 0x4c1470) */
	for (c = ui->controls[card].child; c >= 0; c = ui->controls[c].next) {
		b = &ui->controls[c];
		if ((b->flags & SHOWN) != 0 && b->id >= 1 && b->id <= 9) break;
	}
	kp_t_ok(T, c >= 0, "a shown button");
	x = px + half(b->left + b->right); /* the button's rectangle is the dialog's */
	y = py + half(b->top + b->bottom);
	input(k->H, MOUSE_MOVE, x, y, 0, 0);
	input(k->H, RIGHT_DOWN, x, y, 0, 0);
	input(k->H, RIGHT_UP, x, y, 0, 0);
	key_frames(k);
}

static void right_click_on_the_card_ends_the_mode(KpT *T)
{
	Hud *H;
	KpUi *ui;
	KpGame *g;
	Keys k;
	int64_t scv;
	int32_t card, own;
	if (!ready(T, "test_hud.right_click_on_the_card_ends_the_mode", ADDON)) return;
	H = with_hud(T, kp_t_game(T, ADDON, 1, 0, NULL), 1280, 720);
	ui = H->ui;
	g = H->g;
	scv = own_unit(g, 0, SCV, 0);
	kp_t_ok(T, scv != 0, "an SCV");
	g->players.minerals[g->local_player] = 1000;
	kp_select_locally(g, &scv, 1);
	memset(&k, 0, sizeof k);
	k.H = H;
	k.now = 1316;
	k.idle = 1; /* the pump's idle event: a hotkey's pressed button fires (SchedulePressRelease 0x4c3570) */
	frame(H, 1280, 720, k.now, 1, CURSOR(600, 300), CAMERA(0, 0));
	card = dialog_of(ui, "rez\\statbtn", 1);
	kp_t_ok(T, card >= 0 && H->hud.canvas->arrangement.layout == KP_LAYOUT_WIDE, "the wide layout's command card");
	own = ui->card.set;
	keys(&k, KEY_B, 1); /* B: the build card */
	kp_t_ok(T, ui->card.set != own, "the build card");
	/* the console art off the panels at the card rectangle's logical point: the logical screen's coordinates, not
	 * the card's (the wide layout's card lies elsewhere), and the normal mode's right click over the art does nothing */
	kp_ui_set_over_console(ui, 1);
	kp_t_ui_input(ui, MOUSE_MOVE, 560, 400);
	kp_t_ui_input(ui, RIGHT_DOWN, 560, 400);
	kp_t_ui_input(ui, RIGHT_UP, 560, 400);
	kp_t_ok(T, ui->card.set != own, "the console art's right click keeps the build card");
	right_click(T, &k, card);
	kp_t_eq(T, ui->card.set, own, "back to the selection's card");
	keys(&k, KEYS_BR, 2); /* B, R: the Refinery's placement */
	kp_t_ok(T, kp_ui_game_view_active(ui), "the placement");
	right_click(T, &k, card);
	kp_t_ok(T, !kp_ui_game_view_active(ui), "the placement ends");
	keys(&k, KEY_M, 1); /* M: the move's targeting */
	kp_t_ok(T, ui->input.targeting != 0, "the targeting");
	right_click(T, &k, card);
	kp_t_eq(T, ui->input.targeting, 0, "the targeting ends");
}

/* Portrait 82 (the Flag's) takes its sprite owner's colour (ShowPortrait 0x4a6f10, MapPlayerColor 0x41d560): 82 on
 * for the players' colours, 0x62 on for a colour of 8 or more. */
static int64_t portrait_of(Hud *H, int64_t flag, int64_t other, int32_t owner, uint32_t *now)
{
	KpGame *g = H->g;
	const KpUiPortrait *p = &H->ui->portrait;
	g->w->spr.owner[g->u.sprite[flag]] = owner;
	kp_select_locally(g, &other, 1);
	*now += 100;
	frame(H, 1280, 720, *now, 1, NO_CURSOR, CAMERA(0, 0));
	kp_select_locally(g, &flag, 1);
	*now += 100;
	frame(H, 1280, 720, *now, 1, NO_CURSOR, CAMERA(0, 0));
	return p->control >= 0 ? H->ui->controls[p->control].wuser : 0xffff;
}

static void flag_portrait_takes_its_owners_colour(KpT *T)
{
	Hud *H;
	int64_t flag, other;
	uint32_t now = 1016;
	if (!ready(T, "test_hud.flag_portrait_takes_its_owners_colour", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	flag = own_unit(H->g, 1, -1, 0);
	other = own_unit(H->g, 1, -1, 1);
	kp_t_ok(T, flag != 0 && other != 0, "two units of the local player's");
	kp_t_eq(T, kp_t_dat(T, H->og, "units", "portrait", FLAG), 82, NULL);
	H->g->u.type[flag] = FLAG;
	kp_t_eq(T, portrait_of(H, flag, other, 0, &now), 82, "player 1's colour");
	kp_t_eq(T, portrait_of(H, flag, other, 5, &now), 87, "player 6's colour");
	kp_t_eq(T, portrait_of(H, flag, other, 11, &now), 0x62 + 11, "a neutral colour's row");
}

/* The status panel's tooltip follows a new layout under a still mouse (RefreshStatusHoverTooltip 0x4a2b70): a
 * Marine's weapon slot hovered shows its tooltip, the Supply Depot's layout has no such slot and the tooltip goes. */
static void select_unit(Hud *H, int64_t n, uint32_t *now)
{
	kp_select_locally(H->g, &n, 1);
	*now += 100;
	frame(H, 1280, 720, *now, 1, NO_CURSOR, CAMERA(0, 0));
}

static void shown_children(const KpUi *ui, int32_t d, uint8_t *out)
{
	int32_t c;
	memset(out, 0, KP_UI_CONTROLS);
	for (c = ui->controls[d].child; c >= 0; c = ui->controls[c].next) out[c] = (ui->controls[c].flags & SHOWN) != 0;
}

static int tooltip_shown(KpUi *ui)
{
	int32_t x, y, w = 0, h = 0;
	const KpUiSurface *t = kp_ui_tooltip(ui, &x, &y, &w, &h);
	return t != NULL && w > 0 && h > 0 && w <= t->w && h <= t->h;
}

static void status_tooltip_follows_the_panels_layout(KpT *T)
{
	static uint8_t depot_shows[KP_UI_CONTROLS], marine_shows[KP_UI_CONTROLS];
	Hud *H;
	KpUi *ui;
	int64_t marine, depot;
	int32_t panel, c, slot = -1, px = 0, py = 0;
	uint32_t now = 1016;
	if (!ready(T, "test_hud.status_tooltip_follows_the_panels_layout", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	marine = own_unit(H->g, 1, MARINE, 0);
	depot = own_unit(H->g, 1, SUPPLY_DEPOT, 0);
	kp_t_ok(T, marine != 0 && depot != 0, "a Marine and a Supply Depot");
	panel = dialog_of(ui, "rez\\statdata.bin", 0);
	kp_t_ok(T, panel >= 0, "the status panel");
	select_unit(H, depot, &now);
	shown_children(ui, panel, depot_shows);
	select_unit(H, marine, &now);
	shown_children(ui, panel, marine_shows);
	kp_t_ok(T, kp_canvas_place(H->hud.canvas, panel, &px, &py), "the panel placed");
	for (c = ui->controls[panel].child; c >= 0 && slot < 0; c = ui->controls[c].next) {
		const KpUiControl *k = &ui->controls[c];
		if (!marine_shows[c] || depot_shows[c]) continue;
		input(H, MOUSE_MOVE, px + half(k->left + k->right), py + half(k->top + k->bottom), 0, 0);
		if (tooltip_shown(ui)) slot = c;
	}
	kp_t_ok(T, slot >= 0, "a slot of the Marine's with a tooltip, none of the Depot's");
	select_unit(H, depot, &now);
	kp_t_ok(T, !tooltip_shown(ui), "the Depot's layout: no tooltip under the still mouse");
}

/* The leaderboard's expansion (command 40053, Ctrl+R: ToggleLeaderboardExpanded 0x4a6260) hides the rows after the
 * first at once and shows them again. */
static int shown_count(const KpUi *ui, int32_t d)
{
	int32_t c;
	int n = 0;
	for (c = ui->controls[d].child; c >= 0; c = ui->controls[c].next) n += (ui->controls[c].flags & SHOWN) != 0;
	return n;
}

static void leaderboard_key_folds_its_rows(KpT *T)
{
	KpOracleGame *og;
	KpRunner *run;
	Hud *H;
	int32_t board;
	int64_t step;
	uint32_t now = 1016;
	int expanded, folded;
	if (!ready(T, "test_hud.leaderboard_key_folds_its_rows", OUTCOME)) return;
	og = kp_t_game(T, OUTCOME, 0, 0, NULL);
	run = runner(T, og->g);
	H = with_hud(T, og, 1280, 720);
	board = dialog_of(H->ui, "rez\\statlb.bin", 0);
	kp_t_ok(T, board >= 0, "the leaderboard");
	for (step = 2; step <= 40; step++) {
		kp_runner_to(run, step);
		now += 42;
		frame(H, 1280, 720, now, 1, NO_CURSOR, CAMERA(0, 0));
	}
	expanded = shown_count(H->ui, board);
	kp_t_ui_input(H->ui, COMMAND, 40053, 0);
	folded = shown_count(H->ui, board);
	kp_t_ok(T, folded < expanded, "folded: %d of %d controls shown", folded, expanded);
	kp_t_ui_input(H->ui, COMMAND, 40053, 0);
	kp_t_eq(T, shown_count(H->ui, board), expanded, "expanded again");
}

/* The trigger countdown (terran03's 30 minutes) is the resource panel's control -10 (SetCountdownText 0x4a7960): the
 * game's second pass formats it (UpdateCountdownText 0x4bde30, "m:ss" or "h:mm:ss"), a countdown at 0 hides it
 * (HideCountdownText 0x4a79a0). */
static const char *countdown_shown(KpT *T, Hud *H, int32_t panel, uint32_t *now)
{
	int32_t k;
	frame(H, 1280, 720, *now += 42, 1, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, *now += 42, 1, NO_CURSOR, CAMERA(0, 0));
	k = child_of(H->ui, panel, -10);
	kp_t_ok(T, k >= 0, "the countdown's control");
	return (H->ui->controls[k].flags & SHOWN) != 0 ? (const char *)H->ui->controls[k].text : NULL;
}

static void countdown_is_drawn_in_the_resource_panel(KpT *T)
{
	KpOracleGame *og;
	KpRunner *run;
	Hud *H;
	int32_t panel;
	int64_t step;
	uint32_t now = 1016;
	const char *text;
	if (!ready(T, "test_hud.countdown_is_drawn_in_the_resource_panel", TERRAN03)) return;
	og = kp_t_game(T, TERRAN03, 0, 0, NULL);
	run = runner(T, og->g);
	H = with_hud(T, og, 1280, 720);
	panel = dialog_of(H->ui, "rez\\statres.bin", 0);
	kp_t_ok(T, panel >= 0, "the resource panel");
	text = countdown_shown(T, H, panel, &now);
	kp_t_ok(T, text == NULL, "hidden before the countdown is set");
	for (step = 2; step <= 40; step++) {
		kp_runner_to(run, step);
		text = countdown_shown(T, H, panel, &now);
	}
	kp_t_ok(T, text != NULL, "terran03's countdown is shown");
	if (text != NULL) kp_t_ok(T, strncmp(text, "29:", 3) == 0, "the 30 minutes run down: %s", text);
	og->g->trig.countdown = 3725;
	og->g->trig.countdown_text = 3725;
	kp_t_ok(T, strcmp(countdown_shown(T, H, panel, &now), "1:02:05") == 0, "an hour's text");
	og->g->trig.countdown_text = 0;
	kp_t_ok(T, strcmp(countdown_shown(T, H, panel, &now), "0:00") == 0, "the final 0:00");
	og->g->trig.countdown_text = -1;
	kp_t_ok(T, countdown_shown(T, H, panel, &now) == NULL, "hidden with the countdown at 0");
}

/* The mission warp (HandleMissionWarpCheat 0x40e030 under Ophelia's cheat): "terran 2" typed in the text box ends the
 * game as Quit Mission does and the glue's next entry goes to that mission's ready room (SetPendingGlueMission
 * 0x457e10, RunGlueLoop 0x457510); without the cheat, or past the campaign's rows, the line is nothing. */
static void line(Hud *H, const char *text, uint32_t *now)
{
	int k;
	for (k = 0; k < 3; k++) {
		if (k != 1) {
			kp_hud_key(H->ui, 1, 0x0d, 0);
			kp_hud_key(H->ui, 0, 0x0d, 0);
		} else {
			kp_hud_text(H->ui, text);
		}
		*now += 50;
		frame(H, 1280, 720, *now, 0, NO_CURSOR, KEEP);
	}
}

static void mission_warp_goes_to_the_ready_room(KpT *T)
{
	enum { OPHELIA = 0x200, QUIT_MISSION = 4, TERRAN_ROOM = 7, CAMPAIGN = 6 };
	Hud *H;
	KpUi *ui;
	const uint8_t *tabl;
	const KpDefsTable *table;
	uint32_t now = 1016;
	size_t at = 1, rows = 0;
	int k, left = 2, found = 0, mission;
	if (!ready(T, "test_hud.mission_warp_goes_to_the_ready_room", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	frame(H, 1280, 720, now, 1, NO_CURSOR, CAMERA(0, 0));
	line(H, "terran 2", &now);
	kp_t_eq(T, ui->game_exit, 0, "no warp without Ophelia's cheat");
	kp_scalar_set(H->g, KP_CHEATS, OPHELIA);
	line(H, "terran 99", &now);
	kp_t_eq(T, ui->game_exit, 0, "past the campaign's rows: nothing");
	line(H, "terran 4294967298", &now);
	kp_t_eq(T, ui->game_exit, 0, "a number past 32 bits: nothing (not row 2)");
	line(H, "terran 2", &now);
	kp_t_eq(T, ui->game_exit, QUIT_MISSION, "the game ends as Quit Mission");
	kp_ui_end_game(ui);
	kp_ui_menus_enter(ui, CAMPAIGN);
	kp_t_ok(T, kp_ui_menus_poll(ui), "the glue's entry ends at once");
	kp_t_eq(T, ui->menus.action, KP_UI_MENU_MISSION, "with the mission");
	kp_t_eq(T, ui->menus.state, TERRAN_ROOM, "for the Terran ready room");
	kp_t_eq(T, ui->menus.expansion, 0, NULL);
	mission = ui->menus.mission;
	ui->menus.action = KP_UI_MENU_NONE;
	/* the original campaign's Terran rows from mission 0 (Boot Camp): the third row neither a cinematic nor hidden */
	table = kp_defs_table(kp_t_data(T)->files.profile, "TABL");
	kp_t_ok(T, table != NULL, "the profile's TABL");
	tabl = table->data;
	for (k = 0; k < tabl[0]; k++) {
		size_t n = (size_t)tabl[at + 2] + (size_t)tabl[at + 3] * 256;
		if (tabl[at] == 0 && tabl[at + 1] == 1) {
			rows = at + 4;
			found = 1;
		}
		at += 4 + 8 * n;
	}
	kp_t_ok(T, found, "the original campaign's Terran rows");
	for (k = 0;; k++) {
		const uint8_t *r = tabl + rows + 8 * (size_t)k;
		if (r[4] + r[5] * 256 == 0 && r[7] == 0) {
			if (left == 0) break;
			left--;
		}
	}
	kp_t_eq(T, mission, tabl[rows + 8 * (size_t)k + 2] + tabl[rows + 8 * (size_t)k + 3] * 256, "the row's mission");
	kp_ui_menus_enter(ui, CAMPAIGN);
	kp_t_eq(T, kp_ui_menus_poll(ui), 0, "once: the next entry is the campaign menu");
}

/* The window's activity (WM_ACTIVATEAPP): a held arrow key scrolls the map; the focus goes and its release never
 * comes, the key bytes are cleared and the map stands (UpdateMapScroll 0x49bf10 while inactive, then no key held). */
static int scrolled(KpUi *ui)
{
	int64_t x, y;
	int k;
	for (k = 0; k < 10; k++) kp_ui_update_scroll(ui, 320, 240); /* the cursor at the logical screen's centre: no edge */
	return kp_hud_take_camera(ui, &x, &y);
}

static void inactive_window_stops_the_scroll(KpT *T)
{
	Hud *H;
	KpUi *ui;
	int64_t x, y;
	if (!ready(T, "test_hud.inactive_window_stops_the_scroll", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	kp_ui_set_view(ui, 1280, 640);
	kp_ui_set_screen(ui, 0, 0);
	kp_hud_take_camera(ui, &x, &y);
	kp_t_ui_input(ui, KEY_DOWN, 0x27, 0);
	kp_t_ok(T, scrolled(ui), "the held key scrolls");
	kp_ui_set_active(ui, 0);
	kp_t_ok(T, !scrolled(ui), "inactive: the map stands");
	kp_ui_set_active(ui, 1);
	kp_t_ok(T, !scrolled(ui), "active again: the key's byte went with the focus");
}

/* A type selection (Ctrl+click: FilterSelectableUnits 0x4bc5b0) takes a unit cloaked for free (IsCloakingForFree
 * 0x4a04e0: an Arbiter's field, status 0x800) with its uncloaked kind; a unit cloaked on its own stays out. */
static void cloak(KpGame *g, int64_t n, int64_t bits)
{
	g->u.status[n] |= bits;
	g->u.visibility[n] = 0xff; /* detected: the local player sees it */
}

static void type_selection_takes_the_units_cloaked_for_free(KpT *T)
{
	enum { CLOAKED = 0x100, FREE_CLOAK = 0x800 };
	Hud *H;
	KpGame *g;
	int64_t a, b, c, x, y, cx, cy;
	int k, chosen_a = 0, chosen_b = 0, chosen_c = 0;
	if (!ready(T, "test_hud.type_selection_takes_the_units_cloaked_for_free", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	b = own_unit(g, 1, MARINE, 1);
	c = own_unit(g, 1, MARINE, 2);
	kp_t_ok(T, a != 0 && b != 0 && c != 0, "three Marines");
	x = g->u.x[a];
	y = g->u.y[a];
	view_on(g, x, y, &cx, &cy);
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(cx, cy));
	cloak(g, b, CLOAKED + FREE_CLOAK);
	cloak(g, c, CLOAKED);
	kp_t_ok(T, g->u.x[b] - cx >= 0 && g->u.x[b] - cx < 1280 && g->u.y[b] - cy >= 0 && g->u.y[b] - cy < 640, "in the view");
	kp_t_ok(T, g->u.x[c] - cx >= 0 && g->u.x[c] - cx < 1280 && g->u.y[c] - cy >= 0 && g->u.y[c] - cy < 640, "in the view");
	input_keys(H, MOUSE_MOVE, x - cx, y - cy, cx, cy, 0, 1, 0);
	input_keys(H, LEFT_DOWN, x - cx, y - cy, cx, cy, 0, 1, 0);
	input_keys(H, LEFT_UP, x - cx, y - cy, cx, cy, 0, 1, 0);
	for (k = 0; k < 12; k++) {
		chosen_a |= g->local_selection[k] == a;
		chosen_b |= g->local_selection[k] == b;
		chosen_c |= g->local_selection[k] == c;
	}
	kp_t_ok(T, chosen_a, "the clicked Marine");
	kp_t_ok(T, chosen_b, "the Marine cloaked for free");
	kp_t_ok(T, !chosen_c, "not the Marine cloaked on its own");
}

/* A double click on a selected unit selects its kind on the screen (ClickSelectAtPoint 0x4bbe70: the unit's selected
 * flag and the press as a double click 0x6ca730); a single click on it selects it alone. */
static void double_click_selects_the_kind_on_the_screen(KpT *T)
{
	Hud *H;
	KpGame *g;
	int64_t a, b, c, x, y, cx, cy;
	int k, chosen_a = 0, chosen_b = 0, chosen_c = 0, count = 0;
	if (!ready(T, "test_hud.double_click_selects_the_kind_on_the_screen", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	b = own_unit(g, 1, MARINE, 1);
	c = own_unit(g, 1, MARINE, 2);
	kp_t_ok(T, a != 0 && b != 0 && c != 0, "three Marines");
	x = g->u.x[a];
	y = g->u.y[a];
	view_on(g, x, y, &cx, &cy);
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(cx, cy));
	input_keys(H, MOUSE_MOVE, x - cx, y - cy, cx, cy, 0, 0, 0);
	input_keys(H, LEFT_DOWN, x - cx, y - cy, cx, cy, 0, 0, 0);
	input_keys(H, LEFT_UP, x - cx, y - cy, cx, cy, 0, 0, 0);
	for (k = 0; k < 12; k++) count += g->local_selection[k] != 0;
	kp_t_eq(T, count, 1, "one click selects the unit alone");
	input_keys(H, LEFT_DOUBLE, x - cx, y - cy, cx, cy, 0, 0, 0);
	input_keys(H, LEFT_UP, x - cx, y - cy, cx, cy, 0, 0, 0);
	for (k = 0; k < 12; k++) {
		chosen_a |= g->local_selection[k] == a;
		chosen_b |= g->local_selection[k] == b;
		chosen_c |= g->local_selection[k] == c;
	}
	kp_t_ok(T, chosen_a && chosen_b && chosen_c, "the double click takes every Marine on the screen");
}

/* A right click in its selection's tick gives the order: UpdateGameUi 0x445020 (UpdateStatusUi 0x4a7ee0's snapshot of
 * the selection, which RightClickInGame 0x47f300 reads) runs on each pass of GameLoop 0x4451f0, a step or none, so the
 * next frame without a step takes the new selection (a script's box and right click at once dropped the order). */
static void a_right_click_in_the_selections_tick_orders(KpT *T)
{
	Hud *H;
	KpGame *g;
	KpUi *ui;
	int64_t a, x, y, cx, cy;
	if (!ready(T, "test_hud.a_right_click_in_the_selections_tick_orders", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	ui = H->ui;
	a = own_unit(g, 1, MARINE, 0);
	kp_t_ok(T, a != 0, "a Marine");
	x = g->u.x[a];
	y = g->u.y[a];
	view_on(g, x, y, &cx, &cy);
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(cx, cy));
	input_keys(H, MOUSE_MOVE, x - cx, y - cy, cx, cy, 0, 0, 0);
	input_keys(H, LEFT_DOWN, x - cx, y - cy, cx, cy, 0, 0, 0);
	input_keys(H, LEFT_UP, x - cx, y - cy, cx, cy, 0, 0, 0);
	kp_t_eq(T, g->local_selection[0], a, "the click selects the Marine");
	frame(H, 1280, 720, 1032, 0, NO_CURSOR, CAMERA(cx, cy));
	kp_t_eq(T, ui->hud.status_unit, a, "a frame without a step takes the selection");
	input_keys(H, MOUSE_MOVE, x - cx + 64, y - cy, cx, cy, 0, 0, 0);
	kp_t_eq(T, input_keys(H, RIGHT_DOWN, x - cx + 64, y - cy, cx, cy, 0, 0, 0).commands, 1, "the right click's order");
}

/* Alt with one unit recalls the automatic group most recently recalled that holds it (SelectRecentGroupOfUnit 0x464030).
 * With no best yet the original compares a group's stamp with the word before the player's stamps (0x66cad8 + (p * 8 -
 * 1) * 2): the previous player's last stamp, zero for player 0: a stamp that is not above it is no recall. */
static void alt_recalls_the_group_with_a_newer_stamp_than_the_word_before(KpT *T)
{
	Hud *H;
	KpGame *g;
	int64_t a, b, p;
	int k, count;
	if (!ready(T, "test_hud.alt_recalls_the_group_with_a_newer_stamp_than_the_word_before", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	p = g->local_player;
	a = own_unit(g, 1, MARINE, 0);
	b = own_unit(g, 1, MARINE, 1);
	kp_t_ok(T, a != 0 && b != 0, "two Marines");
	g->groups[p][10 + 2][0] = kp_ui_unit_ref(g, a);
	g->groups[p][10 + 2][1] = kp_ui_unit_ref(g, b);
	H->ui->input.keys[2] = 1;
	/* the word before: the previous player's last stamp (player 0: the bss's zero) */
	if (p > 0) g->recent_stamps[p - 1][KP_RECENT - 1] = 100;
	g->recent_stamps[p][2] = p > 0 ? 100 : 0;
	kp_ui_select_units(H->ui, &a, 1, 0);
	for (k = 0, count = 0; k < 12; k++) count += g->local_selection[k] != 0;
	kp_t_eq(T, count, 1, "a stamp not above the word before: no recall, the unit alone");
	g->recent_stamps[p][2] = p > 0 ? 101 : 1;
	kp_ui_select_units(H->ui, &a, 1, 0);
	for (k = 0, count = 0; k < 12; k++) count += g->local_selection[k] != 0;
	kp_t_eq(T, count, 2, "a stamp above it: the group");
}

/* A game with no mission key (a custom game) plays the race's track the start's music rotation names
 * (LoadConsoleSkinAndPickMusic 0x443680: 1 + 3 * race + 0x503354, which kp_start has advanced, test_kp_core's
 * music_rotation_is_the_starts); a campaign row its key's. */
static void music_track_is_the_starts_rotation(KpT *T)
{
	Hud *H;
	KpGame *g;
	int race;
	if (!ready(T, "test_hud.music_track_is_the_starts_rotation", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	race = kp_ui_local_race(H->ui);
	kp_t_ok(T, race >= 0 && race < 3, "the local race");
	kp_scalar_set(g, KP_MISSION_INDEX, 0);
	g->music_rotation = 2;
	kp_ui_music_start_game(H->ui);
	kp_t_eq(T, H->ui->music.track, 1 + 3 * race + 2, "the rotation's track");
	g->music_rotation = 0;
	kp_ui_music_start_game(H->ui);
	kp_t_eq(T, H->ui->music.track, 1 + 3 * race, "the next rotation's");
}

/* The last line the ring took and its colour. */
static const char *last_line(const KpUi *ui, uint8_t *colour)
{
	enum { RING = 11 };
	int s = (ui->lines.next + RING - 1) % RING;
	*colour = ui->lines.colour[s];
	return (const char *)ui->lines.text[s];
}

/* A replay's chat command 0x5c (phase M stage M2): the game plays sound 23 and gives the line's event (the sender's
 * record, from the replay's blocks); DisplayChatMessage 0x46a860 says "name:<c> text" with c the local player's code 7
 * or another's 2, in c, or with usechatcolors in the sender's minimap colour; a sender past the players says the text
 * alone in colour 2. */
static void chat_command_shows_its_line(KpT *T)
{
	enum { CHAT_SIZE = 82 };
	uint8_t cmd[CHAT_SIZE] = { 0x5c, 1, 'h', 'i' }, colour;
	char want[64];
	Hud *H;
	KpGame *g;
	KpEvent e;
	KpOracleOpts o;
	int64_t k, chats = 0, sounds = 0, other;
	if (!ready(T, "test_hud.chat_command_shows_its_line", TERRAN01)) return;
	kp_oracle_opts(&o);
	o.host.events = 1;
	H = with_hud(T, kp_t_game(T, TERRAN01, 0, 0, &o), 1280, 720);
	g = H->g;
	g->w->replay = 1;
	while (kp_event_take(g, &e)) {
	}
	kp_execute_command(g, 1, cmd, sizeof cmd);
	for (k = 0; kp_event_peek(g, k, &e); k++) {
		if (e.kind == KP_EVENT_CHAT) {
			chats++;
			kp_t_ok(T, e.a == 1 && e.b == 1 && e.text != NULL && strcmp(e.text, "hi") == 0, "the line's event");
		}
		if (e.kind == KP_EVENT_SOUND_SCREEN && (e.a & 0xffff) == 23) sounds++;
	}
	kp_t_ok(T, chats == 1 && sounds == 1, "one line, one sound: %lld %lld", (long long)chats, (long long)sounds);
	other = g->local_player == 1 ? 2 : 1;
	H->ui->options &= ~KP_UI_OPTION_CHAT_COLOURS;
	kp_ui_game_event(H->ui, KP_EVENT_CHAT, other, 1, 0, "hi");
	snprintf(want, sizeof want, "%s:\x02 hi", (const char *)kp_ui_record_name(H->ui, other));
	kp_t_eq_str(T, last_line(H->ui, &colour), want, "another's line");
	kp_t_eq(T, colour, 2, "in its code's colour");
	kp_ui_game_event(H->ui, KP_EVENT_CHAT, g->local_player, 1, 0, "hi");
	snprintf(want, sizeof want, "%s:\x07 hi", (const char *)kp_ui_record_name(H->ui, g->local_player));
	kp_t_eq_str(T, last_line(H->ui, &colour), want, "the local player's");
	kp_t_eq(T, colour, 7, "in 7");
	H->ui->options |= KP_UI_OPTION_CHAT_COLOURS;
	H->ui->minimap.player_colours[kp_ui_player_row(H->ui, other) & 0xf] = 0x6f;
	kp_ui_game_event(H->ui, KP_EVENT_CHAT, other, 1, 0, "hi");
	(void)last_line(H->ui, &colour);
	kp_t_eq(T, colour, 8, "usechatcolors: minimap 0x6f is line colour 8");
	kp_ui_game_event(H->ui, KP_EVENT_CHAT, 9, 1, 0, "hi");
	kp_t_eq_str(T, last_line(H->ui, &colour), "hi", "past the players: the text");
	kp_t_eq(T, colour, 2, "in 2");
}

/* The minimap's colour mode 2 (Shift+Tab, 0x671a88) draws the game view's sprites as the viewer (class 2), an ally (7)
 * or another player (0): SetDrawColor 0x41d740 and 0x41d4f0; the first colour slot 0x5264fc with that class is the
 * class itself in a game of one human. The other modes draw each player as itself. */
static void colour_mode_two_draws_the_view_by_alliance(KpT *T)
{
	Hud *H;
	KpGame *g;
	uint8_t rows[KP_UI_PLAYER_ROWS];
	int p, mode;
	if (!ready(T, "test_hud.colour_mode_two_draws_the_view_by_alliance", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	for (mode = 0; mode < 3; mode++) {
		H->ui->minimap.colour_mode = mode;
		kp_t_eq(T, kp_ui_team_rows(H->ui, rows), mode == 2, "only mode 2 gives rows");
		for (p = 0; p < KP_UI_PLAYER_ROWS && mode != 2; p++) kp_t_eq(T, kp_ui_player_row(H->ui, p), p, "its own row");
	}
	kp_set_alliance(g, g->local_player, (g->local_player + 1) % 8, 1);
	kp_set_alliance(g, g->local_player, (g->local_player + 2) % 8, 0);
	kp_ui_team_rows(H->ui, rows);
	for (p = 0; p < KP_UI_PLAYER_ROWS; p++) {
		int expect = p == g->local_player ? 2 : kp_alliance(g, g->local_player, p) ? 7 : 0;
		kp_t_eq(T, rows[p], expect, "player %d", p);
	}
	kp_t_eq(T, rows[g->local_player], 2, "the viewer");
	kp_t_eq(T, rows[(g->local_player + 1) % 8], 7, "an ally");
	kp_t_eq(T, rows[(g->local_player + 2) % 8], 0, "an enemy");
	kp_set_alliance(g, g->local_player, (g->local_player + 1) % 8, 2); /* allied victory: any nonzero byte */
	kp_t_eq(T, kp_ui_player_row(H->ui, (g->local_player + 1) % 8), 7, "alliance byte 2");
}

/* The touch layer over the console (ADR 0014): what gives the gestures' clicks to the console. */
typedef struct {
	Hud *H;
	int64_t cx, cy;
	int commands, moved;
	uint8_t first[KP_UI_COMMAND_BYTES];
} TouchHost;

static int touch_target(void *ud, int32_t x, int32_t y)
{
	TouchHost *t = (TouchHost *)ud;
	return kp_hud_touch_target(&t->H->hud, x, y, t->cx, t->cy);
}

static void touch_mouse(void *ud, int event, int32_t x, int32_t y)
{
	TouchHost *t = (TouchHost *)ud;
	size_t size = 0;
	kp_hud_input(&t->H->hud, event, x, y, t->cx, t->cy);
	t->commands += kp_t_ui_take_commands(t->H->ui, t->commands ? NULL : t->first, t->commands ? NULL : &size);
	t->moved |= kp_hud_take_camera(t->H->ui, &t->cx, &t->cy); /* the host's camera, as kp_app_input.c takes it */
}

static void touch_cancel(void *ud) { kp_hud_capture_lost(&((TouchHost *)ud)->H->hud); }

static void touch_button(void *ud, int moment, int32_t x, int32_t y)
{
	TouchHost *t = (TouchHost *)ud;
	size_t size = 0;
	kp_hud_pad_button(&t->H->hud, moment, x, y);
	t->commands += kp_t_ui_take_commands(t->H->ui, t->commands ? NULL : t->first, t->commands ? NULL : &size);
}

static int selected_count(const KpGame *g)
{
	int k, n = 0;
	for (k = 0; k < 12; k++) n += g->local_selection[k] != 0;
	return n;
}

/* A tap at the game view's point (px, py) and its lift a frame later. */
static void tap_at(KpTouch *t, int64_t px, int64_t py, uint32_t now)
{
	kp_touch_event(t, KP_TOUCH_DOWN, 1, (double)px, (double)py, now);
	kp_touch_event(t, KP_TOUCH_UP, 1, (double)px, (double)py, now + 60);
}

/* The smart tap: a tap on one of the player's own units selects it, a tap on the ground with them selected is the
 * right click's order, a long press on another of one's own units orders onto it (a right click there), the console
 * is a panel's. */
static void touch_taps_select_and_order(KpT *T)
{
	Hud *H;
	KpGame *g;
	KpTouch touch;
	KpTouchHost host;
	TouchHost th;
	int64_t a, b, x, y, cx, cy, gx = 0, gy = 0, bx, by;
	int k, found = 0;
	if (!ready(T, "test_hud.touch_taps_select_and_order", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	b = own_unit(g, 1, MARINE, 1);
	kp_t_ok(T, a != 0 && b != 0, "two Marines");
	x = g->u.x[a];
	y = g->u.y[a];
	view_on(g, x, y, &cx, &cy);
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(cx, cy));
	memset(&th, 0, sizeof th);
	th.H = H;
	th.cx = cx;
	th.cy = cy;
	memset(&host, 0, sizeof host);
	host.ud = &th;
	host.target = touch_target;
	host.mouse = touch_mouse;
	host.cancel = touch_cancel;
	kp_touch_init(&touch, &host);
	kp_t_eq(T, kp_hud_touch_target(&H->hud, (int32_t)(x - cx), (int32_t)(y - cy), cx, cy), KP_TOUCH_SELECT,
		"nothing selected: a select tap");
	kp_t_eq(T, kp_hud_touch_target(&H->hud, 640, 719, cx, cy), KP_TOUCH_PANEL, "the console's");
	tap_at(&touch, x - cx, y - cy, 2000);
	kp_t_eq(T, selected_count(g), 1, "the tap selects the Marine alone");
	kp_t_ok(T, g->local_selection[0] == a, NULL);
	kp_t_eq(T, th.commands, 1, "the selection's command only");
	frame(H, 1280, 720, 3000, 1, NO_CURSOR, CAMERA(cx, cy)); /* the status panel takes the selection */
	kp_t_eq(T, kp_hud_touch_target(&H->hud, (int32_t)(x - cx), (int32_t)(y - cy), cx, cy), KP_TOUCH_SELECT,
		"one's own unit: still a select tap");
	for (k = 1; k < 12 && !found; k++) { /* a point of the ground with no unit, on the screen */
		gx = x - cx + 40 * k;
		gy = y - cy;
		found = gx < 1200 && kp_ui_pick_unit(H->ui, (int32_t)(gx + cx), (int32_t)(gy + cy)) == 0;
	}
	kp_t_ok(T, found, "ground beside the Marine");
	kp_t_eq(T, kp_hud_touch_target(&H->hud, (int32_t)gx, (int32_t)gy, cx, cy), KP_TOUCH_ORDER,
		"the ground with one's own unit selected: an order tap");
	th.commands = 0;
	tap_at(&touch, gx, gy, 4000);
	kp_t_eq(T, th.commands, 1, "the tap orders");
	kp_t_eq(T, th.first[0], 0x14, "the right click's command");
	kp_t_eq(T, selected_count(g), 1, "the selection stays");
	th.commands = 0;
	bx = g->u.x[b] - cx;
	by = g->u.y[b] - cy;
	kp_t_ok(T, bx >= 0 && bx < 1280 && by >= 0 && by < 640, "another Marine on the screen");
	kp_touch_event(&touch, KP_TOUCH_DOWN, 2, (double)bx, (double)by, 6000);
	kp_touch_frame(&touch, 6000 + KP_TOUCH_LONG_MS);
	kp_touch_event(&touch, KP_TOUCH_UP, 2, (double)bx, (double)by, 6600);
	kp_t_eq(T, th.commands, 1, "the long press on another of one's own units orders onto it");
	kp_t_eq(T, th.first[0], 0x14, NULL);
	kp_t_ok(T, g->local_selection[0] == a && selected_count(g) == 1, "the selection stays");
}

/* A tap on the pad's button at its centre (KP_UI_PAD_*): pressed, then tapped. */
static void pad_tap(Hud *H, int button)
{
	int32_t x = 0, y = 0;
	kp_hud_pad_point(&H->hud, button, &x, &y);
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_PRESS, x, y);
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_TAP, x, y);
}

/* The touch pad (ADR 0014 point 4): a column along the game view's left edge under the resource line; folded it shows
 * Shift, its toggle and the groups with units in them, the toggle opens all ten; a long press on a group's button
 * assigns the selection to it (Ctrl and the digit) and folds the pad, which shows the group from then on; a tap
 * recalls it; Shift's tap is the next clicks' Shift; the pad leaves the canvas with the touch mode. Shift lies on top,
 * over the toggle, so that the opening leaves it in place. */
static void touch_pad_assigns_and_recalls_groups(KpT *T)
{
	Hud *H;
	KpGame *g;
	int64_t a;
	int32_t x = 0, y = 0, rx = 0, ry = 0, sx = 0, sy = 0;
	uint8_t first[KP_UI_COMMAND_BYTES];
	size_t size = 0;
	int n;
	if (!ready(T, "test_hud.touch_pad_assigns_and_recalls_groups", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	kp_t_ok(T, a != 0, "a Marine");
	H->ui->effects.colour[0] = 1; /* the blend colour the glue's theme sets (1 in every record) */
	kp_hud_pad(&H->hud, 1, 1.5);
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0)); /* laid out under the resource line composed */
	kp_t_ok(T, H->hud.canvas->overlay == &H->hud.pad.surface, "the pad over the panels");
	kp_t_ok(T, H->hud.pad.bw >= (int32_t)(KP_HUD_PAD_DP * 1.5), "a button of %d dp: %d pixels", KP_HUD_PAD_DP,
		H->hud.pad.bw);
	kp_t_ok(T, kp_canvas_place(H->hud.canvas, H->ui->hud.resources, &rx, &ry), "the resource line placed");
	kp_t_ok(T, H->hud.pad.y > ry + (H->ui->controls[H->ui->hud.resources].bottom - H->ui->controls[H->ui->hud.resources].top),
		"under the resource line: %d", H->hud.pad.y);
	kp_t_ok(T, H->hud.pad.x < 20, "along the left edge");
	kp_t_eq(T, alpha_at(H->hud.canvas, H->hud.pad.x + 3, H->hud.pad.y + 3), KP_UI_CANVAS_BLEND_A,
		"a button's fill blended over the world");
	kp_t_eq(T, alpha_at(H->hud.canvas, H->hud.pad.x, H->hud.pad.y), KP_UI_CANVAS_OVERLAY_A, "its outline opaque");
	kp_t_eq(T, H->hud.pad.count, 2, "folded: Shift and the toggle (no group has units)");
	kp_t_ok(T, H->hud.pad.buttons[0] == KP_UI_PAD_SHIFT && H->hud.pad.buttons[1] == KP_UI_PAD_TOGGLE,
		"Shift on top, the toggle under it");
	kp_t_ok(T, !kp_hud_pad_point(&H->hud, 0, &x, &y), "an empty group not shown folded");
	pad_tap(H, KP_UI_PAD_TOGGLE);
	frame(H, 1280, 720, 1032, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_ok(T, H->hud.pad.open && H->hud.pad.count == 12, "opened: all ten groups (%d buttons)", H->hud.pad.count);
	kp_t_ok(T, H->hud.pad.y + H->hud.pad.h < 720 - 80, "over the game view");
	kp_t_ok(T, kp_hud_pad_point(&H->hud, 0, &x, &y), "group 1's button");
	kp_t_eq(T, kp_hud_pad_at(&H->hud, x, y), 0, NULL);
	kp_t_eq(T, kp_hud_touch_target(&H->hud, x, y, 0, 0), KP_TOUCH_BUTTON, "the pad's touch is a button's");
	kp_t_eq(T, kp_hud_pad_at(&H->hud, x, y + H->hud.pad.bh / 2 + H->hud.pad.gap / 2), -1, "the gap between two buttons");
	kp_select_locally(g, &a, 1);
	frame(H, 1280, 720, 1048, 1, NO_CURSOR, CAMERA(0, 0));
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_PRESS, x, y);
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_LONG, x, y);
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_END, x, y);
	n = kp_t_ui_take_commands(H->ui, first, &size);
	kp_t_eq(T, n, 1, "the long press assigns");
	kp_t_ok(T, size == 3 && first[0] == 0x13 && first[1] == 0 && first[2] == 1, "group 1 assigned");
	kp_t_ok(T, !H->hud.pad.open, "and folds the pad");
	kp_t_ui_take_commands(H->ui, NULL, NULL);
	g->groups[g->local_player][1][0] = kp_ui_unit_ref(g, a); /* the assignment's command run */
	frame(H, 1280, 720, 1064, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_eq(T, H->hud.pad.count, 3, "folded: Shift, the toggle and group 1");
	kp_t_ok(T, kp_hud_pad_point(&H->hud, 0, &x, &y), "group 1 shown folded");
	kp_t_ok(T, kp_hud_pad_point(&H->hud, KP_UI_PAD_SHIFT, &sx, &sy), NULL);
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_PRESS, x, y);
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_TAP, sx, sy);
	kp_t_eq(T, kp_t_ui_take_commands(H->ui, NULL, NULL), 0, "a lift on another button does nothing");
	pad_tap(H, KP_UI_PAD_SHIFT);
	kp_t_ok(T, H->hud.pad.shift && H->ui->input.keys[0] == 1, "Shift on");
	pad_tap(H, KP_UI_PAD_SHIFT);
	kp_t_ok(T, !H->hud.pad.shift && H->ui->input.keys[0] == 0, "Shift off");
	kp_hud_pad(&H->hud, 0, 1.5);
	frame(H, 1280, 720, 1080, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_ok(T, H->hud.canvas->overlay == NULL, "no pad off the touch mode");
	kp_t_eq(T, kp_hud_pad_at(&H->hud, H->hud.pad.x + 1, H->hud.pad.y + 1), -1, NULL);
}

/* A group whose units all died keeps their refs (the original's recall skips them): the pad counts it empty, as its
 * recall selects nothing, and the folded pad leaves it out. */
static void touch_pad_drops_a_dead_group(KpT *T)
{
	Hud *H;
	KpGame *g;
	int64_t a;
	int32_t x = 0, y = 0;
	if (!ready(T, "test_hud.touch_pad_drops_a_dead_group", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	kp_t_ok(T, a != 0, "a Marine");
	kp_hud_pad(&H->hud, 1, 1.5);
	g->groups[g->local_player][1][0] = kp_ui_unit_ref(g, a);
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_eq(T, (int)kp_ui_groups_held(H->ui), 1 << 1, "group 1 held");
	kp_t_ok(T, kp_hud_pad_point(&H->hud, 0, &x, &y), "group 1 shown folded");
	g->u.order[a] = KP_ORD_DIE; /* the Marine dead, its ref still in the group */
	g->u.order_state[a] = 1;
	kp_t_ok(T, g->groups[g->local_player][1][0] != 0, "the group keeps the ref");
	kp_t_eq(T, (int)kp_ui_groups_held(H->ui), 0, "group 1 empty");
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_ok(T, !kp_hud_pad_point(&H->hud, 0, &x, &y), "and no longer shown folded");
}

/* A long press on a group's button that holds units assigns the selection to it anew, through the fingers' automaton,
 * with the pad's Shift on too (the Fold7: Ctrl, Shift and the digit assigned nothing); Shift stays on after. */
static void touch_pad_reassigns_a_held_group(KpT *T)
{
	Hud *H;
	KpGame *g;
	KpTouch touch;
	KpTouchHost host;
	TouchHost th;
	int64_t a, b;
	int32_t x = 0, y = 0;
	if (!ready(T, "test_hud.touch_pad_reassigns_a_held_group", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	b = own_unit(g, 1, MARINE, 1);
	kp_t_ok(T, a != 0 && b != 0, "two Marines");
	g->groups[g->local_player][1][0] = kp_ui_unit_ref(g, a); /* group 1 holds the first */
	kp_hud_pad(&H->hud, 1, 1.5);
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_ok(T, kp_hud_pad_point(&H->hud, 0, &x, &y), "group 1 shown folded");
	memset(&th, 0, sizeof th);
	th.H = H;
	memset(&host, 0, sizeof host);
	host.ud = &th;
	host.target = touch_target;
	host.mouse = touch_mouse;
	host.cancel = touch_cancel;
	host.button = touch_button;
	kp_touch_init(&touch, &host);
	kp_select_locally(g, &b, 1);
	frame(H, 1280, 720, 1032, 1, NO_CURSOR, CAMERA(0, 0));
	kp_t_ui_take_commands(H->ui, NULL, NULL);
	pad_tap(H, KP_UI_PAD_SHIFT); /* Shift on: a long press assigns all the same */
	kp_touch_event(&touch, KP_TOUCH_DOWN, 1, x, y, 2000);
	frame(H, 1280, 720, 2016, 0, NO_CURSOR, CAMERA(0, 0));
	kp_touch_frame(&touch, 2000 + KP_TOUCH_LONG_MS);
	frame(H, 1280, 720, 2000 + KP_TOUCH_LONG_MS, 0, NO_CURSOR, CAMERA(0, 0));
	kp_touch_event(&touch, KP_TOUCH_UP, 1, x, y, 2600);
	kp_t_eq(T, th.commands, 1, "the long press on the held group assigns");
	kp_t_ok(T, th.first[0] == 0x13 && th.first[1] == 0 && th.first[2] == 1, "group 1 assigned anew");
	kp_t_ok(T, H->hud.pad.shift && H->ui->input.keys[0] == 1, "Shift stays on");
}

/* The pad's Shift is the next click's: an order with it on is queued and turns it off, so does a selection's change; a
 * pad's button that queues nothing (the toggle) leaves it on. A long press locks it: every order queued, drawn with a
 * third outline, until a tap turns it off. */
static void touch_pad_shift_lasts_one_click(KpT *T)
{
	Hud *H;
	KpGame *g;
	KpTouch touch;
	KpTouchHost host;
	TouchHost th;
	int64_t a, b, x, y, cx, cy, gx = 0, gy = 0;
	int32_t sx = 0, sy = 0;
	int k, found = 0;
	if (!ready(T, "test_hud.touch_pad_shift_lasts_one_click", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	b = own_unit(g, 1, MARINE, 1);
	kp_t_ok(T, a != 0 && b != 0, "two Marines");
	x = g->u.x[a];
	y = g->u.y[a];
	view_on(g, x, y, &cx, &cy);
	kp_hud_pad(&H->hud, 1, 1.5);
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(cx, cy));
	memset(&th, 0, sizeof th);
	th.H = H;
	th.cx = cx;
	th.cy = cy;
	memset(&host, 0, sizeof host);
	host.ud = &th;
	host.target = touch_target;
	host.mouse = touch_mouse;
	host.cancel = touch_cancel;
	host.button = touch_button;
	kp_touch_init(&touch, &host);
	tap_at(&touch, x - cx, y - cy, 1100); /* the Marine selected */
	kp_t_ok(T, g->local_selection[0] == a, "the Marine selected");
	frame(H, 1280, 720, 1200, 1, NO_CURSOR, CAMERA(cx, cy));
	for (k = 1; k < 12 && !found; k++) { /* a point of the ground with no unit, on the screen */
		gx = x - cx + 40 * k;
		gy = y - cy;
		found = gx < 1200 && kp_ui_pick_unit(H->ui, (int32_t)(gx + cx), (int32_t)(gy + cy)) == 0;
	}
	kp_t_ok(T, found, "ground beside the Marine");
	pad_tap(H, KP_UI_PAD_SHIFT);
	kp_t_ok(T, H->hud.pad.shift && H->ui->input.keys[0] == 1, "Shift on");
	pad_tap(H, KP_UI_PAD_TOGGLE);
	pad_tap(H, KP_UI_PAD_TOGGLE);
	kp_t_ok(T, H->hud.pad.shift, "the toggle queues nothing: Shift stays on");
	th.commands = 0;
	tap_at(&touch, gx, gy, 2000);
	kp_t_eq(T, th.commands, 1, "the tap orders");
	kp_t_ok(T, th.first[0] == 0x14 && th.first[9] == 1, "the right click queued (its Shift byte)");
	kp_t_ok(T, !H->hud.pad.shift && H->ui->input.keys[0] == 0, "and Shift off");
	frame(H, 1280, 720, 2100, 0, NO_CURSOR, CAMERA(cx, cy));
	pad_tap(H, KP_UI_PAD_SHIFT);
	th.commands = 0;
	tap_at(&touch, g->u.x[b] - cx, g->u.y[b] - cy, 3000);
	kp_t_ok(T, th.commands >= 1, "the tap on another Marine changes the selection");
	kp_t_ok(T, !H->hud.pad.shift && H->ui->input.keys[0] == 0, "and Shift off");
	th.commands = 0;
	tap_at(&touch, gx, gy, 4000);
	kp_t_ok(T, th.commands == 1 && th.first[9] == 0, "the next order not queued");
	kp_hud_pad_point(&H->hud, KP_UI_PAD_SHIFT, &sx, &sy);
	kp_touch_event(&touch, KP_TOUCH_DOWN, 1, sx, sy, 5000);
	kp_touch_frame(&touch, 5000 + KP_TOUCH_LONG_MS);
	kp_touch_event(&touch, KP_TOUCH_UP, 1, sx, sy, 5600);
	kp_t_ok(T, H->hud.pad.shift == KP_UI_PAD_SHIFT_LOCKED && H->ui->input.keys[0] == 1, "the long press locks Shift");
	for (k = 0; k < 2; k++) {
		th.commands = 0;
		tap_at(&touch, gx, gy, (uint32_t)(6000 + 1000 * k));
		kp_t_ok(T, th.commands == 1 && th.first[9] == 1, "locked: order %d queued", k + 1);
	}
	kp_t_eq(T, H->hud.pad.shift, KP_UI_PAD_SHIFT_LOCKED, "and Shift still locked");
	frame(H, 1280, 720, 8000, 0, NO_CURSOR, CAMERA(cx, cy));
	kp_t_ok(T, index_at(H->hud.canvas, H->hud.pad.x + 2, H->hud.pad.y + H->hud.pad.bh / 2)
		== H->ui->ui_colours[16], "drawn locked: a third outline");
	pad_tap(H, KP_UI_PAD_SHIFT);
	kp_t_ok(T, H->hud.pad.shift == KP_UI_PAD_SHIFT_OFF && H->ui->input.keys[0] == 0, "a tap unlocks it");
}

/* The pad's fill stays the blend colour's: the in-game dialogs set their border's colour as the blend's
 * (SetDialogBorderColor 0x47bd40), so the pad is drawn again with it once the game menu closed (the fill drawn with
 * the colour before was no longer the blend's and went opaque: the Fold7's Victory, the pad's buttons flickered); under
 * the dialogs, the result's too, it is gone. */
static void touch_pad_follows_the_blend_colour(KpT *T)
{
	Hud *H;
	uint32_t now = 1000;
	uint8_t before;
	int k;
	if (!ready(T, "test_hud.touch_pad_follows_the_blend_colour", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	H->ui->effects.colour[0] = 1; /* the glue theme's */
	kp_hud_pad(&H->hud, 1, 1.5);
	frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, now += 16, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_eq(T, alpha_at(H->hud.canvas, H->hud.pad.x + 3, H->hud.pad.y + 3), KP_UI_CANVAS_BLEND_A, "the fill blended");
	before = H->ui->effects.colour[0];
	for (k = 0; k < 2; k++) { /* the game menu opened and closed */
		uint16_t vk = k == 0 ? KP_HUD_VK_F10 : KP_HUD_VK_ESCAPE;
		int f;
		kp_hud_key(H->ui, 1, vk, 0);
		kp_hud_key(H->ui, 0, vk, 0);
		for (f = 0; f < 10; f++) {
			kp_t_ui_idle(H->ui);
			frame(H, 1280, 720, now += 16, 0, NO_CURSOR, KEEP);
		}
		if (k == 0) kp_t_ok(T, H->ui->modeless >= 0 && H->hud.canvas->overlay == NULL, "no pad under the game menu");
	}
	kp_t_ok(T, H->ui->modeless < 0 && H->ui->effects.colour[0] != before, "closed: its border's blend colour stays");
	kp_t_eq(T, alpha_at(H->hud.canvas, H->hud.pad.x + 3, H->hud.pad.y + 3), KP_UI_CANVAS_BLEND_A,
		"the pad back: the fill blended");
	kp_t_eq(T, index_at(H->hud.canvas, H->hud.pad.x + 3, H->hud.pad.y + 3), H->ui->effects.colour[0],
		"with the blend colour");
	kp_t_ok(T, kp_ui_show_result(H->ui, 3) >= 0, "the victory");
	frame(H, 1280, 720, now += 16, 1, NO_CURSOR, KEEP);
	kp_t_ok(T, H->hud.canvas->overlay == NULL, "no pad under the victory");
}

/* A save loaded from the glue's load screen starts its game with that screen's blend colour (PalCs's, 254), an index of
 * the tileset's colour cycles (248..254): the pad's translucent texels carry the colour's nearest entry outside the
 * cycles, which the HD picture mixes into the world (the raw index cycled the buttons' fill on the Fold7); a colour
 * outside the cycles (a ready room's, 138) stays itself. */
static void touch_pad_blend_colour_outside_the_cycles(KpT *T)
{
	enum { THEME_PALCS = 1, THEME_PALRT = 2, EFFECT_INDEX = 1 };
	static const int THEMES[2] = { THEME_PALCS, THEME_PALRT };
	Hud *H;
	uint32_t now = 1000;
	int k;
	if (!ready(T, "test_hud.touch_pad_blend_colour_outside_the_cycles", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	kp_t_ok(T, H->ui->theme_effects != NULL && H->ui->theme_effect_size > EFFECT_INDEX, "the themes' effect colours");
	kp_hud_pad(&H->hud, 1, 1.5);
	for (k = 0; k < 2; k++) {
		uint8_t colour = H->ui->theme_effects[H->ui->theme_effect_size * (size_t)THEMES[k] + EFFECT_INDEX], index;
		H->ui->effects.colour[0] = colour;
		frame(H, 1280, 720, now += 16, 0, NO_CURSOR, CAMERA(0, 0));
		kp_t_eq(T, alpha_at(H->hud.canvas, H->hud.pad.x + 3, H->hud.pad.y + 3), KP_UI_CANVAS_BLEND_A, "the fill blended");
		index = index_at(H->hud.canvas, H->hud.pad.x + 3, H->hud.pad.y + 3);
		if (k == 0) {
			kp_t_ok(T, H->tileset.cycled[colour], "PalCs's colour %d cycles", colour);
			kp_t_ok(T, !H->tileset.cycled[index], "the fill's index %d outside the cycles", index);
			kp_t_eq(T, index, kp_ui_nearest_colour(H->tileset.rgb, H->tileset.cycled, H->tileset.rgb[3 * colour],
				H->tileset.rgb[3 * colour + 1], H->tileset.rgb[3 * colour + 2]), "the colour's nearest outside them");
		} else {
			kp_t_ok(T, !H->tileset.cycled[colour], "the ready room's colour %d does not cycle", colour);
			kp_t_eq(T, index, colour, "kept");
		}
	}
}

/* A second tap on a group's button within the original's 500 ms centres the view on the group (the second recall), in
 * the opened pad too: its fold waits for the second tap, so the button has not moved. */
static void touch_pad_second_tap_centres_the_group(KpT *T)
{
	Hud *H;
	KpGame *g;
	int64_t a, x, y;
	int32_t bx = 0, by = 0, bx2 = 0, by2 = 0;
	int open;
	if (!ready(T, "test_hud.touch_pad_second_tap_centres_the_group", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	kp_t_ok(T, a != 0, "a Marine");
	g->groups[g->local_player][3][0] = kp_ui_unit_ref(g, a); /* group 3 holds the Marine */
	kp_hud_pad(&H->hud, 1, 1.5);
	for (open = 1; open >= 0; open--) {
		uint32_t now = open ? 1000 : 5000;
		x = g->u.x[a] > 1500 ? 0 : g->map_w_px - 1280; /* the view away from the Marine */
		y = 0;
		frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(x, y));
		frame(H, 1280, 720, now + 16, 0, NO_CURSOR, CAMERA(x, y));
		if (open) pad_tap(H, KP_UI_PAD_TOGGLE);
		frame(H, 1280, 720, now + 32, 0, NO_CURSOR, CAMERA(x, y));
		kp_t_eq(T, H->hud.pad.open, open, open ? "opened" : "folded");
		kp_t_ok(T, kp_hud_pad_point(&H->hud, 2, &bx, &by), "group 3's button");
		pad_tap(H, 2);
		kp_t_ui_take_commands(H->ui, NULL, NULL);
		kp_t_ok(T, !kp_hud_take_camera(H->ui, &x, &y), "the first tap recalls the group only");
		frame(H, 1280, 720, now + 300, 0, NO_CURSOR, CAMERA(x, y));
		kp_t_ok(T, kp_hud_pad_point(&H->hud, 2, &bx2, &by2) && bx2 == bx && by2 == by, "the button where it was");
		pad_tap(H, 2);
		kp_t_ui_take_commands(H->ui, NULL, NULL);
		kp_t_ok(T, kp_hud_take_camera(H->ui, &x, &y), "%s: the second tap centres the view", open ? "opened" : "folded");
		kp_t_ok(T, g->u.x[a] >= x && g->u.x[a] < x + 1280 && g->u.y[a] >= y && g->u.y[a] < y + 640, "on the Marine");
		frame(H, 1280, 720, now + 316 + KP_HUD_PAD_FOLD_MS, 0, NO_CURSOR, CAMERA(x, y));
		kp_t_ok(T, !H->hud.pad.open, "folded after");
	}
}

/* A tap near a minimap ping centres the view on its event (the Space's last event for the fingers; ours), a touch away
 * from it is the minimap's. */
static void touch_ping_centres_its_event(KpT *T)
{
	Hud *H;
	KpUi *ui;
	const KpUiControl *d, *c;
	const KpUiPing *ping;
	int32_t px = 0, py = 0, lx, ly, mx, my;
	int64_t x, y;
	if (!ready(T, "test_hud.touch_ping_centres_its_event", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	kp_hud_pad(&H->hud, 1, 1.5);
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(0, 0));
	mx = (int32_t)H->g->map_w_px / 2 + 13;
	my = (int32_t)H->g->map_h_px / 2 + 7;
	kp_ui_minimap_ping(ui, (uint32_t)mx, (uint32_t)my, 0);
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	ping = &ui->minimap.pings[0];
	kp_t_ok(T, ping->active, "the ping");
	d = &ui->controls[ui->minimap.dialog];
	c = &ui->controls[ui->minimap.control];
	kp_t_ok(T, kp_canvas_place(H->hud.canvas, ui->minimap.dialog, &px, &py), "the minimap placed");
	lx = px + (c->left + ping->x + 0x40) - d->left + 3; /* a little off the ping's centre */
	ly = py + (315 + c->top + ping->y + 0x40) - d->top - 2;
	kp_t_eq(T, kp_hud_touch_target(&H->hud, lx, ly, 0, 0), KP_TOUCH_PANEL_BUTTON, "the touch near the ping is its");
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_PRESS, lx, ly);
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_TAP, lx, ly);
	kp_t_ok(T, kp_hud_take_camera(ui, &x, &y), "the tap moved the view");
	kp_t_ok(T, x + 640 - mx < 8 && mx - (x + 640) <= 8 && y + 320 - my < 8 && my - (y + 320) <= 8,
		"centred on the event (%d,%d): the view at %d,%d", (int)mx, (int)my, (int)x, (int)y);
	kp_t_eq(T, kp_hud_touch_target(&H->hud, lx + 60, ly, 0, 0), KP_TOUCH_PANEL, "away from it: the minimap's");
	{ /* a slide from the ping is the minimap's drag: the view where the finger went, not on the event */
		KpTouch touch;
		KpTouchHost host;
		TouchHost th;
		memset(&th, 0, sizeof th);
		th.H = H;
		memset(&host, 0, sizeof host);
		host.ud = &th;
		host.target = touch_target;
		host.mouse = touch_mouse;
		host.cancel = touch_cancel;
		host.button = touch_button;
		kp_touch_init(&touch, &host);
		kp_touch_set_density(&touch, 1.5);
		kp_touch_event(&touch, KP_TOUCH_DOWN, 1, lx, ly, 2000);
		kp_touch_event(&touch, KP_TOUCH_MOVE, 1, lx + 30, ly, 2010);
		kp_touch_event(&touch, KP_TOUCH_UP, 1, lx + 30, ly, 2020);
		kp_t_ok(T, th.moved, "the drag moved the view");
		kp_t_ok(T, th.cx + 640 - mx > 200, "along the drag, off the event: the view at %d", (int)th.cx);
	}
	ui->minimap.pings[0].active = 0;
	kp_t_eq(T, kp_hud_touch_target(&H->hud, lx, ly, 0, 0), KP_TOUCH_PANEL, "the ping gone: the minimap's");
}

/* The pad keeps out of the way: the fold waits while a button is pressed (laid out again it would move the button
 * from under the finger), it is gone under a modeless dialog (the game menu's buttons take their taps), a group's
 * button types nothing into a focused message line, the window's key bytes cleared turn its Shift off, and a short view
 * leaves the last groups out rather than reach the console. */
static void touch_pad_stays_out_of_the_way(KpT *T)
{
	Hud *H;
	KpUi *ui;
	KpGame *g;
	int64_t a;
	int32_t x = 0, y = 0, edit;
	const uint8_t *text;
	uint32_t now = 1000;
	int k;
	char name[128];
	if (!ready(T, "test_hud.touch_pad_stays_out_of_the_way", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	kp_t_ok(T, a != 0, "a Marine");
	g->groups[g->local_player][3][0] = kp_ui_unit_ref(g, a);
	kp_hud_pad(&H->hud, 1, 1.5);
	frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, now += 16, 0, NO_CURSOR, CAMERA(0, 0));
	pad_tap(H, KP_UI_PAD_TOGGLE);
	frame(H, 1280, 720, now += 16, 0, NO_CURSOR, CAMERA(0, 0));
	pad_tap(H, 2); /* group 3 recalled: the pad folds a moment later */
	kp_t_ui_take_commands(ui, NULL, NULL);
	kp_t_ok(T, kp_hud_pad_point(&H->hud, 4, &x, &y), "group 5's button");
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_PRESS, x, y);
	frame(H, 1280, 720, now += 2 * KP_HUD_PAD_FOLD_MS, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_ok(T, H->hud.pad.open && kp_hud_pad_at(&H->hud, x, y) == 4, "not folded under the pressed button");
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_END, x, y);
	frame(H, 1280, 720, now += 16, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_ok(T, !H->hud.pad.open, "folded once it is let go");
	/* the game menu */
	kp_t_ok(T, kp_hud_pad_point(&H->hud, KP_UI_PAD_SHIFT, &x, &y), NULL);
	kp_hud_key(ui, 1, KP_HUD_VK_F10, 0);
	kp_hud_key(ui, 0, KP_HUD_VK_F10, 0);
	for (k = 0; k < 10; k++) {
		kp_t_ui_idle(ui);
		frame(H, 1280, 720, now += 16, 0, NO_CURSOR, KEEP);
	}
	kp_t_ok(T, ui->modeless >= 0 && strcmp(kp_t_ui_bin(ui, ui->modeless, name, sizeof name), "rez\\gamemenu.bin") == 0,
		"the game menu");
	kp_t_ok(T, H->hud.canvas->overlay == NULL, "no pad over it");
	kp_t_eq(T, kp_hud_pad_at(&H->hud, x, y), -1, "nor its buttons");
	kp_t_ok(T, kp_hud_touch_target(&H->hud, x, y, 0, 0) != KP_TOUCH_BUTTON, NULL);
	kp_hud_key(ui, 1, KP_HUD_VK_ESCAPE, 0);
	kp_hud_key(ui, 0, KP_HUD_VK_ESCAPE, 0);
	for (k = 0; k < 10; k++) {
		kp_t_ui_idle(ui);
		frame(H, 1280, 720, now += 16, 0, NO_CURSOR, KEEP);
	}
	kp_t_ok(T, ui->modeless < 0 && H->hud.canvas->overlay == &H->hud.pad.surface, "the pad back with the menu closed");
	/* the message line */
	kp_hud_key(ui, 1, 0x0d, 0);
	kp_hud_key(ui, 0, 0x0d, 0);
	kp_t_ok(T, kp_ui_edit_focused(ui), "the message line typed into");
	kp_t_ui_take_commands(ui, NULL, NULL);
	pad_tap(H, 2);
	kp_t_ok(T, kp_hud_pad_point(&H->hud, 2, &x, &y), NULL);
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_PRESS, x, y);
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_LONG, x, y);
	kp_hud_pad_button(&H->hud, KP_TOUCH_BUTTON_END, x, y);
	edit = child_of(ui, ui->hud.textbox, 6);
	text = edit >= 0 ? kp_ui_edit_buffer(ui, edit) : NULL;
	kp_t_ok(T, text != NULL && text[0] == 0, "no digit typed: \"%s\"", text ? (const char *)text : "?");
	kp_t_eq(T, kp_t_ui_take_commands(ui, NULL, NULL), 0, "no group recalled or assigned");
	kp_hud_key(ui, 1, 0x1b, 0);
	kp_hud_key(ui, 0, 0x1b, 0);
	/* the focus lost */
	pad_tap(H, KP_UI_PAD_SHIFT);
	kp_t_ok(T, H->hud.pad.shift == KP_UI_PAD_SHIFT_ONCE && ui->input.keys[0] == 1, "Shift on");
	kp_ui_set_active(ui, 0);
	kp_hud_keys_cleared(&H->hud);
	kp_t_ok(T, H->hud.pad.shift == KP_UI_PAD_SHIFT_OFF && ui->input.keys[0] == 0, "off with the key bytes");
	kp_ui_set_active(ui, 1);
	/* a short view: the opened column above the console */
	kp_hud_pad(&H->hud, 1, 4);
	frame(H, 1280, 480, now += 16, 0, NO_CURSOR, CAMERA(0, 0));
	pad_tap(H, KP_UI_PAD_TOGGLE);
	frame(H, 1280, 480, now += 16, 0, NO_CURSOR, CAMERA(0, 0));
	kp_t_ok(T, H->hud.pad.open && H->hud.pad.bh == KP_HUD_PAD_MIN_PX, "opened, its buttons the shortest: %d",
		H->hud.pad.bh);
	kp_t_ok(T, H->hud.pad.count < KP_UI_PAD_BUTTONS && H->hud.pad.y + H->hud.pad.h <= 480 - KP_HUD_CONSOLE_ROWS,
		"%d buttons down to %d", H->hud.pad.count, H->hud.pad.y + H->hud.pad.h);
}

/* A tap on the minimap moves the view there, a drag on it moves it on, as the mouse's press and drag: on a wide
 * screen and on a phone's narrow one. */
static void touch_minimap_moves_the_view(KpT *T)
{
	static const int32_t screens[][2] = { { 1280, 720 }, { 540, 1151 }, { 385, 822 } };
	size_t n;
	int f2;
	for (n = 0; n < sizeof screens / sizeof screens[0]; n++) {
		Hud *H;
		Frame f;
		KpTouch touch;
		KpTouchHost host;
		TouchHost th;
		const KpUiControl *k;
		int32_t w = screens[n][0], h = screens[n][1], minimap, px = 0, py = 0, x, y;
		if (!ready(T, "test_hud.touch_minimap_moves_the_view", TERRAN01)) return;
		H = with_hud(T, terran01(T), w, h);
		f = frame(H, w, h, 1016, 0, NO_CURSOR, CAMERA(0, 0));
		minimap = dialog_of(H->ui, "rez\\minimap.bin", 0);
		kp_t_ok(T, minimap >= 0 && kp_canvas_place(H->hud.canvas, minimap, &px, &py), "%dx%d: the minimap placed", w, h);
		k = &H->ui->controls[minimap];
		memset(&th, 0, sizeof th);
		th.H = H;
		th.cx = f.x;
		th.cy = f.y;
		memset(&host, 0, sizeof host);
		host.ud = &th;
		host.target = touch_target;
		host.mouse = touch_mouse;
		host.cancel = touch_cancel;
		kp_touch_init(&touch, &host);
		x = px + 70 - k->left; /* the minimap image's bottom rows: the view at the map's bottom */
		y = py + 470 - k->top;
		kp_t_eq(T, kp_hud_touch_target(&H->hud, x, y, f.x, f.y), KP_TOUCH_PANEL, "%dx%d: the minimap a panel's", w, h);
		kp_touch_event(&touch, KP_TOUCH_DOWN, 1, (double)x, (double)y, 2000);
		for (f2 = 0; f2 < 6; f2++) {
			frame(H, w, h, 2016 + 16 * (uint32_t)f2, 1, NO_CURSOR, CAMERA(th.cx, th.cy));
			kp_touch_frame(&touch, 2016 + 16 * (uint32_t)f2);
		}
		kp_touch_event(&touch, KP_TOUCH_UP, 1, (double)x, (double)y, 2120);
		frame(H, w, h, 2140, 1, NO_CURSOR, CAMERA(th.cx, th.cy));
		kp_t_ok(T, th.moved && th.cy > 0, "%dx%d: the tap moved the view down (%d,%d)", w, h, (int)th.cx, (int)th.cy);
	}
}

/* A tap on the selected unit's portrait centres the view on the unit (CenterScreenOnUnit 0x422b10), as the mouse's
 * click there. */
static void touch_portrait_centres_the_view(KpT *T)
{
	Hud *H;
	KpGame *g;
	KpTouch touch;
	KpTouchHost host;
	TouchHost th;
	const KpUiControl *c;
	int64_t a, cx, cy;
	int32_t dialog, px = 0, py = 0, x, y;
	if (!ready(T, "test_hud.touch_portrait_centres_the_view", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	kp_t_ok(T, a != 0, "a Marine");
	cx = max64(0, g->u.x[a] - 640);
	cy = max64(0, g->u.y[a] - 300) & ~7;
	frame(H, 1280, 720, 1000, 0, NO_CURSOR, CAMERA(cx, cy));
	memset(&th, 0, sizeof th);
	th.H = H;
	th.cx = cx;
	th.cy = cy;
	memset(&host, 0, sizeof host);
	host.ud = &th;
	host.target = touch_target;
	host.mouse = touch_mouse;
	host.cancel = touch_cancel;
	kp_touch_init(&touch, &host);
	tap_at(&touch, g->u.x[a] - cx, g->u.y[a] - cy, 1500);
	frame(H, 1280, 720, 1600, 1, NO_CURSOR, CAMERA(cx, cy));
	kp_t_ok(T, H->ui->hud.status_unit == a, "the Marine's status");
	/* the view away from the Marine */
	th.cx = g->u.x[a] > 2000 ? 0 : g->map_w_px - 1280;
	th.cy = 0;
	th.moved = 0;
	frame(H, 1280, 720, 1700, 1, NO_CURSOR, CAMERA(th.cx, th.cy));
	c = &H->ui->controls[H->ui->portrait.control];
	kp_t_ok(T, c->slot.unit == a, "the Marine's portrait");
	dialog = c->parent;
	kp_t_ok(T, kp_canvas_place(H->hud.canvas, dialog, &px, &py), "the portrait's dialog placed");
	x = px + (c->left + c->right) / 2; /* a control's rectangle is its dialog's */
	y = py + (c->top + c->bottom) / 2;
	kp_t_eq(T, kp_hud_touch_target(&H->hud, x, y, th.cx, th.cy), KP_TOUCH_PANEL, "the portrait a panel's");
	tap_at(&touch, x, y, 2000);
	kp_t_ok(T, th.moved, "the tap moved the view");
	kp_t_ok(T, g->u.x[a] >= th.cx && g->u.x[a] < th.cx + 1280 && g->u.y[a] >= th.cy && g->u.y[a] < th.cy + 640,
		"the Marine in the view: (%d,%d) at (%d,%d)", (int)g->u.x[a], (int)g->u.y[a], (int)th.cx, (int)th.cy);
}

/* A phone's Back in a game: F10 opens the game menu (the game's Escape would skip the transmissions), then Escape
 * closes it. */
static void back_opens_and_closes_the_game_menu(KpT *T)
{
	Hud *H;
	KpUi *ui;
	uint32_t now = 1016;
	uint16_t vk;
	int k, pass;
	char name[128];
	if (!ready(T, "test_hud.back_opens_and_closes_the_game_menu", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	frame(H, 1280, 720, now, 1, NO_CURSOR, CAMERA(0, 0));
	for (pass = 0; pass < 2; pass++) {
		vk = kp_hud_back_key(ui);
		kp_t_eq(T, vk, pass == 0 ? KP_HUD_VK_F10 : KP_HUD_VK_ESCAPE, pass == 0 ? "the game: F10" : "the menu: Escape");
		kp_hud_key(ui, 1, vk, 0);
		kp_hud_key(ui, 0, vk, 0);
		for (k = 0; k < 10; k++) {
			now += 16;
			kp_t_ui_idle(ui);
			frame(H, 1280, 720, now, 0, NO_CURSOR, KEEP);
		}
		if (pass == 0) {
			kp_t_ok(T, ui->modeless >= 0 && strcmp(kp_t_ui_bin(ui, ui->modeless, name, sizeof name), "rez\\gamemenu.bin") == 0,
				"Back opened the game menu");
		} else {
			kp_t_ok(T, ui->modeless < 0, "Back closed the game menu");
		}
	}
}

/* A trigger's camera pan goes on with no pointer (the touch mode's frames): it arrives, its wait ends and the minimap
 * moves the view again (the pan holds the view while it runs). Before, only the mouse's frames stepped it: in the touch
 * mode the pan never ended, the minimap and the portrait did nothing and the trigger waited forever. It arrives from a
 * view off the original's 8-pixel grid too (a two-finger pan's, a rotation's kept centre): its smallest step is 8
 * pixels, so a view 3 pixels from the target never got there and the pan held the view for good. */
static void a_pan_ends_without_a_pointer(KpT *T)
{
	static const int64_t STARTS[][2] = { { 0, 0 }, { 203, 85 } };
	size_t n;
	for (n = 0; n < sizeof STARTS / sizeof STARTS[0]; n++) {
		Hud *H;
		Frame f;
		int64_t x = 0, y = 0;
		uint32_t now = 1016;
		int k, released = 0;
		if (!ready(T, "test_hud.a_pan_ends_without_a_pointer", TERRAN01)) return;
		H = with_hud(T, terran01(T), 1280, 720);
		frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(0, 0)); /* the game's first view replaces the host's */
		now += 16;
		f = frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(STARTS[n][0], STARTS[n][1]));
		x = f.x;
		y = f.y;
		kp_ui_start_pan(H->ui, 1600, 1200);
		for (k = 0; k < 400 && H->ui->input.scroll.pan; k++) {
			now += 16;
			f = frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(x, y));
			x = f.x;
			y = f.y;
			released |= f.released;
			if (H->ui->input.scroll.pan && x == H->ui->input.scroll.pan_x && y == H->ui->input.scroll.pan_y) {
				kp_ui_end_pan(H->ui); /* the trigger's wait ended: the game ends the pan (its released callback) */
			}
		}
		kp_t_ok(T, released, "from %d,%d: the pan's wait released (the view at %d,%d)", (int)STARTS[n][0],
			(int)STARTS[n][1], (int)x, (int)y);
		kp_t_ok(T, x > 0 && y > 0, "the view went toward the target: %d,%d", (int)x, (int)y);
		kp_t_ok(T, !H->ui->input.scroll.pan, "the pan ended");
	}
}

/* The status panel's leader skips a disabled first unit (0x49c140), in the HUD and for the placement mode alike. */
static void status_leader_skips_a_disabled_first_unit(KpT *T)
{
	Hud *H;
	KpGame *g;
	int64_t a, b;
	if (!ready(T, "test_hud.status_leader_skips_a_disabled_first_unit", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, MARINE, 0);
	b = own_unit(g, 1, MARINE, 1);
	kp_t_ok(T, a != 0 && b != 0 && a != b, "two Marines");
	memset(g->local_selection, 0, sizeof g->local_selection);
	g->local_selection[0] = a;
	g->local_selection[1] = b;
	kp_t_eq(T, kp_selection_leader(g), a, "equal ranks: the earlier unit");
	g->u.lockdown_timer[a] = 100;
	kp_t_eq(T, kp_selection_leader(g), b, "the first unit locked down: the next leads");
	g->local_selection_serial++;
	frame(H, 1280, 720, 1000, 1, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, 1016, 1, NO_CURSOR, CAMERA(0, 0));
	kp_t_eq(T, H->ui->hud.status_unit, b, "the HUD agrees");
	g->u.lockdown_timer[b] = 100;
	kp_t_eq(T, kp_selection_leader(g), a, "both disabled: the earlier unit");
}

/* The placement mode's builder is the leader: a locked-down first SCV does not close it while an enabled one follows,
 * and it closes when every builder is disabled (CanPlaceCurrent 0x47db60 on 0x6ab4c4). */
static void placement_follows_the_status_leader(KpT *T)
{
	Hud *H;
	KpGame *g;
	int64_t a, b;
	if (!ready(T, "test_hud.placement_follows_the_status_leader", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	a = own_unit(g, 1, SCV, 0);
	b = own_unit(g, 1, SCV, 1);
	kp_t_ok(T, a != 0 && b != 0 && a != b, "two SCVs");
	memset(g->local_selection, 0, sizeof g->local_selection);
	g->local_selection[0] = a;
	g->local_selection[1] = b;
	kp_scalar_set(g, KP_COMMAND_PLAYER, g->local_player);
	kp_placement_start(g, 30, 109);
	kp_placement_recheck(g);
	kp_t_eq(T, kp_scalar(g, KP_PLACEMENT_ACTIVE), 1, "two enabled SCVs: the mode stays");
	g->u.lockdown_timer[a] = 100;
	kp_placement_recheck(g);
	kp_t_eq(T, kp_scalar(g, KP_PLACEMENT_ACTIVE), 1, "the first locked down: the second builds");
	g->u.lockdown_timer[b] = 100;
	kp_placement_recheck(g);
	kp_t_eq(T, kp_scalar(g, KP_PLACEMENT_ACTIVE), 0, "every builder disabled: the mode closes");
}

/* A placement's touch: a point on the preview's footprint is its ghost's (the tap that places it), one off it moves it
 * (kp_ui_placement_at, phase 10). A Supply Depot (3 x 2 tiles) at the pointer's tile. */
static void touch_placement_knows_its_ghost(KpT *T)
{
	Hud *H;
	if (!ready(T, "test_hud.touch_placement_knows_its_ghost", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	frame(H, 1280, 720, 1016, 0, NO_CURSOR, CAMERA(0, 0));
	kp_ui_start_placement(H->ui, 30, 109);
	input(H, MOUSE_MOVE, 400, 300, 0, 0);
	frame(H, 1280, 720, 1032, 0, KP_HUD_POINTER_AIM, 400, 300, CAMERA(0, 0));
	kp_t_eq(T, kp_hud_touch_target(&H->hud, 410, 310, 0, 0), KP_TOUCH_GHOST, "on the footprint");
	kp_t_eq(T, kp_hud_touch_target(&H->hud, 479, 351, 0, 0), KP_TOUCH_GHOST, "its last pixel (from 384,288)");
	kp_t_eq(T, kp_hud_touch_target(&H->hud, 480, 300, 0, 0), KP_TOUCH_PLACE, "past its right");
	kp_t_eq(T, kp_hud_touch_target(&H->hud, 350, 250, 0, 0), KP_TOUCH_PLACE, "off it");
	kp_ui_end_placement(H->ui);
	kp_t_eq(T, kp_hud_touch_target(&H->hud, 410, 310, 0, 0), KP_TOUCH_SELECT, "the placement over");
}

/* An add-on's placement (the Command Center's Comsat Station) starts with its preview beside the parent as it stands,
 * not at the cursor: the pointer is on the tile the add-on takes, the preview's footprint holds the point the host
 * parks it at once, and the tile is one the placement accepts (phase 10). */
static void addon_preview_starts_beside_its_parent(KpT *T)
{
	Hud *H;
	int64_t cc;
	int32_t x, y, again_x, again_y, sprite, px;
	int64_t tile_x, tile_y;
	uint32_t now = 1016;
	Frame f;
	if (!ready(T, "test_hud.addon_preview_starts_beside_its_parent", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	cc = own_unit(H->g, 1, COMMAND_CENTER, 0);
	kp_t_ok(T, cc != 0, "a Command Center");
	sprite = kp_unit_sprite(H->g, cc);
	frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(0, 0)); /* the game's first view replaces the host's */
	now += 16;
	f = frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(H->g->w->spr.x[sprite] - 600, H->g->w->spr.y[sprite] - 300));
	kp_select_locally(H->g, &cc, 1);
	now += 100;
	frame(H, 1280, 720, now, 1, NO_CURSOR, CAMERA(f.x, f.y));
	kp_t_eq(T, H->ui->hud.status_unit, cc, "the Command Center is the status unit");
	input(H, MOUSE_MOVE, 150, 700, f.x, f.y); /* the pointer on the console, as at a button's press */
	kp_ui_start_placement(H->ui, 36, COMSAT);
	kp_t_eq(T, H->ui->input.placement_parent, COMMAND_CENTER, "the parent's preview too");
	kp_t_ok(T, H->ui->placement.shown[1], "the add-on's preview shows with the pointer on the console");
	kp_t_eq(T, H->ui->placement.error, 0, "the parent's own place takes its add-on");
	kp_t_eq(T, H->ui->placement.tile_x * 32, H->g->w->spr.x[sprite] + 64, "beside the parent's right edge");
	kp_t_ok(T, kp_ui_placement_take_anchor(H->ui, &x, &y), "the host takes the point");
	kp_t_ok(T, kp_ui_placement_at(H->ui, x, y), "the point is on the preview");
	kp_t_ok(T, !kp_ui_placement_take_anchor(H->ui, &again_x, &again_y), "once");
	kp_t_eq(T, kp_hud_touch_target(&H->hud, x, y, f.x, f.y), KP_TOUCH_GHOST, "a tap there is the preview's");
	/* a touch on a panel (the cancel button) puts the pointer there in its dialog's coordinates, inside the larger view:
	 * the preview stays */
	tile_x = H->ui->placement.tile_x;
	tile_y = H->ui->placement.tile_y;
	px = H->ui->placement.x[1];
	input(H, MOUSE_MOVE, 150, 700, f.x, f.y);
	now += 16;
	frame(H, 1280, 720, now, 1, KP_HUD_POINTER_AIM, 150, 700, CAMERA(f.x, f.y));
	kp_t_ok(T, H->ui->placement.tile_x == tile_x && H->ui->placement.tile_y == tile_y && H->ui->placement.x[1] == px,
		"the preview stays while the pointer is on a panel");
	kp_t_ok(T, H->ui->placement.shown[1], "and shows");
	kp_ui_end_placement(H->ui);
	kp_t_ok(T, !kp_ui_placement_take_anchor(H->ui, &x, &y), "none after the placement");
}

/* The original's interface keeps the pointer where it is: without the layout host's choice (ui->addon_anchor) an
 * add-on's preview starts at the pointer and the layout's answer for it stays (the anchor's 0 stuck in a host that never
 * answers, the UI oracle's, and kept the console's dialogs out of every later click); with it, the add-on's tile in the
 * view's partial first column, which ScreenToPlacementTile snaps to the next tile, gets no anchor. */
static void addon_anchor_is_the_layouts_alone(KpT *T)
{
	Hud *H;
	int64_t cc, edge;
	int32_t x, y, sprite;
	int16_t mouse_x, mouse_y;
	int8_t over;
	uint32_t now = 1016;
	Frame f;
	if (!ready(T, "test_hud.addon_anchor_is_the_layouts_alone", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	cc = own_unit(H->g, 1, COMMAND_CENTER, 0);
	kp_t_ok(T, cc != 0, "a Command Center");
	sprite = kp_unit_sprite(H->g, cc);
	frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(0, 0)); /* the game's first view replaces the host's */
	now += 16;
	f = frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(H->g->w->spr.x[sprite] - 600, H->g->w->spr.y[sprite] - 300));
	kp_select_locally(H->g, &cc, 1);
	now += 100;
	frame(H, 1280, 720, now, 1, NO_CURSOR, CAMERA(f.x, f.y));
	input(H, MOUSE_MOVE, 5, 700, f.x, f.y); /* the pointer on the console, as at a button's press */
	H->ui->addon_anchor = 0;
	mouse_x = H->ui->mouse_x;
	mouse_y = H->ui->mouse_y;
	over = H->ui->input.over_console;
	kp_ui_start_placement(H->ui, 36, COMSAT);
	kp_t_eq(T, H->ui->input.placement_parent, COMMAND_CENTER, "an add-on's placement");
	kp_t_ok(T, !kp_ui_placement_take_anchor(H->ui, &x, &y), "no anchor");
	kp_t_ok(T, H->ui->mouse_x == mouse_x && H->ui->mouse_y == mouse_y, "the pointer stays");
	kp_t_eq(T, H->ui->input.over_console, over, "the layout's answer stays");
	kp_ui_end_placement(H->ui);
	H->ui->addon_anchor = 1;
	edge = H->g->w->spr.x[sprite] + 64 + 8; /* the add-on's first tile starts 64 pixels right of the centre */
	now += 16;
	frame(H, 1280, 720, now, 0, NO_CURSOR, CAMERA(edge, f.y));
	kp_t_eq(T, H->ui->input.screen_x, edge, "the view 8 pixels into the add-on's first tile");
	kp_ui_start_placement(H->ui, 36, COMSAT);
	kp_t_ok(T, !kp_ui_placement_take_anchor(H->ui, &x, &y), "a tile no view point gives back has no anchor");
	kp_ui_end_placement(H->ui);
}

/* A rotation keeps the view's centre (plan section 2.1): 1280 x 720 to 720 x 1280 and back. */
static void a_new_screen_keeps_the_view_centre(KpT *T)
{
	int64_t x = 1000, y = 800;
	kp_hud_keep_focus(1280, 720, 720, 1280, &x, &y);
	kp_t_eq(T, x, 1000 + 280, "the centre's column: 1000 + 640 = 1280 + 360");
	kp_t_eq(T, y, 800 - 280, "and its row: 800 + 320 = 520 + 600");
	kp_hud_keep_focus(720, 1280, 1280, 720, &x, &y);
	kp_t_ok(T, x == 1000 && y == 800, "back where it was");
}

/* The portraits' mode (SetPortraitMode 0x4a6e90) shows the status unit's portrait again in the new mode: its idle
 * movie opens anew (ShowPortrait 0x4a6f10(1)), with the idle variant's draw of the portrait generator. */
static void portrait_mode_shows_the_portrait_again(KpT *T)
{
	Hud *H;
	KpUiPortrait *p;
	int64_t unit;
	uint32_t now = 1016;
	int k, frame_before;
	KpRngPortrait rng;
	if (!ready(T, "test_hud.portrait_mode_shows_the_portrait_again", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	p = &H->ui->portrait;
	unit = own_unit(H->g, 1, -1, 0);
	kp_t_ok(T, unit != 0, "a unit");
	kp_select_locally(H->g, &unit, 1);
	for (k = 0; k < 20; k++) {
		now += 100;
		frame(H, 1280, 720, now, 1, NO_CURSOR, CAMERA(0, 0));
	}
	frame_before = p->video.open ? (int)p->video.smk.frame : -1;
	rng = p->rng;
	kp_t_ok(T, p->video.open == 1 && frame_before > 0, "the idle movie plays");
	kp_t_eq(T, p->mode, 2, "animated");
	kp_ui_portrait_set_mode(H->ui, 2);
	kp_t_eq(T, p->video.open, 1, "the movie again");
	kp_t_ok(T, (int)p->video.smk.frame < frame_before, "from its start");
	kp_t_ok(T, p->rng.x != rng.x || p->rng.y != rng.y || p->rng.z != rng.z, "the idle variant drawn again");
	kp_ui_portrait_set_mode(H->ui, 0);
	kp_t_eq(T, p->mode, 0, "none");
}

/* A paused game's minimap takes no press (MinimapImageProc 0x46d6a0 at IsGamePaused 0x47cb60): a left press leaves
 * the view, a right press orders nothing; unpaused both work. */
static Input press(Hud *H, int down, int up, int32_t x, int32_t y, int64_t cx, int64_t cy)
{
	Input r;
	input(H, MOUSE_MOVE, x, y, cx, cy);
	r = input(H, down, x, y, cx, cy);
	input(H, up, x, y, cx, cy);
	return r;
}

static void paused_minimap_takes_no_press(KpT *T)
{
	Hud *H;
	Frame f;
	Input r;
	int64_t unit;
	int32_t minimap, px = 0, py = 0, x, y;
	if (!ready(T, "test_hud.paused_minimap_takes_no_press", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	unit = own_unit(H->g, 1, -1, 0);
	kp_t_ok(T, unit != 0, "a unit");
	kp_select_locally(H->g, &unit, 1);
	f = frame(H, 1280, 720, 1016, 1, NO_CURSOR, CAMERA(0, 0));
	minimap = dialog_of(H->ui, "rez\\minimap.bin", 0);
	kp_t_ok(T, minimap >= 0 && kp_canvas_place(H->hud.canvas, minimap, &px, &py), "the minimap placed");
	x = px + 70 - H->ui->controls[minimap].left; /* the minimap image's bottom rows */
	y = py + 470 - H->ui->controls[minimap].top;
	kp_scalar_set(H->g, KP_PAUSED, 1);
	r = press(H, LEFT_DOWN, LEFT_UP, x, y, f.x, f.y);
	kp_t_ok(T, !r.moved, "paused: the view stays");
	r = press(H, RIGHT_DOWN, RIGHT_UP, x, y, f.x, f.y);
	kp_t_eq(T, r.commands, 0, "paused: no order");
	kp_scalar_set(H->g, KP_PAUSED, 0);
	r = press(H, LEFT_DOWN, LEFT_UP, x, y, f.x, f.y);
	kp_t_ok(T, r.moved && r.y > 0, "the view moves down");
	r = press(H, RIGHT_DOWN, RIGHT_UP, x, y, f.x, f.y);
	kp_t_ok(T, r.commands > 0, "the right press orders the selection");
}

/* A click on the portrait centres the view on its speaker (PortraitControlInteract 0x4a6d30: user code 2 with a unit,
 * CenterScreenOnUnit 0x422b10): the selected unit's portrait. */
static int64_t clamp8(int64_t v, int64_t hi)
{
	v = max64(0, min64(v, hi));
	return v - v % 8;
}

static void portrait_click_centres_its_unit(KpT *T)
{
	Hud *H;
	KpGame *g;
	Input r;
	int64_t unit, x, y, tx, ty;
	int32_t portrait, c, px = 0, py = 0;
	int32_t s;
	const KpUiControl *k;
	if (!ready(T, "test_hud.portrait_click_centres_its_unit", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	g = H->g;
	unit = own_unit(g, 0, -1, 0);
	kp_t_ok(T, unit != 0, "a unit of the local player");
	kp_select_locally(g, &unit, 1);
	frame(H, 1280, 720, 1016, 1, NO_CURSOR, CAMERA(0, 0));
	frame(H, 1280, 720, 1116, 0, NO_CURSOR, CAMERA(0, 0));
	kp_hud_take_camera(H->ui, &x, &y);
	portrait = dialog_of(H->ui, "rez\\statport.bin", 0);
	kp_t_ok(T, portrait >= 0 && kp_canvas_place(H->hud.canvas, portrait, &px, &py), "the portrait placed");
	c = child_of(H->ui, portrait, 1);
	kp_t_ok(T, c >= 0, "the portrait's control");
	k = &H->ui->controls[c];
	x = px + half(k->left + k->right); /* the control's rectangle is the dialog's */
	y = py + half(k->top + k->bottom);
	input(H, MOUSE_MOVE, x, y, 0, 0);
	input(H, LEFT_DOWN, x, y, 0, 0);
	r = input(H, LEFT_UP, x, y, 0, 0);
	/* the unit's tile at the wide view's centre, within the view's scroll limits (SetScreenPosition 0x40b450) */
	s = (int32_t)g->u.sprite[unit];
	tx = g->w->spr.x[s] / 32;
	ty = g->w->spr.y[s] / 32;
	kp_t_ok(T, r.moved, "the view moved");
	kp_t_eq(T, r.x, clamp8((tx - 1280 / 32 / 2) * 32, g->map_w_px - 1280), "the view's x");
	kp_t_eq(T, r.y, clamp8((ty - 640 / 32 / 2) * 32, g->map_h_px - 12 * 32 - (640 - 400) + 8), "the view's y");
	kp_t_ok(T, r.x != 0 || r.y != 0, "the view moved");
}

/* The portrait's hotkey (the space, statport.bin's control -10; PortraitHotkey 0x4a6760), a character of the host's
 * text, moves the view to the last transmission: a trigger portrait at a unit keeps the original's view's screen with the unit at its centre
 * (0x527014), which a wide view moves so the unit stays at its centre. */
static void portrait_hotkey_centres_the_last_transmission(KpT *T)
{
	Hud *H;
	KpUi *ui;
	KpGame *g;
	int64_t n, unit = 0, x = 0, y = 0, sx, sy;
	if (!ready(T, "test_hud.portrait_hotkey_centres_the_last_transmission", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	ui = H->ui;
	g = H->g;
	kp_ui_set_view(ui, 1280, 640);
	for (n = 1; n <= KP_UNITS && unit == 0; n++) {
		if (g->u.sprite[n] != -1 && g->u.x[n] > 1000 && g->u.y[n] > 700 && g->u.x[n] < g->map_w_px - 700
			&& g->u.y[n] < g->map_h_px - 400) {
			unit = n;
		}
	}
	kp_t_ok(T, unit != 0, "a unit away from the map's edges");
	game_event(ui, KP_EVENT_PORTRAIT, g->u.type[unit], 2000, unit);
	kp_ui_set_screen(ui, 0, 0);
	kp_hud_take_camera(ui, &x, &y);
	kp_hud_text(ui, " "); /* the host's text: the view it moved is the host's to take (kp_app_input.c) */
	kp_t_ok(T, kp_hud_take_camera(ui, &x, &y), "the view moved");
	sx = g->w->spr.x[g->u.sprite[unit]];
	sy = g->w->spr.y[g->u.sprite[unit]];
	kp_t_eq(T, x, (sx - 640) - (sx - 640) % 8, "the unit at the wide view's centre");
	kp_t_eq(T, y, (sy - 320) - (sy - 320) % 8, NULL);
}

/* The text lines are the game screen's (DrawTextLines 0x46acd0 in its layer's callback 0x445ea0): the drag box drawn
 * after them lies over them, and the console art over both; a short narrow screen, whose minimap art rises higher than
 * the original's, lifts them as much (kp_layout.c). (The order is checked by what the canvas holds: the box's pixels
 * over a line's and the console's art over the box's. The lines never reach the art, which lifts them on the narrow
 * screens.) */
typedef struct {
	Hud *H;
	uint32_t now;
	uint8_t *art; /* the console art's opaque pixels of the last line_pixels' screen */
} Lines;

static Frame lines_frame(Lines *L, int32_t w, int32_t h, int has_cursor, int64_t x, int64_t y)
{
	L->now += 16;
	return frame(L->H, w, h, L->now, 0, has_cursor, x, y, CAMERA(0, 0));
}

/* The text lines' pixels on a w x h screen after an event (the lines before expired: 7 s), those of them on the
 * console art's opaque pixels without the line, and the lowest row of them. */
static int line_pixels(Lines *L, int32_t w, int32_t h, int64_t kind, int64_t a, int64_t b, int64_t c, int *on_art,
	int32_t *bottom)
{
	const KpCanvas *cv = L->H->hud.canvas;
	int32_t x, y, cols = w < 640 ? w : 640;
	int shown = 0;
	L->now += 8000;
	lines_frame(L, w, h, NO_CURSOR);
	for (y = 0; y < h; y++) {
		for (x = 0; x < cols; x++) L->art[(size_t)y * 640 + (size_t)x] = alpha_at(cv, x, y) == 255;
	}
	hud_event(L->H, kind, a, b, c);
	lines_frame(L, w, h, NO_CURSOR);
	*on_art = 0;
	*bottom = -1;
	for (y = 0; y < h; y++) {
		for (x = 0; x < cols; x++) {
			if (alpha_at(cv, x, y) != OVERLAY_A) continue;
			shown++;
			*bottom = y;
			*on_art += L->art[(size_t)y * 640 + (size_t)x];
		}
	}
	return shown;
}

static void canvas_draws_the_text_lines_with_the_game_view(KpT *T)
{
	Hud *H;
	Lines L;
	Frame f;
	const KpCanvas *c;
	int32_t x, y, hx = -1, hy = -1, bottom, art = 0, box = 0;
	int wide, shown, on_art;
	uint8_t line_index, box_index;
	if (!ready(T, "test_hud.canvas_draws_the_text_lines_with_the_game_view", TERRAN01)) return;
	H = with_hud(T, terran01(T), 1280, 720);
	c = H->hud.canvas;
	L.H = H;
	L.now = 1016;
	L.art = (uint8_t *)calloc(640 * 720, 1);
	kp_t_ok(T, L.art != NULL, "out of memory");
	kp_t_defer(T, free, L.art);
	f = lines_frame(&L, 1280, 720, NO_CURSOR);
	hud_event(H, KP_EVENT_ERROR, H->g->local_player, 1, 0);
	lines_frame(&L, 1280, 720, NO_CURSOR);
	for (y = 0x127; y <= 0x127 + 12 && hx < 0; y++) {
		for (x = 10; x <= 400; x++) {
			if (alpha_at(c, x, y) == OVERLAY_A) {
				hx = x;
				hy = y;
				break;
			}
		}
	}
	kp_t_ok(T, hx >= 0, "the error line drawn");
	line_index = index_at(c, hx, hy);
	input(H, MOUSE_MOVE, hx - 40, hy, f.x, f.y);
	input(H, LEFT_DOWN, hx - 40, hy, f.x, f.y);
	input(H, MOUSE_MOVE, hx + 40, hy + 30, f.x, f.y);
	lines_frame(&L, 1280, 720, CURSOR(hx + 40, hy + 30));
	box_index = index_at(c, hx, hy);
	kp_t_ok(T, box_index != line_index, "the box's top edge over the line's pixel");
	kp_t_eq(T, box_index, index_at(c, hx + 40, hy + 15), "in the box's colour");
	input(H, LEFT_UP, hx + 40, hy + 30, f.x, f.y);
	/* the order of the composition: the lines, the game view's overlays (the box over the line above), then the
	 * console art: a drag box down into the original screen's console art lies under the art */
	lines_frame(&L, 640, 480, NO_CURSOR);
	for (y = 200; y <= 395; y++) art += alpha_at(c, 20, y) == 255;
	kp_t_ok(T, art > 0, "the console art on the box's left edge");
	input(H, MOUSE_MOVE, 20, 200, 0, 0);
	input(H, LEFT_DOWN, 20, 200, 0, 0);
	input(H, MOUSE_MOVE, 130, 395, 0, 0);
	lines_frame(&L, 640, 480, CURSOR(130, 395));
	for (y = 200; y <= 395; y++) {
		box += alpha_at(c, 20, y) == OVERLAY_A;
		art -= alpha_at(c, 20, y) == 255;
	}
	input(H, LEFT_UP, 130, 395, 0, 0);
	kp_t_ok(T, box > 0, "the box's left edge drawn");
	kp_t_eq(T, art, 0, "the console art over the box");
	/* a ring line (a unit that could not be placed: the ring's bottom row) on a short narrow screen stays whole, above
	 * the console's art */
	wide = line_pixels(&L, 1280, 720, KP_EVENT_UNIT_UNPLACED, 0, 10, 20, &on_art, &bottom);
	shown = line_pixels(&L, 540, 600, KP_EVENT_UNIT_UNPLACED, 0, 10, 20, &on_art, &bottom);
	kp_t_ok(T, c->arrangement.top < 290, "the narrow screen's minimap art rises higher than the original's");
	kp_t_eq(T, shown, wide, "the ring line whole");
	kp_t_eq(T, on_art, 0, "none of it over the art");
	kp_t_ok(T, bottom < c->arrangement.top, "above the console's art");
}

/* The placement's preview (placebox.cpp): the hotkeys B and S of an SCV start a Supply Depot's placement, and the
 * canvas's game view shows its ghost and its footprint's cells stippled (StipplePlacementCell 0x405c12: half of each
 * 32 x 32 cell) at the tile under the mouse, which follows the mouse and goes with the placement. */
static int stippled(const KpCanvas *c, int64_t x0, int64_t y0, int64_t x1, int64_t y1)
{
	int counts[256], best = 0;
	int64_t x, y;
	memset(counts, 0, sizeof counts);
	for (y = y0; y <= y1; y++) {
		for (x = x0; x <= x1; x++) {
			uint8_t index, alpha;
			kp_canvas_pixel(c, (int32_t)x, (int32_t)y, &index, &alpha);
			if (alpha == OVERLAY_A && ++counts[index] > best) best = counts[index];
		}
	}
	return best;
}

/* The text box's prompt (SetTextboxPrompt 0x4b38c0: control 5, network.tbl 0x40) while the text box is closed, or
 * NULL. */
static const char *prompt(const KpUi *ui)
{
	int32_t d = dialog_of(ui, "textbox", 1), c;
	if (d < 0 || (c = child_of(ui, d, 5)) < 0) return NULL;
	return (ui->controls[c].flags & SHOWN) != 0 && ui->controls[c].text ? (const char *)ui->controls[c].text : NULL;
}

static void canvas_draws_the_placement_preview(KpT *T)
{
	static const uint16_t KEYS[2][2] = { { 66, 98 }, { 83, 115 } };
	Hud *H;
	KpGame *g;
	const KpCanvas *c;
	int64_t scv = 0, n, cx, cy, tx, ty, x0, y0;
	uint32_t now = 1016;
	int k;
	const char *p;
	if (!ready(T, "test_hud.canvas_draws_the_placement_preview", BUILD_TERRAN)) return;
	H = with_hud(T, kp_t_game(T, BUILD_TERRAN, 946684819u, 0, NULL), 1280, 720);
	g = H->g;
	c = H->hud.canvas;
	for (n = 1; n <= KP_UNITS && scv == 0; n++) {
		if (g->u.type[n] == SCV && g->u.owner[n] == g->local_player) scv = n;
	}
	kp_t_ok(T, scv != 0, "an SCV of the local player");
	g->players.minerals[g->local_player] = 1000;
	kp_select_locally(g, &scv, 1);
	cx = max64(0, g->u.x[scv] - 640);
	cy = max64(0, g->u.y[scv] - 320);
	now += 300; /* each press releases (SchedulePressRelease 0x4c3570) before the next */
	frame(H, 1280, 720, now, 1, CURSOR(600, 300), CAMERA(cx, cy));
	for (k = 0; k < 2; k++) {
		type_key(H->ui, KEYS[k][0], KEYS[k][1]);
		now += 300;
		frame(H, 1280, 720, now, 0, CURSOR(600, 300), CAMERA(cx, cy));
	}
	input(H, MOUSE_MOVE, 700, 300, cx, cy);
	now += 300;
	frame(H, 1280, 720, now, 0, CURSOR(700, 300), CAMERA(cx, cy));
	kp_t_ok(T, kp_ui_game_view_active(H->ui), "the preview shows");
	p = prompt(H->ui);
	kp_t_eq_str(T, p ? p : "(none)", "Select Location", "the placement's prompt");
	/* the depot's 3 x 2 cells at the tile under the mouse, half of their pixels in one stipple colour */
	tx = (700 + cx) / 32;
	ty = (300 + cy) / 32;
	x0 = tx * 32 - cx;
	y0 = ty * 32 - cy;
	kp_t_eq(T, stippled(c, x0, y0, x0 + 3 * 32 - 1, y0 + 2 * 32 - 1), 3 * 2 * 512, "the cells stippled");
	input(H, MOUSE_MOVE, 300, 200, cx, cy);
	now += 300;
	frame(H, 1280, 720, now, 0, CURSOR(300, 200), CAMERA(cx, cy));
	kp_t_ok(T, stippled(c, x0 + 8, y0 + 8, x0 + 3 * 32 - 9, y0 + 2 * 32 - 9) < 100, "the preview followed the mouse");
	input(H, RIGHT_DOWN, 300, 200, cx, cy); /* CancelPlacementRightClick 0x448760 */
	input(H, RIGHT_UP, 300, 200, cx, cy);
	now += 300;
	frame(H, 1280, 720, now, 0, CURSOR(300, 200), CAMERA(cx, cy));
	kp_t_ok(T, !kp_ui_game_view_active(H->ui), "the preview goes with the placement");
	kp_t_ok(T, prompt(H->ui) == NULL, "and its prompt");
	kp_t_eq(T, stippled(c, 250, 150, 450, 330), 0, "nothing left on the canvas");
}

/* The game menu composited onto the backdrop (BlitDialogToScreen 0x4c5630) lies under the console: the console art's
 * holes keep it, in a layout whose console starts below the menu's rectangle too. */
static void canvas_keeps_a_menu_under_the_console_art(KpT *T)
{
	KpOracleGame *og;
	KpOracleUi *u;
	KpUi *ui;
	KpCanvas *c;
	KpPanel panels[KP_CANVAS_PANELS];
	const KpUiSurface *bitmap;
	int32_t d, o, x, y, px = 0, py = 0;
	uint32_t now = 1000;
	int k, count = 0, drawn = 0;
	char name[128];
	if (!kp_t_ready(T, "test_hud.canvas_keeps_a_menu_under_the_console_art", MENU_FILES)) return;
	og = terran01(T);
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	ui = u->ui;
	kp_ui_font_set(ui, 1);
	kp_t_ok(T, kp_ui_apply_theme(ui, kp_oracle_race_theme(1)) == 0, "ui: no terran GRP");
	ui->now = now;
	kp_t_ok(T, kp_ui_hud_create(ui, og->g, NULL) == 0, "ui: the console: %s", ui->error);
	kp_ui_window_key(ui, 1, 0x79, 0); /* F10: the game menu */
	kp_ui_window_key(ui, 0, 0x79, 0);
	for (k = 0; k < 10; k++) {
		now += 16;
		ui->now = now;
		kp_ui_tick(ui, now);
		kp_t_ui_idle(ui);
		kp_ui_present(ui);
	}
	d = ui->modeless;
	kp_t_ok(T, d >= 0, "the game menu");
	kp_t_eq_str(T, kp_t_ui_bin(ui, d, name, sizeof name), "rez\\gamemenu.bin", NULL);
	for (o = ui->open; o >= 0 && count < KP_CANVAS_PANELS; o = ui->controls[o].next) count++;
	k = count;
	for (o = ui->open; o >= 0 && k > 0; o = ui->controls[o].next) panel_of(ui, o, &panels[--k]); /* bottom first */
	c = canvas(T);
	kp_canvas_compose(c, ui, 1024, 576, panels, count, -1);
	kp_t_ok(T, kp_canvas_place(c, d, &px, &py), "the menu placed");
	bitmap = &ui->controls[d].bitmap;
	kp_t_ok(T, bitmap->pixels != NULL, "the menu's bitmap");
	for (y = 0; y < bitmap->h; y += 4) {
		for (x = 0; x < bitmap->w; x += 4) {
			if (bitmap->pixels[y * bitmap->w + x] == 0) continue;
			drawn += alpha_at(c, px + x, py + y) != 0 ? 0 : 1;
		}
	}
	kp_t_eq(T, drawn, 0, "every pixel of the menu shows (opaque or blended over the world)");
}

/* The game menu's translucent background (BlitSingleColourBlend 0x4ca9b0 onto the screen buffer) blends with the
 * text lines under it as the original's screen holds them: on the canvas, not with the world in the render pass. */
static void canvas_blends_a_menu_over_the_text_lines(KpT *T)
{
	static const int32_t ALL[4] = { 0, 0, 639, 479 };
	Hud *H;
	KpUi *ui;
	const KpCanvas *c;
	const KpUiSurface *lines, *bitmap;
	uint8_t row[256], colour;
	uint32_t now = 1016;
	int32_t d, x, y, px = 0, py = 0, lx = 0, ly = 0;
	int k, over = 0, wrong = 0, world = 0;
	char name[128];
	if (!ready(T, "test_hud.canvas_blends_a_menu_over_the_text_lines", TERRAN01)) return;
	H = with_hud(T, terran01(T), 640, 480);
	ui = H->ui;
	c = H->hud.canvas;
	frame(H, 640, 480, now, 1, NO_CURSOR, CAMERA(0, 0));
	for (k = 0; k < 11; k++) game_event(ui, KP_EVENT_UNIT_UNPLACED, MARINE, 1234, 567); /* the message rows */
	kp_ui_window_key(ui, 1, 0x79, 0); /* F10: the game menu */
	kp_ui_window_key(ui, 0, 0x79, 0);
	for (k = 0; k < 10; k++) {
		now += 16;
		kp_t_ui_idle(ui);
		frame(H, 640, 480, now, 0, NO_CURSOR, KEEP);
	}
	d = ui->modeless;
	kp_t_ok(T, d >= 0 && strcmp(kp_t_ui_bin(ui, d, name, sizeof name), "rez\\gamemenu.bin") == 0, "the game menu");
	kp_ui_lines_expire(ui);
	lines = kp_ui_lines_layer(ui);
	kp_t_ok(T, lines != NULL, "the text lines");
	kp_ui_canvas_blend_row(ui, row);
	colour = ui->effects.colour[0];
	kp_t_ok(T, kp_canvas_place(c, d, &px, &py), "the menu placed");
	kp_t_ok(T, kp_layout_place(&c->arrangement, "lines", ALL, &lx, &ly), "the lines placed");
	bitmap = &ui->controls[d].bitmap;
	for (y = 0; y < bitmap->h; y++) {
		for (x = 0; x < bitmap->w; x++) {
			int32_t sx = px + x, sy = py + y, ox = sx - lx, oy = sy - ly;
			uint8_t line = 0, index, alpha;
			if (bitmap->pixels[y * bitmap->w + x] != colour) continue;
			if (ox >= 0 && oy >= 0 && ox < lines->w && oy < lines->h) line = lines->pixels[oy * lines->w + ox];
			kp_canvas_pixel(c, sx, sy, &index, &alpha);
			if (line != 0) {
				over++;
				if (alpha != 255 || index != row[line]) wrong++;
			} else if (alpha == KP_UI_CANVAS_BLEND_A) {
				world++;
			}
		}
	}
	kp_t_ok(T, over > 0, "text line pixels under the menu");
	kp_t_eq(T, wrong, 0, "each blended with its line pixel");
	kp_t_ok(T, world > 0, "and the rest over the world");
	/* with the vector text the lines' glyphs under the menu stay, in the menu's blend of their colours (ADR 0011) */
	{
		const KpUiCanvas *v = &c->canvas;
		uint8_t codes[256], fills[256];
		int tinted = 0, plain = 0;
		memset(codes, 1, sizeof codes);
		memset(fills, 0, sizeof fills);
		kp_ui_set_vector_text(ui, 1, 1, codes);
		for (k = 0; k < 11; k++) game_event(ui, KP_EVENT_UNIT_UNPLACED, MARINE, 1234, 567);
		now += 16;
		kp_t_ui_idle(ui);
		frame(H, 640, 480, now, 0, NO_CURSOR, KEEP);
		for (k = 0; k < v->glyph_count; k++) {
			const KpUiCanvasGlyph *g = &v->glyphs[k];
			int32_t gx = g->x + g->box[2] - px, gy = g->y + g->box[3] - py;
			if (gx >= 0 && gy >= 0 && gx < bitmap->w && gy < bitmap->h) continue;
			fills[g->fill] = 1; /* outside the menu: the lines' own colours */
		}
		for (k = 0; k < v->glyph_count; k++) {
			const KpUiCanvasGlyph *g = &v->glyphs[k];
			int32_t gx = g->x + g->box[2] - px, gy = g->y + g->box[3] - py, f, child;
			int blended = 0, own = 0;
			if (gx < 0 || gy < 0 || gx >= bitmap->w || gy >= bitmap->h || bitmap->pixels[gy * bitmap->w + gx] != colour) {
				continue;
			}
			/* the menu's own text (its buttons' and title's, painted again once the log is on) is not the lines' */
			for (child = ui->controls[d].child; child >= 0; child = ui->controls[child].next) {
				const KpUiControl *cc = &ui->controls[child];
				own |= gx >= cc->left && gx <= cc->right && gy >= cc->top && gy <= cc->bottom;
			}
			if (own) continue;
			for (f = 0; f < 256; f++) blended |= fills[f] && row[f] == g->fill;
			if (blended) tinted++;
			else plain++;
		}
		kp_t_ok(T, tinted > 0, "the lines' glyphs under the menu, blended");
		kp_t_eq(T, plain, 0, "none of them in its own colours");
	}
}

/* --- the glue --- */

typedef struct {
	KpT *T;
	KpUi *ui;
	KpGlue *glue;
	KpProfile *profile;
	uint32_t now;
	KpGlueEvent last;
	int has_last;
	uint8_t *ghost_before;   /* glue_ghosts' copy of the canvas (800 x 600, index and alpha) */
} Glue;

static void free_glue(void *p)
{
	kp_glue_free((KpGlue *)p);
	free(p);
}

/* The glue over a new interface and profile, no screen yet. */
static Glue *glue_bare(KpT *T)
{
	Glue *G = (Glue *)calloc(1, sizeof *G);
	kp_t_ok(T, G != NULL, "out of memory");
	kp_t_defer(T, free, G);
	G->T = T;
	G->ui = interface(T);
	G->profile = (KpProfile *)calloc(1, sizeof *G->profile);
	kp_t_ok(T, G->profile != NULL, "out of memory");
	kp_t_defer(T, free, G->profile);
	kp_profile_init(G->profile);
	G->glue = (KpGlue *)calloc(1, sizeof *G->glue);
	kp_t_ok(T, G->glue != NULL, "out of memory");
	G->now = 1000;
	kp_glue_init(G->glue, G->ui, G->profile, G->now);
	kp_t_defer(T, free_glue, G->glue);
	return G;
}

/* The glue on its main menu. */
static Glue *glue(KpT *T)
{
	Glue *G = glue_bare(T);
	kp_glue_menus(G->glue, KP_GLUE_MAIN);
	return G;
}

/* A frame of the 800 x 600 screen at the clock's time: the last event the screens ended with. */
static void glue_frame_now(Glue *G)
{
	uint8_t rgb[768];
	int changed, palette;
	KpGlueEvent e;
	e = kp_glue_frame(G->glue, 800, 600, G->now, &changed, rgb, &palette);
	if (e.kind != KP_GLUE_GOES_ON) {
		G->last = e;
		G->has_last = 1;
	}
}

static void glue_frame(Glue *G)
{
	G->now += 16;
	glue_frame_now(G);
}

/* The first of needle in size bytes of text (a script has no terminator), NULL if none. */
static const char *find_in(const char *text, size_t size, const char *needle)
{
	size_t n = strlen(needle), k;
	for (k = 0; text != NULL && k + n <= size; k++) {
		if (memcmp(text + k, needle, n) == 0) return text + k;
	}
	return NULL;
}

static const char *top(Glue *G, char *name, size_t size)
{
	return G->ui->open >= 0 ? kp_t_ui_bin(G->ui, G->ui->open, name, size) : "";
}

static void wait_for(Glue *G, const char *bin, int frames)
{
	char name[128];
	int k;
	for (k = 0; k < frames; k++) {
		glue_frame(G);
		if (strcmp(top(G, name, sizeof name), bin) == 0) {
			for (k = 0; k < 150; k++) glue_frame(G); /* its slide and animations */
			return;
		}
	}
	kp_t_fail(G->T, "glue: no %s (at %s)", bin, top(G, name, sizeof name));
}

/* A key typed: its press, its character (as text) and its release. */
static void glue_key(Glue *G, char ch)
{
	char text[2];
	uint16_t vk = (uint16_t)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch);
	text[0] = ch;
	text[1] = '\0';
	kp_hud_key(G->ui, 1, vk, 0);
	kp_hud_text(G->ui, text);
	kp_hud_key(G->ui, 0, vk, 0);
}

/* The text of the shown edit control. */
static const uint8_t *edit_shown(KpUi *ui, int *slot)
{
	int k;
	for (k = 0; k < KP_UI_EDITS; k++) {
		int32_t c = ui->edits[k].control;
		if (c >= 0 && (ui->controls[c].flags & KP_UI_VISIBLE)) {
			*slot = k;
			return ui->edits[k].text;
		}
	}
	return NULL;
}

static void glue_vk(KpUi *ui, uint16_t vk)
{
	kp_hud_key(ui, 1, vk, 0);
	kp_hud_key(ui, 0, vk, 0);
}

/* A press and release at the control's point of the top dialog (dx, dy from its top-left; dx < 0: its centre). */
static void glue_click(Glue *G, int id, int32_t dx, int32_t dy)
{
	const KpUiControl *d, *k;
	int32_t c, x, y;
	kp_t_ok(G->T, G->ui->open >= 0, "glue: no dialog");
	d = &G->ui->controls[G->ui->open];
	c = child_of(G->ui, G->ui->open, id);
	if (c < 0) kp_t_fail(G->T, "glue: no control %d", id);
	k = &G->ui->controls[c];
	if (dx < 0) {
		x = G->glue->place_x + d->left + half(k->left + k->right);
		y = G->glue->place_y + d->top + half(k->top + k->bottom);
	} else {
		x = G->glue->place_x + d->left + k->left + dx;
		y = G->glue->place_y + d->top + k->top + dy;
	}
	kp_glue_input(G->glue, MOUSE_MOVE, x, y);
	glue_frame(G);
	kp_glue_input(G->glue, LEFT_DOWN, x, y);
	glue_frame(G);
	kp_glue_input(G->glue, LEFT_UP, x, y);
	glue_frame(G);
}

/* The glue's campaign menu: the controls taking events (flag 0x10) of the dialog and its children; -1 when another
 * screen is on top. */
static int taking(Glue *G)
{
	const KpUi *ui = G->ui;
	char name[128];
	int32_t c;
	int n = 0;
	if (ui->open < 0 || strcmp(kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\gluexpcmpgn.bin") != 0) return -1;
	for (c = ui->open; c >= 0;) {
		const KpUiControl *k = &ui->controls[c];
		n += (k->flags & 0x10) != 0;
		c = k->type == 0 ? k->child : k->next;
	}
	return n;
}

/* The nearest colour of the glue palette at a quarter of entry i's brightness, the lowest index on a tie. */
/* Whether the interface's image log holds a picture of the score directory's file `name` (lower case). */
static int score_picture_logged(const KpUi *ui, const char *name)
{
	size_t n = strlen(name);
	int32_t k;
	for (k = 0; k < ui->image_log.picture_count; k++) {
		const KpUiFile *f = ui->image_log.pictures[k].file;
		size_t len = f->path_len;
		if (len >= n && kp_ascii_ncasecmp(f->path + len - n, name, n) == 0) return 1;
	}
	return 0;
}

/* The glue over the generated data: the main menu, Single Player by the mouse, the game mode's Expansion and
 * the login's Ok by their hotkeys, a new ID typed into the popup and its Ok clicked, the expansion campaign's Protoss
 * episode: its first mission's ready room, the profile named and its progress raised; the room's Start and the score
 * screen's Continue end their screens. */
/* Outside an edit box a non-Latin layout's character is the hotkey of its physical key's Latin letter, no key's low byte
 * stands for a control key; in the box the characters are typed whole and every step takes a character (ADR 0016). */
static void glue_text_takes_code_points(KpT *T)
{
	Glue *G;
	KpUi *ui;
	const uint8_t *t;
	int slot = 0, k;
	if (!kp_t_ready(T, "test_hud.glue_text_takes_code_points", GLUE_FILES)) return;
	G = glue(T);
	ui = G->ui;
	wait_for(G, "rez\\glumain.bin", 2000);
	glue_click(G, 3, -1, -1); /* Single Player */
	wait_for(G, "rez\\glugamemode.bin", 2000);
	kp_hud_text(ui, "\321\245"); /* U+0465: its low byte is 'e', the screen's hotkey */
	kp_hud_text(ui, "\320\233"); /* U+041B: its low byte is Escape */
	kp_hud_text_key(ui, "\321\203", '1'); /* a key that is no letter */
	kp_hud_text_key(ui, "\321\245", KP_UI_VK_NO_LETTER); /* a letter in a sign's place, as the Russian layout has */
	for (k = 0; k < 40; k++) glue_frame(G);
	kp_t_eq(T, ui->menus.screen >= 0 && ui->menus.action == KP_UI_MENU_NONE, 1, "no hotkey of a key's low byte");
	kp_hud_key(ui, 1, 'E', 0);
	kp_hud_text_key(ui, "\321\203", 'E'); /* the Russian layout's letter on E */
	kp_hud_key(ui, 0, 'E', 0);
	wait_for(G, "rez\\glupedit.bin", 2000);
	kp_t_ok(T, kp_ui_edit_focused(ui), "the popup is typed into");
	kp_hud_text_key(ui, "\303\251x\342\202\254", 'Q');
	t = edit_shown(ui, &slot);
	kp_t_ok(T, t != NULL, "the popup's edit control");
	kp_t_eq_str(T, (const char *)t, "\303\251x\342\202\254", "the characters, not the key's letter");
	kp_t_eq(T, ui->edits[slot].cursor, 6, "after them");
	glue_vk(ui, 0x25);
	kp_t_eq(T, ui->edits[slot].cursor, 3, "Left over the euro's 3 bytes");
	glue_vk(ui, 0x25);
	glue_vk(ui, 0x25);
	kp_t_eq(T, ui->edits[slot].cursor, 0, NULL);
	glue_vk(ui, 0x27);
	kp_t_eq(T, ui->edits[slot].cursor, 2, "Right over 2 bytes");
	glue_vk(ui, 0x2e);
	kp_t_eq_str(T, (const char *)t, "\303\251\342\202\254", "Delete takes the x");
	glue_vk(ui, 0x2e);
	kp_t_eq_str(T, (const char *)t, "\303\251", "and the euro whole");
	kp_hud_text(ui, "\342\202\254");
	glue_vk(ui, 0x25);
	kp_t_eq(T, ui->edits[slot].cursor, 2, NULL);
	glue_vk(ui, 0x2d); /* overwriting */
	kp_hud_text(ui, "z");
	glue_vk(ui, 0x2d);
	kp_t_eq_str(T, (const char *)t, "\303\251z", "the character under the cursor replaced whole");
	glue_vk(ui, 0x08);
	kp_t_eq_str(T, (const char *)t, "\303\251", "Backspace");
	glue_vk(ui, 0x08);
	kp_t_eq_str(T, (const char *)t, "", NULL);
	ui->edits[slot].scroll = 3; /* a new text's scroll stays on a character's start until the drawing recalculates it */
	kp_ui_edit_set_text(ui, ui->edits[slot].control, (const uint8_t *)"\303\251\303\251\303\251");
	kp_t_eq(T, ui->edits[slot].scroll, 2, "not inside the second character");
	ui->edits[slot].scroll = 3;
	kp_ui_edit_set_text(ui, ui->edits[slot].control, (const uint8_t *)"abcdef");
	kp_t_eq(T, ui->edits[slot].scroll, 3, "ASCII's stays");
	kp_ui_edit_set_text(ui, ui->edits[slot].control, (const uint8_t *)"");
	kp_t_eq(T, ui->edits[slot].scroll, 0, "and none past the end");
	for (k = 0; k < 40; k++) kp_hud_text(ui, "\303\251");
	kp_t_eq(T, (int64_t)kp_text_chars(t), 24, "the limit counts characters");
	kp_t_eq(T, (int64_t)strlen((const char *)t), 48, NULL);
	glue_frame_now(G); /* drawn with its scroll on a character's start */
	kp_t_eq(T, (int64_t)kp_text_floor(t, ui->edits[slot].scroll), ui->edits[slot].scroll, NULL);
	glue_click(G, 1, -1, -1); /* the popup's Ok */
	wait_for(G, "rez\\glulogin.bin", 2000);
	kp_t_ok(T, strncmp(ui->menus.profiles[0].name, "\303\251\303\251", 4) == 0, "the new ID's name in UTF-8");
	kp_t_eq(T, (int64_t)kp_text_chars((const uint8_t *)ui->menus.profiles[0].name), 24, NULL);
}

static void glue_menus_start_a_campaign_mission(KpT *T)
{
	Glue *G;
	KpUi *ui;
	KpOracleGame *game;
	int32_t x, y, px, py;
	int k, edges = 0, sliding = 0, margins = 0, black = 0;
	if (!kp_t_ready(T, "test_hud.glue_menus_start_a_campaign_mission", GLUE_FILES)) return;
	G = glue(T);
	ui = G->ui;
	wait_for(G, "rez\\glumain.bin", 2000);
	/* the margins of the 800 x 600 screen black on every side (kp_ui_canvas_screen; issue #6: they repeated the menu's
	 * edges, dimmed), opaque, where the menu's own edge is not black */
	px = G->glue->place_x;
	py = G->glue->place_y;
	kp_t_ok(T, px > 0 && py > 0, "margins on every side: the menu at %d, %d", (int)px, (int)py);
	for (y = 0; y < 600; y += 3) {
		for (x = 0; x < 800; x += 3) {
			uint8_t index, alpha;
			if (x >= px && x < px + 640 && y >= py && y < py + 480) continue;
			kp_canvas_pixel(&G->glue->canvas, x, y, &index, &alpha);
			margins++;
			black += index == 0 && alpha == 255;
		}
	}
	kp_t_eq(T, black, margins, "the margins black");
	kp_t_eq(T, ui->glue.palette[0] | ui->glue.palette[1] << 8 | ui->glue.palette[2] << 16, 0, "index 0 is black");
	for (y = py; y < py + 480; y += 7) edges += index_at(&G->glue->canvas, px, y) != 0;
	kp_t_ok(T, edges > 0, "the menu's left edge is not black");
	glue_click(G, 3, -1, -1); /* Single Player */
	wait_for(G, "rez\\glugamemode.bin", 2000);
	glue_key(G, 'e');
	wait_for(G, "rez\\glupedit.bin", 2000);
	kp_hud_text(ui, "Kop");
	glue_click(G, 1, -1, -1); /* the popup's Ok */
	wait_for(G, "rez\\glulogin.bin", 2000);
	glue_key(G, 'o');
	wait_for(G, "rez\\gluexpcmpgn.bin", 2000);
	glue_key(G, 'p');
	/* the campaign menu slides out (its hotkey's press fires first): nothing on it takes events (SlideOutGlueDialog
	 * 0x457a40, ClearControlFlag10 0x457500 over the dialog and its controls) */
	kp_t_ok(T, taking(G) > 0, "the menu takes events");
	for (k = 0; k < 30 && !sliding; k++) {
		glue_frame(G);
		sliding = taking(G) == 0;
	}
	kp_t_ok(T, sliding, "while it slides out no control takes events");
	for (k = 0; k < 600 && !(G->has_last && G->last.kind == KP_GLUE_MISSION); k++) glue_frame(G);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_MISSION, "the mission to start");
	kp_t_eq(T, G->last.mission, 32, NULL);
	kp_t_eq(T, G->last.state, 9, NULL);
	kp_t_eq_str(T, G->profile->name, "Kop", NULL);
	kp_t_eq(T, kp_profile_progress(G->profile)->expansion[2], 32, NULL);
	/* the mission's ready room (its establishing text first), Start, then the score screen and its Continue */
	if (!kp_t_has(T, PROTOSS01)) {
		kp_t_log(T, "SKIP the room and the score: no " PROTOSS01);
		return;
	}
	game = kp_t_game(T, PROTOSS01, 0, 1, NULL);
	kp_t_ok(T, kp_glue_room(G->glue, game->g, G->last.state) == 0, "the ready room: %s", ui->error);
	wait_for(G, "rez\\glurdyp.bin", 4000); /* after the establishing text's 25 s */
	G->has_last = 0;
	glue_key(G, 's');
	for (k = 0; k < 3000 && !G->has_last; k++) glue_frame(G);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_ROOM_START, "the room's Start");
	/* the room's slide-out hid the cursor; the game shows it again (RunGame 0x445310: ShowCursorLayer 0x43e600) */
	kp_t_ok(T, kp_ui_cursor_key(ui) < 0, "no cursor after the room");
	kp_t_ok(T, kp_ui_hud_create(ui, game->g, NULL) == 0, "ui: the console: %s", ui->error);
	kp_t_ok(T, kp_ui_cursor_key(ui) >= 0, "the game's cursor");
	kp_t_eq(T, ui->cursor_theme, 0, "the game's arrow, not the room's");
	kp_ui_end_game(ui);
	kp_ui_set_hd(ui, 1);
	kp_glue_score(G->glue, game->g, 3, 754, 0, NULL, 0, 0);
	wait_for(G, "rez\\gluscore.bin", 2000);
	/* the HD interface (ADR 0013 R4d): the panel's picture is logged for its HD art, the tabs' closing strip is not
	 * (Remastered's untab art is a wider strip for its own layout, it hid the tabs' notches over the SD panel) */
	kp_t_ok(T, score_picture_logged(ui, "pmain.pcx"), "the score panel's picture is logged");
	kp_t_ok(T, !score_picture_logged(ui, "untab.pcx"), "the tabs' strip stays SD");
	G->has_last = 0;
	glue_click(G, 7, -1, -1); /* Continue */
	for (k = 0; k < 3000 && !G->has_last; k++) glue_frame(G);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_SCORE_DONE, "the score screen's end");
}

/* The login's Delete takes the ID and its progress out of the host's profile at once (DeleteSelectedProfile 0x45a4b0);
 * a new ID of the same name logs in with no progress. */
static char deleted_id[KP_PROFILE_NAME];

static void glue_delete_profile_saves(void *host, const char *name)
{
	(void)host;
	snprintf(deleted_id, sizeof deleted_id, "%s", name);
}

static void glue_login_delete_then_new_id_starts_without_progress(KpT *T)
{
	Glue *G;
	KpCampaignProfile none;
	if (!kp_t_ready(T, "test_hud.glue_login_delete_then_new_id_starts_without_progress", GLUE_FILES)) return;
	G = glue(T);
	G->profile->character_count = 1;
	snprintf(G->profile->characters[0].name, sizeof G->profile->characters[0].name, "Old");
	G->profile->characters[0].progress.expansion[2] = 32;
	snprintf(G->profile->name, sizeof G->profile->name, "Old");
	kp_profile_add_save(G->profile, "oldsave");
	kp_glue_saves(G->ui, G->profile);
	G->ui->delete_profile_saves = glue_delete_profile_saves;
	deleted_id[0] = 0;
	kp_glue_menus(G->glue, KP_GLUE_MAIN); /* the menus over the filled profile */
	wait_for(G, "rez\\glumain.bin", 2000);
	glue_click(G, 3, -1, -1); /* Single Player */
	wait_for(G, "rez\\glugamemode.bin", 2000);
	glue_key(G, 'e');
	wait_for(G, "rez\\glulogin.bin", 2000);
	kp_t_eq(T, G->ui->menus.profile_count, 1, "the login lists the profile's ID");
	glue_click(G, 7, -1, -1); /* Delete */
	wait_for(G, "rez\\glupokcancel.bin", 2000);
	glue_click(G, 1, -1, -1); /* its Ok */
	wait_for(G, "rez\\glulogin.bin", 2000);
	kp_t_eq(T, G->profile->character_count, 0, "the ID gone from the host's profile at once");
	kp_t_eq_str(T, G->profile->name, "", "no logged-in ID");
	kp_t_eq_str(T, deleted_id, "Old", "the host deletes its saves (DeleteCharacterAndSaves 0x4baf70)");
	kp_t_eq(T, G->profile->save_count, 0, "its saves leave the profile");
	kp_t_eq(T, G->ui->menus.save_count, 0, "and the interface's list");
	glue_click(G, 6, -1, -1); /* New ID */
	wait_for(G, "rez\\glupedit.bin", 2000);
	kp_hud_text(G->ui, "Old");
	glue_click(G, 1, -1, -1); /* the popup's Ok */
	wait_for(G, "rez\\glulogin.bin", 2000);
	glue_key(G, 'o');
	wait_for(G, "rez\\gluexpcmpgn.bin", 2000);
	kp_t_eq(T, G->profile->character_count, 1, NULL);
	kp_t_eq_str(T, G->profile->name, "Old", NULL);
	kp_campaign_new_profile(&none);
	kp_t_ok(T, memcmp(kp_profile_progress(G->profile), &none, sizeof none) == 0, "the new ID has no progress");
}

/* The top dialog's list box, -1 none. */
static int32_t glue_list(const KpUi *ui)
{
	int32_t c;
	for (c = ui->open >= 0 ? ui->controls[ui->open].child : -1; c >= 0; c = ui->controls[c].next) {
		if (ui->controls[c].type == 12 && ui->controls[c].list != NULL) return c;
	}
	return -1;
}

/* The logical point of a list's row (its middle, inside the rows), with dx from its left. */
static void glue_list_point(const Glue *G, int32_t list, int row, int32_t dx, int32_t *x, int32_t *y)
{
	const KpUiControl *d = &G->ui->controls[G->ui->open], *k = &G->ui->controls[list];
	*x = G->glue->place_x + d->left + k->left + dx;
	*y = G->glue->place_y + d->top + k->top + row * k->list->row_h + k->list->row_h / 2;
}

/* The login screen over a profile of the IDs, the first one selected. */
static Glue *glue_login(KpT *T, const char *const *ids, int count)
{
	Glue *G = glue_bare(T);
	int k;
	G->profile->character_count = count;
	for (k = 0; k < count; k++) {
		snprintf(G->profile->characters[k].name, sizeof G->profile->characters[k].name, "%s", ids[k]);
	}
	snprintf(G->profile->name, sizeof G->profile->name, "%s", ids[0]);
	kp_glue_saves(G->ui, G->profile);
	G->ui->delete_profile_saves = glue_delete_profile_saves;
	deleted_id[0] = 0;
	kp_glue_menus(G->glue, KP_GLUE_MAIN);
	wait_for(G, "rez\\glumain.bin", 2000);
	glue_click(G, 3, -1, -1); /* Single Player */
	wait_for(G, "rez\\glugamemode.bin", 2000);
	glue_key(G, 'e');
	wait_for(G, "rez\\glulogin.bin", 2000);
	kp_t_eq(T, kp_ui_list_count(G->ui, glue_list(G->ui)), count, "the login lists the IDs");
	kp_ui_list_select(G->ui, glue_list(G->ui), 0);
	return G;
}

/* The login's rows, listed (FillLoginList 0x45a620) or new (CreateNewProfile 0x45a320), keep their IDs once one before
 * them goes (DeleteSelectedProfile 0x45a4b0): a second Delete takes the ID its row shows, with its saves. */
static void glue_login_rows_keep_their_ids(KpT *T)
{
	enum { LOGIN_NEW = 6, LOGIN_DELETE = 7, POPUP_OK = 1, LISTED = 2, COUNT = 4 };
	static const char *const IDS[COUNT] = { "Anna", "Boris", "Clara", "David" };
	Glue *G;
	KpUi *ui;
	int gone, k;
	if (!kp_t_ready(T, "test_hud.glue_login_rows_keep_their_ids", GLUE_FILES)) return;
	G = glue_login(T, IDS, LISTED);
	ui = G->ui;
	for (k = LISTED; k < COUNT; k++) {
		glue_click(G, LOGIN_NEW, -1, -1);
		wait_for(G, "rez\\glupedit.bin", 2000);
		kp_hud_text(ui, IDS[k]);
		glue_click(G, POPUP_OK, -1, -1);
		wait_for(G, "rez\\glulogin.bin", 2000);
	}
	kp_t_eq(T, kp_ui_list_count(ui, glue_list(ui)), COUNT, "the listed IDs and the new ones");
	kp_ui_list_select(ui, glue_list(ui), 0);
	for (gone = 1; gone < COUNT; gone++) {
		glue_click(G, LOGIN_DELETE, -1, -1);
		wait_for(G, "rez\\glupokcancel.bin", 2000);
		glue_click(G, POPUP_OK, -1, -1);
		wait_for(G, "rez\\glulogin.bin", 2000);
		kp_t_eq_str(T, deleted_id, IDS[gone - 1], "Delete %d takes the first row's ID", gone);
		kp_t_eq(T, kp_ui_list_count(ui, glue_list(ui)), COUNT - gone, "the rows after Delete %d", gone);
		for (k = gone; k < COUNT; k++) {
			kp_t_eq_str(T, (const char *)kp_ui_list_text(ui, glue_list(ui), k - gone), IDS[k], "row %d after Delete %d",
				k - gone + 1, gone);
		}
	}
}

static int stale_continuations;

static void stale_continuation(KpUi *ui, int32_t control)
{
	(void)ui;
	(void)control;
	stale_continuations++;
}

/* The new ID's popup is a modal run (RunEditPopup 0x45fd50 by RunModal 0x4c35c0): no click beside it and no key it leaves
 * reaches the login under it, and it ends with its own continuation alone, not with one an earlier dialog left. */
static void glue_new_id_popup_blocks_the_login(KpT *T)
{
	enum { LOGIN_NEW = 6, POPUP_CANCEL = 3, VK_ENTER = 0x0d };
	static const char *const IDS[2] = { "Anna", "Boris" };
	static const int BUTTONS[4] = { 4, 5, 6, 7 }; /* the login's Ok, Cancel, New ID and Delete */
	Glue *G;
	KpUi *ui;
	int32_t login, popup, xs[4], ys[4];
	int k, clicks = 0;
	char name[128];
	if (!kp_t_ready(T, "test_hud.glue_new_id_popup_blocks_the_login", GLUE_FILES)) return;
	G = glue_login(T, IDS, 2);
	ui = G->ui;
	login = ui->open;
	for (k = 0; k < 4; k++) {
		const KpUiControl *d = &ui->controls[login], *c = &ui->controls[child_of(ui, login, BUTTONS[k])];
		xs[k] = d->left + half(c->left + c->right);
		ys[k] = d->top + half(c->top + c->bottom);
	}
	kp_t_ok(T, ui->menus.modal_count < KP_UI_MODALS, "a free modal run");
	ui->menus.modal[ui->menus.modal_count].then = stale_continuation; /* an earlier dialog's, ended long ago */
	stale_continuations = 0;
	glue_click(G, LOGIN_NEW, -1, -1);
	wait_for(G, "rez\\glupedit.bin", 2000);
	popup = ui->open;
	for (k = 0; k < 4; k++) {
		const KpUiControl *d = &ui->controls[popup];
		int j;
		if (xs[k] >= d->left && xs[k] <= d->right && ys[k] >= d->top && ys[k] <= d->bottom) continue; /* under the popup */
		clicks++;
		for (j = 0; j < 3; j++) {
			static const int EVENTS[3] = { MOUSE_MOVE, LEFT_DOWN, LEFT_UP };
			kp_glue_input(G->glue, EVENTS[j], G->glue->place_x + xs[k], G->glue->place_y + ys[k]);
			glue_frame(G);
		}
		for (j = 0; j < 30; j++) glue_frame(G);
		kp_t_eq_str(T, top(G, name, sizeof name), "rez\\glupedit.bin", "a click on the login's control %d", BUTTONS[k]);
		kp_t_ok(T, ui->open == popup && ui->menus.screen == login && ui->menus.action == KP_UI_MENU_NONE,
			"the login's control %d takes no click", BUTTONS[k]);
	}
	kp_t_ok(T, clicks > 0, "a button of the login's beside the popup");
	glue_vk(ui, VK_ENTER); /* the popup's Ok is disabled with no name typed */
	for (k = 0; k < 30; k++) glue_frame(G);
	kp_t_ok(T, ui->open == popup && ui->menus.action == KP_UI_MENU_NONE, "Enter logs nobody in under the popup");
	glue_click(G, POPUP_CANCEL, -1, -1);
	wait_for(G, "rez\\glulogin.bin", 2000);
	kp_t_ok(T, ui->open == login && ui->menus.action == KP_UI_MENU_NONE, "the login again");
	kp_t_eq(T, stale_continuations, 0, "an earlier dialog's continuation");
	kp_t_eq(T, ui->menus.profile_count, 2, "the IDs as they were");
}

/* The list's scroll bar position. */
static int bar_pos(KpUi *ui, int32_t list) { return kp_ui_scrollbar_pos(&ui->controls[ui->controls[list].list->bar]); }

/* The mouse wheel over the glue's lists. The login's dialog gives its list's scroll bar each wheel event, a row a
 * notch, wherever the pointer is (LoginDialogProc 0x45a040): after a click on a row too, whose tracking flag the
 * release leaves (the list follows its bar unless its redraw is suspended, ListScrollBarChanged 0x4c7300; it followed
 * only while that flag was clear), and a selection scrolled into view moves the bar (ScrollListToItem 0x4c7280). The load screen
 * ignores the wheel in the original; the remake's list there scrolls under the pointer and anywhere over its dialog
 * (kp_ui_wheel). A finger's list is found under the point only (kp_glue_list_row). */
static void glue_wheel_scrolls_the_lists(KpT *T)
{
	enum { IDS = 20, SAVES = 20 };
	Glue *G;
	KpUi *ui;
	int32_t list, x, y, ox, oy;
	int k, page, last;
	char name[KP_PROFILE_NAME];
	if (!kp_t_ready(T, "test_hud.glue_wheel_scrolls_the_lists", GLUE_FILES)) return;
	G = glue(T);
	ui = G->ui;
	G->profile->character_count = IDS;
	for (k = 0; k < IDS; k++) snprintf(G->profile->characters[k].name, sizeof G->profile->characters[k].name, "ID%02d", k);
	snprintf(G->profile->name, sizeof G->profile->name, "ID00");
	for (k = 0; k < SAVES; k++) {
		snprintf(name, sizeof name, "save%02d", k);
		kp_profile_add_save(G->profile, name);
	}
	kp_glue_saves(ui, G->profile);
	kp_glue_menus(G->glue, KP_GLUE_MAIN);
	wait_for(G, "rez\\glumain.bin", 2000);
	glue_click(G, 3, -1, -1); /* Single Player */
	wait_for(G, "rez\\glugamemode.bin", 2000);
	glue_key(G, 'e');
	wait_for(G, "rez\\glulogin.bin", 2000);
	list = glue_list(ui);
	kp_t_ok(T, list >= 0 && ui->controls[list].list->bar >= 0, "the login's list and its bar");
	if (list < 0 || ui->controls[list].list->bar < 0) return;
	page = ui->controls[list].list->page;
	last = IDS - page;
	kp_t_ok(T, page > 0 && page < IDS, "the rows do not fit (%d a page)", page);
	glue_list_point(G, list, 1, 8, &x, &y);
	kp_t_eq(T, kp_glue_list_row(G->glue, x, y), ui->controls[list].list->row_h, "a finger's list under the point");
	kp_glue_input(G->glue, MOUSE_MOVE, x, y); /* a click on row 1: the list's press tracks the pointer (0x40000000) */
	glue_frame(G);
	kp_glue_input(G->glue, LEFT_DOWN, x, y);
	glue_frame(G);
	kp_glue_input(G->glue, LEFT_UP, x, y);
	for (k = 0; k < 10; k++) glue_frame(G);
	kp_t_eq(T, kp_ui_list_selection(ui, list), 1, "the click selects its row");
	kp_t_ok(T, (ui->controls[list].flags & 0x40000000u) != 0, "the list's tracking flag outlives the release");
	kp_glue_wheel(G->glue, -3, x, y);
	kp_t_eq(T, kp_ui_list_top(ui, list), 3, "three notches toward the user: three rows on");
	kp_t_eq(T, bar_pos(ui, list), 3, "the bar with them");
	glue_frame(G);
	kp_glue_wheel(G->glue, 1, x, y);
	kp_t_eq(T, kp_ui_list_top(ui, list), 2, "one away: a row back");
	kp_glue_wheel(G->glue, -100, x, y);
	kp_t_eq(T, kp_ui_list_top(ui, list), last, "no further than the last page");
	ox = G->glue->place_x + ui->controls[ui->open].left + 4;
	oy = G->glue->place_y + ui->controls[ui->open].top + 4;
	kp_t_eq(T, kp_glue_list_row(G->glue, ox, oy), 0, "no finger's list off the rows");
	kp_glue_wheel(G->glue, 1, ox, oy);
	kp_glue_wheel(G->glue, 1, -1000, -1000);
	kp_t_eq(T, kp_ui_list_top(ui, list), last - 2, "the login's list wherever the pointer is, off the screen too");
	kp_ui_list_select(ui, list, 0);
	kp_t_eq(T, kp_ui_list_selection(ui, list), 0, NULL);
	kp_t_eq(T, kp_ui_list_top(ui, list), 0, "the selection scrolled into view");
	kp_t_eq(T, bar_pos(ui, list), 0, "and the bar with it");
	kp_ui_list_select(ui, list, IDS - 1);
	kp_t_eq(T, kp_ui_list_top(ui, list), last, NULL);
	kp_t_eq(T, bar_pos(ui, list), last, NULL);
	kp_ui_list_select(ui, list, 0);
	glue_key(G, 'o');
	wait_for(G, "rez\\gluexpcmpgn.bin", 2000);
	glue_click(G, 5, -1, -1); /* Load Game */
	wait_for(G, "rez\\gluload.bin", 2000);
	list = glue_list(ui);
	kp_t_ok(T, list >= 0 && ui->controls[list].list->bar >= 0, "the load screen's list and its bar");
	if (list < 0 || ui->controls[list].list->bar < 0) return;
	kp_t_eq(T, kp_ui_list_count(ui, list), SAVES, NULL);
	glue_list_point(G, list, 0, 8, &x, &y);
	kp_glue_wheel(G->glue, -2, x, y);
	kp_t_eq(T, kp_ui_list_top(ui, list), 2, "the remake's wheel under the pointer");
	kp_t_eq(T, bar_pos(ui, list), 2, NULL);
	ox = G->glue->place_x + ui->controls[ui->open].left + 4;
	oy = G->glue->place_y + ui->controls[ui->open].top + 4;
	kp_glue_wheel(G->glue, 1, ox, oy);
	kp_t_eq(T, kp_ui_list_top(ui, list), 1, "and over its dialog, its only list");
	/* a screen run modally takes every mouse event (RunModalDialog 0x4c35c0's flag 0x80000000), off the screen too */
	kp_glue_wheel(G->glue, -1, -1000, -1000);
	kp_t_eq(T, kp_ui_list_top(ui, list), 2, "the screen's only list wherever the pointer is");
	kp_t_eq(T, kp_ui_list_selection(ui, list), 0, "the wheel selects nothing");
}

/* A list gives its shown scroll bar the mouse events at a point of the bar (ListBoxProc 0x4c6480): a press on a row,
 * captured by the list (ListBoxMouseDown 0x4c6ce0), moved onto the bar and released there is the bar's release, so
 * the list neither selects the row pressed nor lets the mouse go; a release on the rows then does both. */
static void glue_list_gives_the_bar_its_events(KpT *T)
{
	enum { IDS = 20, ROW = 3 };
	Glue *G;
	KpUi *ui;
	const KpUiControl *d, *b;
	int32_t list, x, y, bx;
	int k;
	if (!kp_t_ready(T, "test_hud.glue_list_gives_the_bar_its_events", GLUE_FILES)) return;
	G = glue(T);
	ui = G->ui;
	G->profile->character_count = IDS;
	for (k = 0; k < IDS; k++) snprintf(G->profile->characters[k].name, sizeof G->profile->characters[k].name, "ID%02d", k);
	snprintf(G->profile->name, sizeof G->profile->name, "ID00");
	kp_glue_menus(G->glue, KP_GLUE_MAIN);
	wait_for(G, "rez\\glumain.bin", 2000);
	glue_click(G, 3, -1, -1); /* Single Player */
	wait_for(G, "rez\\glugamemode.bin", 2000);
	glue_key(G, 'e');
	wait_for(G, "rez\\glulogin.bin", 2000);
	list = glue_list(ui);
	kp_t_ok(T, list >= 0 && ui->controls[list].list->bar >= 0, "the login's list and its bar");
	if (list < 0 || ui->controls[list].list->bar < 0) return;
	b = &ui->controls[ui->controls[list].list->bar];
	d = &ui->controls[b->parent];
	kp_t_ok(T, (b->flags & KP_UI_VISIBLE) && b->left > ui->controls[list].right, "the bar shown beside the rows");
	kp_t_eq(T, kp_ui_list_selection(ui, list), 0, "the player's ID selected");
	glue_list_point(G, list, ROW, 8, &x, &y);
	bx = G->glue->place_x + d->left + (b->left + b->right) / 2; /* the bar's middle at the row's height */
	kp_glue_input(G->glue, MOUSE_MOVE, x, y);
	glue_frame(G);
	kp_glue_input(G->glue, LEFT_DOWN, x, y);
	glue_frame(G);
	kp_t_eq(T, ui->capture[LEFT_UP], list, "the press on a row: the list holds the release");
	kp_glue_input(G->glue, MOUSE_MOVE, bx, y);
	glue_frame(G);
	kp_glue_input(G->glue, LEFT_UP, bx, y);
	glue_frame(G);
	kp_t_eq(T, kp_ui_list_selection(ui, list), 0, "released over the bar: the row is not selected");
	kp_t_eq(T, ui->capture[LEFT_UP], list, "and the list still holds the release");
	kp_glue_input(G->glue, MOUSE_MOVE, x, y);
	glue_frame(G);
	kp_glue_input(G->glue, LEFT_UP, x, y);
	for (k = 0; k < 10; k++) glue_frame(G);
	kp_t_eq(T, kp_ui_list_selection(ui, list), ROW, "released on the rows: the row selected");
	kp_t_eq(T, ui->capture[LEFT_UP], -1, "and the mouse let go");
}

/* A ready room ended by the phone's Back (Escape) with the game gone after it: the glue goes on to its menus and the
 * game's idle procedure (GameIdleThunk) is nowhere to be found. */
static void glue_room_cancel_by_back_leaves_no_game_input(KpT *T)
{
	Glue *G;
	KpUi *ui;
	KpOracleGame *game;
	int k;
	if (!kp_t_ready(T, "test_hud.glue_room_cancel_by_back_leaves_no_game_input", GLUE_FILES)) return;
	if (!kp_t_has(T, PROTOSS01)) {
		kp_t_log(T, "SKIP the room's Back: no " PROTOSS01);
		return;
	}
	G = glue(T);
	ui = G->ui;
	game = kp_t_game(T, PROTOSS01, 0, 1, NULL);
	kp_t_ok(T, kp_glue_room(G->glue, game->g, 9) == 0, "the ready room: %s", ui->error);
	wait_for(G, "rez\\glurdyp.bin", 4000);
	kp_t_ok(T, ui->input.proc[KP_UI_IDLE] == NULL, "no game input in the room");
	/* the back gesture's edge swipe: a finger down that the system takes over (the touch cancelled) */
	kp_glue_input(G->glue, MOUSE_MOVE, G->glue->place_x + 2, G->glue->place_y + 2);
	kp_glue_input(G->glue, LEFT_DOWN, G->glue->place_x + 2, G->glue->place_y + 2);
	kp_glue_capture_lost(G->glue);
	kp_t_ok(T, ui->input.proc[KP_UI_IDLE] == NULL, "no game input in the room after a cancelled touch");
	G->has_last = 0;
	kp_hud_key(ui, 1, 0x1b, 0);
	kp_hud_key(ui, 0, 0x1b, 0);
	for (k = 0; k < 3000 && !G->has_last; k++) glue_frame(G);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_ROOM_CANCEL, "Back cancels the room");
	ui->game = NULL; /* the host's destroy_scene */
	kp_glue_menus(G->glue, KP_GLUE_CAMPAIGN);
	for (k = 0; k < 20; k++) glue_frame(G); /* the idle event of each frame reaches no game */
	kp_t_ok(T, ui->input.proc[KP_UI_IDLE] == NULL, "no game input after the room");
}

/* --- the minimap's network dialogs (phase N stage N4) --- */

#define NET_ALPHA 1                /* terran01's human record (the seat) and its rescuable's, the network game's humans */
#define NET_BETA 2
#define MINIMAP_MESSAGE 3          /* the minimap's Messaging and Diplomacy buttons */
#define MINIMAP_DIPLOMACY 4
#define ALLY_FIRST_BOX 1           /* allyfltr.bin's alliance boxes 1..12, vision boxes 13..24, names -10.. */
#define ALLY_FIRST_VISION 13
#define ALLY_FIRST_NAME (-10)
#define MESSAGE_PLAYER 1           /* msgfltr.bin's option buttons and list */
#define MESSAGE_ALLIES 3
#define MESSAGE_LIST 4
#define CHAT_ALLIES 9
#define CMD_VISION 0x0d
#define CMD_ALLIANCE 0x0e

typedef struct {
	KpT *T;
	Hud *H;
	uint32_t now;
	KpTNetHost host;
} NetConsole;

static void net_frames(NetConsole *c, int n)
{
	int k;
	for (k = 0; k < n; k++) {
		c->now += 16;
		kp_t_ui_idle(c->H->ui);
		frame(c->H, 640, 480, c->now, 0, NO_CURSOR, KEEP);
	}
}

/* terran01's console as Alpha's seat of a network game with Beta (kp_t_net_game), Alpha Storm ID 0. */
static NetConsole *net_console(KpT *T)
{
	NetConsole *c = (NetConsole *)calloc(1, sizeof *c);
	KpOracleGame *og = terran01(T);
	kp_t_ok(T, c != NULL, "out of memory");
	kp_t_defer(T, free, c);
	kp_t_net_game(T, og->g, NET_ALPHA, NET_BETA, 0);
	c->T = T;
	c->H = hud_of(T, og, 640, 480, &c->host);
	c->now = 1000;
	net_frames(c, 5);
	return c;
}

static int32_t net_control(NetConsole *c, int32_t dialog, int16_t id)
{
	int32_t k = dialog >= 0 ? kp_ui_find_control(c->H->ui, dialog, id) : -1;
	if (k < 0) kp_t_fail(c->T, "no control %d", id);
	return k;
}

static int net_shown(NetConsole *c, int32_t k) { return (c->H->ui->controls[k].flags & KP_UI_VISIBLE) != 0; }
static int net_checked(NetConsole *c, int32_t k) { return c->H->ui->controls[k].words36[0] != 0; }

/* A control's activation (its code 2: a click's), then the frames. */
static void net_activate(NetConsole *c, int32_t k)
{
	(void)kp_ui_send_user(c->H->ui, k, KP_UI_CLOSE, 0);
	net_frames(c, 4);
}

static void net_enter(NetConsole *c)
{
	kp_hud_key(c->H->ui, 1, 0x0d, 0);
	kp_hud_key(c->H->ui, 0, 0x0d, 0);
	net_frames(c, 10);
}

static const char *net_modeless(NetConsole *c, char *name, size_t size)
{
	KpUi *ui = c->H->ui;
	return ui->modeless >= 0 ? kp_t_ui_bin(ui, ui->modeless, name, size) : "";
}

/* MinimapButtonInit 0x46d130 in a network game of two: Messaging and Diplomacy shown, the terrain button hidden. The
 * Messaging dialog (msgfltr.bin, OpenMessageDialog 0x441be0, ApplyMessageDialog 0x441f00): the list holds the other
 * humans; Allies sets the chat's target 9 with the allies' Storm IDs, a listed player its record with its Storm ID and
 * the sender's. */
static void message_dialog_chooses_the_chat_target(KpT *T)
{
	NetConsole *c;
	KpUi *ui;
	int32_t button, list;
	char name[128];
	if (!ready(T, "test_hud.message_dialog_chooses_the_chat_target", TERRAN01)) return;
	c = net_console(T);
	ui = c->H->ui;
	kp_set_alliance(c->H->g, NET_ALPHA, NET_BETA, 1);
	button = net_control(c, ui->minimap.dialog, MINIMAP_MESSAGE);
	kp_t_ok(T, net_shown(c, button), "the Messaging button");
	kp_t_ok(T, net_shown(c, net_control(c, ui->minimap.dialog, MINIMAP_DIPLOMACY)), "the Diplomacy button");
	net_activate(c, button);
	kp_t_eq_str(T, net_modeless(c, name, sizeof name), "rez\\msgfltr.bin", NULL);
	list = net_control(c, ui->modeless, MESSAGE_LIST);
	kp_t_eq(T, kp_ui_list_count(ui, list), 1, "Beta alone listed");
	kp_t_eq(T, (int64_t)kp_ui_list_data(ui, list, 0), NET_BETA, NULL);
	net_activate(c, net_control(c, ui->modeless, MESSAGE_ALLIES));
	net_enter(c);
	kp_t_eq_str(T, net_modeless(c, name, sizeof name), "", "OK closes it");
	kp_t_eq(T, ui->hud.chat_target, CHAT_ALLIES, NULL);
	kp_t_eq(T, ui->hud.chat_recipients, kp_ui_ally_recipients(ui), "the allies");
	net_activate(c, button);
	net_activate(c, net_control(c, ui->modeless, MESSAGE_PLAYER));
	net_enter(c);
	kp_t_eq(T, ui->hud.chat_target, NET_BETA, "Beta");
	kp_t_eq(T, ui->hud.chat_recipients, 0x3, "Beta's Storm ID and the sender's");
}

/* The Diplomacy dialog (allyfltr.bin, OpenAllianceDialog 0x441b70, ApplyAllianceDialog 0x441cb0): a row per other
 * human; a checked alliance box takes the seat's own stance byte, a vision box the row's bit; OK queues the alliance
 * command 0x0e (two bits a player) and the vision command 0x0d, the game unchanged until they run. */
static void alliance_dialog_queues_stances_and_vision(KpT *T)
{
	NetConsole *c;
	KpUi *ui;
	KpGame *g;
	int32_t row, box, vision;
	uint8_t cmds[2][KP_UI_COMMAND_BYTES];
	size_t sizes[2], n;
	uint32_t stances;
	int64_t own;
	int count = 0;
	char name[128];
	if (!ready(T, "test_hud.alliance_dialog_queues_stances_and_vision", TERRAN01)) return;
	c = net_console(T);
	ui = c->H->ui;
	g = c->H->g;
	own = kp_alliance(g, NET_ALPHA, NET_ALPHA);
	net_activate(c, net_control(c, ui->minimap.dialog, MINIMAP_DIPLOMACY));
	kp_t_eq_str(T, net_modeless(c, name, sizeof name), "rez\\allyfltr.bin", NULL);
	row = net_control(c, ui->modeless, ALLY_FIRST_NAME);
	box = net_control(c, ui->modeless, ALLY_FIRST_BOX);
	vision = net_control(c, ui->modeless, ALLY_FIRST_VISION);
	kp_t_ok(T, net_shown(c, row) && ui->controls[row].user == NET_BETA, "Beta's row");
	kp_t_ok(T, !net_shown(c, net_control(c, ui->modeless, ALLY_FIRST_NAME - 1)), "one row");
	kp_t_ok(T, !(ui->controls[box].flags & KP_UI_DISABLED) && !net_checked(c, box), "an enemy");
	kp_t_ok(T, !(ui->controls[vision].flags & KP_UI_DISABLED) && !net_checked(c, vision), "no vision shared");
	(void)kp_t_ui_take_commands(ui, NULL, NULL);
	net_activate(c, box);
	net_activate(c, vision);
	kp_t_ok(T, net_checked(c, box) && net_checked(c, vision), "both checked");
	net_enter(c);
	kp_t_eq_str(T, net_modeless(c, name, sizeof name), "", "OK closes it");
	while ((n = kp_ui_take_command(ui, cmds[count < 2 ? count : 1], KP_UI_COMMAND_BYTES)) != 0) {
		if (count < 2) sizes[count] = n;
		count++;
	}
	kp_t_eq(T, count, 2, "the alliance and the vision");
	kp_t_ok(T, sizes[0] == 5 && cmds[0][0] == CMD_ALLIANCE, "0x0e");
	stances = (uint32_t)cmds[0][1] | (uint32_t)cmds[0][2] << 8 | (uint32_t)cmds[0][3] << 16 | (uint32_t)cmds[0][4] << 24;
	kp_t_eq(T, (int64_t)((stances >> (2 * NET_BETA)) & 3), own & 3, "Beta takes the seat's own byte");
	kp_t_eq(T, (int64_t)((stances >> (2 * NET_ALPHA)) & 3), own & 3, "the seat's own kept");
	kp_t_ok(T, sizes[1] == 3 && cmds[1][0] == CMD_VISION, "0x0d");
	kp_t_eq(T, (int64_t)(cmds[1][1] | cmds[1][2] << 8), kp_shared_vision(g, NET_ALPHA) | (1 << NET_BETA), "Beta's bit");
	kp_t_eq(T, kp_alliance(g, NET_ALPHA, NET_BETA), 0, "the game changes by the command only");
}

/* The logical point of a console dialog's control: its middle where the canvas places the dialog. */
static void net_point(NetConsole *c, int32_t k, int32_t *x, int32_t *y)
{
	const KpUiControl *b = &c->H->ui->controls[k];
	int32_t px = 0, py = 0;
	kp_t_ok(c->T, kp_canvas_place(c->H->hud.canvas, b->parent, &px, &py), "the control's dialog placed");
	*x = px + half(b->left + b->right);
	*y = py + half(b->top + b->bottom);
}

/* Whether the pointer over the console's control shows a tooltip (moved there from the game view, none shown). */
static int net_tooltip(NetConsole *c, int32_t k)
{
	int32_t x, y;
	net_point(c, k, &x, &y);
	input(c->H, MOUSE_MOVE, 320, 100, 0, 0);
	kp_t_ok(c->T, !tooltip_shown(c->H->ui), "no tooltip over the game view");
	input(c->H, MOUSE_MOVE, x, y, 0, 0);
	return tooltip_shown(c->H->ui);
}

/* IsSinglePlayerPaused 0x47cb70 (the flag and no network game): a player who pauses a network game stops neither the
 * others' chat (TextboxDialogProc 0x4b3960) nor their scroll (UpdateMapScroll 0x49bf10), their minimap (0x46de70, its
 * buttons and Tab) or the menu button's tooltip; a phone's Back opens the menu there as in a running game. A single
 * player's pause stops them all. */
static void a_network_pause_stops_no_chat_scroll_or_minimap(KpT *T)
{
	enum { MENU = 1, TAB = 9, ARROW_RIGHT = 0x27 };
	static const char *const KIND[2] = { "a single player's pause", "a network game's pause" };
	int net;
	if (!ready(T, "test_hud.a_network_pause_stops_no_chat_scroll_or_minimap", TERRAN01)) return;
	for (net = 1; net >= 0; net--) {
		NetConsole *c = net_console(T);
		KpUi *ui = c->H->ui;
		int32_t message = net_control(c, ui->minimap.dialog, MINIMAP_MESSAGE), menu, x, y;
		int64_t cx, cy;
		int hidden, got;
		char name[128];
		menu = net_control(c, dialog_of(ui, "rez\\stat_f10.bin", 0), MENU);
		if (!net) {
			ui->menus.multiplayer = 0;
			c->H->g->setup.multiplayer = 0;
		}
		kp_scalar_set(c->H->g, KP_PAUSED, 1);
		got = kp_hud_back_key(ui);
		kp_t_ok(T, got == (net ? KP_HUD_VK_F10 : KP_HUD_VK_ESCAPE), "%s: Back is the key %d", KIND[net], got);
		got = net_tooltip(c, message);
		kp_t_ok(T, got == net, "%s: the Messaging button's tooltip %d", KIND[net], got);
		got = net_tooltip(c, menu);
		kp_t_ok(T, got == net, "%s: the menu button's tooltip %d", KIND[net], got);
		hidden = ui->minimap.terrain_hidden;
		type_key(ui, TAB, TAB);
		got = ui->minimap.terrain_hidden != hidden;
		kp_t_ok(T, got == net, "%s: Tab switches the terrain %d", KIND[net], got);
		kp_ui_set_screen(ui, 0, 0);
		kp_hud_take_camera(ui, &cx, &cy);
		kp_t_ui_input(ui, KEY_DOWN, ARROW_RIGHT, 0);
		got = scrolled(ui);
		kp_t_ui_input(ui, KEY_UP, ARROW_RIGHT, 0);
		kp_t_ok(T, got == net, "%s: the arrow scrolls %d", KIND[net], got);
		net_enter(c);
		got = kp_ui_edit_focused(ui) != 0;
		kp_t_ok(T, got == net, "%s: Enter opens the chat line %d", KIND[net], got);
		kp_hud_text(ui, "hi");
		net_enter(c);
		kp_t_ok(T, c->host.chats == net, "%s: %d lines sent", KIND[net], c->host.chats);
		if (net) kp_t_eq_str(T, c->host.chat, "hi", "the line");
		kp_t_ok(T, !kp_ui_edit_focused(ui), "%s: the chat line closed", KIND[net]);
		net_point(c, message, &x, &y);
		(void)net_tooltip(c, message);
		input(c->H, LEFT_DOWN, x, y, 0, 0);
		input(c->H, MOUSE_MOVE, x + 1, y, 0, 0); /* the held button gets the moves itself (0x46d300) */
		got = tooltip_shown(ui);
		kp_t_ok(T, got == net, "%s: the held Messaging button's tooltip %d", KIND[net], got);
		net_frames(c, 2);
		input(c->H, LEFT_UP, x, y, 0, 0);
		net_frames(c, 10);
		kp_t_eq_str(T, net_modeless(c, name, sizeof name), net ? "rez\\msgfltr.bin" : "", "%s", KIND[net]);
	}
}

/* The console over a team member's seat has the art of the member's own race (the theme by 0x5264c2, 0x443680), not of the
 * leader it plays as. */
static void a_team_members_theme_is_of_its_own_race(KpT *T)
{
	KpGameSetup s;
	int seat;
	if (!ready(T, "test_hud.a_team_members_theme_is_of_its_own_race", TERRAN01)) return;
	kp_t_team_setup(&s, KP_RACE_ZERG, KP_RACE_PROTOSS); /* record 0, a member; record 1, its leader */
	for (seat = 0; seat < 2; seat++) {
		KpTNetHost host;
		KpUi *ui = hud_of(T, kp_t_team_game(T, &s, 1 - seat), 640, 480, &host)->ui;
		const char *path = kp_oracle_race_theme(seat == 0 ? KP_RACE_ZERG : KP_RACE_PROTOSS);
		const KpUiFile *art = kp_ui_file(ui->grps, ui->grp_count, path);
		kp_t_ok(T, ui->game->local_record == seat && ui->game->local_player == 1, "record %d's seat", seat);
		kp_t_ok(T, art != NULL && ui->theme.grp == art->data, "record %d's art: %s", seat, path);
	}
}

/* --- the multiplayer screens over a network of the test's (KpUiNet, phase N stage N3) --- */

typedef struct {
	KpUiNet net;
	int poll;     /* the chat room's next PollLobby answer */
	int room;     /* PollLobby's step 3: the race ready room's state, 0 none */
	int ready;    /* PollBriefingTurn's answer */
	int entered, released, aborted, armed, starts, start_aborts, polls;
	char address[KP_UI_ADDRESS]; /* the host by its address the network keeps (KpUiNet.address) */
	char looked_up[KP_UI_ADDRESS]; /* the address set_address began to look up (lookup_address) */
	int address_sets, refuse_address, lookup_address;
	int joins, join_answer; /* KpUiNet.join's calls and its answer (-1: the test answers by kp_ui_menus_join_done) */
	KpUi *ui;
	const char *poll_fatal; /* PollBriefingTurn's turn step reports a fatal network error with this detail (NULL none) */
	int replay;             /* the lobby is a replay's, slot 2 a computer's (LayoutLobbySlots opens it) */
	int queued, taken;      /* the lobby's messages waiting (each poll takes one: KP_UI_LOBBY_MESSAGE), taken */
	int slot_types[2];      /* the network glue's slots as the room left them (lobby_open_slot) */
	int map_ready;          /* the lobby's map is loaded and every peer has it (the preview's timer goes on) */
	const KpUiPreview *world; /* lobby_preview's answer (NULL: the map does not load) */
	int previews, preview_releases;
	int refuse_enter;         /* lobby_enter answers 0 (InitJoinedLobby 0x474c60), */
	uint16_t refuse_report;   /* after reporting this network.tbl string (0: none) */
	int games_gone;           /* fake_listed_games' first games that left */
	uint32_t joined_id;       /* the game the last join named */
} FakeNet;

static FakeNet *fake(void *host) { return (FakeNet *)host; }
static int fake_enter(void *host)
{
	FakeNet *n = fake(host);
	n->entered++;
	if (n->refuse_enter && n->refuse_report) kp_ui_menus_net_report(n->ui, n->refuse_report, NULL, 0, 0);
	return !n->refuse_enter;
}
static void fake_release(void *host) { fake(host)->released++; }
static void fake_abort(void *host) { fake(host)->aborted++; }
static int fake_ready_room(void *host) { return fake(host)->room; }
static void fake_arm(void *host) { fake(host)->armed++; }

static int fake_poll(void *host)
{
	FakeNet *n = fake(host);
	int r = n->poll;
	n->poll = 0;
	if (r == 0 && n->queued > 0) {
		n->queued--;
		n->taken++;
		return KP_UI_LOBBY_MESSAGE;
	}
	return r;
}

/* The lobby a host of two slots shows: Alpha's game, slot 2 open (a replay's: the network's type of it) */
static void fake_view(void *host, KpUiLobby *out)
{
	FakeNet *n = fake(host);
	memset(out, 0, sizeof *out);
	snprintf(out->game_name, sizeof out->game_name, "Test Game");
	snprintf(out->title, sizeof out->title, "Test Map");
	out->width = out->height = 64;
	out->max_players = 2;
	out->speed = 4;
	out->type = 2; /* Melee */
	out->host = 1;
	snprintf(out->slots[0].name, sizeof out->slots[0].name, "Alpha");
	out->slots[0].type = 2;  /* a human */
	out->slots[0].race = 6;  /* random */
	out->slots[1].type = 6;  /* open */
	out->slots[1].storm = -1;
	out->slots[0].storm = 0;
	out->lobby_state = 1;
	out->map_ready = out->transfer_done = n->map_ready;
	if (n->replay) {
		out->replay = 1;
		out->slots[1].type = (uint8_t)n->slot_types[1];
	}
}

static void fake_open_slot(void *host, int slot)
{
	if (slot >= 0 && slot < 2) fake(host)->slot_types[slot] = 6;
}

static int fake_preview(void *host, KpUiPreview *out)
{
	FakeNet *n = fake(host);
	n->previews++;
	if (n->world == NULL) return 0;
	*out = *n->world;
	return 1;
}

static void fake_preview_release(void *host) { fake(host)->preview_releases++; }

static void fake_start(void *host, int abort)
{
	if (abort) fake(host)->start_aborts++;
	else fake(host)->starts++;
}

#define NETTBL_NETWORK_ERROR 0x51 /* network.tbl's "A network error has occured." */

static int fake_ready(void *host)
{
	FakeNet *n = fake(host);
	n->polls++;
	if (n->poll_fatal != NULL) { /* ReportNetError 0x474a00 from the turn step: the game's report */
		kp_ui_menus_net_report(n->ui, NETTBL_NETWORK_ERROR, n->poll_fatal, 1, 0);
		n->poll_fatal = NULL;
		return 0;
	}
	return n->ready;
}

static void fake_address(void *host, char *out, size_t size) { snprintf(out, size, "%s", fake(host)->address); }

static int fake_set_address(void *host, const char *text)
{
	FakeNet *n = fake(host);
	n->address_sets++;
	if (n->refuse_address) return 0;
	if (n->lookup_address) { /* the test gives the answer: kp_ui_menus_address_found */
		snprintf(n->looked_up, sizeof n->looked_up, "%s", text);
		return -1;
	}
	snprintf(n->address, sizeof n->address, "%s", text);
	return 1;
}

/* The join screen's one listed game, and the join's answer */
static int fake_games(void *host, KpUiGame *out, int max)
{
	(void)host;
	if (max < 1) return 0;
	memset(out, 0, sizeof *out);
	out->id = 7;
	snprintf(out->name, sizeof out->name, "Koprulu");
	snprintf(out->title, sizeof out->title, "The Hunters");
	out->players = 1;
	out->max_players = 8;
	out->type = 2; /* Melee */
	out->width = out->height = 128;
	return 1;
}

static int fake_join(void *host, const KpUiGame *game)
{
	FakeNet *n = fake(host);
	n->joins++;
	n->joined_id = game->id;
	return game->id == 7 ? n->join_answer : 0;
}

#define LISTED_GAMES 4

/* Four listed games, less the first ones that left */
static int fake_listed_games(void *host, KpUiGame *out, int max)
{
	static const char *const NAMES[LISTED_GAMES] = { "Alpha", "Bravo", "Charlie", "Delta" };
	int k, n = 0;
	for (k = fake(host)->games_gone; k < LISTED_GAMES && n < max; k++, n++) {
		(void)fake_games(host, &out[n], 1);
		out[n].id = (uint32_t)(k + 1);
		snprintf(out[n].name, sizeof out[n].name, "%s", NAMES[k]);
	}
	return n;
}

/* The interface's network: the test's, the UDP provider chosen, in multiplayer */
static FakeNet *fake_net(KpT *T, KpUi *ui)
{
	FakeNet *n = (FakeNet *)calloc(1, sizeof *n);
	kp_t_ok(T, n != NULL, "out of memory");
	kp_t_defer(T, free, n);
	n->net.lobby_enter = fake_enter;
	n->net.lobby_poll = fake_poll;
	n->net.lobby_view = fake_view;
	n->net.lobby_open_slot = fake_open_slot;
	n->net.lobby_preview = fake_preview;
	n->net.lobby_preview_release = fake_preview_release;
	n->net.lobby_abort = fake_abort;
	n->net.lobby_release = fake_release;
	n->net.ready_room = fake_ready_room;
	n->net.briefing_arm = fake_arm;
	n->net.briefing_start = fake_start;
	n->net.briefing_poll = fake_ready;
	n->net.host = n;
	n->ui = ui;
	ui->net = &n->net;
	ui->menus.multiplayer = 1;
	ui->menus.conn.provider = 0x5544504eu; /* 'UDPN' */
	return n;
}

static void until_event(Glue *G, int frames)
{
	int k;
	G->has_last = 0;
	for (k = 0; k < frames && !G->has_last; k++) glue_frame(G);
}

/* The join that does not block (the architecture review of 2026-11-27): Ok begins the network's join (KpUiNet.join's
 * -1) and the screen waits, its list and buttons disabled and the list not refreshed, Ok ignored; a refused answer
 * (kp_ui_menus_join_done 0) gives the screen back with Ok disabled, as a join refused at once; a joined answer ends
 * the screen as Ok does (the chat room's state). No answer is taken once no screen waits. */
static void glue_join_waits_for_the_network(KpT *T)
{
	enum { JOIN = 10, CHAT = 3, FRAMES = 1000, LIST = 5, OK = 13, CANCEL = 14, CREATE = 15 };
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	char name[128];
	int k;
	if (!kp_t_ready(T, "test_hud.glue_join_waits_for_the_network", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	n = fake_net(T, ui);
	n->net.games = fake_games;
	n->net.join = fake_join;
	n->join_answer = -1;
	kp_glue_menus(G->glue, JOIN);
	wait_for(G, "rez\\glujoin.bin", FRAMES);
	for (k = 0; k < 150 && (ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED); k++) glue_frame(G);
	kp_t_ok(T, !(ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED), "Ok with a game listed");
	kp_t_ok(T, !kp_ui_menus_join_done(ui, 1), "no screen waits before Ok");
	glue_click(G, OK, -1, -1);
	for (k = 0; k < 10; k++) glue_frame(G);
	kp_t_eq(T, n->joins, 1, "Ok began the join");
	kp_t_ok(T, ui->menus.join.waiting, "the screen waits");
	kp_t_ok(T, (ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED)
			&& (ui->controls[child_of(ui, ui->open, LIST)].flags & KP_UI_DISABLED)
			&& (ui->controls[child_of(ui, ui->open, CANCEL)].flags & KP_UI_DISABLED)
			&& (ui->controls[child_of(ui, ui->open, CREATE)].flags & KP_UI_DISABLED),
		"Ok, the list, Cancel and Create disabled while it waits");
	for (k = 0; k < 150; k++) glue_frame(G); /* past the list's refresh timer */
	glue_click(G, OK, -1, -1);
	for (k = 0; k < 10; k++) glue_frame(G);
	kp_t_eq(T, n->joins, 1, "Ok takes nothing while it waits");
	kp_t_ok(T, (ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED), "Ok stays disabled over the refreshes");
	kp_t_ok(T, kp_ui_menus_join_done(ui, 0), "the screen takes the refusal");
	glue_frame(G);
	kp_t_ok(T, !ui->menus.join.waiting, "no longer waiting");
	kp_t_ok(T, (ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED)
			&& !(ui->controls[child_of(ui, ui->open, LIST)].flags & KP_UI_DISABLED)
			&& !(ui->controls[child_of(ui, ui->open, CANCEL)].flags & KP_UI_DISABLED),
		"refused: Ok disabled, the list and Cancel work again");
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\glujoin.bin", "the screen stays");
	for (k = 0; k < 150 && (ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED); k++) glue_frame(G);
	kp_t_ok(T, !(ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED), "the list's refresh enables Ok");
	glue_click(G, OK, -1, -1);
	for (k = 0; k < 10; k++) glue_frame(G);
	kp_t_ok(T, n->joins == 2 && ui->menus.join.waiting, "Ok began a second join");
	kp_t_ok(T, kp_ui_menus_join_done(ui, 1), "the screen takes the join");
	until_event(G, FRAMES);
	kp_t_ok(T, G->has_last, "the screens ended");
	kp_t_eq(T, ui->menus.state, CHAT, "the chat room's state");
	kp_t_ok(T, !kp_ui_menus_join_done(ui, 1), "no screen waits after it");
	/* a network that joins at once: no wait */
	n->join_answer = 1;
	kp_glue_menus(G->glue, JOIN);
	wait_for(G, "rez\\glujoin.bin", FRAMES);
	for (k = 0; k < 150 && (ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED); k++) glue_frame(G);
	glue_click(G, OK, -1, -1);
	until_event(G, FRAMES);
	kp_t_ok(T, n->joins == 3 && !ui->menus.join.waiting && G->has_last && ui->menus.state == CHAT,
		"joined at once: the chat room's state, no wait");
}

/* The join screen's rows keep their games once one before them leaves (PruneGameList 0x459640 packs the records the
 * rows' texts come from): the rows name the games that stay, and Ok joins the one its row names. */
static void glue_join_rows_keep_their_games(KpT *T)
{
	enum { JOIN = 10, FRAMES = 1000, LIST = 5, OK = 13 };
	static const char *const NAMES[LISTED_GAMES] = { "Alpha", "Bravo", "Charlie", "Delta" };
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	int32_t list;
	int gone, k;
	if (!kp_t_ready(T, "test_hud.glue_join_rows_keep_their_games", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	n = fake_net(T, ui);
	n->net.games = fake_listed_games;
	n->net.join = fake_join;
	kp_glue_menus(G->glue, JOIN);
	wait_for(G, "rez\\glujoin.bin", FRAMES);
	list = child_of(ui, ui->open, LIST);
	for (gone = 0; gone < LISTED_GAMES - 1; gone++) {
		n->games_gone = gone;
		for (k = 0; k < FRAMES && kp_ui_list_count(ui, list) != LISTED_GAMES - gone; k++) glue_frame(G);
		kp_t_eq(T, kp_ui_list_count(ui, list), LISTED_GAMES - gone, "the games with %d gone", gone);
		for (k = gone; k < LISTED_GAMES; k++) {
			const char *text = (const char *)kp_ui_list_text(ui, list, k - gone);
			kp_t_ok(T, strncmp(text, NAMES[k], strlen(NAMES[k])) == 0, "row %d with %d gone: %s, not %s", k - gone + 1, gone,
				text, NAMES[k]);
		}
	}
	kp_ui_list_select(ui, list, 0);
	glue_click(G, OK, -1, -1);
	kp_t_eq(T, (int64_t)n->joined_id, LISTED_GAMES - 1, "Ok joins the first row's game");
}

/* --- a string table of a translation's or a mod's --- */

typedef struct {
	uint32_t id;
	const char *text;
} TableRow;

/* The interface's string table with the rows' texts replaced. */
static void replace_texts(KpT *T, KpUi *ui, int table, const TableRow *rows, int count)
{
	uint32_t n = ui->tbl_wide[table] ? kp_le_u32(ui->tbl[table]) : kp_le_u16(ui->tbl[table]), id;
	uint8_t *out = NULL;
	size_t at = 0;
	int pass, k;
	for (pass = 0; pass < 2; pass++) { /* the size, then the texts */
		at = 4 + 4 * (size_t)n;
		for (id = 1; id <= n; id++) {
			const char *text = (const char *)kp_ui_tbl(ui, table, id);
			for (k = 0; k < count; k++) {
				if (rows[k].id == id) text = rows[k].text;
			}
			if (pass) {
				kp_le_put32(out + 4 * (size_t)id, (uint32_t)at);
				memcpy(out + at, text, strlen(text) + 1);
			}
			at += strlen(text) + 1;
		}
		if (pass) break;
		out = (uint8_t *)malloc(at);
		kp_t_ok(T, out != NULL, "out of memory");
		kp_t_defer(T, free, out);
		kp_le_put32(out, n);
	}
	ui->tbl[table] = out;
	ui->tbl_size[table] = at;
	ui->tbl_wide[table] = 1;
}

static int fake_providers(void *host, KpUiProvider *out, int max)
{
	(void)host;
	if (max < 1) return 0;
	memset(out, 0, sizeof *out);
	out->id = 0x5544504eu; /* 'UDPN' */
	out->max_players = 8;
	snprintf(out->name, sizeof out->name, "Local Area Network");
	return 1;
}

/* Play Custom's folder with one map, read */
static int fake_maps(void *host, KpUi *ui)
{
	KpUiMapEntry *e = &ui->menus.entries[0];
	(void)host;
	memset(e, 0, sizeof *e);
	e->kind = KP_UI_ENTRY_MAP;
	e->loaded = 1;
	e->players = 4;
	e->computers = 3;
	e->humans = 2;
	e->width = 128;
	e->height = 96;
	snprintf(e->file, sizeof e->file, "a.scm");
	snprintf(e->map, sizeof e->map, "A Map");
	ui->menus.entry_count = 1;
	return 1;
}

/* A gluAll.tbl whose texts have other conversions than the original's (a mod's, another translation's) reaches no
 * printf: its %s takes a text where the screen has one, nothing where it has none, its numbers the screen's, and any
 * other % stays as written. On the connection screen, the chat room, and Play Custom's map panel. */
static void glue_foreign_formats_show_as_texts(KpT *T)
{
	enum { CONNECTION = 2, CHAT = 3, FRAMES = 1000 };
	static const TableRow ROWS[] = {
		{ 0x68, "%s%d players%n" }, { 0x20, "%u%s x %u%n" }, { 0x1e, "%s%u%n" }, { 0x23, "%s%u" }, { 0x25, "%s%u" },
		{ 0x1f, "Players%c%s%s%s" }, { 0x21, "Size%s%c" }, { 0x24, "%n%s" }, { 0x26, "%5d%s" },
	};
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	if (!kp_t_ready(T, "test_hud.glue_foreign_formats_show_as_texts", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	replace_texts(T, ui, KP_UI_GLUALL, ROWS, (int)(sizeof ROWS / sizeof ROWS[0]));
	ui->list_entries = fake_maps;
	kp_glue_menus(G->glue, KP_GLUE_PLAY_CUSTOM);
	wait_for(G, "rez\\glucustm.bin", 2000);
	kp_ui_list_select(ui, ui->menus.map_list, 0);
	glue_frame(G);
	kp_t_eq_str(T, (const char *)ui->menus.map_lines[0], "Players\x12" "4%n4%n4%n", "the players' line");
	kp_t_eq_str(T, (const char *)ui->menus.map_lines[1], "Size128 x 96%n\x12", "the size's");
	kp_t_eq_str(T, (const char *)ui->menus.map_lines[2], "%n3", "the computers'");
	kp_t_eq_str(T, (const char *)ui->menus.map_lines[3], "%5d2", "the humans'");

	G = glue_bare(T);
	ui = G->ui;
	replace_texts(T, ui, KP_UI_GLUALL, ROWS, (int)(sizeof ROWS / sizeof ROWS[0]));
	n = fake_net(T, ui);
	n->net.providers = fake_providers;
	kp_glue_menus(G->glue, CONNECTION);
	wait_for(G, "rez\\gluconn.bin", FRAMES);
	kp_t_eq_str(T, (const char *)ui->menus.conn.players, "8 players%n", "the provider's players");

	G = glue_bare(T);
	ui = G->ui;
	replace_texts(T, ui, KP_UI_GLUALL, ROWS, (int)(sizeof ROWS / sizeof ROWS[0]));
	(void)fake_net(T, ui);
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	kp_t_eq_str(T, (const char *)ui->menus.chat.size, "64 x 64%n", "the chat room's map size");
}

/* The chat room (glue state 3) on the network's answers: PollLobby's start ends the screens with the network's event in
 * the race ready room's state of a Use Map Settings game (else the room's own state, the game at once); a leave reason
 * aborts the game and shows its text in a modal popup, the room closing only after the popup's Ok (LeaveLobby 0x450980),
 * then the provider's join screen; a replay's lobby opens the network's slot that is neither a human nor closed. */
static void glue_chat_room_follows_the_network(KpT *T)
{
	enum { CHAT = 3, ZERG_ROOM = 8, JOIN = 10, FRAMES = 1000 };
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	if (!kp_t_ready(T, "test_hud.glue_chat_room_follows_the_network", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	n = fake_net(T, ui);
	n->room = ZERG_ROOM;
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	kp_t_eq(T, n->entered, 1, "the room joined the lobby (InitJoinedLobby)");
	n->poll = KP_UI_LOBBY_START;
	until_event(G, FRAMES);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_NETWORK, "the start is the network's event (%d)", G->last.kind);
	kp_t_eq(T, G->last.state, ZERG_ROOM, "in the Zerg ready room's state");
	kp_t_eq(T, n->released, 1, "the room released the lobby");
	kp_t_eq(T, n->aborted, 0, "the game not aborted");
	/* a melee game starts at once: the room's own state */
	n->room = 0;
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	n->poll = KP_UI_LOBBY_START;
	until_event(G, FRAMES);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_NETWORK && G->last.state == CHAT, "a melee game's start");
	/* booted: the popup over the room, which closes after its Ok */
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	kp_ui_lobby_leave(ui, 0);
	glue_frame(G);
	kp_t_eq(T, n->aborted, 1, "the leave aborts the game");
	wait_for(G, "rez\\glupok.bin", FRAMES);
	kp_t_ok(T, ui->menus.chat.dialog >= 0 && !ui->menus.chat.destroyed, "the room stays under its popup");
	kp_t_eq(T, ui->menus.state, CHAT, "still the chat room's state");
	glue_vk(ui, 0x0d);
	until_event(G, FRAMES);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_PROFILE, "the screens go on (%d)", G->last.kind);
	kp_t_eq(T, ui->menus.state, JOIN, "the UDP provider's join screen next");
	kp_t_eq(T, n->released, 3, "each room released the lobby");
	/* a replay's lobby (LayoutLobbySlots 0x451b50): a slot neither human nor closed is opened in the network's record */
	n->replay = 1;
	n->slot_types[0] = 2;
	n->slot_types[1] = 5; /* a lobby computer */
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	n->poll = KP_UI_LOBBY_REFRESH; /* RefreshLobbySlots 0x451da0 */
	glue_frame(G);
	kp_t_eq(T, n->slot_types[1], 6, "the computer's slot is open in the network's record");
	kp_t_eq(T, n->slot_types[0], 2, "the human's kept");
}

/* A lobby that cannot be entered (InitJoinedLobby 0x474c60: a saved game this player has no file of, a map that cannot
 * be handed out) closes its room for the provider's game list. What the network reported stands over the room until
 * its Ok, as the original's report is a box of its own before the room closes (ReportNetError 0x474a00); without a
 * report the room closes at once. */
static void glue_chat_room_tells_why_it_closes(KpT *T)
{
	enum { CHAT = 3, JOIN = 10, FRAMES = 1000, READ = 200, NO_SAVE = 0x5f };
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	int k;
	if (!kp_t_ready(T, "test_hud.glue_chat_room_tells_why_it_closes", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	n = fake_net(T, ui);
	n->refuse_enter = 1;
	n->refuse_report = NO_SAVE;
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\glupok.bin", FRAMES);
	kp_t_eq_str(T, ui->menus.popup_text, (const char *)kp_ui_tbl(ui, KP_UI_NETWORK, NO_SAVE), "the report's text");
	G->has_last = 0;
	for (k = 0; k < READ; k++) glue_frame(G);
	kp_t_ok(T, !G->has_last && ui->menus.chat.dialog >= 0 && !ui->menus.chat.destroyed, "the room stays under it");
	kp_t_eq(T, n->polls, 0, "the lobby is not polled");
	glue_vk(ui, 0x0d);
	until_event(G, FRAMES);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_PROFILE, "the screens go on (%d)", G->last.kind);
	kp_t_eq(T, ui->menus.state, JOIN, "the UDP provider's join screen next");
	kp_t_eq(T, n->released, 1, "the room released the lobby");
	n->refuse_report = 0;
	kp_glue_menus(G->glue, CHAT);
	until_event(G, FRAMES);
	kp_t_ok(T, G->has_last && ui->menus.state == JOIN && n->entered == 2, "no report: the room closes by itself");
}

/* The chat room takes the lobby's messages as they arrive, not one a frame (the map transfer's pace followed the
 * slower seat's frame rate): a frame makes another pass of LobbyUpdate 0x450d80 while the last took a message, up to
 * KP_UI_LOBBY_PASSES, and a pass that refreshes the rows ends the frame's passes as LobbyUpdate returns there. */
static void glue_chat_room_takes_its_messages_as_they_arrive(KpT *T)
{
	enum { CHAT = 3, FRAMES = 1000, QUEUED = KP_UI_LOBBY_PASSES + 10 };
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	if (!kp_t_ready(T, "test_hud.glue_chat_room_takes_its_messages_as_they_arrive", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	n = fake_net(T, ui);
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	n->queued = QUEUED;
	glue_frame(G);
	kp_t_eq(T, n->taken, KP_UI_LOBBY_PASSES, "a frame's passes take as many as they may");
	glue_frame(G);
	kp_t_eq(T, n->taken, QUEUED, "the next frame the rest");
	kp_t_eq(T, n->queued, 0, "none left");
	n->queued = 5;
	n->poll = KP_UI_LOBBY_REFRESH;
	glue_frame(G);
	kp_t_eq(T, n->taken, QUEUED, "a refresh ends the frame's passes");
	glue_frame(G);
	kp_t_eq(T, n->taken, QUEUED + 5, "then the messages");
}

/* The chat room's map preview (LobbyMapPreviewTimer 0x450640): once the lobby's map is loaded and every peer has it,
 * the 1000 ms timer asks the preview world once and InitMinimap 0x46e260 draws it under minimappreview.bin: a 64-tile
 * map at twice its size (LayoutMinimap 0x46d850), each megatile's MMNI colours through the tileset's colours' nearest
 * of the glue palette (FindNearestStaticColor 0x4666c0), the terrain whole, a neutral resource's box in the resources'
 * colour (DrawMinimapUnitBox 0x46cb80); the room's close releases the world and frees the bitmaps (128 x 128 again).
 * A side LayoutMinimap has no case for keeps 128 x 128 and reads nothing past the world's megatiles. A map that does
 * not load leaves the dialog's background and is not asked again. */
static void glue_chat_room_previews_the_map(KpT *T)
{
	/* ODD: a side LayoutMinimap has no case for; LAST_GAME: the image a 192-tile map's game leaves */
	enum { CHAT = 3, FRAMES = 1000, SIDE = 64, MARK = 30, SECONDS = 2, PLAIN = 5, ODD = 48, LAST_GAME = 96 };
	static const uint8_t MMNI[8] = { PLAIN, PLAIN, PLAIN, PLAIN, 7, 8, 9, 10 };
	static uint16_t megatiles[SIDE * SIDE];
	uint16_t *odd;
	KpPreviewUnit units[1];
	KpUiPreview world;
	uint8_t rgb[768], cycled[256], glue_rgb[768], mapped[256];
	const uint8_t *glue;
	const KpUiMinimap *m;
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	int k, x, y, terrain_ok, box_ok;
	if (!kp_t_ready(T, "test_hud.glue_chat_room_previews_the_map", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	n = fake_net(T, ui);
	memset(megatiles, 0, sizeof megatiles);
	megatiles[MARK * SIDE + MARK] = 1;
	for (k = 0; k < 768; k++) rgb[k] = (uint8_t)(k * 7);
	memset(cycled, 0, sizeof cycled);
	cycled[3] = 1;
	memset(units, 0, sizeof units);
	units[0].x = 320;
	units[0].y = 320;
	units[0].w = 64;
	units[0].h = 32;
	units[0].building = 1;
	units[0].resource = 1;
	units[0].owner = 11;
	memset(&world, 0, sizeof world);
	world.map_w = world.map_h = SIDE;
	world.megatiles = megatiles;
	world.mmni = MMNI;
	world.mmni_size = sizeof MMNI;
	world.rgb = rgb;
	world.cycled = cycled;
	world.units = units;
	world.unit_count = 1;
	n->world = &world;
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	kp_t_ok(T, ui->menus.chat.preview >= 0, "the preview's dialog opened with the room");
	for (k = 0; k < SECONDS * 1000 / 16; k++) glue_frame(G);
	kp_t_eq(T, n->previews, 0, "no world before the map is ready");
	n->map_ready = 1;
	for (k = 0; k < SECONDS * 1000 / 16; k++) glue_frame(G);
	kp_t_eq(T, n->previews, 1, "the world asked once");
	m = &ui->minimap;
	kp_t_ok(T, m->preview && m->image != NULL, "the preview's image");
	kp_t_ok(T, m->w == 2 * SIDE && m->h == 2 * SIDE && m->shift == 1, "a 64-tile map at twice its size (%dx%d)", m->w, m->h);
	glue = kp_ui_glue_palette(ui, NULL);
	for (k = 0; k < 256; k++) {
		glue_rgb[3 * k] = glue[4 * k];
		glue_rgb[3 * k + 1] = glue[4 * k + 1];
		glue_rgb[3 * k + 2] = glue[4 * k + 2];
	}
	for (k = 0; k < 256; k++) mapped[k] = kp_ui_nearest_colour(glue_rgb, cycled, rgb[3 * k], rgb[3 * k + 1], rgb[3 * k + 2]);
	kp_t_ok(T, memcmp(m->palette_map, mapped, sizeof mapped) == 0, "the tileset's colours as the glue palette's nearest");
	terrain_ok = m->image[(2 * MARK) * m->w + 2 * MARK] == mapped[7] && m->image[(2 * MARK) * m->w + 2 * MARK + 1] == mapped[8]
		&& m->image[(2 * MARK + 1) * m->w + 2 * MARK] == mapped[9] && m->image[(2 * MARK + 1) * m->w + 2 * MARK + 1] == mapped[10]
		&& m->image[0] == mapped[PLAIN] && m->image[m->w * m->h - 1] == mapped[PLAIN];
	kp_t_ok(T, terrain_ok, "the megatiles' four colours, the rest plain, no fog");
	/* the box: half the placement off the point, at twice the scale, 4 x 2 pixels of a building */
	box_ok = 1;
	for (y = 19; y < 21; y++) {
		for (x = 18; x < 22; x++) box_ok &= m->image[y * m->w + x] == ui->ui_colours[25];
	}
	box_ok &= m->image[19 * m->w + 22] == mapped[PLAIN] && m->image[21 * m->w + 18] == mapped[PLAIN];
	kp_t_ok(T, box_ok, "the mineral's box in the resources' colour");
	kp_ui_lobby_leave(ui, 0);
	glue_frame(G);
	wait_for(G, "rez\\glupok.bin", FRAMES);
	glue_vk(ui, 0x0d);
	until_event(G, FRAMES);
	kp_t_eq(T, n->preview_releases, 1, "the room's close released the world");
	kp_t_ok(T, !m->preview && m->image == NULL && m->terrain == NULL && m->w == 128 && m->h == 128,
		"the bitmaps freed, 128 x 128 again");
	/* a side LayoutMinimap has no case for: the image keeps 128 x 128, the values the game's minimap leaves at its end
	 * (not a last game's, 96 x 96 of a 192-tile map), and its cells past the map read none of the world's map-sized
	 * megatiles (ASan sees a read past them): megatile 0 */
	odd = (uint16_t *)calloc((size_t)ODD * ODD, sizeof *odd);
	kp_t_ok(T, odd != NULL, "out of memory");
	kp_t_defer(T, free, odd);
	odd[ODD * ODD - 1] = 1;
	world.map_w = world.map_h = ODD;
	world.megatiles = odd;
	world.unit_count = 0;
	ui->minimap.w = ui->minimap.h = LAST_GAME;
	n->previews = 0;
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	for (k = 0; k < SECONDS * 1000 / 16; k++) glue_frame(G);
	kp_t_eq(T, n->previews, 1, "the odd map's world asked");
	kp_t_ok(T, m->preview && m->image != NULL && m->w == 128 && m->h == 128 && m->shift == 0, "128 x 128 (%dx%d)", m->w,
		m->h);
	kp_t_ok(T, m->image[0] == mapped[PLAIN] && m->image[(ODD - 1) * m->w + ODD - 1] == mapped[7],
		"the map's cells by its own width");
	kp_t_eq(T, m->image[m->w * m->h - 1], mapped[PLAIN], "a cell past the map");
	kp_ui_lobby_leave(ui, 0);
	glue_frame(G);
	wait_for(G, "rez\\glupok.bin", FRAMES);
	glue_vk(ui, 0x0d);
	until_event(G, FRAMES);
	kp_t_eq(T, n->preview_releases, 2, "released again");
	/* a map that does not load: the background stays and the timer is gone */
	n->world = NULL;
	n->previews = 0;
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	for (k = 0; k < 3 * SECONDS * 1000 / 16; k++) glue_frame(G);
	kp_t_eq(T, n->previews, 1, "asked once");
	kp_t_ok(T, !m->preview && m->image == NULL, "no image");
}

/* Koprulu's host by its address (stage N5): the join screen's Address only when the network takes one; it opens
 * koprulu\address.bin with the network's address, which takes the characters of an address only; Ok gives the text to
 * the network, and one it does not take shows the popup's label (hidden again once the address changes) and keeps the
 * popup; a name the network looks up keeps the popup waiting (Ok and the edit disabled) for the answer, found (the
 * popup ends) or not (the label); Cancel gives nothing, and ends a wait (a later answer dropped). The join screen stays
 * under the popup throughout. */
static void glue_join_address_asks_the_host(KpT *T)
{
	enum { JOIN = 10, FRAMES = 1000, ADDRESS = 16, OK = 1, CANCEL = 3, EDIT = 4, NOT_FOUND = 5 };
	static const char typed[] = "bad!host";
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	char name[128];
	int32_t c;
	size_t k;
	if (!kp_t_ready(T, "test_hud.glue_join_address_asks_the_host", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	n = fake_net(T, ui);
	kp_glue_menus(G->glue, JOIN);
	wait_for(G, "rez\\glujoin.bin", FRAMES);
	kp_t_ok(T, child_of(ui, ui->open, ADDRESS) < 0, "Address without the network's addresses");
	n->net.address = fake_address;
	n->net.set_address = fake_set_address;
	snprintf(n->address, sizeof n->address, "old.host");
	kp_glue_menus(G->glue, JOIN);
	wait_for(G, "rez\\glujoin.bin", FRAMES);
	c = child_of(ui, ui->open, ADDRESS);
	kp_t_ok(T, c >= 0 && (ui->controls[c].flags & KP_UI_VISIBLE), "Address shown");
	glue_click(G, ADDRESS, -1, -1);
	wait_for(G, "koprulu\\address.bin", FRAMES);
	c = child_of(ui, ui->open, EDIT);
	kp_t_ok(T, c >= 0 && ui->controls[c].text && strcmp((const char *)ui->controls[c].text, "old.host") == 0,
		"the network's address in the edit");
	c = child_of(ui, ui->open, NOT_FOUND);
	kp_t_ok(T, c >= 0 && !(ui->controls[c].flags & KP_UI_VISIBLE), "the label hidden at first");
	for (k = 0; k < sizeof typed - 1; k++) glue_key(G, typed[k]);
	glue_frame(G);
	c = child_of(ui, ui->open, EDIT);
	kp_t_eq_str(T, ui->controls[c].text ? (const char *)ui->controls[c].text : "", "badhost",
		"the first character replaces the address, '!' is no address's");
	n->refuse_address = 1;
	glue_click(G, OK, -1, -1);
	for (k = 0; k < 10; k++) glue_frame(G);
	kp_t_eq(T, n->address_sets, 1, "Ok gave the address");
	kp_t_eq_str(T, top(G, name, sizeof name), "koprulu\\address.bin", "the popup stays");
	c = child_of(ui, ui->open, NOT_FOUND);
	kp_t_ok(T, c >= 0 && (ui->controls[c].flags & KP_UI_VISIBLE), "the label shown");
	n->refuse_address = 0;
	glue_key(G, ':');
	glue_frame(G);
	c = child_of(ui, ui->open, NOT_FOUND);
	kp_t_ok(T, c >= 0 && !(ui->controls[c].flags & KP_UI_VISIBLE), "the label hidden once the address changes");
	glue_key(G, '7');
	/* a name the network looks up: the popup waits for the answer, Ok and the edit disabled */
	n->lookup_address = 1;
	glue_click(G, OK, -1, -1);
	for (k = 0; k < 10; k++) glue_frame(G);
	kp_t_ok(T, n->address_sets == 2 && strcmp(n->looked_up, "badhost:7") == 0, "Ok gave the name to look up");
	kp_t_eq_str(T, top(G, name, sizeof name), "koprulu\\address.bin", "the popup waits");
	kp_t_ok(T, (ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED)
			&& (ui->controls[child_of(ui, ui->open, EDIT)].flags & KP_UI_DISABLED),
		"Ok and the edit disabled while it waits");
	glue_key(G, 'x');
	glue_click(G, OK, -1, -1);
	for (k = 0; k < 10; k++) glue_frame(G);
	c = child_of(ui, ui->open, EDIT);
	kp_t_ok(T, n->address_sets == 2 && ui->controls[c].text && strcmp((const char *)ui->controls[c].text, "badhost:7") == 0,
		"neither the edit nor Ok take anything while it waits");
	kp_t_ok(T, kp_ui_menus_address_found(ui, 0), "the popup takes the lookup's answer");
	glue_frame(G);
	c = child_of(ui, ui->open, NOT_FOUND);
	kp_t_ok(T, c >= 0 && (ui->controls[c].flags & KP_UI_VISIBLE), "no address: the label shown");
	kp_t_ok(T, !(ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED)
			&& !(ui->controls[child_of(ui, ui->open, EDIT)].flags & KP_UI_DISABLED),
		"Ok and the edit work again");
	kp_t_eq_str(T, top(G, name, sizeof name), "koprulu\\address.bin", "the popup stays");
	glue_click(G, OK, -1, -1);
	for (k = 0; k < 10; k++) glue_frame(G);
	c = child_of(ui, ui->open, NOT_FOUND);
	kp_t_ok(T, n->address_sets == 3 && c >= 0 && !(ui->controls[c].flags & KP_UI_VISIBLE), "Ok looks it up again, the label hidden");
	kp_t_ok(T, kp_ui_menus_address_found(ui, 1), "the popup takes the lookup's answer");
	snprintf(n->address, sizeof n->address, "%s", n->looked_up); /* the network keeps what it found */
	for (k = 0; k < 150; k++) glue_frame(G);
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\glujoin.bin", "the join screen once the name was found");
	kp_t_ok(T, !G->has_last, "the screens ended (%d)", G->last.kind);
	kp_t_eq(T, ui->menus.state, JOIN, "the join screen's state");
	kp_t_ok(T, !kp_ui_menus_address_found(ui, 1), "no popup waits for an answer");
	/* Cancel while it waits: the answer that comes later is the network's to drop */
	glue_click(G, ADDRESS, -1, -1);
	wait_for(G, "koprulu\\address.bin", FRAMES);
	glue_key(G, 'y');
	glue_click(G, OK, -1, -1);
	for (k = 0; k < 10; k++) glue_frame(G);
	kp_t_ok(T, n->address_sets == 4 && strcmp(n->looked_up, "y") == 0, "Ok gave the name to look up");
	glue_click(G, CANCEL, -1, -1);
	for (k = 0; k < 150; k++) glue_frame(G);
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\glujoin.bin", "Cancel ends the wait");
	kp_t_ok(T, !kp_ui_menus_address_found(ui, 1), "the answer after Cancel is dropped");
	kp_t_eq_str(T, n->address, "badhost:7", "the network's address kept");
	n->lookup_address = 0;
	glue_click(G, ADDRESS, -1, -1);
	wait_for(G, "koprulu\\address.bin", FRAMES);
	kp_t_ok(T, !(ui->controls[child_of(ui, ui->open, OK)].flags & KP_UI_DISABLED)
			&& !(ui->controls[child_of(ui, ui->open, EDIT)].flags & KP_UI_DISABLED),
		"a new popup does not wait");
	glue_key(G, 'x');
	glue_click(G, CANCEL, -1, -1);
	for (k = 0; k < 150; k++) glue_frame(G);
	kp_t_ok(T, n->address_sets == 4 && strcmp(n->address, "badhost:7") == 0, "Cancel gave \"%s\"", n->address);
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\glujoin.bin", "the join screen after Cancel");
}

/* A network game's race ready room (ReadyRoomPostLoad 0x460c80, FinishBriefing 0x460a20, PollBriefingReady
 * 0x461120): the artwork and Replay hidden, the ready state armed; Start disables itself, shows "Waiting for other
 * players" and sends the 0x54; the room ends as the game's start only when every player's arrived, and Cancel leaves
 * Storm's game. */
static void glue_network_ready_room_waits_for_the_players(KpT *T)
{
	enum { PROTOSS_ROOM = 9, START = 13, CANCEL = 14, REPLAY = 20, ARTWORK = 5, WAITING = -12, FRAMES = 4000 };
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	KpOracleGame *game;
	int pass;
	if (!kp_t_ready(T, "test_hud.glue_network_ready_room_waits_for_the_players", GLUE_FILES)) return;
	if (!kp_t_has(T, PROTOSS01)) {
		kp_t_log(T, "SKIP the network ready room: no " PROTOSS01);
		return;
	}
	for (pass = 0; pass < 2; pass++) {
		G = glue(T);
		ui = G->ui;
		n = fake_net(T, ui);
		game = kp_t_game(T, PROTOSS01, 0, 1, NULL);
		kp_t_ok(T, kp_glue_room(G->glue, game->g, PROTOSS_ROOM) == 0, "the ready room: %s", ui->error);
		wait_for(G, "rez\\glurdyp.bin", FRAMES);
		kp_t_eq(T, n->armed, 1, "the ready state armed");
		kp_t_ok(T, !(ui->controls[child_of(ui, ui->open, REPLAY)].flags & KP_UI_VISIBLE), "Replay hidden");
		kp_t_ok(T, !(ui->controls[child_of(ui, ui->open, ARTWORK)].flags & KP_UI_VISIBLE), "the artwork hidden");
		if (pass == 1) {
			glue_click(G, CANCEL, -1, -1);
			until_event(G, FRAMES);
			kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_ROOM_CANCEL, "Cancel ends the room");
			kp_t_eq(T, n->start_aborts, 1, "Cancel leaves Storm's game");
			kp_t_eq(T, n->starts, 0, "no 0x54 sent");
			continue;
		}
		glue_click(G, START, -1, -1);
		glue_frame(G);
		kp_t_eq(T, n->starts, 1, "Start sends the 0x54");
		kp_t_ok(T, ui->controls[child_of(ui, ui->open, START)].flags & KP_UI_DISABLED, "Start disabled");
		kp_t_ok(T, ui->controls[child_of(ui, ui->open, WAITING)].flags & KP_UI_VISIBLE, "Waiting for other players");
		until_event(G, 200);
		kp_t_ok(T, !G->has_last, "the room waits for the other players");
		kp_t_ok(T, n->polls > 0, "the room polls the turns");
		n->ready = 1;
		until_event(G, FRAMES);
		kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_ROOM_START, "every player's 0x54: the game starts");
		ui->game = NULL; /* the host's destroy_scene */
	}
}

/* The fatal dialog's OK by its key (Enter), the frames until it closed. */
static void fatal_ok(Glue *G)
{
	int k;
	glue_vk(G->ui, 0x0d);
	for (k = 0; k < 200 && kp_ui_fatal_shown(G->ui); k++) glue_frame(G);
}

/* ReportNetError 0x474a00's screens (ShowNetErrorMessage 0x474a70, RequestGlueExit 0x457cf0, GlueExitHook 0x458440):
 * a report over an open screen shows at once, the string alone when it is not fatal (rez\gluPOk.bin, the screen
 * kept), with the detail when it is (rez\gluPOkSplit.bin); a fatal one's Ok closes the chat room and the main menu
 * follows; a race ready room whose turn step reports it answers 100 after the popup's Ok; with no dialog open the
 * report is deferred with its detail and shown by the next screen; in a game it shows at once in rez\dlgFatal.bin
 * (ShowFatalErrorDialog 0x43ec00), whose OK ends the game (Quit Mission) and the glue, or deferred with no dialog open. */
static void glue_fatal_network_report_exits_the_glue(KpT *T)
{
	enum { CHAT = 3, PROTOSS_ROOM = 9, START = 13, TEXT = 2, TEXT2 = 5, FRAMES = 4000 };
	static const char detail[] = "Storm error 0x85100071";
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	KpOracleGame *game;
	char name[128];
	int32_t c;
	const char *network;
	if (!kp_t_ready(T, "test_hud.glue_fatal_network_report_exits_the_glue", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	n = fake_net(T, ui);
	network = (const char *)kp_ui_tbl(ui, KP_UI_NETWORK, NETTBL_NETWORK_ERROR);
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	/* not fatal: the string alone, the room kept */
	kp_ui_menus_net_report(ui, NETTBL_NETWORK_ERROR, detail, 0, 0);
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\glupok.bin", "a popup at once");
	kp_t_eq_str(T, ui->menus.popup_text, network, "network.tbl's string");
	kp_t_eq(T, ui->menus.popup_text2[0], 0, "no detail");
	kp_t_eq(T, kp_ui_menus_glue_exit(ui, 0), 0, "no exit");
	wait_for(G, "rez\\glupok.bin", FRAMES);
	glue_vk(ui, 0x0d);
	until_event(G, 200);
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\gluchat.bin", "the room after its Ok");
	kp_t_ok(T, !G->has_last, "the room goes on");
	/* fatal: the detail too, then the room closes and the main menu follows */
	kp_ui_menus_net_report(ui, NETTBL_NETWORK_ERROR, detail, 1, 0);
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\glupoksplit.bin", "the split popup at once");
	c = child_of(ui, ui->open, TEXT);
	kp_t_ok(T, c >= 0 && ui->controls[c].text && strcmp((const char *)ui->controls[c].text, network) == 0, "the string");
	c = child_of(ui, ui->open, TEXT2);
	kp_t_ok(T, c >= 0 && ui->controls[c].text && strcmp((const char *)ui->controls[c].text, detail) == 0, "the detail");
	wait_for(G, "rez\\glupoksplit.bin", FRAMES);
	kp_t_ok(T, !G->has_last && ui->menus.chat.dialog >= 0, "the room waits for the popup's Ok");
	glue_vk(ui, 0x0d);
	until_event(G, FRAMES);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_PROFILE, "the screens go on (%d)", G->last.kind);
	kp_t_eq(T, ui->menus.state, KP_GLUE_MAIN, "the main menu next");
	kp_t_eq(T, n->released, 1, "the room released the lobby");
	kp_t_eq(T, kp_ui_menus_glue_exit(ui, 0), 0, "the exit taken");
	wait_for(G, "rez\\glumain.bin", FRAMES);
	/* in a game: the fatal dialog over it at once, the exits at its OK */
	ui->game_exit = 0;
	kp_ui_menus_net_report(ui, NETTBL_NETWORK_ERROR, detail, 1, 1);
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\dlgfatal.bin", "the fatal dialog at once");
	kp_t_ok(T, kp_ui_fatal_shown(ui), "shown");
	c = child_of(ui, ui->open, -10);
	kp_t_ok(T, c >= 0 && ui->controls[c].text && strcmp((const char *)ui->controls[c].text, network) == 0, "the string");
	c = child_of(ui, ui->open, -20);
	kp_t_ok(T, c >= 0 && ui->controls[c].text && strcmp((const char *)ui->controls[c].text, detail) == 0, "the detail");
	kp_t_eq(T, ui->menus.net_error, 0, "not deferred");
	kp_t_eq(T, ui->game_exit, 0, "the game goes on until its OK");
	kp_t_eq(T, kp_ui_menus_glue_exit(ui, 0), 0, "the glue too");
	kp_t_ok(T, ui->cursor_locked, "LockCursor");
	fatal_ok(G);
	kp_t_ok(T, !kp_ui_fatal_shown(ui), "its OK closes it");
	kp_t_ok(T, !ui->cursor_locked, "UnlockCursor");
	kp_t_eq(T, ui->game_exit, KP_UI_EXIT_QUIT_MISSION, "RequestGameExit(4)");
	kp_t_eq(T, kp_ui_menus_glue_exit(ui, 1), 1, "the glue's exit after the game");
	ui->game_exit = 0;
	/* not fatal: the string alone, no exit */
	kp_ui_menus_net_report(ui, NETTBL_NETWORK_ERROR, detail, 0, 1);
	c = child_of(ui, ui->open, -20);
	kp_t_ok(T, kp_ui_fatal_shown(ui) && c >= 0 && ui->controls[c].text == NULL, "the string alone");
	fatal_ok(G);
	kp_t_ok(T, !kp_ui_fatal_shown(ui) && ui->game_exit == 0 && !kp_ui_menus_glue_exit(ui, 0), "closed, no exit");
	/* with no dialog open: deferred with its detail, shown by the next screen */
	while (ui->open >= 0) kp_ui_end_dialog(ui, ui->open);
	kp_ui_menus_net_report(ui, NETTBL_NETWORK_ERROR, detail, 1, 0);
	kp_t_eq(T, ui->menus.net_error, NETTBL_NETWORK_ERROR, "deferred");
	kp_t_eq_str(T, ui->menus.net_detail, detail, "with its detail");
	kp_t_eq(T, kp_ui_menus_glue_exit(ui, 1), 1, "the exit asked (the host takes it)");
	kp_ui_menus_flush_net_error(ui);
	kp_t_eq_str(T, ui->menus.popup_text2, detail, "the flush shows the detail");
	kp_t_eq(T, ui->menus.net_error, 0, "shown once");
	kp_ui_menus_close_popup(ui);
	/* in a game with no dialog open: deferred, and the game ends */
	kp_ui_menus_net_report(ui, NETTBL_NETWORK_ERROR, detail, 1, 1);
	kp_t_eq(T, ui->game_exit, KP_UI_EXIT_QUIT_MISSION, "RequestGameExit(4)");
	kp_t_eq(T, ui->menus.net_error, NETTBL_NETWORK_ERROR, "deferred");
	kp_t_eq(T, kp_ui_menus_glue_exit(ui, 1), 1, "the glue's exit after the game");
	ui->game_exit = 0;
	ui->menus.net_error = 0;
	/* a race ready room waiting for its players: its poll reports it, 100 after the popup's Ok */
	if (!kp_t_has(T, PROTOSS01)) {
		kp_t_log(T, "SKIP the ready room's exit: no " PROTOSS01);
		return;
	}
	game = kp_t_game(T, PROTOSS01, 0, 1, NULL);
	ui->menus.multiplayer = 1; /* the main menu left multiplayer */
	kp_t_ok(T, kp_glue_room(G->glue, game->g, PROTOSS_ROOM) == 0, "the ready room: %s", ui->error);
	wait_for(G, "rez\\glurdyp.bin", FRAMES);
	glue_click(G, START, -1, -1);
	glue_frame(G);
	n->poll_fatal = detail;
	until_event(G, 400);
	kp_t_ok(T, !G->has_last, "the room stays under the report's popup (%d)", G->last.kind);
	kp_t_ok(T, n->polls > 0, "the room polled the turns");
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\glupoksplit.bin", "the report over the room");
	wait_for(G, "rez\\glupoksplit.bin", FRAMES);
	glue_vk(ui, 0x0d);
	until_event(G, FRAMES);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_ROOM_CANCEL, "the room ends (%d)", G->last.kind);
	kp_t_eq(T, ui->result, KP_UI_ROOM_EXIT, "with 100");
	kp_t_eq(T, kp_ui_menus_glue_exit(ui, 0), 0, "the room took the exit");
	/* the score screen: the exit hook closes it with -1 (RunScoreScreen 0x461940: the main menu, not the provider's) */
	kp_glue_score(G->glue, game->g, 3, 754, 0, NULL, 0, 0);
	wait_for(G, "rez\\gluscore.bin", FRAMES);
	kp_ui_menus_net_report(ui, NETTBL_NETWORK_ERROR, NULL, 1, 0);
	wait_for(G, "rez\\glupok.bin", FRAMES);
	glue_vk(ui, 0x0d);
	until_event(G, FRAMES);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_SCORE_DONE, "the score screen ends (%d)", G->last.kind);
	kp_t_eq(T, ui->score.result, -1, "with the exit's -1");
	kp_t_eq(T, kp_ui_menus_glue_exit(ui, 0), 0, "the exit taken");
	ui->game = NULL; /* the host's destroy_scene */
}

/* The screens' work for the host: View Intro is an event of its own once the host plays cinematics (else the main menu
 * opens again, as it did), and a mission history's cinematic row ends as its mission with the cinematic to play first
 * (it left a blank screen: no state of the glue loop took it). */
static void glue_hands_the_cinematics_to_the_host(KpT *T)
{
	Glue *G;
	KpUiMenus *m;
	if (!kp_t_ready(T, "test_hud.glue_hands_the_cinematics_to_the_host", GLUE_FILES)) return;
	G = glue(T);
	m = &G->ui->menus;
	wait_for(G, "rez\\glumain.bin", 2000);
	G->glue->cinematics = 0; /* a host that plays none: the main menu again */
	m->screen = -1;
	m->action = KP_UI_MENU_INTRO;
	G->has_last = 0;
	glue_frame(G);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_PROFILE, "View Intro without cinematics is no event");
	wait_for(G, "rez\\glumain.bin", 2000);
	G->glue->cinematics = 1;
	m->screen = -1;
	m->action = KP_UI_MENU_INTRO;
	G->has_last = 0;
	glue_frame(G);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_INTRO, "View Intro is the host's");
	kp_t_eq(T, G->glue->screen, KP_GLUE_NONE, "no screen until the host opens the menu again");
	kp_glue_menus(G->glue, KP_GLUE_MAIN);
	m->screen = -1;
	m->action = KP_UI_MENU_CINEMATIC;
	m->state = 8; /* the Zerg ready room, the state the campaign menu ended in */
	m->mission = 15; /* the Zerg table's row of cinematic 13 (test_campaign.cinematic_rows_go_on_from_their_row) */
	m->cinematic = 13;
	G->has_last = 0;
	G->ui->glue.crt.holdrand = 0x1234;
	glue_frame(G);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_MISSION, "a cinematic row is the host's");
	kp_t_eq(T, G->last.mission, 15, NULL);
	kp_t_eq(T, G->last.state, 8, NULL);
	kp_t_eq(T, G->last.cinematic, 13, "the row's cinematic and mission: the host goes on from the row");
	kp_t_eq(T, G->ui->glue.crt.holdrand, 0x1234, "the glue draws nothing for it: the mission's draws are the host's");
	{ /* CreateCampaignMissionGame's two decodes end reseeded with the clock */
		KpRngCrt want;
		m->time_seeds = NULL;
		m->time_seed = 777;
		kp_rng_crt_init(&want, 777);
		kp_ui_menus_mission_draws(G->ui);
		kp_t_eq(T, G->ui->glue.crt.holdrand, want.holdrand, "the host's draws leave the clock's seed");
	}
}

/* The main menu keeps the animations of Multiplayer and Campaign Editor (outside V1) but not their labels or any
 * response to a click; the other buttons keep both. The version label says the remake's. */
static void main_menu_buttons_the_remake_lacks_are_inert(KpT *T)
{
	Glue *G;
	KpUi *ui;
	enum { ID_SINGLE = 3, ID_MULTI = 4, ID_EDITOR = 5, ID_INTRO = 8, ID_VERSION = 10 };
	int32_t multi, editor, k;
	if (!kp_t_ready(T, "test_hud.main_menu_buttons_the_remake_lacks_are_inert", GLUE_FILES)) return;
	G = glue(T);
	ui = G->ui;
	wait_for(G, "rez\\glumain.bin", 2000);
	multi = child_of(ui, ui->open, ID_MULTI);
	editor = child_of(ui, ui->open, ID_EDITOR);
	kp_t_ok(T, multi >= 0 && editor >= 0, "Multiplayer and Campaign Editor");
	kp_t_ok(T, ui->controls[multi].text == NULL && ui->controls[editor].text == NULL, "no labels");
	kp_t_ok(T, ui->controls[multi].clips >= 0 && ui->controls[editor].clips >= 0, "their animations stay");
	kp_t_ok(T, ui->controls[child_of(ui, ui->open, ID_SINGLE)].text != NULL, "Single Player keeps its label");
	kp_t_ok(T, ui->controls[child_of(ui, ui->open, ID_INTRO)].text != NULL, "View Intro keeps its label");
	{
		const uint8_t *label = ui->controls[child_of(ui, ui->open, ID_VERSION)].text;
		kp_t_ok(T, label != NULL && strcmp((const char *)label, "Remake based on the original version 1.17.0") == 0,
			"the version label: %s", label ? (const char *)label : "none");
	}
	for (k = 0; k < 2; k++) {
		int32_t c = k == 0 ? multi : editor;
		glue_click(G, k == 0 ? ID_MULTI : ID_EDITOR, -1, -1);
		kp_t_ok(T, !(ui->controls[c].flags & KP_UI_PRESSED), "a click presses nothing");
		kp_t_ok(T, ui->menus.screen >= 0 && ui->menus.action == KP_UI_MENU_NONE, "a click ends no screen");
	}
	glue_key(G, 'm');
	glue_key(G, 'c');
	for (k = 0; k < 30; k++) glue_frame(G);
	kp_t_ok(T, ui->menus.screen >= 0 && ui->menus.action == KP_UI_MENU_NONE, "no hotkey ends the main menu");
}

/* The campaign menus (the original's and the expansion's) keep Load Saved, Change ID, Play Custom, Load Replay and
 * Previous Menu with their labels; Play Custom and Load Replay open their screen (glue states 11 and 12, both
 * rez\gluCustm.bin: RunCampaignMenu 0x453f00's and 0x458b00's results 10 and 11). */
static void campaign_menu_buttons_open_their_screens(KpT *T)
{
	static const struct { int state; const char *bin; } MENUS[2] = {
		{ KP_GLUE_CAMPAIGN, "rez\\glucmpgn.bin" }, { KP_GLUE_EXPANSION_CAMPAIGN, "rez\\gluexpcmpgn.bin" } };
	static const struct { int16_t id; int state; } BUTTONS[2] = { { 10, KP_GLUE_PLAY_CUSTOM }, { 11, KP_GLUE_LOAD_REPLAY } };
	enum { ID_LOAD = 5, ID_CHANGE_ID = 9 };
	Glue *G;
	KpUi *ui;
	int m, b, j;
	if (!kp_t_ready(T, "test_hud.campaign_menu_buttons_open_their_screens", GLUE_FILES)) return;
	for (m = 0; m < 2; m++) {
		for (b = 0; b < 2; b++) { /* each button on a glue of its own: a menu entered over an open screen stacks on it */
			int32_t dialog, c;
			char name[128];
			G = glue_bare(T);
			ui = G->ui;
			kp_glue_menus(G->glue, MENUS[m].state);
			wait_for(G, MENUS[m].bin, 2000);
			for (j = 0; j < 60; j++) glue_frame(G); /* the slide in */
			dialog = ui->open;
			kp_t_ok(T, ui->controls[child_of(ui, dialog, ID_LOAD)].text != NULL, "%s: Load Saved keeps its label",
				MENUS[m].bin);
			kp_t_ok(T, ui->controls[child_of(ui, dialog, ID_CHANGE_ID)].text != NULL, "Change ID keeps its label");
			c = child_of(ui, dialog, BUTTONS[b].id);
			kp_t_ok(T, c >= 0 && ui->controls[c].text != NULL, "%s: button %d keeps its label", MENUS[m].bin,
				(int)BUTTONS[b].id);
			glue_click(G, BUTTONS[b].id, -1, -1);
			wait_for(G, "rez\\glucustm.bin", 2000);
			kp_t_ok(T, strcmp(kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\glucustm.bin") == 0
				&& ui->menus.state == BUTTONS[b].state, "%s: button %d opens gluCustm in state %d (state %d)",
				MENUS[m].bin, (int)BUTTONS[b].id, BUTTONS[b].state, ui->menus.state);
		}
	}
}

/* A replays folder for Load Replay's list: the root holds the folder "sub" and a.rep, sub holds b.rep. */
static int fake_replays(void *host, KpUi *ui)
{
	KpUiMenus *m = &ui->menus;
	(void)host;
	memset(m->entries, 0, sizeof m->entries[0] * 2);
	if (m->map_dir[0] == 0) {
		m->entries[0].kind = KP_UI_ENTRY_FOLDER;
		snprintf(m->entries[0].file, sizeof m->entries[0].file, "sub");
		snprintf(m->entries[1].file, sizeof m->entries[1].file, "a.rep");
	} else {
		m->entries[0].kind = KP_UI_ENTRY_UP;
		snprintf(m->entries[1].file, sizeof m->entries[1].file, "b.rep");
	}
	m->entry_count = 2;
	return 2;
}

/* Two interfaces in one process keep each its own screens' controls (ADR 0023: no static state in the native core):
 * Load Replay opened on one glue, then on another whose controls a loaded dialog already takes (so its screen is
 * another control), each keeps its own dialog and list while both run. */
static void two_interfaces_keep_their_own_screens(KpT *T)
{
	enum { ID_LIST = 5 };
	Glue *A, *B;
	int j;
	if (!kp_t_ready(T, "test_hud.two_interfaces_keep_their_own_screens", GLUE_FILES)) return;
	A = glue_bare(T);
	B = glue_bare(T);
	A->ui->list_entries = B->ui->list_entries = fake_replays;
	kp_glue_menus(A->glue, KP_GLUE_LOAD_REPLAY);
	wait_for(A, "rez\\glucustm.bin", 2000);
	kp_t_ok(T, kp_ui_load_dialog(B->ui, "rez\\glucmpgn.bin") >= 0, "a dialog loaded on the second");
	kp_glue_menus(B->glue, KP_GLUE_LOAD_REPLAY);
	wait_for(B, "rez\\glucustm.bin", 2000);
	for (j = 0; j < 10; j++) {
		glue_frame(A);
		glue_frame(B);
	}
	kp_t_ok(T, A->ui->open >= 0 && B->ui->open >= 0 && A->ui->open != B->ui->open,
		"the screens are other controls (%d, %d)", (int)A->ui->open, (int)B->ui->open);
	kp_t_eq(T, A->ui->menus.create_dialog, A->ui->open, "the first's dialog");
	kp_t_eq(T, B->ui->menus.create_dialog, B->ui->open, "the second's dialog");
	kp_t_eq(T, A->ui->menus.map_list, child_of(A->ui, A->ui->open, ID_LIST), "the first's list");
	kp_t_eq(T, B->ui->menus.map_list, child_of(B->ui, B->ui->open, ID_LIST), "the second's list");
}

/* Load Replay's folders (BuildMapList 0x45ba40, OnCreateGameOk 0x455240's 0x8000000b): a folder is listed as
 * "[name]", Ok on it enters it (the folder label its name, "[Up One Level]" first), and Ok on that goes back to the
 * root's list and label; the screen stays. */
static void load_replay_enters_folders_and_goes_up(KpT *T)
{
	enum { ID_LIST = 5, ID_FOLDER = 6, ID_OK = 12 };
	Glue *G;
	KpUi *ui;
	int32_t list, folder;
	char name[128];
	if (!kp_t_ready(T, "test_hud.load_replay_enters_folders_and_goes_up", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	ui->list_entries = fake_replays;
	kp_glue_menus(G->glue, KP_GLUE_LOAD_REPLAY);
	wait_for(G, "rez\\glucustm.bin", 2000);
	list = child_of(ui, ui->open, ID_LIST);
	folder = child_of(ui, ui->open, ID_FOLDER);
	kp_t_ok(T, list >= 0 && folder >= 0, "the list and the folder label");
	if (list < 0 || folder < 0) return;
	kp_t_ok(T, child_of(ui, ui->open, 42) < 0 && child_of(ui, ui->open, 43) < 0,
		"no Import or Export without the host's file picker: the original's screen");
	kp_t_eq_str(T, (const char *)ui->controls[list].list->text[0], "[sub]", "a folder in brackets");
	kp_t_eq_str(T, (const char *)ui->controls[list].list->text[1], "a.rep", "then the replay");
	kp_t_eq_str(T, (const char *)ui->controls[folder].text, "replays", "the root's label");
	kp_ui_list_select(ui, list, 0);
	glue_click(G, ID_OK, -1, -1);
	for (int k = 0; k < 30; k++) glue_frame(G);
	kp_t_eq_str(T, ui->menus.map_dir, "sub", "Ok entered the folder");
	kp_t_eq_str(T, (const char *)ui->controls[folder].text, "sub", "its label");
	kp_t_ok(T, strncmp((const char *)ui->controls[list].list->text[0], "[", 1) == 0
		&& strcmp((const char *)ui->controls[list].list->text[0], "[sub]") != 0, "[Up One Level] first: %s",
		(const char *)ui->controls[list].list->text[0]);
	kp_t_eq_str(T, (const char *)ui->controls[list].list->text[1], "b.rep", "the folder's replay");
	kp_ui_list_select(ui, list, 0);
	glue_click(G, ID_OK, -1, -1);
	for (int k = 0; k < 30; k++) glue_frame(G);
	kp_t_eq_str(T, ui->menus.map_dir, "", "Ok on [Up One Level] goes back to the root");
	kp_t_eq_str(T, (const char *)ui->controls[folder].text, "replays", "the root's label again");
	kp_t_eq_str(T, (const char *)ui->controls[list].list->text[1], "a.rep", "the root's list");
	kp_t_ok(T, strcmp(top(G, name, sizeof name), "rez\\glucustm.bin") == 0 && ui->menus.action == KP_UI_MENU_NONE,
		"the screen stays");
}

static int imports, exported = -1;

static void fake_import(void *host)
{
	(void)host;
	imports++;
}

static void fake_export(void *host, int index)
{
	(void)host;
	exported = index;
}

/* Koprulu's Import and Export on Load Replay with the host's file picker: Import asks the host, Export the selected
 * file's (a folder's nothing), the screen stays; the host's answer selects the copy, or its refusal opens the Ok
 * popup. */
static void load_replay_imports_and_exports_through_the_host(KpT *T)
{
	enum { ID_LIST = 5, R_IMPORT = 42, R_EXPORT = 43, R_CUSTOM_IMPORT = 44 };
	Glue *G;
	KpUi *ui;
	int32_t list;
	int k;
	char name[128];
	if (!kp_t_ready(T, "test_hud.load_replay_imports_and_exports_through_the_host", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	ui->list_entries = fake_replays;
	ui->import_file = fake_import;
	ui->export_replay = fake_export;
	imports = 0;
	exported = -1;
	kp_glue_menus(G->glue, KP_GLUE_LOAD_REPLAY);
	wait_for(G, "rez\\glucustm.bin", 2000);
	list = child_of(ui, ui->open, ID_LIST);
	kp_t_ok(T, list >= 0 && child_of(ui, ui->open, R_IMPORT) >= 0 && child_of(ui, ui->open, R_EXPORT) >= 0,
		"the list, Import and Export");
	kp_t_ok(T, child_of(ui, ui->open, R_CUSTOM_IMPORT) < 0, "not Play Custom's Import");
	if (list < 0) return;
	glue_click(G, R_IMPORT, -1, -1);
	for (k = 0; k < 30; k++) glue_frame(G);
	kp_t_eq(T, imports, 1, "Import asks the host's picker");
	kp_t_ok(T, strcmp(top(G, name, sizeof name), "rez\\glucustm.bin") == 0 && ui->menus.action == KP_UI_MENU_NONE,
		"the screen stays");
	kp_ui_list_select(ui, list, 0);
	glue_click(G, R_EXPORT, -1, -1);
	for (k = 0; k < 30; k++) glue_frame(G);
	kp_t_eq(T, exported, -1, "a folder is not exported");
	kp_ui_list_select(ui, list, 1);
	glue_click(G, R_EXPORT, -1, -1);
	for (k = 0; k < 30; k++) glue_frame(G);
	kp_t_eq(T, exported, 1, "Export gives the host the selected replay");
	kp_ui_list_select(ui, list, 0);
	kp_ui_file_imported(ui, "a.rep", 0);
	kp_t_eq(T, kp_ui_list_selection(ui, list), 1, "the imported copy selected");
	kp_t_eq(T, ui->controls[list].list->hover, 1, "and highlighted");
	kp_ui_file_imported(ui, NULL, 63);
	for (k = 0; k < 30; k++) glue_frame(G);
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\glupok.bin", "a refused file's Ok popup");
}

/* Play Custom's own Import with the host's file picker (above Ok: the slots fill the space under the list), without
 * Load Replay's Import and Export; Import asks the host and the screen stays; the host's answer selects the copy. */
static void play_custom_imports_through_the_host(KpT *T)
{
	enum { ID_LIST = 5, R_IMPORT = 42, R_EXPORT = 43, R_CUSTOM_IMPORT = 44 };
	Glue *G;
	KpUi *ui;
	int32_t list;
	int k;
	char name[128];
	if (!kp_t_ready(T, "test_hud.play_custom_imports_through_the_host", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	ui->list_entries = fake_replays;
	ui->import_file = fake_import;
	ui->export_replay = fake_export;
	imports = 0;
	kp_glue_menus(G->glue, KP_GLUE_PLAY_CUSTOM);
	wait_for(G, "rez\\glucustm.bin", 2000);
	list = child_of(ui, ui->open, ID_LIST);
	kp_t_ok(T, list >= 0 && child_of(ui, ui->open, R_CUSTOM_IMPORT) >= 0, "the list and Import");
	kp_t_ok(T, child_of(ui, ui->open, R_IMPORT) < 0 && child_of(ui, ui->open, R_EXPORT) < 0,
		"not Load Replay's Import and Export");
	if (list < 0) return;
	glue_click(G, R_CUSTOM_IMPORT, -1, -1);
	for (k = 0; k < 30; k++) glue_frame(G);
	kp_t_eq(T, imports, 1, "Import asks the host's picker");
	kp_t_ok(T, strcmp(top(G, name, sizeof name), "rez\\glucustm.bin") == 0 && ui->menus.action == KP_UI_MENU_NONE,
		"the screen stays");
	kp_ui_list_select(ui, list, 0);
	kp_ui_file_imported(ui, "a.rep", 0);
	kp_t_eq(T, kp_ui_list_selection(ui, list), 1, "the imported copy selected");
}

/* Show Credits: the remake's makers come first, then the game's credits; Space turns the pages and Escape ends the
 * screen, back to the main menu. */
static void show_credits_begins_with_the_remake(KpT *T)
{
	Glue *G;
	KpUi *ui;
	enum { ID_CREDITS = 9, CENTRE = 5 };
	const char *text, *me, *claude, *original;
	int k, open;
	if (!kp_t_ready(T, "test_hud.show_credits_begins_with_the_remake", GLUE_FILES)) return;
	G = glue(T);
	ui = G->ui;
	wait_for(G, "rez\\glumain.bin", 2000);
	glue_click(G, ID_CREDITS, -1, -1);
	for (k = 0; k < 600 && G->glue->screen != KP_GLUE_CREDITS; k++) glue_frame(G);
	kp_t_eq(T, G->glue->screen, KP_GLUE_CREDITS, "Show Credits opens the credits");
	text = ui->credits.text;
	kp_t_ok(T, text != NULL, "the script");
	me = find_in(text, ui->credits.size, "n0madic");
	claude = find_in(text, ui->credits.size, "Anthropic Claude");
	original = find_in(text, ui->credits.size, "Blizzard Entertainment");
	kp_t_ok(T, me != NULL && claude != NULL, "the remake's makers");
	kp_t_ok(T, original != NULL && me < original && claude < original, "the original's creators after them");
	kp_t_ok(T, strstr(ui->credits.texts[CENTRE], "Koprulu Sector") != NULL, "the first page");
	open = ui->open_count;
	kp_t_ok(T, kp_ui_credits_game_open(ui) >= 0, "Show Credits again");
	kp_t_eq(T, ui->open_count, open, "the screen standing went first");
	kp_t_ok(T, strstr(ui->credits.texts[CENTRE], "Koprulu Sector") != NULL, "from its first page");
	glue_key(G, ' ');
	glue_frame(G);
	kp_t_ok(T, strstr(ui->credits.texts[CENTRE], "n0madic") != NULL, "Space turns to the makers' page");
	glue_key(G, ' ');
	glue_frame(G);
	kp_t_ok(T, strstr(ui->credits.texts[CENTRE], "StarCraft") != NULL, "and on");
	kp_hud_key(ui, 1, 0x1b, 0);
	kp_hud_key(ui, 0, 0x1b, 0);
	for (k = 0; k < 600 && G->glue->screen != KP_GLUE_MENUS; k++) glue_frame(G);
	kp_t_eq(T, G->glue->screen, KP_GLUE_MENUS, "Escape ends the credits");
	kp_t_ok(T, ui->credits.owned == NULL, "the script is released");
	wait_for(G, "rez\\glumain.bin", 2000);
}

/* The title screen (title.cpp): rez\titledlg.bin over title.pcx with its palette, the title's music, no cursor; the
 * loading text's two bitmaps (InitTitleLoadingText 0x4b5300: the background under the text, one with the text drawn);
 * TitleBlinkTimer 0x4b55d0 every 500 ms by turns, not while the application is inactive; DestroyTitleDialog 0x4b55b0
 * takes its timer and bitmaps. */
static void title_blinks_like_the_original(KpT *T)
{
	enum { TEXT_ID = -10, LEFT = 220, TOP = 400, W = 200, H = 20, OPEN = 1000, PERIOD = 500 };
	KpUi *ui;
	const KpUiFile *f;
	const KpUiTitle *t;
	char name[128];
	int32_t k, x, y;
	int differ = 0, same_palette = 1;
	if (!kp_t_ready(T, "test_hud.title_blinks_like_the_original", GLUE_FILES)) return;
	ui = interface(T);
	t = &ui->title;
	ui->now = OPEN;
	kp_t_ok(T, kp_ui_title_open(ui) >= 0, "the title opens: %s", ui->error);
	kp_t_eq(T, strcmp(kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\titledlg.bin"), 0, "rez\\titledlg.bin on top");
	kp_t_ok(T, kp_ui_title_is_open(ui), "IsTitleScreenOpen");
	kp_t_eq(T, ui->music.track, KP_UI_TITLE_MUSIC, "the title's music");
	kp_t_ok(T, ui->cursor_hidden, "the cursor hidden");
	f = kp_ui_glue_file(ui, "glue\\title\\title.pcx");
	kp_t_ok(T, f != NULL && ui->controls[t->dialog].image == t->background.pixels, "title.pcx the dialog's image");
	for (k = 0; k < 256; k++) {
		if (memcmp(ui->glue.palette + 4 * k, f->data + f->size - 768 + 3 * k, 3) != 0) same_palette = 0;
	}
	kp_t_ok(T, same_palette, "title.pcx's palette the glue's");
	k = t->text;
	kp_t_ok(T, k >= 0 && ui->controls[k].id == TEXT_ID && (ui->controls[k].flags & KP_UI_VISIBLE), "the loading text shown");
	kp_t_eq(T, t->shown.w, W, "the bitmaps the text's width");
	kp_t_eq(T, t->blank.h, H, "and height");
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			uint8_t under = t->background.pixels[(TOP + y) * t->background.w + LEFT + x];
			kp_t_eq(T, t->blank.pixels[y * W + x], under, "the plain bitmap the background under the text");
			differ += t->shown.pixels[y * W + x] != under;
		}
	}
	kp_t_ok(T, differ > 0, "the other with the text drawn on it");
	kp_ui_tick(ui, OPEN + PERIOD);
	kp_t_eq(T, t->toggle, 0, "no blink at 500 ms (a timer fires past its period)");
	kp_ui_tick(ui, OPEN + PERIOD + 1);
	kp_t_ok(T, t->toggle == 1 && ui->controls[k].image == t->shown.pixels, "the text's bitmap after 500 ms");
	kp_ui_tick(ui, OPEN + 2 * PERIOD + 2);
	kp_t_ok(T, t->toggle == 0 && ui->controls[k].image == t->blank.pixels, "the plain one after 500 ms more");
	ui->inactive = 1;
	kp_ui_tick(ui, OPEN + 3 * PERIOD + 3);
	kp_t_ok(T, t->toggle == 0 && ui->controls[k].image == t->blank.pixels, "no blink while the application is inactive");
	ui->inactive = 0;
	kp_ui_title_close(ui);
	kp_t_ok(T, !kp_ui_title_is_open(ui) && ui->open < 0, "DestroyTitleDialog: no dialog");
	kp_t_ok(T, t->shown.pixels == NULL && t->blank.pixels == NULL && t->background.pixels == NULL, "its bitmaps freed");
	kp_t_eq(T, kp_ui_tick(ui, OPEN + 10 * PERIOD), 0, "and its timers gone");
}

/* The start's title (kp_glue_title): KP_UI_GLUE_SLEEP_MS on the screen from its first frame with no timer running (the
 * blink stands, as through RunGlueLoop 0x457510's Sleep), the input dropped (the pointer's position kept), the music
 * going on; then the main menu, the title's music still playing (the main menu starts it only when none plays). */
static void glue_title_stands_before_the_main_menu(KpT *T)
{
	enum { VK_SHIFT_KEY = 0x10, POINT_X = 320, POINT_Y = 300 };
	Glue *G;
	KpUi *ui;
	char name[128];
	uint32_t first;
	if (!kp_t_ready(T, "test_hud.glue_title_stands_before_the_main_menu", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	kp_glue_title(G->glue, G->now);
	kp_t_eq(T, G->glue->screen, KP_GLUE_TITLE, "the title");
	glue_frame(G);
	first = G->now;
	kp_t_eq(T, strcmp(top(G, name, sizeof name), "rez\\titledlg.bin"), 0, "its dialog on the screen");
	kp_glue_key(G->glue, 1, VK_SHIFT_KEY, 0);
	kp_glue_text(G->glue, "x", 'X');
	kp_glue_key(G->glue, 0, 'X', 0);
	kp_t_eq(T, ui->input.keys[0], 0, "a key dropped (Shift not held)");
	kp_glue_input(G->glue, KP_UI_MOUSE_MOVE, POINT_X, POINT_Y);
	kp_glue_input(G->glue, KP_UI_LEFT_DOWN, POINT_X, POINT_Y);
	kp_glue_input(G->glue, KP_UI_LEFT_UP, POINT_X, POINT_Y);
	kp_t_ok(T, ui->mouse_x == POINT_X - G->glue->place_x && ui->mouse_y == POINT_Y - G->glue->place_y,
		"the pointer's position kept for the main menu");
	while (G->now + 16 - first < KP_UI_GLUE_SLEEP_MS) glue_frame(G);
	kp_t_eq(T, G->glue->screen, KP_GLUE_TITLE, "it stands until the Sleep's end, from its first frame");
	kp_t_eq(T, ui->title.toggle, 0, "no blink: no timer runs");
	kp_t_ok(T, kp_ui_title_is_open(ui) && !G->has_last, "the input changed nothing");
	glue_frame(G);
	kp_t_eq(T, G->glue->screen, KP_GLUE_MENUS, "then the menus");
	kp_t_ok(T, !kp_ui_title_is_open(ui), "the title destroyed");
	wait_for(G, "rez\\glumain.bin", 200);
	kp_t_ok(T, ui->music.playing && ui->music.track == KP_UI_TITLE_MUSIC, "the title's music goes on in the main menu");
	kp_t_eq(T, ui->menus.state, KP_GLUE_MAIN, "the main menu (the dropped key opened nothing)");
	kp_t_ok(T, !ui->cursor_hidden, "its cursor shown");
}

/* A first frame long after kp_glue_title (a slow start: the window, the art) takes none of the title's time; a title
 * whose picture cannot be read does not open: the main menu at once, nothing of the title left. */
static void glue_title_counts_from_its_first_frame(KpT *T)
{
	enum { LATE_MS = 3000, NOT_A_PICTURE = 100 };
	Glue *G;
	KpUi *ui;
	KpUiFile *f;
	size_t size;
	if (!kp_t_ready(T, "test_hud.glue_title_counts_from_its_first_frame", GLUE_FILES)) return;
	G = glue_bare(T);
	kp_glue_title(G->glue, G->now);
	G->now += LATE_MS;
	glue_frame(G);
	kp_t_eq(T, G->glue->screen, KP_GLUE_TITLE, "the title after a slow first frame");
	G = glue_bare(T);
	ui = G->ui;
	f = (KpUiFile *)kp_ui_glue_file(ui, "glue\\title\\title.pcx");
	kp_t_ok(T, f != NULL, "title.pcx");
	size = f->size;
	f->size = NOT_A_PICTURE; /* this interface's own entry: its bytes stay the data's */
	kp_t_eq(T, kp_ui_title_open(ui), -1, "no title without its picture");
	kp_t_ok(T, strstr(ui->error, "title.pcx") != NULL, "it says why: %s", ui->error);
	kp_t_ok(T, !kp_ui_title_is_open(ui) && ui->open < 0 && ui->title.background.pixels == NULL, "nothing left of it");
	kp_t_ok(T, !ui->music.playing && !ui->cursor_hidden, "no music, the cursor shown");
	kp_glue_title(G->glue, G->now);
	kp_t_eq(T, G->glue->screen, KP_GLUE_MENUS, "the glue's main menu at once");
	f->size = size;
}

/* An interface freed with its title open (a flow freed during the start's title): kp_ui_title_free frees the title's
 * own memory and leaves the dialog, whose bitmap kp_ui_free frees once with the other controls (destroying it there
 * after the controls were freed freed that bitmap twice). */
static void title_open_at_the_interfaces_end_is_freed(KpT *T)
{
	KpUi *ui;
	int32_t d;
	const uint8_t *bitmap;
	if (!kp_t_ready(T, "test_hud.title_open_at_the_interfaces_end_is_freed", GLUE_FILES)) return;
	ui = interface(T);
	ui->now = 1000;
	kp_t_ok(T, (d = kp_ui_title_open(ui)) >= 0, "the title opens: %s", ui->error);
	kp_t_ok(T, ui->title.shown.pixels != NULL && ui->title.background.pixels != NULL, "its bitmaps and picture");
	bitmap = ui->controls[d].bitmap.pixels;
	kp_ui_title_free(ui);
	kp_t_ok(T, ui->title.shown.pixels == NULL && ui->title.blank.pixels == NULL && ui->title.background.pixels == NULL,
		"the title's own memory freed");
	kp_t_ok(T, !kp_ui_title_is_open(ui), "no title");
	kp_t_ok(T, ui->controls[d].used && ui->open == d && ui->controls[d].bitmap.pixels == bitmap,
		"the dialog left to kp_ui_free, its bitmap with it");
	/* the deferred free_interface frees the controls (and calls kp_ui_title_free again: nothing) */
}

/* Whether the script text[0..size) ends with the glue file name's bytes. */
static int ends_with_file(KpUi *ui, const char *text, size_t size, const char *name)
{
	const KpUiFile *f = kp_ui_glue_file(ui, name);
	return f != NULL && size >= f->size && memcmp(text + size - f->size, f->data, f->size) == 0;
}

/* The campaign's epilog (RunCampaignEpilog 0x414ef0) once a glue screen ended (as the score screen or a mission
 * history's row does before it): its music (track 9) and the expansion's or the original's text, then its credits (the
 * remake's makers, then crdt_exp or crdt_lst) after the text's end, an Escape too (the original does not ask the
 * aborted flag); an Escape in the credits ends them, the main menu follows. */
static void campaign_epilog_runs_its_text_then_its_credits(KpT *T)
{
	enum { EPILOG_MUSIC = 9, ID_INTRO = 8 };
	static const struct { int expansion; const char *text, *credits, *other; } RUNS[2] = {
		{ 1, "rez\\epilogX.txt", "rez\\crdt_exp.txt", "rez\\crdt_lst.txt" },
		{ 0, "rez\\epilog.txt", "rez\\crdt_lst.txt", "rez\\crdt_exp.txt" },
	};
	Glue *G;
	KpUi *ui;
	int r, k;
	if (!kp_t_ready(T, "test_hud.campaign_epilog_runs_its_text_then_its_credits", GLUE_FILES)) return;
	for (r = 0; r < 2; r++) {
		const KpUiFile *text, *credits, *other;
		const char *me;
		G = glue(T);
		ui = G->ui;
		ui->sound.device = 1;
		ui->sound.music = 50;
		wait_for(G, "rez\\glumain.bin", 2000);
		G->glue->cinematics = 1; /* View Intro ends the main menu's screen: the host's movies */
		glue_click(G, ID_INTRO, -1, -1);
		for (k = 0; k < 600 && G->glue->screen != KP_GLUE_NONE; k++) glue_frame(G);
		kp_t_ok(T, G->glue->screen == KP_GLUE_NONE && ui->open < 0, "the main menu's screen ended");
		text = kp_ui_glue_file(ui, RUNS[r].text);
		credits = kp_ui_glue_file(ui, RUNS[r].credits);
		other = kp_ui_glue_file(ui, RUNS[r].other);
		kp_t_ok(T, text != NULL && credits != NULL && other != NULL, "%s and the credits in the glue's files",
			RUNS[r].text);
		kp_glue_epilog(G->glue, RUNS[r].expansion);
		kp_t_eq(T, G->glue->screen, KP_GLUE_EPILOG, "the epilog");
		kp_t_ok(T, ui->credits.text == (const char *)text->data && ui->credits.size == text->size, "%s", RUNS[r].text);
		kp_t_eq(T, ui->music.track, EPILOG_MUSIC, "the epilog's music");
		glue_frame(G);
		kp_hud_key(ui, 1, 0x1b, 0);
		kp_hud_key(ui, 0, 0x1b, 0);
		for (k = 0; k < 60; k++) glue_frame(G);
		kp_t_eq(T, G->glue->screen, KP_GLUE_EPILOG, "an Escape in the text: its credits");
		kp_t_ok(T, ui->credits.text != NULL && ui->credits.text == ui->credits.owned, "the credits' script");
		kp_t_ok(T, ends_with_file(ui, ui->credits.text, ui->credits.size, RUNS[r].credits), "%s last",
			RUNS[r].credits);
		me = find_in(ui->credits.text, ui->credits.size, "n0madic");
		kp_t_ok(T, me != NULL && me < ui->credits.text + ui->credits.size - credits->size, "the remake's makers first");
		kp_t_ok(T, ui->credits.size - credits->size < other->size, "and not %s", RUNS[r].other);
		kp_t_ok(T, strstr(ui->credits.texts[5], "Koprulu Sector") != NULL, "from its first page");
		kp_t_eq(T, ui->music.track, EPILOG_MUSIC, "the music goes on");
		kp_hud_key(ui, 1, 0x1b, 0);
		kp_hud_key(ui, 0, 0x1b, 0);
		for (k = 0; k < 600 && G->glue->screen != KP_GLUE_MENUS; k++) glue_frame(G);
		kp_t_eq(T, G->glue->screen, KP_GLUE_MENUS, "an Escape in the credits ends them");
		kp_t_eq(T, ui->menus.state, KP_GLUE_MAIN, "the main menu");
		kp_t_ok(T, ui->credits.owned == NULL, "the script is released");
		wait_for(G, "rez\\glumain.bin", 2000);
	}
}

/* The canvas after a repaint of the whole screen against the canvas as the frames left it: a dialog that closed
 * leaves nothing of itself (EndDialog 0x4c2b50 marks the dialog dirty, MarkControlDirty 0x4c2840). */
static void glue_ghosts(Glue *G, const char *when, int settle)
{
	enum { W = 800, H = 600 };
	uint8_t *before;
	int32_t x, y, differ = 0, first_x = -1, first_y = -1;
	int k;
	if (G->ghost_before == NULL) { /* one copy per test: the checks run every frame of a popup's animation */
		G->ghost_before = (uint8_t *)malloc(2 * (size_t)W * (size_t)H);
		kp_t_ok(G->T, G->ghost_before != NULL, "out of memory");
		kp_t_defer(G->T, free, G->ghost_before);
	}
	before = G->ghost_before;
	for (k = 0; k < settle; k++) glue_frame(G);
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) kp_canvas_pixel(&G->glue->canvas, x, y, &before[2 * (y * W + x)], &before[2 * (y * W + x) + 1]);
	}
	kp_ui_add_dirty_rect(G->ui, 0, 0, KP_UI_SCREEN_W - 1, KP_UI_SCREEN_H - 1);
	glue_frame_now(G); /* the same time: no timer fires, the animations keep their frames */
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			uint8_t index, alpha;
			kp_canvas_pixel(&G->glue->canvas, x, y, &index, &alpha);
			if (index == before[2 * (y * W + x)] && alpha == before[2 * (y * W + x) + 1]) continue;
			if (differ++ == 0) {
				first_x = x;
				first_y = y;
			}
		}
	}
	kp_t_ok(G->T, differ == 0, "%s: %d pixels differ from a full repaint, the first at (%d, %d)", when, differ, first_x, first_y);
}

static void glue_leaves_no_ghost(Glue *G, const char *when)
{
	/* the mouse over no control */
	kp_glue_input(G->glue, MOUSE_MOVE, G->glue->place_x + 2, G->glue->place_y + 2);
	glue_ghosts(G, when, 40);
}

/* Every frame of a popup's animations (each overlay's 30 ms timer repaints its own rectangle) shows the screen as a
 * full repaint draws it.
 * A label under a popup would not: DrawFlcButtonText 0x4c8650 plots the label over its whole rectangle, not only the
 * repainted one, and a nested popup is blended into its screen's bitmap again only inside the repainted rectangles
 * (BlitDialogToScreen 0x4c5630), so a frame where only the popup's overlays moved left the label's glyphs over the
 * popup until the screen's own timer repainted the label's button whole: the main menu's Multiplayer label ("yer",
 * 140 pixels under the game mode popup's left edge), the original's drawing alike. The remake shows no label on
 * Multiplayer and Campaign Editor (outside V1), and every other label under a popup lies outside the rectangles its
 * overlays repaint. */
static void glue_popup_frames_leave_no_ghost(Glue *G, const char *popup, int frames)
{
	int k;
	kp_glue_input(G->glue, MOUSE_MOVE, G->glue->place_x + 2, G->glue->place_y + 2);
	for (k = 0; k < frames; k++) {
		char when[96];
		glue_frame(G);
		snprintf(when, sizeof when, "%s, frame %d", popup, k);
		glue_ghosts(G, when, 0);
	}
}

/* A screen that closes over another (the game mode's over the main menu, the new ID's popup over the login) and a
 * popup that opens and closes leave the screen below as a full repaint draws it. */
static void glue_closing_a_screen_leaves_no_ghost(KpT *T)
{
	Glue *G;
	KpUi *ui;
	char name[128];
	int k;
	if (!kp_t_ready(T, "test_hud.glue_closing_a_screen_leaves_no_ghost", GLUE_FILES)) return;
	G = glue(T);
	ui = G->ui;
	wait_for(G, "rez\\glumain.bin", 2000);
	glue_leaves_no_ghost(G, "main menu");
	glue_click(G, 3, -1, -1); /* Single Player */
	wait_for(G, "rez\\glugamemode.bin", 2000);
	glue_popup_frames_leave_no_ghost(G, "the game mode's popup", 120);
	kp_hud_key(ui, 1, 0x1b, 0); /* Escape: Cancel */
	kp_hud_key(ui, 0, 0x1b, 0);
	wait_for(G, "rez\\glumain.bin", 2000);
	for (k = 0; k < 40; k++) glue_frame(G);
	glue_leaves_no_ghost(G, "main menu after the game mode's Cancel");
	glue_click(G, 3, -1, -1);
	wait_for(G, "rez\\glugamemode.bin", 2000);
	glue_key(G, 'e');
	for (k = 0; k < 2000 && strcmp(top(G, name, sizeof name), "rez\\glupedit.bin") != 0; k++) glue_frame(G);
	glue_popup_frames_leave_no_ghost(G, "the new ID's popup", 120); /* while it slides in */
	glue_leaves_no_ghost(G, "the new ID's popup");
	kp_hud_key(ui, 1, 0x1b, 0); /* Escape: Cancel */
	kp_hud_key(ui, 0, 0x1b, 0);
	for (k = 0; k < 40; k++) glue_frame(G);
	glue_leaves_no_ghost(G, "after the popup's Cancel");
}

/* An overlay's movie frame (DrawFlcOverlay 0x4c8520) writes its dialog's bitmap outside the image log: its pixels are no
 * longer the background picture's, also where a frame wrote the value the picture had there (the HD interface, ADR
 * 0013 R4d: Remastered's glue movies are not imported, they stay SD). The main menu's buttons play their movies over
 * glue\\PalMm\\Backgnd.pcx; the development checks' audit (KpUiCanvas.hd_audit) counts what any image lost. */
static void glue_overlays_take_their_pixels_from_the_images(KpT *T)
{
	Glue *G;
	KpUiCanvas *c;
	int32_t most = 0;
	int k;
	if (!kp_t_ready(T, "test_hud.glue_overlays_take_their_pixels_from_the_images", GLUE_FILES)) return;
	G = glue(T);
	wait_for(G, "rez\\glumain.bin", 2000);
	c = &G->glue->canvas.canvas; /* the glue's canvas made at its first frame */
	kp_ui_set_hd(G->ui, 1);
	kp_t_ok(T, kp_ui_canvas_hd(c, 1) == 0, "the item planes");
	c->hd_audit = 1;
	kp_ui_add_dirty_rect(G->ui, 0, 0, KP_UI_SCREEN_W - 1, KP_UI_SCREEN_H - 1);
	for (k = 0; k < 120; k++) {
		glue_frame(G);
		if (c->hd_unlogged > most) most = c->hd_unlogged;
	}
	kp_t_ok(T, G->ui->image_log.picture_count > 0, "the background's picture is logged");
	kp_t_eq(T, most, 0, "pixels the movies wrote over an image: %s", c->hd_unlogged_paths);
}

/* Every theme sets its own arrow.grp as the cursor (InitGlueDialog 0x457f00, LoadGlueCursors 0x4584e0): its indices
 * are the theme's palette's, so the arrow is green on each screen's palette. The game's arrow (cursor\\arrow.grp) read
 * through a theme's palette is not: its indices are the tileset's. */
static void green_arrow(KpT *T, Glue *G, const char *screen)
{
	uint8_t pixels[(KP_CURSOR_SIZE * KP_CURSOR_SIZE)];
	int32_t w, h, dx, dy, k, opaque = 0;
	kp_t_ok(T, kp_ui_cursor_frame(G->ui, pixels, sizeof pixels, &w, &h, &dx, &dy) == 0, "%s: a cursor frame", screen);
	for (k = 0; k < w * h; k++) {
		const uint8_t *c = &G->ui->glue.palette[4 * pixels[k]];
		if (pixels[k] == 0) continue;
		opaque++;
		if (c[1] < c[0] || c[1] < c[2]) kp_t_fail(T, "%s: index %d is (%d, %d, %d), not green", screen, pixels[k], c[0], c[1], c[2]);
	}
	kp_t_ok(T, opaque > 100, "%s: the arrow's pixels", screen);
}

static void glue_cursor_keeps_its_colours_on_every_theme(KpT *T)
{
	Glue *G;
	KpUi *ui;
	int64_t main_key;
	uint8_t pixels[(KP_CURSOR_SIZE * KP_CURSOR_SIZE)];
	int32_t w, h, dx, dy;
	if (!kp_t_ready(T, "test_hud.glue_cursor_keeps_its_colours_on_every_theme", GLUE_FILES)) return;
	G = glue(T);
	ui = G->ui;
	wait_for(G, "rez\\glumain.bin", 2000);
	green_arrow(T, G, "main menu");
	main_key = kp_ui_cursor_key(ui);
	glue_click(G, 3, -1, -1); /* Single Player */
	wait_for(G, "rez\\glugamemode.bin", 2000);
	glue_key(G, 'e');
	wait_for(G, "rez\\glupedit.bin", 2000);
	kp_hud_text(ui, "Kop");
	glue_click(G, 1, -1, -1);
	wait_for(G, "rez\\glulogin.bin", 2000);
	green_arrow(T, G, "login");
	kp_t_ok(T, kp_ui_cursor_key(ui) >> 32 != main_key >> 32, "another theme's arrow is another cursor frame");
	glue_key(G, 'o');
	wait_for(G, "rez\\gluexpcmpgn.bin", 2000);
	green_arrow(T, G, "campaign menu");
	/* a new cursor id leaves the theme's arrow for the game's (SetCursorId 0x43e9a0); the same id keeps it */
	kp_ui_cursor_set(ui, 0);
	kp_t_ok(T, ui->cursor_theme != 0, "the same id keeps the theme's arrow");
	kp_ui_cursor_set(ui, 9);
	kp_t_eq(T, ui->cursor_theme, 0, "a new id drops it");
	kp_t_ok(T, kp_ui_cursor_frame(ui, pixels, sizeof pixels, &w, &h, &dx, &dy) == 0, "the drag cursor's frame");
}

/* The host's side of DeleteSaveFile 0x498b30 for the load screen's test: the calls, the last name, the answer. */
static int deletes, delete_result;
static char deleted[32];

static int glue_delete_save(void *host, const char *name)
{
	(void)host;
	deletes++;
	snprintf(deleted, sizeof deleted, "%s", name);
	return delete_result;
}

/* The host's check_save for the load screen's test: the calls, the save asked last; gluAll 67 (another version). */
static int checks, checked;

static uint16_t glue_check_save(void *host, int index)
{
	(void)host;
	checks++;
	checked = index;
	return 67;
}

/* The glue's load screen (RunLoadGameScreen 0x459970) lists the player's saved games; Delete asks (gluAll 0x16) and
 * deletes the chosen one (DeleteSelectedSave 0x4599e0: the host's file, the list again: a file that stays is listed
 * again, with no error box), Ok ends the screen with the save to load. A save the host refuses at Ok (Koprulu's:
 * saves do not migrate, ADR 0021) shows why in an OK popup (gluAll 66 or 67) and keeps the screen. */
static void glue_load_screen_deletes_and_loads(KpT *T)
{
	enum { LIST = 6, OK = 4, DELETE = 7, LOAD_SCREEN = 13 };
	Glue *G;
	KpUi *ui;
	char name[128];
	int k, pass;
	if (!kp_t_ready(T, "test_hud.glue_load_screen_deletes_and_loads", GLUE_FILES)) return;
	G = glue(T);
	ui = G->ui;
	kp_profile_add_save(G->profile, "beta");
	kp_profile_add_save(G->profile, "alpha");
	kp_glue_saves(ui, G->profile);
	ui->delete_save = glue_delete_save;
	deletes = 0;
	wait_for(G, "rez\\glumain.bin", 2000);
	kp_glue_menus(G->glue, LOAD_SCREEN);
	wait_for(G, "rez\\gluload.bin", 2000);
	for (pass = 0; pass < 2; pass++) { /* a file that stays, then one deleted */
		delete_result = pass;
		glue_click(G, LIST, 8, 4); /* the first saved game */
		glue_click(G, DELETE, -1, -1);
		wait_for(G, "rez\\glupokcancel.bin", 2000);
		glue_click(G, 1, -1, -1); /* the popup's Ok */
		for (k = 0; k < 30; k++) glue_frame(G);
		kp_t_eq(T, deletes, pass + 1, "the host deletes the file");
		kp_t_eq_str(T, deleted, "alpha", NULL);
		kp_t_eq(T, ui->menus.save_count, 2 - pass, pass == 0 ? "a file that stays: listed again" : "deleted");
		kp_t_eq_str(T, top(G, name, sizeof name), "rez\\gluload.bin", "back on the load screen");
	}
	ui->delete_save = NULL;
	ui->check_save = glue_check_save;
	checks = 0;
	glue_click(G, LIST, 8, 4); /* now "beta" */
	glue_click(G, OK, -1, -1);
	wait_for(G, "rez\\glupok.bin", 2000);
	kp_t_eq(T, checks, 1, "the host reads the save at Ok");
	kp_t_eq(T, checked, 0, "the chosen row");
	kp_t_eq_str(T, ui->menus.popup_text, (const char *)kp_ui_tbl(ui, KP_UI_GLUALL, 67), "why: gluAll 67");
	glue_click(G, 1, -1, -1); /* the popup's Ok */
	for (k = 0; k < 30; k++) glue_frame(G);
	kp_t_eq_str(T, top(G, name, sizeof name), "rez\\gluload.bin", "the screen stays");
	kp_t_ok(T, !(G->has_last && G->last.kind == KP_GLUE_LOAD), "no save to load");
	ui->check_save = NULL;
	glue_click(G, LIST, 8, 4);
	glue_click(G, OK, -1, -1);
	for (k = 0; k < 600 && !(G->has_last && G->last.kind == KP_GLUE_LOAD); k++) glue_frame(G);
	kp_t_ok(T, G->has_last && G->last.kind == KP_GLUE_LOAD, "the screen ends with a save to load");
	kp_t_eq(T, G->last.save, 0, "the first of the list to load");
}

/* The vector text (ADR 0011, 2026-10-26): the fonts' bytes and modes, and glyphs laid on the original's pens and
 * baseline at the FNT font's cap height (its body rows): a word keeps even letter spacing inside its cells, with the
 * glyphs' drop shadows and the clip of a covered glyph. */
static void free_caption(void *c)
{
	kp_caption_free((KpCaption *)c);
	free(c);
}

/* A cinematic's subtitle as an image (kp_caption_render) in ui.kpd's text font (Exo 2, which has Cyrillic): its lines
 * centred, one wrapped where it passes the width, white text in a dark outline, nothing between; a font without the
 * text's characters (font16x's Michroma has no Cyrillic) gives none. */
static void caption_lays_out_a_subtitle(KpT *T)
{
	static const char TWO[] = "\xd0\x9f\xd0\xb5\xd1\x80\xd0\xb2\xd0\xb0\xd1\x8f\n\xd0\x92\xd1\x82\xd0\xbe\xd1\x80\xd0\xb0\xd1\x8f \xd1\x81\xd1\x82\xd1\x80\xd0\xbe\xd0\xba\xd0\xb0"; /* "Первая\nВторая строка" */
	static const char LONG[] = "Jim, I can't see a damned thing in here";
	KpOracleUi *u;
	const uint8_t *const *files;
	const size_t *sizes;
	KpCaption *cp;
	int32_t k, white = 0, dark = 0, clear = 0;
	if (!kp_t_ready(T, "test_hud.caption_lays_out_a_subtitle", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	kp_t_eq(T, kp_ui_vector_fonts(u->ui, &files, &sizes), 2, "ui.kpd's VFNT");
	cp = (KpCaption *)calloc(1, sizeof *cp);
	if (!cp) kp_t_fail(T, "out of memory");
	kp_t_defer(T, free_caption, cp);
	kp_t_eq(T, kp_caption_render(cp, files[0], sizes[0], TWO, sizeof TWO - 1, 32.0f, 1000), 0, "a subtitle");
	kp_t_eq(T, cp->lines, 2, "its two lines");
	kp_t_ok(T, cp->h > 2 * 32 && cp->h < 2 * 32 + 20 && cp->w > 32 && cp->w < 1000, "%dx%d", cp->w, cp->h);
	for (k = 0; k < cp->w * cp->h; k++) {
		const uint8_t *p = cp->rgba + 4 * k;
		if (p[0] > p[3]) kp_t_fail(T, "not premultiplied at %d", k);
		if (p[3] == 255 && p[0] == 255) white++;
		else if (p[3] > 128 && p[0] < 32) dark++;
		else if (p[3] == 0) clear++;
	}
	kp_t_ok(T, white > 100 && dark > 100 && clear > cp->w * cp->h / 4, "white %d, outline %d, clear %d", white, dark, clear);
	kp_t_eq(T, kp_caption_render(cp, files[0], sizes[0], LONG, sizeof LONG - 1, 32.0f, 300), 0, NULL);
	/* every line within the width on its own: the image narrower than it (not cut to it) */
	kp_t_ok(T, cp->lines >= 2 && cp->w < 300, "wrapped at a space: %d lines, %d wide", cp->lines, cp->w);
	kp_t_eq(T, kp_caption_render(cp, files[0], sizes[0], "\xff\xfe", 2, 32.0f, 300), -1, "no character");
	kp_t_ok(T, cp->rgba == NULL && cp->w == 0, "and no image");
	kp_t_eq(T, kp_caption_render(cp, files[1], sizes[1], TWO, sizeof TWO - 1, 32.0f, 1000), -1,
		"a font without the Cyrillic");
}

static void vector_text_lays_glyphs_on_the_original_pens(KpT *T)
{
	KpOracleUi *u;
	KpVText *v;
	KpUiCanvas c;
	KpUiCanvasGlyph g[4];
	float hhh[3 * KP_VTEXT_QUAD_FLOATS];
	const uint8_t *const *files;
	const size_t *sizes;
	const float *q;
	int top, cap, k, count;
	if (!kp_t_ready(T, "test_hud.vector_text_lays_glyphs_on_the_original_pens", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	v = (KpVText *)calloc(1, sizeof *v);
	kp_t_ok(T, v != NULL, "out of memory");
	kp_t_defer(T, free, v);
	count = kp_ui_vector_fonts(u->ui, &files, &sizes);
	kp_t_eq(T, count, 2, "ui.kpd's VFNT: the text's font and font16x's wide one");
	kp_t_ok(T, kp_vtext_init(v, files, sizes, count) == 0 && v->ttf_count == 2, "TrueType fonts");
	kp_t_ok(T, v->codes['A'] && v->codes[0xe9] && !v->codes[0x7f] && !v->codes[0x81] && !v->codes[' '],
		"the fonts' Windows-1252 bytes");
	kp_t_ok(T, kp_vtext_active(KP_VIDEO_AUTO, 2.0) && !kp_vtext_active(KP_VIDEO_AUTO, 1.5)
		&& kp_vtext_active(KP_VTEXT_VECTOR, 1.0) && !kp_vtext_active(KP_VTEXT_ORIGINAL, 4.0), "the modes");
	kp_t_ok(T, kp_vtext_atlas(v, u->ui->font_files, u->ui->font_file_sizes, 3.0) == 0 && v->atlas_changed, "the atlas");
	kp_ui_font_cap(u->ui->font_files[1], u->ui->font_file_sizes[1], &top, &cap);
	kp_t_ok(T, top == 3 && cap == 7, "font10's H body: top %d height %d", top, cap);
	kp_ui_font_cap(u->ui->font_files[4], u->ui->font_file_sizes[4], &top, &cap);
	kp_t_ok(T, top == 4 && cap == 10, "font16x's H body: top %d height %d", top, cap);
	memset(&c, 0, sizeof c);
	memset(g, 0, sizeof g);
	for (k = 0; k < 3; k++) { /* "HHH": three cells that follow each other */
		g[k].x = 10 + 7 * k;
		g[k].y = 20;
		g[k].font = u->ui->font_files[1];
		g[k].code = 'H';
		g[k].advance = 7;
		g[k].fill = 100;
		g[k].whole = 1;
		g[k].box[0] = 6; /* the FNT header: width, height, x, y */
		g[k].box[1] = 8;
		g[k].box[3] = 3;
	}
	c.glyphs = g;
	c.glyph_count = 1;
	g[0].code = 0x2019;
	kp_t_eq(T, kp_vtext_quads(v, &c), 1, "U+2019: the glyph of its byte slot 0x92");
	g[0].code = 0x041b;
	kp_t_eq(T, kp_vtext_quads(v, &c), 0, "a code point outside the atlas: no quad");
	g[0].code = 'H';
	kp_t_eq(T, kp_vtext_quads(v, &c), 1, NULL);
	q = v->quads;
	kp_t_ok(T, q[0] >= 10.0f && q[2] <= 17.0f + 1e-4f, "inside its cell: %g..%g", (double)q[0], (double)q[2]);
	kp_t_ok(T, q[3] > 30.0f - 0.7f && q[3] < 30.0f + 0.7f, "on the baseline (20 + 3 + 7): bottom %g", (double)q[3]);
	kp_t_ok(T, q[3] - q[1] > 6.3f && q[3] - q[1] < 7.7f, "the cap height: %g", (double)(q[3] - q[1]));
	kp_t_ok(T, q[12] == 100.0f && q[8] < -1000.0f && q[10] > 1000.0f, "its colour and an open clip");
	c.glyph_count = 3;
	kp_t_eq(T, kp_vtext_quads(v, &c), 3, NULL);
	q = v->quads;
	kp_t_ok(T, fabsf((q[16] - q[0]) - (q[32] - q[16])) < 1e-3f, "even letter spacing: %g, %g", (double)(q[16] - q[0]),
		(double)(q[32] - q[16]));
	kp_t_ok(T, q[0] >= 10.0f - 1e-3f && q[34] <= 31.0f + 1e-3f
		&& fabsf((q[0] - 10.0f) - (31.0f - q[34])) < 1.5f, "the word centred in its cells: %g..%g", (double)q[0],
		(double)q[34]);
	/* the quads stay while the glyphs do */
	memcpy(hhh, v->quads, sizeof hhh);
	v->quads_changed = 0;
	kp_t_eq(T, kp_vtext_quads(v, &c), 3, NULL);
	kp_t_ok(T, !v->quads_changed, "the same glyphs: the quads kept");
	/* the edit box's caret: a glyph of no advance at the second H's pen leaves the word as it was, over its H */
	g[3] = g[1];
	g[3].code = '_';
	g[3].advance = 0;
	c.glyph_count = 4;
	kp_t_eq(T, kp_vtext_quads(v, &c), 4, NULL);
	q = v->quads;
	kp_t_ok(T, v->quads_changed && q[0] == hhh[0] && q[16] == hhh[16] && q[48] == hhh[32], "the H's where they were");
	kp_t_ok(T, fabsf((q[32] - v->glyphs[1]['_'].left / 3.0f) - (q[16] - v->glyphs[1]['H'].left / 3.0f)) < 1e-3f,
		"the caret at the second H's pen");
	g[3] = g[2]; /* past the text's end */
	g[3].x = g[2].x + 7;
	g[3].code = '_';
	g[3].advance = 0;
	kp_t_eq(T, kp_vtext_quads(v, &c), 4, NULL);
	q = v->quads;
	kp_t_ok(T, q[0] == hhh[0] && q[16] == hhh[16] && q[32] == hhh[32], "a caret after the word leaves it");
	c.glyph_count = 1;
	g[0].has_shadow = 1;
	g[0].shadow = 5;
	g[0].whole = 0;
	g[0].clip[0] = 12; /* covered left of x 12 */
	g[0].clip[1] = 23;
	g[0].clip[2] = 16;
	g[0].clip[3] = 31;
	kp_t_eq(T, kp_vtext_quads(v, &c), 2, "the shadow under the glyph");
	q = v->quads;
	kp_t_ok(T, q[12] == 5.0f && q[28] == 100.0f, "the shadow first");
	kp_t_ok(T, (q[16] - q[0]) * 3.0f < -1.99f && (q[16] - q[0]) * 3.0f > -2.01f && (q[17] - q[1]) * 3.0f < -1.99f
		&& (q[17] - q[1]) * 3.0f > -2.01f, "half a logical pixel right and down in whole window pixels at scale 3: 2");
	kp_t_ok(T, q[24] == 12.0f && q[25] < -1000.0f && q[26] > 1000.0f && q[27] > 1000.0f,
		"cut only where its uncovered pixels end short of its bitmap");
	kp_vtext_free(v);
}

/* A popup's glyphs share the draw of the screen under it (a blit carries them into its target), so the lines' quads
 * follow the canvas's order of the glyphs, not the layout's (draw, font, row): the wide font's label, listed first, is
 * drawn under the other font's text listed after it. */
static void vector_text_draws_lines_in_the_canvas_order(KpT *T)
{
	KpOracleUi *u;
	KpVText *v;
	KpUiCanvas c;
	KpUiCanvasGlyph g[2];
	const uint8_t *const *files;
	const size_t *sizes;
	const float *q;
	int k, count;
	if (!kp_t_ready(T, "test_hud.vector_text_draws_lines_in_the_canvas_order", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	v = (KpVText *)calloc(1, sizeof *v);
	kp_t_ok(T, v != NULL, "out of memory");
	kp_t_defer(T, free, v);
	count = kp_ui_vector_fonts(u->ui, &files, &sizes);
	kp_t_ok(T, kp_vtext_init(v, files, sizes, count) == 0, "TrueType fonts");
	kp_t_ok(T, kp_vtext_atlas(v, u->ui->font_files, u->ui->font_file_sizes, 3.0) == 0, "the atlas");
	memset(&c, 0, sizeof c);
	memset(g, 0, sizeof g);
	for (k = 0; k < 2; k++) { /* one draw; two rows apart, the later row of the lower font slot */
		g[k].x = 10;
		g[k].y = 20 + 4 * k;
		g[k].font = u->ui->font_files[k ? 1 : 4];
		g[k].code = 'H';
		g[k].advance = 7;
		g[k].fill = k ? 100 : 50;
		g[k].whole = 1;
		g[k].box[0] = 6;
		g[k].box[1] = 8;
		g[k].box[3] = 3;
	}
	c.glyphs = g;
	c.glyph_count = 2;
	kp_t_eq(T, kp_vtext_quads(v, &c), 2, NULL);
	q = v->quads;
	kp_t_ok(T, q[12] == 50.0f && q[28] == 100.0f, "the first listed glyph's quad first, though its font sorts last: %g, %g",
		(double)q[12], (double)q[28]);
	kp_vtext_free(v);
}

/* No press reaches the chat room's map preview, so its image's procedure (MinimapDialogInit 0x46db30's table 0x508c50,
 * MinimapImageProc 0x46d6a0) is not bound: the image shows only while the pointer is over Map Preview, which it does
 * not overlap, and the full-screen chat room, linked above the preview it opened in its post-load, takes a press over
 * the image even while it shows. */
static void glue_chat_room_preview_takes_no_press(KpT *T)
{
	enum { CHAT = 3, FRAMES = 1000, SIDE = 64, SECONDS = 2, PREVIEW_BUTTON = 6 };
	static const uint8_t MMNI[2] = { 5, 5 };
	static uint16_t megatiles[SIDE * SIDE];
	static uint8_t rgb[768], cycled[256];
	KpUiPreview world;
	KpUiControl *chat;
	const KpUiControl *button, *dialog, *image;
	KpUiEvent e;
	Glue *G;
	KpUi *ui;
	FakeNet *n;
	int32_t img, x, y, d;
	int k, above = 0;
	if (!kp_t_ready(T, "test_hud.glue_chat_room_preview_takes_no_press", GLUE_FILES)) return;
	G = glue_bare(T);
	ui = G->ui;
	n = fake_net(T, ui);
	memset(&world, 0, sizeof world);
	world.map_w = world.map_h = SIDE;
	world.megatiles = megatiles;
	world.mmni = MMNI;
	world.mmni_size = sizeof MMNI;
	world.rgb = rgb;
	world.cycled = cycled;
	n->world = &world;
	n->map_ready = 1;
	kp_glue_menus(G->glue, CHAT);
	wait_for(G, "rez\\gluchat.bin", FRAMES);
	for (k = 0; k < SECONDS * 1000 / 16; k++) glue_frame(G);
	kp_t_ok(T, ui->minimap.preview && ui->menus.chat.preview >= 0, "the preview's world");
	img = kp_ui_find_control(ui, ui->menus.chat.preview, 1);
	kp_t_ok(T, img >= 0, "the preview's image");
	chat = &ui->controls[ui->menus.chat.dialog];
	button = &ui->controls[child_of(ui, ui->menus.chat.dialog, PREVIEW_BUTTON)];
	dialog = &ui->controls[ui->menus.chat.preview];
	image = &ui->controls[img];
	for (d = ui->open; d >= 0 && d != ui->menus.chat.preview; d = ui->controls[d].next) above |= d == ui->menus.chat.dialog;
	kp_t_ok(T, above && d == ui->menus.chat.preview, "the chat room above its preview");
	kp_t_ok(T, chat->left == 0 && chat->top == 0 && chat->right >= 639 && chat->bottom >= 479, "the chat room fills the screen");
	kp_glue_input(G->glue, MOUSE_MOVE, G->glue->place_x + chat->left + half(button->left + button->right),
		G->glue->place_y + chat->top + half(button->top + button->bottom));
	glue_frame(G);
	kp_t_ok(T, image->flags & KP_UI_VISIBLE, "shown over Map Preview");
	x = dialog->left + half(image->left + image->right);
	y = dialog->top + half(image->top + image->bottom);
	kp_t_ok(T, x < chat->left + button->left || x > chat->left + button->right || y < chat->top + button->top
		|| y > chat->top + button->bottom, "the image off Map Preview");
	kp_glue_input(G->glue, MOUSE_MOVE, G->glue->place_x + x, G->glue->place_y + y);
	glue_frame(G);
	kp_t_ok(T, !(image->flags & KP_UI_VISIBLE), "hidden again with the pointer on it");
	kp_ui_set_visible(ui, img, 1); /* shown anyway: the chat room still takes the press */
	memset(&e, 0, sizeof e);
	e.type = LEFT_DOWN;
	e.x = (int16_t)x;
	e.y = (int16_t)y;
	kp_t_ok(T, chat->interact(ui, chat, &e) != 0, "the chat room takes a press over the image");
	e.type = LEFT_UP;
	(void)chat->interact(ui, chat, &e);
}

/* A game view narrower than the original's 640 columns (the narrow layout) narrows the text lines' columns: the ring's
 * lines wrapped at the wide view's 620 are wrapped again when the view narrows, each drawn inside the view (none past
 * its width less 10), the text whole in the ring's order; a line added there wraps at the narrow columns; a wide view
 * again keeps the lines as they are and the original's columns. */
enum { RING_ROWS = 11 }; /* the message ring's rows (kp_ui_lines.c RING) */

static size_t ring_text(const KpUi *ui, char *out, size_t size, int *rows)
{
	const KpUiLines *l = &ui->lines;
	size_t at = 0;
	int k;
	*rows = 0;
	out[0] = 0;
	for (k = 0; k < RING_ROWS; k++) {
		const char *t = (const char *)l->text[(l->next + k) % RING_ROWS];
		if (t[0] == 0) continue;
		(*rows)++;
		at += (size_t)snprintf(out + at, at < size ? size - at : 0, "%s", t);
	}
	return at;
}

static int32_t lines_right(const KpUiSurface *lines)
{
	int32_t x, y, right = -1;
	for (y = 0; y < lines->h; y++)
		for (x = 0; x < lines->w; x++)
			if (lines->pixels[y * lines->w + x] != 0 && x > right) right = x;
	return right;
}

static void text_lines_follow_a_narrow_view(KpT *T)
{
	static const char TEXT[] = "The quick brown fox jumps over the lazy dog while the zealots warp in near the nexus, "
		"and the marines of the third company hold the ramp against the brood until the dropships arrive at dawn.";
	enum { NARROW_W = 502, NARROW_H = 893, WIDE_W = 1280, WIDE_H = 720 };
	char text[2048];
	const KpUiSurface *lines;
	Hud *H;
	KpUi *ui;
	uint32_t now = 1016;
	int wide_rows, rows;
	if (!ready(T, "test_hud.text_lines_follow_a_narrow_view", TERRAN01)) return;
	H = with_hud(T, terran01(T), WIDE_W, WIDE_H);
	ui = H->ui;
	frame(H, WIDE_W, WIDE_H, now, 1, NO_CURSOR, CAMERA(0, 0));
	kp_t_ok(T, ui->view_w >= 640, "a wide view (%d)", ui->view_w);
	kp_ui_lines_add(ui, (const uint8_t *)TEXT, 2, now + 100000, 0);
	ring_text(ui, text, sizeof text, &wide_rows);
	kp_t_eq_str(T, text, TEXT, "the wide view's lines");
	lines = kp_ui_lines_layer(ui);
	kp_t_ok(T, lines_right(lines) > NARROW_W, "wider than the narrow view (to %d)", lines_right(lines));
	now += 16;
	frame(H, NARROW_W, NARROW_H, now, 0, NO_CURSOR, KEEP);
	kp_t_ok(T, ui->view_w < 640, "a narrow view (%d)", ui->view_w);
	lines = kp_ui_lines_layer(ui);
	ring_text(ui, text, sizeof text, &rows);
	kp_t_eq_str(T, text, TEXT, "the text whole, wrapped again");
	kp_t_ok(T, rows > wide_rows, "on more rows (%d, %d)", rows, wide_rows);
	kp_t_ok(T, lines_right(lines) <= ui->view_w - 10, "inside the view (to %d of %d)", lines_right(lines), ui->view_w);
	kp_ui_lines_add(ui, (const uint8_t *)TEXT, 2, now + 100000, 0);
	lines = kp_ui_lines_layer(ui);
	kp_t_ok(T, lines_right(lines) <= ui->view_w - 10, "a narrow view's line inside it too");
	ring_text(ui, text, sizeof text, &rows);
	now += 16;
	frame(H, WIDE_W, WIDE_H, now, 0, NO_CURSOR, KEEP);
	kp_t_ok(T, ui->view_w >= 640, "wide again");
	(void)kp_ui_lines_layer(ui);
	ring_text(ui, text, sizeof text, &wide_rows);
	kp_t_eq(T, wide_rows, rows, "the lines kept as they are");
	kp_t_ok(T, strstr(text, TEXT) != NULL && strlen(text) == 2 * strlen(TEXT), "both texts whole");
}

static const KpTest TESTS[] = {
	{ "a_load_ends_the_placement", a_load_ends_the_placement, 0 },
	{ "a_load_places_the_saved_view", a_load_places_the_saved_view, 0 },
	{ "a_load_redraws_the_minimap", a_load_redraws_the_minimap, 0 },
	{ "a_load_restores_the_pending_releases", a_load_restores_the_pending_releases, 0 },
	{ "a_load_starts_the_resource_counts", a_load_starts_the_resource_counts, 0 },
	{ "vector_text_lays_glyphs_on_the_original_pens", vector_text_lays_glyphs_on_the_original_pens, 0 },
	{ "vector_text_draws_lines_in_the_canvas_order", vector_text_draws_lines_in_the_canvas_order, 0 },
	{ "caption_lays_out_a_subtitle", caption_lays_out_a_subtitle, 0 },
	{ "camera_pan_arrives_in_a_wide_view", camera_pan_arrives_in_a_wide_view, 0 },
	{ "multiplayer_scrolls_by_its_own_speeds", multiplayer_scrolls_by_its_own_speeds, 0 },
	{ "canvas_blends_a_menu_over_the_text_lines", canvas_blends_a_menu_over_the_text_lines, 0 },
	{ "canvas_composes_the_classic_screen", canvas_composes_the_classic_screen, 0 },
	{ "console_pieces_close_at_every_width", console_pieces_close_at_every_width, 0 },
	{ "console_items_follow_the_pieces", console_items_follow_the_pieces, 0 },
	{ "console_of_the_original_screen_is_exact", console_of_the_original_screen_is_exact, 0 },
	{ "console_spring_stays_on_the_original_screen", console_spring_stays_on_the_original_screen, 0 },
	{ "console_layout_depends_on_the_pieces", console_layout_depends_on_the_pieces, 0 },
	{ "hd_coverage_sees_through_translucent_art", hd_coverage_sees_through_translucent_art, 0 },
	{ "canvas_draws_the_drag_box_and_the_command_marker", canvas_draws_the_drag_box_and_the_command_marker, 0 },
	{ "canvas_draws_the_placement_preview", canvas_draws_the_placement_preview, 0 },
	{ "canvas_draws_the_text_lines_with_the_game_view", canvas_draws_the_text_lines_with_the_game_view, 0 },
	{ "text_lines_follow_a_narrow_view", text_lines_follow_a_narrow_view, 0 },
	{ "canvas_keeps_a_menu_under_the_console_art", canvas_keeps_a_menu_under_the_console_art, 0 },
	{ "click_on_a_producer_flashes_its_rally_point", click_on_a_producer_flashes_its_rally_point, 0 },
	{ "flag_portrait_takes_its_owners_colour", flag_portrait_takes_its_owners_colour, 0 },
	{ "glue_load_screen_deletes_and_loads", glue_load_screen_deletes_and_loads, 0 },
	{ "glue_cursor_keeps_its_colours_on_every_theme", glue_cursor_keeps_its_colours_on_every_theme, 0 },
	{ "title_blinks_like_the_original", title_blinks_like_the_original, 0 },
	{ "glue_title_stands_before_the_main_menu", glue_title_stands_before_the_main_menu, 0 },
	{ "glue_title_counts_from_its_first_frame", glue_title_counts_from_its_first_frame, 0 },
	{ "title_open_at_the_interfaces_end_is_freed", title_open_at_the_interfaces_end_is_freed, 0 },
	{ "glue_closing_a_screen_leaves_no_ghost", glue_closing_a_screen_leaves_no_ghost, 0 },
	{ "glue_overlays_take_their_pixels_from_the_images", glue_overlays_take_their_pixels_from_the_images, 0 },
	{ "glue_menus_start_a_campaign_mission", glue_menus_start_a_campaign_mission, 0 },
	{ "glue_login_delete_then_new_id_starts_without_progress", glue_login_delete_then_new_id_starts_without_progress,
		0 },
	{ "glue_login_rows_keep_their_ids", glue_login_rows_keep_their_ids, 0 },
	{ "glue_new_id_popup_blocks_the_login", glue_new_id_popup_blocks_the_login, 0 },
	{ "glue_room_cancel_by_back_leaves_no_game_input", glue_room_cancel_by_back_leaves_no_game_input, 0 },
	{ "glue_chat_room_follows_the_network", glue_chat_room_follows_the_network, 0 },
	{ "glue_chat_room_tells_why_it_closes", glue_chat_room_tells_why_it_closes, 0 },
	{ "glue_join_waits_for_the_network", glue_join_waits_for_the_network, 0 },
	{ "glue_join_rows_keep_their_games", glue_join_rows_keep_their_games, 0 },
	{ "glue_foreign_formats_show_as_texts", glue_foreign_formats_show_as_texts, 0 },
	{ "glue_join_address_asks_the_host", glue_join_address_asks_the_host, 0 },
	{ "message_dialog_chooses_the_chat_target", message_dialog_chooses_the_chat_target, 0 },
	{ "alliance_dialog_queues_stances_and_vision", alliance_dialog_queues_stances_and_vision, 0 },
	{ "a_network_pause_stops_no_chat_scroll_or_minimap", a_network_pause_stops_no_chat_scroll_or_minimap, 0 },
	{ "a_team_members_theme_is_of_its_own_race", a_team_members_theme_is_of_its_own_race, 0 },
	{ "glue_network_ready_room_waits_for_the_players", glue_network_ready_room_waits_for_the_players, 0 },
	{ "glue_fatal_network_report_exits_the_glue", glue_fatal_network_report_exits_the_glue, 0 },
	{ "glue_chat_room_takes_its_messages_as_they_arrive", glue_chat_room_takes_its_messages_as_they_arrive, 0 },
	{ "glue_chat_room_previews_the_map", glue_chat_room_previews_the_map, 0 },
	{ "glue_chat_room_preview_takes_no_press", glue_chat_room_preview_takes_no_press, 0 },
	{ "destroyed_dialog_leaves_no_image", destroyed_dialog_leaves_no_image, 0 },
	{ "glue_hands_the_cinematics_to_the_host", glue_hands_the_cinematics_to_the_host, 0 },
	{ "main_menu_buttons_the_remake_lacks_are_inert", main_menu_buttons_the_remake_lacks_are_inert, 0 },
	{ "campaign_menu_buttons_open_their_screens", campaign_menu_buttons_open_their_screens, 0 },
	{ "load_replay_enters_folders_and_goes_up", load_replay_enters_folders_and_goes_up, 0 },
	{ "two_interfaces_keep_their_own_screens", two_interfaces_keep_their_own_screens, 0 },
	{ "load_replay_imports_and_exports_through_the_host", load_replay_imports_and_exports_through_the_host, 0 },
	{ "play_custom_imports_through_the_host", play_custom_imports_through_the_host, 0 },
	{ "show_credits_begins_with_the_remake", show_credits_begins_with_the_remake, 0 },
	{ "campaign_epilog_runs_its_text_then_its_credits", campaign_epilog_runs_its_text_then_its_credits, 0 },
	{ "held_keys_reach_the_window_at_their_repeats", held_keys_reach_the_window_at_their_repeats, 0 },
	{ "inactive_window_stops_the_scroll", inactive_window_stops_the_scroll, 0 },
	{ "key_characters_follow_translated_keys", key_characters_follow_translated_keys, 0 },
	{ "countdown_is_drawn_in_the_resource_panel", countdown_is_drawn_in_the_resource_panel, 0 },
	{ "leaderboard_key_folds_its_rows", leaderboard_key_folds_its_rows, 0 },
	{ "mission_warp_goes_to_the_ready_room", mission_warp_goes_to_the_ready_room, 0 },
	{ "music_stops_with_its_option_and_the_game", music_stops_with_its_option_and_the_game, 0 },
	{ "music_whose_file_comes_later_starts_then", music_whose_file_comes_later_starts_then, 0 },
	{ "paused_minimap_takes_no_press", paused_minimap_takes_no_press, 0 },
	{ "pending_releases_reach_the_save", pending_releases_reach_the_save, 0 },
	{ "portrait_click_centres_its_unit", portrait_click_centres_its_unit, 0 },
	{ "portrait_hotkey_centres_the_last_transmission", portrait_hotkey_centres_the_last_transmission, 0 },
	{ "portrait_mode_shows_the_portrait_again", portrait_mode_shows_the_portrait_again, 0 },
	{ "right_click_on_the_card_ends_the_mode", right_click_on_the_card_ends_the_mode, 0 },
	{ "status_tooltip_follows_the_panels_layout", status_tooltip_follows_the_panels_layout, 0 },
	{ "text_reaches_the_window_as_code_points", text_reaches_the_window_as_code_points, 0 },
	{ "replay_line_shows_and_hides_the_leaderboard", replay_line_shows_and_hides_the_leaderboard, 0 },
	{ "replay_picks_by_its_vision", replay_picks_by_its_vision, 0 },
	{ "replay_console_keeps_its_holes_and_fluff", replay_console_keeps_its_holes_and_fluff, 0 },
	{ "one_key_is_one_hotkey", one_key_is_one_hotkey, 0 },
	{ "glue_text_takes_code_points", glue_text_takes_code_points, 0 },
	{ "glue_wheel_scrolls_the_lists", glue_wheel_scrolls_the_lists, 0 },
	{ "glue_list_gives_the_bar_its_events", glue_list_gives_the_bar_its_events, 0 },
	{ "type_selection_takes_the_units_cloaked_for_free", type_selection_takes_the_units_cloaked_for_free, 0 },
	{ "double_click_selects_the_kind_on_the_screen", double_click_selects_the_kind_on_the_screen, 0 },
	{ "a_right_click_in_the_selections_tick_orders", a_right_click_in_the_selections_tick_orders, 0 },
	{ "alt_recalls_the_group_with_a_newer_stamp_than_the_word_before", alt_recalls_the_group_with_a_newer_stamp_than_the_word_before, 0 },
	{ "music_track_is_the_starts_rotation", music_track_is_the_starts_rotation, 0 },
	{ "chat_command_shows_its_line", chat_command_shows_its_line, 0 },
	{ "colour_mode_two_draws_the_view_by_alliance", colour_mode_two_draws_the_view_by_alliance, 0 },
	{ "touch_taps_select_and_order", touch_taps_select_and_order, 0 },
	{ "touch_pad_assigns_and_recalls_groups", touch_pad_assigns_and_recalls_groups, 0 },
	{ "touch_pad_reassigns_a_held_group", touch_pad_reassigns_a_held_group, 0 },
	{ "touch_pad_drops_a_dead_group", touch_pad_drops_a_dead_group, 0 },
	{ "touch_pad_follows_the_blend_colour", touch_pad_follows_the_blend_colour, 0 },
	{ "touch_pad_blend_colour_outside_the_cycles", touch_pad_blend_colour_outside_the_cycles, 0 },
	{ "touch_pad_shift_lasts_one_click", touch_pad_shift_lasts_one_click, 0 },
	{ "touch_pad_second_tap_centres_the_group", touch_pad_second_tap_centres_the_group, 0 },
	{ "touch_ping_centres_its_event", touch_ping_centres_its_event, 0 },
	{ "touch_pad_stays_out_of_the_way", touch_pad_stays_out_of_the_way, 0 },
	{ "touch_minimap_moves_the_view", touch_minimap_moves_the_view, 0 },
	{ "touch_portrait_centres_the_view", touch_portrait_centres_the_view, 0 },
	{ "back_opens_and_closes_the_game_menu", back_opens_and_closes_the_game_menu, 0 },
	{ "a_pan_ends_without_a_pointer", a_pan_ends_without_a_pointer, 0 },
	{ "status_leader_skips_a_disabled_first_unit", status_leader_skips_a_disabled_first_unit, 0 },
	{ "placement_follows_the_status_leader", placement_follows_the_status_leader, 0 },
	{ "touch_placement_knows_its_ghost", touch_placement_knows_its_ghost, 0 },
	{ "addon_preview_starts_beside_its_parent", addon_preview_starts_beside_its_parent, 0 },
	{ "addon_anchor_is_the_layouts_alone", addon_anchor_is_the_layouts_alone, 0 },
	{ "a_new_screen_keeps_the_view_centre", a_new_screen_keeps_the_view_centre, 0 },
	{ "wide_game_view_clicks_reach_the_game", wide_game_view_clicks_reach_the_game, 0 },
	{ "a_box_over_the_moved_leaderboard_is_the_game_views", a_box_over_the_moved_leaderboard_is_the_game_views, 0 },
	{ "wide_gestures_keep_their_panel", wide_gestures_keep_their_panel, 0 },
};
KP_SUITE(kp_suite_hud, "test_hud", TESTS);
