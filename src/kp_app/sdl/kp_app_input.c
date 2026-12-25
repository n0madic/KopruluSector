/*
 * The window's input for the interface (plan phase S, stage S5): SDL's keys become the original's virtual-key codes for
 * kp_ui's window_key (the accelerators, the scroll keys, the message line), its text the window's characters, its mouse
 * every event at the logical screen's point (no press is lost between frames). The modifiers' two keys share one
 * virtual key: a release goes to the window only when the other side is up too.
 */
#include "kp_app.h"

#include <math.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

enum { SIDE_LSHIFT, SIDE_RSHIFT, SIDE_LCTRL, SIDE_RCTRL, SIDE_LALT, SIDE_RALT };

/* The virtual-key code of a scancode, 0 for a key the window does not get. */
static uint16_t vk_of(SDL_Scancode s)
{
	if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return (uint16_t)('A' + (s - SDL_SCANCODE_A));
	if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return (uint16_t)('1' + (s - SDL_SCANCODE_1));
	if (s == SDL_SCANCODE_0) return '0';
	if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12) return (uint16_t)(0x70 + (s - SDL_SCANCODE_F1));
	if (s >= SDL_SCANCODE_KP_1 && s <= SDL_SCANCODE_KP_9) return (uint16_t)(0x61 + (s - SDL_SCANCODE_KP_1));
	switch (s) {
	case SDL_SCANCODE_KP_0: return 0x60;
	case SDL_SCANCODE_TAB: return 0x09;
	case SDL_SCANCODE_BACKSPACE: return 0x08;
	case SDL_SCANCODE_INSERT: return 0x2d;
	case SDL_SCANCODE_DELETE: return 0x2e;
	case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return 0x10;
	case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: return 0x11;
	case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: return 0x12;
	case SDL_SCANCODE_PAGEUP: return 0x21;
	case SDL_SCANCODE_PAGEDOWN: return 0x22;
	case SDL_SCANCODE_END: return 0x23;
	case SDL_SCANCODE_HOME: return 0x24;
	case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_AC_BACK: return 0x1b; /* Android's back: the glue's back (a game's: key()) */
	case SDL_SCANCODE_LEFT: return 0x25;
	case SDL_SCANCODE_UP: return 0x26;
	case SDL_SCANCODE_RIGHT: return 0x27;
	case SDL_SCANCODE_DOWN: return 0x28;
	case SDL_SCANCODE_SPACE: return 0x20;
	case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return 0x0d;
	default: return 0;
	}
}

static int side_of(SDL_Scancode s)
{
	switch (s) {
	case SDL_SCANCODE_LSHIFT: return SIDE_LSHIFT;
	case SDL_SCANCODE_RSHIFT: return SIDE_RSHIFT;
	case SDL_SCANCODE_LCTRL: return SIDE_LCTRL;
	case SDL_SCANCODE_RCTRL: return SIDE_RCTRL;
	case SDL_SCANCODE_LALT: return SIDE_LALT;
	case SDL_SCANCODE_RALT: return SIDE_RALT;
	default: return -1;
	}
}

static int32_t clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

/* The drawable's pixels per logical pixel: 1 before the first layout gives a->flow.screen.scale (a cinematic of --cine-play plays
 * before the flow's first frame). */
static double scale_of(const KpApp *a) { return a->flow.screen.scale > 0 ? a->flow.screen.scale : 1; }

/* The logical point of a window point (the window's rows count from the bottom in the drawing), on the logical screen:
 * a drag the window captured past its edge stays at the edge, as the original's cursor clipped to the screen. */
static void logical(KpApp *a, float wx, float wy, int32_t *lx, int32_t *ly)
{
	double px = (double)wx * a->density - a->flow.screen.win_x;
	double py_up = (double)a->flow.screen.full_h - (double)wy * a->density - a->flow.screen.win_y;
	double s = scale_of(a);
	*lx = clamp((int32_t)floor(px / s), 0, a->flow.screen.world_w - 1);
	*ly = clamp(a->flow.screen.world_h - 1 - (int32_t)floor(py_up / s), 0, a->flow.screen.world_h - 1);
}

void kp_input_window_point(const KpApp *a, int32_t lx, int32_t ly, float *wx, float *wy)
{
	double s = scale_of(a), density = a->density > 0 ? a->density : 1;
	double px = (lx + 0.5) * s, py_up = (a->flow.screen.world_h - 1 - ly + 0.5) * s;
	*wx = (float)((px + a->flow.screen.win_x) / density);
	*wy = (float)((a->flow.screen.full_h - a->flow.screen.win_y - py_up) / density);
}

/* An input of the game's console (key, text or mouse), run under the game's failure handler: the commands it made
 * queued, the camera it moved taken (a text's too: the portrait's hotkey, the space, is a character; the next frame
 * gives the interface the host's camera again). */
typedef struct {
	KpApp *a;
	enum { CONSOLE_KEY, CONSOLE_TEXT, CONSOLE_MOUSE, CONSOLE_TARGET, CONSOLE_PAD, CONSOLE_WHEEL } kind;
	int down, repeat, event; /* CONSOLE_WHEEL: event is its rows */
	uint16_t vk;
	const char *text;
	int32_t lx, ly;
	int target; /* CONSOLE_TARGET's answer */
} ConsoleInput;

static void console_input(void *ud)
{
	ConsoleInput *in = (ConsoleInput *)ud;
	KpApp *a = in->a;
	int64_t x, y;
	switch (in->kind) {
	case CONSOLE_KEY: kp_hud_key(a->flow.view.ui, in->down, in->vk, in->repeat); break;
	case CONSOLE_TEXT: kp_hud_text_key(a->flow.view.ui, in->text, a->text_vk); break;
	case CONSOLE_TARGET: in->target = kp_hud_touch_target(&a->flow.view.hud, in->lx, in->ly, a->flow.view.cam_x, a->flow.view.cam_y); return;
	case CONSOLE_PAD: kp_hud_pad_button(&a->flow.view.hud, in->event, in->lx, in->ly); break;
	case CONSOLE_WHEEL: kp_hud_wheel(&a->flow.view.hud, in->event, in->lx, in->ly); break;
	default: kp_hud_input(&a->flow.view.hud, in->event, in->lx, in->ly, a->flow.view.cam_x, a->flow.view.cam_y); break;
	}
	kp_hud_take_commands(a->flow.view.ui, a->flow.game.session);
	if (kp_hud_take_camera(a->flow.view.ui, &x, &y)) {
		a->flow.view.cam_x = x;
		a->flow.view.cam_y = y;
		kp_flow_clamp_camera(&a->flow);
	}
}

/* Whether the console of a game in play takes the input. */
static int console_on(const KpApp *a) { return a->flow.game.playing && a->flow.view.hud_on && a->flow.game.session && a->flow.game.session->g; }

static void console(KpApp *a, ConsoleInput *in)
{
	in->a = a;
	/* a failure in the console's input stops the game as a step's does (the world is left partly changed) */
	if (kp_session_guard(a->flow.game.session, console_input, in) != 0) {
		SDL_Log("play: stopped in the console's input: %s", a->flow.game.session->error);
	}
}

/* --seats: Ctrl+Alt and a digit shows that seat (0 the player's); the key is the development mode's, not the game's.
 * 1 when the key was it. */
static int seat_key(KpApp *a, const SDL_KeyboardEvent *k)
{
	int seat;
	char why[256];
	if (!a->flow.game.seats.count || !(k->mod & SDL_KMOD_CTRL) || !(k->mod & SDL_KMOD_ALT)) return 0;
	if (k->scancode == SDL_SCANCODE_0) seat = 0;
	else if (k->scancode >= SDL_SCANCODE_1 && k->scancode <= SDL_SCANCODE_9) seat = 1 + (int)(k->scancode - SDL_SCANCODE_1);
	else return 0;
	if (k->type == SDL_EVENT_KEY_DOWN && !k->repeat && kp_flow_show_seat(&a->flow, seat, why, sizeof why) != 0) {
		SDL_Log("seats: seat %d: %s", seat, why);
	}
	return 1;
}

static void key(KpApp *a, const SDL_KeyboardEvent *k)
{
	uint16_t vk = vk_of(k->scancode);
	int side = side_of(k->scancode);
	int down = k->type == SDL_EVENT_KEY_DOWN;
	if (seat_key(a, k)) return;
	if (side >= 0) {
		int other = side ^ 1;
		a->held_sides[side] = down;
		if (!down && a->held_sides[other]) return; /* the other side still holds the virtual key */
	}
	if (!vk) return;
	if (k->scancode == SDL_SCANCODE_AC_BACK) { /* in a game the menu, or Escape where it closes or cancels */
		if (down && !k->repeat) a->back_vk = console_on(a) && !kp_flow_glue_active(&a->flow) ? kp_hud_back_key(a->flow.view.ui) : vk;
		if (a->back_vk) vk = a->back_vk;
	}
	if (kp_flow_glue_active(&a->flow)) {
		kp_glue_key(&a->flow.glue, down, vk, k->repeat);
	} else if (console_on(a)) {
		ConsoleInput in;
		memset(&in, 0, sizeof in);
		in.kind = CONSOLE_KEY;
		in.down = down;
		in.vk = vk;
		in.repeat = k->repeat;
		console(a, &in);
	}
}

static void text(KpApp *a, const char *utf8)
{
	if (kp_flow_glue_active(&a->flow)) {
		kp_glue_text(&a->flow.glue, utf8, a->text_vk);
	} else if (console_on(a)) {
		ConsoleInput in;
		memset(&in, 0, sizeof in);
		in.kind = CONSOLE_TEXT;
		in.text = utf8;
		console(a, &in);
	}
}

static void mouse(KpApp *a, int event, float wx, float wy)
{
	int32_t lx, ly;
	logical(a, wx, wy, &lx, &ly);
	kp_input_mouse(a, event, lx, ly);
}

/* An interface mouse event at the logical point, the glue's or the console's. */
static void point(KpApp *a, int event, int32_t lx, int32_t ly)
{
	if (kp_flow_glue_active(&a->flow)) {
		kp_glue_input(&a->flow.glue, event, lx, ly);
	} else if (console_on(a)) {
		ConsoleInput in;
		memset(&in, 0, sizeof in);
		in.kind = CONSOLE_MOUSE;
		in.event = event;
		in.lx = lx;
		in.ly = ly;
		console(a, &in);
	}
}

void kp_input_wheel(KpApp *a, int rows, int32_t lx, int32_t ly)
{
	if (rows == 0) return;
	if (kp_flow_glue_active(&a->flow)) {
		kp_glue_wheel(&a->flow.glue, rows, lx, ly);
	} else if (console_on(a)) {
		ConsoleInput in;
		memset(&in, 0, sizeof in);
		in.kind = CONSOLE_WHEEL;
		in.event = rows;
		in.lx = lx;
		in.ly = ly;
		console(a, &in);
	}
}

void kp_input_mouse(KpApp *a, int event, int32_t lx, int32_t ly)
{
	a->mouse_lx = lx;
	a->mouse_ly = ly;
	a->has_mouse = 1;
	point(a, event, lx, ly);
}

/* --- the touch layer's host (kp_touch.h) --- */

static int touch_target(void *ud, int32_t x, int32_t y)
{
	KpApp *a = (KpApp *)ud;
	ConsoleInput in;
	if (kp_flow_glue_active(&a->flow) || !console_on(a)) return KP_TOUCH_PANEL;
	memset(&in, 0, sizeof in);
	in.kind = CONSOLE_TARGET;
	in.lx = x;
	in.ly = y;
	console(a, &in);
	return in.target;
}

static int touch_placing(void *ud)
{
	KpApp *a = (KpApp *)ud;
	return !kp_flow_glue_active(&a->flow) && console_on(a) && kp_hud_placing(a->flow.view.ui);
}

/* An add-on's preview beside its parent (the interface took the pointer there): a finger's mode parks it for a tap; a
 * mouse's gets it shown until the mouse moves. */
static int touch_anchor(void *ud, int32_t *x, int32_t *y)
{
	KpApp *a = (KpApp *)ud;
	return touch_placing(ud) && kp_ui_placement_take_anchor(a->flow.view.ui, x, y) && a->touch_mode;
}

static void touch_mouse(void *ud, int event, int32_t x, int32_t y) { point((KpApp *)ud, event, x, y); }

static void touch_cancel(void *ud)
{
	KpApp *a = (KpApp *)ud;
	if (a->flow.view.hud_on) kp_hud_capture_lost(&a->flow.view.hud);
	if (a->flow.glue_on) kp_glue_capture_lost(&a->flow.glue);
}

static void touch_aim(void *ud, int shown, int32_t x, int32_t y)
{
	KpApp *a = (KpApp *)ud;
	a->touch_aim = shown;
	a->mouse_lx = x;
	a->mouse_ly = y;
}

static void touch_pan(void *ud, int32_t dx, int32_t dy)
{
	KpApp *a = (KpApp *)ud;
	if (kp_flow_glue_active(&a->flow) || !console_on(a)) return;
	a->flow.view.cam_x -= dx;
	a->flow.view.cam_y -= dy;
	kp_flow_clamp_camera(&a->flow);
}

static int32_t touch_list(void *ud, int32_t x, int32_t y)
{
	KpApp *a = (KpApp *)ud;
	if (kp_flow_glue_active(&a->flow)) return kp_glue_list_row(&a->flow.glue, x, y);
	return console_on(a) ? kp_hud_list_row(&a->flow.view.hud, x, y) : 0;
}

static void touch_scroll(void *ud, int rows, int32_t x, int32_t y) { kp_input_wheel((KpApp *)ud, rows, x, y); }

static void touch_button(void *ud, int moment, int32_t x, int32_t y)
{
	KpApp *a = (KpApp *)ud;
	ConsoleInput in;
	if (kp_flow_glue_active(&a->flow) || !console_on(a)) return;
	memset(&in, 0, sizeof in);
	in.kind = CONSOLE_PAD;
	in.event = moment;
	in.lx = x;
	in.ly = y;
	console(a, &in);
}

#ifdef __EMSCRIPTEN__
/* What the keyboard prints in the places of A..Z, asked of the browser: kp_key_labels, 26 characters (0 one it does not
 * name), when its answer comes. Chromium has the map, in a secure page; Firefox and Safari have none. SDL knows a key's
 * character only after its press there. */
EM_JS(void, web_ask_key_labels, (void), {
	var keyboard = navigator.keyboard;
	if (!keyboard || !keyboard.getLayoutMap) return;
	keyboard.getLayoutMap().then(function(map) {
		var labels = [];
		for (var k = 0; k < 26; k++) {
			var key = map.get("Key" + String.fromCharCode(65 + k));
			labels.push(key && key.length === 1 ? key.charCodeAt(0) : 0);
		}
		Module.kp_key_labels = labels.some(function(c) { return c !== 0; }) ? labels : null;
	}).catch(function(e) { console.warn("keyboard map: " + e); });
});

EM_JS(int, web_key_label, (int place), { return Module.kp_key_labels ? Module.kp_key_labels[place] : -1; });

int kp_input_web_key(uint8_t letter) { return web_key_label(letter - 'a'); }
#endif

void kp_input_init(KpApp *a)
{
	KpTouchHost host;
#ifdef __EMSCRIPTEN__
	web_ask_key_labels();
#endif
	memset(&host, 0, sizeof host);
	host.ud = a;
	host.target = touch_target;
	host.placing = touch_placing;
	host.anchor = touch_anchor;
	host.mouse = touch_mouse;
	host.cancel = touch_cancel;
	host.aim = touch_aim;
	host.pan = touch_pan;
	host.button = touch_button;
	host.list = touch_list;
	host.scroll = touch_scroll;
	kp_touch_init(&a->touch, &host);
}

/* The touch mode (a finger) or the mouse's (a real mouse); a finger's mode hides the cursor, whose id may still be an
 * edge scroll's arrow (with which the game view takes no click). */
static void input_mode(KpApp *a, int touch)
{
	if (a->touch_mode == touch) return;
	a->touch_mode = touch;
	a->touch_aim = 0;
	if (touch && a->flow.view.ui && console_on(a)) kp_ui_cursor_set(a->flow.view.ui, 0);
	if (!touch) kp_touch_cancel(&a->touch);
}

static uint32_t clock_ms(const KpApp *a) { return (uint32_t)(kp_app_now(a) * 1000); }

static void screen_key(const KpApp *a, int32_t key[3])
{
	key[0] = kp_flow_glue_active(&a->flow);
	key[1] = a->flow.screen.world_w;
	key[2] = a->flow.screen.world_h;
}

void kp_input_finger(KpApp *a, int type, int64_t id, double lx, double ly)
{
	if (type == KP_TOUCH_DOWN && !kp_touch_active(&a->touch)) screen_key(a, a->touch_screen);
	input_mode(a, 1);
	kp_touch_event(&a->touch, type, id, lx, ly, clock_ms(a));
}

void kp_input_frame(KpApp *a)
{
	int32_t key[3];
	/* the display's pixels per dp (Android's density, iOS's points) in the logical screen's pixels */
	float display = a->window ? SDL_GetWindowDisplayScale(a->window) : 0.0f;
	double px_per_dp;
	if (display <= 0) display = 1;
	px_per_dp = a->flow.screen.scale > 0 ? display / a->flow.screen.scale : display;
	kp_touch_set_density(&a->touch, px_per_dp);
	if (a->flow.view.hud_on) kp_hud_pad(&a->flow.view.hud, a->touch_mode, px_per_dp); /* the touch pad in the touch mode's games */
	screen_key(a, key);
	if (kp_touch_active(&a->touch) && memcmp(key, a->touch_screen, sizeof key) != 0) kp_touch_cancel(&a->touch);
	kp_touch_frame(&a->touch, clock_ms(a));
}

int kp_input_cursor(const KpApp *a)
{
	if (a->touch_mode) return a->touch_aim ? KP_HUD_POINTER_AIM : KP_HUD_POINTER_NONE;
	return a->has_mouse ? KP_HUD_POINTER_MOUSE : KP_HUD_POINTER_NONE;
}

/* A finger's point (SDL's fraction of the window) on the logical screen, as logical() maps the mouse's but kept below
 * a pixel (the gestures' moves). */
static void finger(KpApp *a, int type, const SDL_TouchFingerEvent *f)
{
	/* a screen's touches only: a trackpad's (macOS's indirect touches) drive the mouse */
	if (SDL_GetTouchDeviceType(f->touchID) != SDL_TOUCH_DEVICE_DIRECT) return;
	double px = (double)f->x * a->flow.screen.full_w - a->flow.screen.win_x, py_up = (double)a->flow.screen.full_h * (1 - (double)f->y) - a->flow.screen.win_y;
	double lx = px / scale_of(a), ly = a->flow.screen.world_h - py_up / scale_of(a);
	if (lx < 0) lx = 0;
	if (ly < 0) ly = 0;
	if (lx > a->flow.screen.world_w - 1) lx = a->flow.screen.world_w - 1;
	if (ly > a->flow.screen.world_h - 1) ly = a->flow.screen.world_h - 1;
	if (type == KP_TOUCH_DOWN) kp_input_text_sync(a, 1);
	kp_input_finger(a, type, (int64_t)f->fingerID, lx, ly);
}

void kp_input_focus(KpApp *a, int active)
{
	/* WM_ACTIVATEAPP: no scroll, the key bytes cleared; the modifiers' sides released outside the window send no
	 * release here */
	memset(a->held_sides, 0, sizeof a->held_sides);
	kp_touch_cancel(&a->touch);
#ifdef __EMSCRIPTEN__
	if (active) web_ask_key_labels(); /* the player may have changed the keyboard's layout meanwhile */
#endif
	if (!a->flow.view.ui) return;
	kp_ui_set_active(a->flow.view.ui, active);
	if (a->flow.view.hud_on) kp_hud_keys_cleared(&a->flow.view.hud); /* the pad's Shift with the Shift byte */
	if (!active) { /* a button let go elsewhere never comes back */
		if (a->flow.view.hud_on) kp_hud_capture_lost(&a->flow.view.hud);
		if (a->flow.glue_on) kp_glue_capture_lost(&a->flow.glue);
	}
}

void kp_input_text_sync(KpApp *a, int tapped)
{
	int want = a->flow.view.ui != NULL && kp_ui_edit_focused(a->flow.view.ui);
	int active = SDL_TextInputActive(a->window);
	/* a tap brings back the soft keyboard the user dismissed (a hardware keyboard's text input stays as it is) */
	int reshow = tapped && SDL_HasScreenKeyboardSupport() && !SDL_ScreenKeyboardShown(a->window);
	if (want && (!active || reshow)) {
		/* a name or a message: no capitals and no corrections of the soft keyboard's own */
		SDL_PropertiesID props = SDL_CreateProperties();
		SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_TYPE_NUMBER, SDL_TEXTINPUT_TYPE_TEXT);
		SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, SDL_CAPITALIZE_NONE);
		SDL_SetBooleanProperty(props, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, false);
		SDL_SetBooleanProperty(props, SDL_PROP_TEXTINPUT_MULTILINE_BOOLEAN, false);
		if (!SDL_StartTextInputWithProperties(a->window, props)) SDL_Log("SDL_StartTextInput: %s", SDL_GetError());
		SDL_DestroyProperties(props);
	} else if (!want && active) {
		SDL_StopTextInput(a->window);
	}
}

/* A keypad key's character as TranslateMessage gives it (SDL's keycodes for the keypad are no characters): its digits
 * and point with Num Lock on, or always on a Mac, whose keypad has no Num Lock; its operators always. 0 none. */
static SDL_Keycode keypad_char(const SDL_KeyboardEvent *k)
{
#ifdef SDL_PLATFORM_MACOS
	int digits = 1;
#else
	int digits = (k->mod & SDL_KMOD_NUM) != 0;
#endif
	if (k->scancode >= SDL_SCANCODE_KP_1 && k->scancode <= SDL_SCANCODE_KP_9) {
		return digits ? (SDL_Keycode)('1' + (k->scancode - SDL_SCANCODE_KP_1)) : 0;
	}
	switch (k->scancode) {
	case SDL_SCANCODE_KP_0: return digits ? '0' : 0;
	case SDL_SCANCODE_KP_PERIOD: return digits ? '.' : 0;
	case SDL_SCANCODE_KP_DIVIDE: return '/';
	case SDL_SCANCODE_KP_MULTIPLY: return '*';
	case SDL_SCANCODE_KP_MINUS: return '-';
	case SDL_SCANCODE_KP_PLUS: return '+';
	default: return 0;
	}
}

void kp_input_key_text(KpApp *a, const SDL_KeyboardEvent *k)
{
	SDL_Keycode c;
	char utf8[5];
	if (k->type != SDL_EVENT_KEY_DOWN || SDL_TextInputActive(a->window) || kp_app_cine_active(a)) return;
	/* Alt's and Ctrl's characters are WM_SYSCHAR's and control characters, Command's none */
	if (k->mod & (SDL_KMOD_ALT | SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_MODE)) return;
	c = keypad_char(k);
	if (c == 0) c = SDL_GetKeyFromScancode(k->scancode, k->mod, false); /* the layout's own, Shift and Caps Lock applied */
	if (c < 0x20 || c == 0x7f || c >= 0x10000) return; /* no character, or a key with none (SDLK_SCANCODE_MASK) */
	*SDL_UCS4ToUTF8((Uint32)c, utf8) = 0;
	text(a, utf8);
}

static int cine_key(const KpApp *a, SDL_Scancode s)
{
	return s >= 0 && s < SDL_SCANCODE_COUNT && (a->cine_keys[s / 8] >> (s % 8) & 1) != 0;
}

static void cine_key_set(KpApp *a, SDL_Scancode s, int held)
{
	if (s < 0 || s >= SDL_SCANCODE_COUNT) return;
	if (held) a->cine_keys[s / 8] |= (uint8_t)(1u << (s % 8));
	else a->cine_keys[s / 8] &= (uint8_t)~(1u << (s % 8));
}

/* A mouse button's bit of KpApp.cine_buttons (SDL_BUTTON_LMASK ...), 0 for a number past them. */
static uint32_t button_bit(uint8_t button) { return button >= 1 && button <= 32 ? SDL_BUTTON_MASK(button) : 0; }

/* While a cinematic plays every event is its own: Escape, Enter, Space, a phone's Back, a mouse button's release or a
 * screen finger's lift ends the movie (PlayCinematic 0x47ec60), the rest is dropped (kp_app_cine_start released the
 * presses before it); the presses are kept for their releases (movie_release) and the mouse's point for the cursor.
 * A trackpad's touches are not taps: its click is the mouse button's. A press ends the movie only after its first
 * picture, or its first wait for its packets on the web (kp_app_cine_skip by the event's time): several fingers lifted
 * at once, or a tap and the mouse release made from it, skip one. S shows or hides the subtitles. */
static void cine_event(KpApp *a, const SDL_Event *e)
{
	switch (e->type) {
	case SDL_EVENT_KEY_DOWN:
	case SDL_EVENT_KEY_UP:
		cine_key_set(a, e->key.scancode, e->type == SDL_EVENT_KEY_DOWN);
		if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat && (e->key.scancode == SDL_SCANCODE_ESCAPE
			|| e->key.scancode == SDL_SCANCODE_RETURN || e->key.scancode == SDL_SCANCODE_KP_ENTER
			|| e->key.scancode == SDL_SCANCODE_SPACE || e->key.scancode == SDL_SCANCODE_AC_BACK)) {
			kp_app_cine_skip(a, e->key.timestamp);
		} else if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat && e->key.scancode == SDL_SCANCODE_S) {
			/* the remake's key: Remastered toggles them by a hotkey too (the same box as the sound options'
			 * Subtitles, a phone's way to them) */
			kp_flow_toggle_subtitles(&a->flow);
		}
		break;
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
		a->cine_buttons |= button_bit(e->button.button);
		break;
	case SDL_EVENT_MOUSE_BUTTON_UP:
		a->cine_buttons &= ~button_bit(e->button.button);
		if (e->button.button == SDL_BUTTON_LEFT || e->button.button == SDL_BUTTON_RIGHT) kp_app_cine_skip(a, e->button.timestamp);
		break;
	case SDL_EVENT_MOUSE_MOTION: /* the cursor where the mouse is when the movie ends (the screen's hover at its next move) */
		if (e->motion.which != SDL_TOUCH_MOUSEID) {
			logical(a, e->motion.x, e->motion.y, &a->mouse_lx, &a->mouse_ly);
			a->has_mouse = 1;
		}
		break;
	case SDL_EVENT_FINGER_UP:
		if (SDL_GetTouchDeviceType(e->tfinger.touchID) == SDL_TOUCH_DEVICE_DIRECT) kp_app_cine_skip(a, e->tfinger.timestamp);
		break;
	default:
		break;
	}
}

/* Whether e is the release of a press a cinematic took, or a repeat of its key: the movie's, not the screen's after
 * it (the original's movie loop took both of the press's messages). */
static int movie_release(KpApp *a, const SDL_Event *e)
{
	switch (e->type) {
	case SDL_EVENT_KEY_DOWN:
		if (!cine_key(a, e->key.scancode)) return 0;
		if (e->key.repeat) return 1;
		cine_key_set(a, e->key.scancode, 0); /* a new press */
		return 0;
	case SDL_EVENT_KEY_UP:
		if (!cine_key(a, e->key.scancode)) return 0;
		cine_key_set(a, e->key.scancode, 0);
		return 1;
	case SDL_EVENT_MOUSE_BUTTON_UP:
		if (!(a->cine_buttons & button_bit(e->button.button))) return 0;
		a->cine_buttons &= ~button_bit(e->button.button);
		return 1;
	default:
		return 0;
	}
}

/* The key a text event after this press stands for outside an edit box (kp_hud_text_key): 0, none, under Alt, Option,
 * AltGr, Ctrl or Command, whose characters are the layout's symbols, and for a key SDL does not know. A key without a
 * virtual key is a sign's place (KP_UI_VK_NO_LETTER): some keyboards have a letter there (Dvorak's s on the semicolon). */
static uint16_t text_key(const SDL_KeyboardEvent *k)
{
	uint16_t vk;
	if (k->scancode == SDL_SCANCODE_UNKNOWN || (k->mod & (SDL_KMOD_ALT | SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_MODE))) return 0;
	vk = vk_of(k->scancode);
	return vk ? vk : KP_UI_VK_NO_LETTER;
}

#ifdef KP_WINDOW_FULLSCREEN
/* Alt+Enter, the window's full screen and back, on any screen and under a movie (whose Enter would end it): 1 when e is
 * its press, a repeat of it or its release, which reach nothing else. */
static int fullscreen_key(KpApp *a, const SDL_Event *e)
{
	const SDL_KeyboardEvent *k = &e->key;
	if (e->type != SDL_EVENT_KEY_DOWN && e->type != SDL_EVENT_KEY_UP) return 0;
	if (k->scancode != SDL_SCANCODE_RETURN && k->scancode != SDL_SCANCODE_KP_ENTER) return 0;
	if (e->type == SDL_EVENT_KEY_UP || k->repeat) {
		int taken = a->fullscreen_key == k->scancode;
		if (taken && e->type == SDL_EVENT_KEY_UP) a->fullscreen_key = SDL_SCANCODE_UNKNOWN;
		return taken;
	}
	a->fullscreen_key = SDL_SCANCODE_UNKNOWN; /* a release lost with the focus */
	if (!(k->mod & SDL_KMOD_ALT) || (k->mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) return 0;
	a->fullscreen_key = k->scancode;
	kp_app_ask_fullscreen(a, !(SDL_GetWindowFlags(a->window) & SDL_WINDOW_FULLSCREEN));
	return 1;
}
#endif

void kp_input_event(KpApp *a, const SDL_Event *e)
{
#ifdef KP_WINDOW_FULLSCREEN
	if (fullscreen_key(a, e)) return;
#endif
	if (e->type == SDL_EVENT_KEY_DOWN) a->text_vk = text_key(&e->key);
	if (kp_app_cine_active(a)) {
		cine_event(a, e);
		return;
	}
	if (movie_release(a, e)) return;
	switch (e->type) {
	case SDL_EVENT_KEY_DOWN:
	case SDL_EVENT_KEY_UP:
		key(a, &e->key);
		break;
	case SDL_EVENT_TEXT_INPUT:
		text(a, e->text.text);
		break;
	case SDL_EVENT_FINGER_DOWN:
		finger(a, KP_TOUCH_DOWN, &e->tfinger);
		break;
	case SDL_EVENT_FINGER_MOTION:
		finger(a, KP_TOUCH_MOVE, &e->tfinger);
		break;
	case SDL_EVENT_FINGER_UP:
		finger(a, KP_TOUCH_UP, &e->tfinger);
		break;
	case SDL_EVENT_FINGER_CANCELED:
		finger(a, KP_TOUCH_CANCEL, &e->tfinger);
		break;
	case SDL_EVENT_MOUSE_MOTION:
		if (e->motion.which == SDL_TOUCH_MOUSEID) break; /* a finger's synthetic mouse (the touch layer has the finger) */
		input_mode(a, 0);
		mouse(a, KP_UI_MOUSE_MOVE, e->motion.x, e->motion.y);
		break;
	case SDL_EVENT_MOUSE_WHEEL: {
		/* a wheel's notches or a trackpad's scroll as SDL adds them up to whole ones, in the system's direction (a
		 * natural scroll's too); the remake's list under the pointer takes them (kp_ui_wheel) */
		int32_t lx, ly;
		if (e->wheel.which == SDL_TOUCH_MOUSEID || e->wheel.integer_y == 0) break;
		logical(a, e->wheel.mouse_x, e->wheel.mouse_y, &lx, &ly);
		kp_input_wheel(a, e->wheel.integer_y, lx, ly);
		break;
	}
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
	case SDL_EVENT_MOUSE_BUTTON_UP: {
		int down = e->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
		if (e->button.which == SDL_TOUCH_MOUSEID) break;
		input_mode(a, 0);
		if (down) kp_input_text_sync(a, 1);
		/* CS_DBLCLKS: the second press of a quick pair arrives as the double click, the third as a press again */
		int twice = down && e->button.clicks % 2 == 0;
		if (e->button.button == SDL_BUTTON_LEFT) {
			mouse(a, !down ? KP_UI_LEFT_UP : twice ? KP_UI_LEFT_DOUBLE : KP_UI_LEFT_DOWN, e->button.x, e->button.y);
		} else if (e->button.button == SDL_BUTTON_RIGHT) {
			mouse(a, !down ? KP_UI_RIGHT_UP : twice ? KP_UI_RIGHT_DOUBLE : KP_UI_RIGHT_DOWN, e->button.x, e->button.y);
		}
		break;
	}
	default:
		break;
	}
}
