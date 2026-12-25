/* The hotkeys dialog (koprulu\hotkeys.bin; not the original's, ADR 0032): the layout of the command card's keys, and
 * the custom layout's keys as Remastered's screen changes them: the race, the unit or building, the command, then its
 * letter. Every layout shows its keys on the unit's card. A unit has one card for each state its buttons stand for
 * (Cloak, then Decloak; a landed building's, then a lifted one's) and each menu they open (a worker's buildings). A letter
 * another command on the same card has leaves that command without one, and the dialog has no OK until it gets another.
 * All of it changes a draft; OK applies it (KP_UI_SECTION_KEYS: the host's profile). */
#include "kp_text.h"
#include "kp_ui.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "kp_game.h"

#define ID_OK (-2)
#define FLAG_TILED 0x20000000u
#define TILED_BUTTON 4               /* 0x508ba0[4]: a menu button's art */
#define BUILD_MENU 0x4a11e0          /* SetCommandCardOverride 0x4a11e0 with the set in the action's value */
#define SET_NO_MENU 228              /* the build menus' way back */
#define UNIT_TYPES 228
#define RACES 3
#define DAT_HERO 0x40
#define FACE_W 36                    /* the command buttons' size (statbtn*.bin) */
#define FACE_H 34
#define FORMAT_LETTER 0x12           /* centred, at the top */
#define COLOUR_FOCUS 16
#define TEXT_KEY '\x03'              /* the colours of the letters: the language's, the player's, a missing one's */
#define TEXT_OWN '\x07'
#define TEXT_NONE '\x06'
#define PLACE "%s"                   /* a message's place for a command */

static KpUiHotkeyDialog *hk(KpUi *ui) { return &ui->hotkeys; }

int kp_ui_hotkeys_offered(const KpUi *ui) { return ui->key_label != NULL && ui->key_label(ui->host, 'a') != 0; }

static uint32_t action_of(const uint8_t *record) { return kp_le_u32(record + 8); }

static int has_letter(const KpUi *ui, const uint8_t *record)
{
	return islower(kp_ui_command_default(ui, kp_ui_button_command(record))) != 0;
}

/* --- the units --- */

static int set_has(const KpUi *ui, uint16_t set, uint16_t command)
{
	int count = 0, k;
	const uint8_t *r = kp_ui_button_set(ui, set, NULL, &count);
	for (k = 0; r != NULL && k < count; k++, r += KP_UI_BUTTON_RECORD) {
		if (kp_ui_button_command(r) == command) return 1;
	}
	return 0;
}

static int is_hero(KpUi *ui, int type)
{
	return ((uint32_t)KP_DAT(ui->game, units, special_ability_flags, type) & DAT_HERO) != 0;
}

/* Whether a hero has a command that no unit but heroes has. */
static int hero_alone(KpUi *ui, int type)
{
	int count = 0, k, t;
	const uint8_t *r = kp_ui_button_set(ui, (uint16_t)type, NULL, &count);
	for (k = 0; r != NULL && k < count; k++, r += KP_UI_BUTTON_RECORD) {
		if (!has_letter(ui, r)) continue;
		for (t = 0; t < UNIT_TYPES; t++) {
			if (!is_hero(ui, t) && set_has(ui, (uint16_t)t, kp_ui_button_command(r))) break;
		}
		if (t == UNIT_TYPES) return 1;
	}
	return 0;
}

static int same_buttons(const KpUi *ui, int a, int b)
{
	int na = 0, nb = 0;
	const uint8_t *ra = kp_ui_button_set(ui, (uint16_t)a, NULL, &na), *rb = kp_ui_button_set(ui, (uint16_t)b, NULL, &nb);
	return ra != NULL && rb != NULL && na == nb && memcmp(ra, rb, (size_t)na * KP_UI_BUTTON_RECORD) == 0;
}

static const uint8_t *unit_name(const KpUi *ui, int type) { return kp_ui_tbl(ui, KP_UI_STAT_TXT, (uint32_t)type + 1); }

/* The race's units and buildings with a command that has a letter, one of each name and buttons. */
static int units_of(KpUi *ui, int race, uint8_t *types)
{
	int n = 0, t, k, count;
	for (t = 0; t < UNIT_TYPES; t++) {
		const uint8_t *r, *name = unit_name(ui, t);
		if (!((uint32_t)KP_DAT(ui->game, units, staredit_group_flags, t) & (1u << race)) || name == NULL) continue;
		count = 0;
		r = kp_ui_button_set(ui, (uint16_t)t, NULL, &count);
		for (k = 0; r != NULL && k < count && !has_letter(ui, r); k++) r += KP_UI_BUTTON_RECORD;
		if (r == NULL || k == count || (is_hero(ui, t) && !hero_alone(ui, t))) continue;
		for (k = 0; k < n; k++) {
			if (same_buttons(ui, types[k], t) && strcmp((const char *)unit_name(ui, types[k]), (const char *)name) == 0) break;
		}
		if (k == n) types[n++] = (uint8_t)t;
	}
	return n;
}

/* --- the cards of a unit --- */

/* The nth button of each cell, of a lifted building's (lifted) or the others: how many cells have one. */
static int card_of(const KpUi *ui, uint16_t set, int lifted, int nth, const uint8_t *cells[KP_UI_CARD_CELLS])
{
	int count = 0, k, j, n = 0;
	const uint8_t *first = kp_ui_button_set(ui, set, NULL, &count);
	memset((void *)cells, 0, sizeof cells[0] * KP_UI_CARD_CELLS);
	for (k = 0; first != NULL && k < count; k++) {
		const uint8_t *r = first + (size_t)k * KP_UI_BUTTON_RECORD;
		uint32_t cell = kp_le_u16(r);
		int before = 0;
		if (cell < 1 || cell > KP_UI_CARD_CELLS || !has_letter(ui, r)
			|| kp_ui_condition_lifted(kp_le_u32(r + 4)) != lifted) continue;
		for (j = 0; j < k; j++) {
			const uint8_t *q = first + (size_t)j * KP_UI_BUTTON_RECORD;
			if (kp_le_u16(q) != cell || !has_letter(ui, q) || kp_ui_condition_lifted(kp_le_u32(q + 4)) != lifted) continue;
			if (kp_ui_button_command(q) == kp_ui_button_command(r)) break; /* listed for two conditions */
			before++;
		}
		if (j < k || before != nth) continue;
		cells[cell - 1] = r;
		n++;
	}
	return n;
}

static void add_page(KpUi *ui, uint16_t set, int lifted, int nth)
{
	KpUiHotkeyDialog *h = hk(ui);
	if (h->pages == KP_UI_HOTKEY_PAGES) return;
	h->page_of[h->pages].set = set;
	h->page_of[h->pages].lifted = (uint8_t)lifted;
	h->page_of[h->pages].nth = (uint8_t)nth;
	h->pages++;
}

static void unit_pages(KpUi *ui, uint16_t unit)
{
	KpUiHotkeyDialog *h = hk(ui);
	const uint8_t *cells[KP_UI_CARD_CELLS], *r;
	int count = 0, k, nth;
	h->pages = 0;
	for (nth = 0; card_of(ui, unit, 0, nth, cells) > 0; nth++) add_page(ui, unit, 0, nth);
	if (card_of(ui, unit, 1, 0, cells) > 0) add_page(ui, unit, 1, 0);
	r = kp_ui_button_set(ui, unit, NULL, &count);
	for (k = 0; r != NULL && k < count; k++, r += KP_UI_BUTTON_RECORD) {
		if (action_of(r) == BUILD_MENU && kp_le_u16(r + 14) != SET_NO_MENU) add_page(ui, (uint16_t)kp_le_u16(r + 14), 0, 0);
	}
}

/* --- the dialog's state on its controls --- */

static const uint8_t *text_of(KpUi *ui, int32_t dialog, int which)
{
	int32_t c = kp_ui_find_control(ui, dialog, (int16_t)(KP_HOTKEY_ID_TEXTS + which));
	return c >= 0 && ui->controls[c].text != NULL ? ui->controls[c].text : (const uint8_t *)"";
}

static void show_message(KpUi *ui, int32_t dialog)
{
	KpUiHotkeyDialog *h = hk(ui);
	int32_t c = kp_ui_find_control(ui, dialog, KP_HOTKEY_ID_MESSAGE);
	int us = ui->key_labels_us != NULL && ui->key_labels_us(ui->host)
		&& (h->note == KP_HOTKEY_TEXT_GRID || h->note == KP_HOTKEY_TEXT_WASD);
	const char *text = (const char *)text_of(ui, dialog, h->note + (us ? KP_HOTKEY_TEXT_GRID_US - KP_HOTKEY_TEXT_GRID : 0));
	const char *at = strstr(text, PLACE);
	char command[256];
	if (at != NULL) {
		(void)kp_ui_command_name(ui, h->lost, command, sizeof command);
		snprintf(h->message, sizeof h->message, "%.*s%s%s", (int)(at - text), text, command, at + strlen(PLACE));
	} else {
		kp_text_copy(h->message, sizeof h->message, text);
	}
	if (c >= 0) kp_ui_set_control_text(ui, c, (const uint8_t *)h->message);
}

/* The first command that the custom layout, the one chosen, has no key for, 0 none: the other layouts need none. */
static uint16_t unbound(const KpUiHotkeyDialog *h)
{
	return h->draft.layout == KP_UI_LAYOUT_CUSTOM ? kp_ui_layout_unbound(&h->draft) : 0;
}

/* The letters under the card's buttons, the selected command's name, the message, and which buttons there are. */
static void refresh(KpUi *ui, int32_t dialog)
{
	KpUiHotkeyDialog *h = hk(ui);
	uint16_t lost = unbound(h);
	int32_t c, ok = kp_ui_find_control(ui, dialog, ID_OK);
	int k;
	(void)card_of(ui, h->page_of[h->page].set, h->page_of[h->page].lifted, h->page_of[h->page].nth, h->cells);
	for (k = 0; k < KP_UI_CARD_CELLS; k++) {
		const uint8_t *r = h->cells[k];
		c = kp_ui_find_control(ui, dialog, (int16_t)(KP_HOTKEY_ID_CELLS + k));
		if (c < 0) continue;
		if (r != NULL) {
			uint16_t command = kp_ui_button_command(r);
			int key = kp_ui_command_key(ui, &h->draft, command, k + 1);
			if (h->waiting && command == h->command) snprintf(h->labels[k], sizeof h->labels[k], "%c...", TEXT_OWN);
			else if (key == 0) snprintf(h->labels[k], sizeof h->labels[k], "%c?", TEXT_NONE);
			else {
				snprintf(h->labels[k], sizeof h->labels[k], "%c%c", kp_ui_command_own(&h->draft, command) ? TEXT_OWN : TEXT_KEY,
					kp_ui_layout_label(ui, &h->draft, key));
			}
			kp_ui_set_control_text(ui, c, (const uint8_t *)h->labels[k]);
		}
		kp_ui_set_visible(ui, c, r != NULL);
		kp_ui_mark_dirty(ui, c);
	}
	if (h->command != 0) (void)kp_ui_command_name(ui, h->command, h->name, sizeof h->name);
	else h->name[0] = 0;
	if ((c = kp_ui_find_control(ui, dialog, KP_HOTKEY_ID_COMMAND)) >= 0) {
		kp_ui_set_control_text(ui, c, (const uint8_t *)h->name);
	}
	show_message(ui, dialog);
	if ((c = kp_ui_find_control(ui, dialog, KP_HOTKEY_ID_MORE)) >= 0) kp_ui_set_visible(ui, c, h->pages > 1);
	if (ok >= 0) kp_ui_set_enabled(ui, ok, lost == 0);
	if ((c = kp_ui_find_control(ui, dialog, KP_HOTKEY_ID_FIND)) >= 0) {
		/* nothing more to find: the focus goes to OK, not on to the next button (Defaults, which Enter would press) */
		if (lost == 0 && ok >= 0 && ui->controls[dialog].active == c) kp_ui_focus_control(ui, ok);
		kp_ui_set_visible(ui, c, lost != 0);
	}
	if ((c = kp_ui_find_control(ui, dialog, KP_HOTKEY_ID_DEFAULTS)) >= 0) {
		kp_ui_set_enabled(ui, c, h->draft.layout == KP_UI_LAYOUT_CUSTOM);
	}
}

/* No command waits for a letter: the message is the layout's again, or names a command that keeps OK away. */
static void settle(KpUi *ui)
{
	KpUiHotkeyDialog *h = hk(ui);
	uint16_t lost = unbound(h);
	h->waiting = 0;
	h->note = (uint8_t)(KP_HOTKEY_TEXT_STANDARD + h->draft.layout);
	if (lost != 0) {
		h->lost = lost;
		h->note = KP_HOTKEY_TEXT_TAKEN;
	}
}

static void show_unit(KpUi *ui, uint16_t unit)
{
	KpUiHotkeyDialog *h = hk(ui);
	h->unit = unit;
	h->page = 0;
	h->command = 0;
	settle(ui);
	unit_pages(ui, unit);
}

/* The race's units into the list, the given one selected (else the first). */
static void show_race(KpUi *ui, int32_t dialog, int race, int unit)
{
	uint8_t types[UNIT_TYPES];
	int32_t list = kp_ui_find_control(ui, dialog, KP_HOTKEY_ID_UNITS);
	int n = units_of(ui, race, types), k, selected = 0;
	hk(ui)->race = (uint8_t)race;
	if (list < 0 || n == 0) return;
	kp_ui_list_redraw(ui, list, 0);
	kp_ui_list_clear(ui, list);
	for (k = 0; k < n; k++) {
		int row = kp_ui_list_add(ui, list, unit_name(ui, types[k]), 0);
		if (row == KP_UI_LIST_NONE) break;
		kp_ui_list_set_data(ui, list, row, types[k]);
		if (types[k] == unit) selected = row;
	}
	kp_ui_list_redraw(ui, list, 1);
	show_unit(ui, types[selected]);
	kp_ui_list_select(ui, list, selected);
}

static int race_with(KpUi *ui, int unit)
{
	uint8_t types[UNIT_TYPES];
	int race, k, n;
	for (race = 0; race < RACES; race++) {
		n = units_of(ui, race, types);
		for (k = 0; k < n; k++) {
			if (types[k] == unit) return race;
		}
	}
	return -1;
}

/* The unit and card that show a command, and the command waiting for its letter. */
static void find_command(KpUi *ui, int32_t dialog, uint16_t command)
{
	KpUiHotkeyDialog *h = hk(ui);
	uint8_t types[UNIT_TYPES];
	const uint8_t *cells[KP_UI_CARD_CELLS];
	int pass, k, n, page, cell;
	int32_t c;
	for (pass = 0; pass < RACES; pass++) { /* the race shown first */
		int race = (h->race + pass) % RACES;
		n = units_of(ui, race, types);
		for (k = 0; k < n; k++) {
			unit_pages(ui, types[k]);
			for (page = 0; page < h->pages; page++) {
				(void)card_of(ui, h->page_of[page].set, h->page_of[page].lifted, h->page_of[page].nth, cells);
				for (cell = 0; cell < KP_UI_CARD_CELLS; cell++) {
					if (cells[cell] == NULL || kp_ui_button_command(cells[cell]) != command) continue;
					h->draft.layout = KP_UI_LAYOUT_CUSTOM;
					if ((c = kp_ui_find_control(ui, dialog, KP_HOTKEY_ID_LAYOUTS + KP_UI_LAYOUT_CUSTOM)) >= 0) {
						(void)kp_ui_send_user(ui, c, KP_UI_VALUE_CHANGED, 1);
					}
					if ((c = kp_ui_find_control(ui, dialog, (int16_t)(KP_HOTKEY_ID_RACES + race))) >= 0) {
						(void)kp_ui_send_user(ui, c, KP_UI_VALUE_CHANGED, 1);
					}
					show_race(ui, dialog, race, types[k]);
					h->page = (uint8_t)page;
					h->command = command;
					h->waiting = 1;
					h->note = KP_HOTKEY_TEXT_PRESS;
					return;
				}
			}
		}
	}
	unit_pages(ui, h->unit);
}

/* --- the controls --- */

static int layout_option(KpUi *ui, KpUiControl *c, KpUiEvent *e)
{
	int r = kp_ui_type_interact(3)(ui, c, e);
	if (e->type == KP_UI_USER && e->code == KP_UI_CLOSE) {
		hk(ui)->draft.layout = (uint8_t)(c->id - KP_HOTKEY_ID_LAYOUTS);
		settle(ui);
		refresh(ui, c->parent);
	}
	return r;
}

static int race_option(KpUi *ui, KpUiControl *c, KpUiEvent *e)
{
	int r = kp_ui_type_interact(3)(ui, c, e);
	if (e->type == KP_UI_USER && e->code == KP_UI_CLOSE) {
		show_race(ui, c->parent, c->id - KP_HOTKEY_ID_RACES, -1);
		refresh(ui, c->parent);
	}
	return r;
}

static int units_list(KpUi *ui, KpUiControl *c, KpUiEvent *e)
{
	int32_t self = (int32_t)(c - ui->controls);
	int r = kp_ui_list_proc(ui, c, e), row;
	if (e->type == KP_UI_USER && e->code == KP_UI_VALUE_CHANGED
		&& (row = kp_ui_list_selection(ui, self)) != KP_UI_LIST_NONE) {
		uint16_t unit = (uint16_t)kp_ui_list_data(ui, self, row);
		if (unit != hk(ui)->unit) {
			show_unit(ui, unit);
			refresh(ui, c->parent);
		}
	}
	return r;
}

/* A command's button with its letter below. */
static void draw_cell(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4])
{
	KpUiHotkeyDialog *h = hk(ui);
	const uint8_t *r = h->cells[c->id - KP_HOTKEY_ID_CELLS];
	int32_t left = c->left + (c->right - c->left + 1 - FACE_W) / 2;
	int16_t below[4] = { c->left, (int16_t)(c->top + FACE_H), c->right, c->bottom };
	(void)x;
	(void)y;
	(void)clip;
	if (r == NULL) return;
	kp_ui_update_focus(ui, c);
	kp_ui_draw_command(ui, left, c->top, FACE_W, FACE_H, (uint16_t)kp_le_u16(r + 2),
		kp_ui_button_command(r) == h->command ? KP_UI_FACE_LIT : KP_UI_FACE_NORMAL, (c->flags & KP_UI_PRESSED) != 0);
	if (c->flags & KP_UI_FOCUS_LINE) {
		uint8_t colour = ui->ui_colours[COLOUR_FOCUS];
		kp_ui_fill_rect(ui, left, c->top, FACE_W, 1, colour);
		kp_ui_fill_rect(ui, left, c->top + FACE_H - 1, FACE_W, 1, colour);
		kp_ui_fill_rect(ui, left, c->top, 1, FACE_H, colour);
		kp_ui_fill_rect(ui, left + FACE_W - 1, c->top, 1, FACE_H, colour);
	}
	kp_ui_draw_control_text(ui, c, 0, FACE_H, below, FORMAT_LETTER);
}

static int cell_button(KpUi *ui, KpUiControl *c, KpUiEvent *e)
{
	KpUiHotkeyDialog *h = hk(ui);
	if (e->type == KP_UI_USER && e->code == KP_UI_CLOSE) {
		const uint8_t *r = h->cells[c->id - KP_HOTKEY_ID_CELLS];
		if (r == NULL) return 1;
		h->command = kp_ui_button_command(r);
		h->waiting = h->draft.layout == KP_UI_LAYOUT_CUSTOM;
		h->note = h->waiting ? KP_HOTKEY_TEXT_PRESS : KP_HOTKEY_TEXT_CHOOSE;
		refresh(ui, c->parent);
		return 1;
	}
	return kp_ui_type_interact(c->type)(ui, c, e);
}

static int tool_button(KpUi *ui, KpUiControl *c, KpUiEvent *e)
{
	KpUiHotkeyDialog *h = hk(ui);
	uint16_t lost;
	if (e->type != KP_UI_USER || e->code != KP_UI_CLOSE) return kp_ui_type_interact(c->type)(ui, c, e);
	switch (c->id) {
	case KP_HOTKEY_ID_MORE:
		if (h->pages > 0) h->page = (uint8_t)((h->page + 1) % h->pages);
		h->command = 0;
		settle(ui);
		break;
	case KP_HOTKEY_ID_FIND:
		if ((lost = unbound(h)) != 0) find_command(ui, c->parent, lost);
		break;
	case KP_HOTKEY_ID_DEFAULTS:
		memset(h->draft.own, 0, sizeof h->draft.own);
		settle(ui);
		break;
	default: break;
	}
	refresh(ui, c->parent);
	return 1;
}

/* A character while a command waits for its letter: the letter is its key now, Escape leaves it as it was, another is
 * none. The dialog's own hotkeys do not see it. */
static void letter_typed(KpUi *ui, int32_t dialog, uint16_t code)
{
	KpUiHotkeyDialog *h = hk(ui);
	if (code == KP_UI_KEY_ESCAPE) {
		settle(ui);
	} else if (code < KP_TEXT_ASCII_END && isalpha(code)) {
		uint16_t lost;
		int taken = kp_ui_layout_bind(ui, &h->draft, h->command, tolower(code), &lost);
		settle(ui);
		if (taken > 0) h->lost = lost; /* the one this letter came from, before those left from others */
	} else {
		return;
	}
	h->held = 1;
	refresh(ui, dialog);
}

static void created(KpUi *ui, int32_t dialog)
{
	KpUiHotkeyDialog *h = hk(ui);
	int64_t status = ui->hud.status_unit;
	int unit = status ? (int)kp_unit_get_type(ui->game, status) : -1, race = unit >= 0 ? race_with(ui, unit) : -1;
	int32_t c;
	int k;
	memset(h, 0, sizeof *h);
	h->draft = ui->key_layout;
	if (race < 0) race = kp_ui_local_race(ui);
	if (race < 0 || race >= RACES) race = 1;
	for (k = KP_HOTKEY_ID_MORE; k <= KP_HOTKEY_ID_DEFAULTS; k++) {
		if ((c = kp_ui_find_control(ui, dialog, (int16_t)k)) < 0) continue;
		kp_ui_set_user_word(&ui->controls[c], TILED_BUTTON, FLAG_TILED);
	}
	if ((c = kp_ui_find_control(ui, dialog, (int16_t)(KP_HOTKEY_ID_LAYOUTS + h->draft.layout))) >= 0) {
		(void)kp_ui_send_user(ui, c, KP_UI_VALUE_CHANGED, 1);
	}
	if ((c = kp_ui_find_control(ui, dialog, (int16_t)(KP_HOTKEY_ID_RACES + race))) >= 0) {
		(void)kp_ui_send_user(ui, c, KP_UI_VALUE_CHANGED, 1);
	}
	show_race(ui, dialog, race, unit);
	refresh(ui, dialog);
}

int kp_ui_hotkey_proc(KpUi *ui, KpUiControl *d, KpUiEvent *e)
{
	KpUiHotkeyDialog *h = hk(ui);
	int32_t self = (int32_t)(d - ui->controls), c;
	switch (e->type) {
	case KP_UI_KEY_DOWN: case KP_UI_KEY_UP: /* a new press, or the given letter's release */
		h->held = 0;
		if (h->waiting) return 1;
		break;
	case KP_UI_KEY_REPEAT:
		if (h->waiting || h->held) return 1;
		break;
	case KP_UI_CHAR:
		if (h->waiting) letter_typed(ui, self, e->key);
		else if (!h->held) break;
		return 1;
	case KP_UI_USER:
		switch (e->code) {
		case KP_UI_CREATE: {
			int r;
			kp_ui_options_created(ui, self);
			r = kp_ui_modeless_default(ui, d, e); /* the children's creation */
			created(ui, self);
			return r;
		}
		case KP_UI_DESTROY: return kp_ui_options_destroyed(ui, d, e);
		case KP_UI_CLOSE:
			if (ui->result == ID_OK) ui->key_layout = h->draft;
			kp_ui_options_closed(ui, self, KP_UI_SECTION_KEYS);
			return 1;
		case KP_UI_POST_LOAD:
			for (c = d->child; c >= 0; c = ui->controls[c].next) {
				KpUiControl *k = &ui->controls[c];
				if (k->type == 3) k->interact = k->id < KP_HOTKEY_ID_RACES ? layout_option : race_option;
				else if (k->id == KP_HOTKEY_ID_UNITS) k->interact = units_list;
				else if (k->id >= KP_HOTKEY_ID_CELLS && k->id < KP_HOTKEY_ID_CELLS + KP_UI_CARD_CELLS) {
					k->interact = cell_button;
					k->draw = draw_cell;
				} else if (k->id >= KP_HOTKEY_ID_MORE && k->id <= KP_HOTKEY_ID_DEFAULTS) {
					k->interact = tool_button;
				}
			}
			break;
		default: break;
		}
		break;
	default: break;
	}
	return kp_ui_modeless_default(ui, d, e);
}
