/* The command card's key layouts (not the original's, ADR 0032). A command is its button's string in stat_txt.tbl: the
 * string's first byte is its key in the string's language, and every set of buttons that has the command has that key.
 * A layout gives the keys anew: a letter for each place on the card (the grids), or a letter for a command (the custom
 * one). Only the card's matching, its texts and the scroll keys ask it: the simulation and the other players get the
 * same commands. */
#include "kp_text.h"
#include "kp_ui.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define COLOUR_KEY 3                 /* a string's marked letter: \3X\1 */
#define COLOUR_BACK 1
#define TEXT_AT 2                    /* a command's text after its key and what the button costs */
#define KEY_SIZE 8                   /* " (\3X\1)" and its end */
#define SET_LETTERS KP_UI_CARD_CELLS

static const char GRID[SET_LETTERS + 1] = "qweasdzxc", BESIDE_WASD[SET_LETTERS + 1] = "rtyfghvbn";

static int is_letter(int c) { return c >= 'a' && c <= 'z'; }

/* The letters by the place on the card, NULL in a layout that goes by the command. */
static const char *places(const KpUiKeyLayout *l)
{
	return l->layout == KP_UI_LAYOUT_GRID ? GRID : l->layout == KP_UI_LAYOUT_WASD ? BESIDE_WASD : NULL;
}

const uint8_t *kp_ui_button_set(const KpUi *ui, uint16_t set, uint16_t *linked, int *count)
{
	const uint8_t *p;
	if (ui->button_sets == NULL || set >= ui->button_set_count) return NULL;
	p = ui->button_sets + ui->button_set_at[set];
	if (linked) *linked = (uint16_t)kp_le_u16(p);
	if (count) *count = (int)kp_le_u16(p + 2);
	return p + 4;
}

uint16_t kp_ui_button_command(const uint8_t *record) { return (uint16_t)kp_le_u16(record + 16); }

int kp_ui_command_default(const KpUi *ui, uint16_t command)
{
	const uint8_t *s = kp_ui_tbl(ui, KP_UI_STAT_TXT, command);
	return s ? s[0] : 0;
}

int kp_ui_command_own(const KpUiKeyLayout *l, uint16_t command)
{
	return l->layout == KP_UI_LAYOUT_CUSTOM && command < KP_UI_LAYOUT_COMMANDS && l->own[command] != 0;
}

int kp_ui_command_key(const KpUi *ui, const KpUiKeyLayout *l, uint16_t command, int cell)
{
	int key = kp_ui_command_default(ui, command);
	const char *place = places(l);
	if (!is_letter(key)) return key; /* Escape cancels in every layout */
	if (place) return cell >= 1 && cell <= KP_UI_CARD_CELLS ? place[cell - 1] : key;
	if (kp_ui_command_own(l, command)) return is_letter(l->own[command]) ? l->own[command] : 0;
	return key;
}

int kp_ui_layout_letter(const KpUi *ui, const KpUiKeyLayout *l, uint16_t code)
{
	uint16_t vk = ui->keys.typed_vk;
	if (places(l) && vk != 0) return vk >= 'A' && vk <= 'Z' ? vk - 'A' + 'a' : 0;
	return tolower(code);
}

char kp_ui_layout_label(const KpUi *ui, const KpUiKeyLayout *l, int key)
{
	uint8_t label = places(l) && ui->key_label ? ui->key_label(ui->host, (uint8_t)key) : 0;
	return (char)(label ? label : toupper(key));
}

const uint8_t *kp_ui_command_name(const KpUi *ui, uint16_t command, char *buf, size_t size)
{
	const uint8_t *s = kp_ui_tbl(ui, KP_UI_STAT_TXT, command), *text;
	size_t at = 0;
	buf[0] = 0;
	if (s == NULL || s[0] == 0) return (const uint8_t *)"";
	for (text = s + TEXT_AT; *text != 0 && *text != '\r' && *text != '\n' && at + 1 < size; text++) {
		if (text[0] == ' ' && text[1] == '(' && text[2] == COLOUR_KEY && text[3] != 0 && text[4] == COLOUR_BACK
			&& text[5] == ')') {
			text += 5; /* a string whose words lack the letter names it so itself */
		} else if (*text != COLOUR_KEY && *text != COLOUR_BACK) {
			buf[at++] = (char)*text;
		}
	}
	buf[at] = 0;
	return text;
}

const uint8_t *kp_ui_command_text(const KpUi *ui, const KpUiKeyLayout *l, uint16_t command, int cell, char *buf,
	size_t size)
{
	const uint8_t *s = kp_ui_tbl(ui, KP_UI_STAT_TXT, command), *text;
	int key = kp_ui_command_key(ui, l, command, cell);
	char label;
	size_t at;
	if (s == NULL || s[0] == 0) return NULL;
	text = s + TEXT_AT;
	if (l->layout == KP_UI_LAYOUT_STANDARD || !is_letter(s[0]) || size < KEY_SIZE) return text;
	if (!places(l) && key == s[0]) return text;
	label = is_letter(key) ? kp_ui_layout_label(ui, l, key) : 0;
	if (label == toupper(s[0]) && strchr((const char *)text, COLOUR_KEY)) return text; /* it shows the key already */
	text = kp_ui_command_name(ui, command, buf, size - KEY_SIZE);
	at = strlen(buf);
	if (label) at += (size_t)snprintf(buf + at, KEY_SIZE, " (%c%c%c)", COLOUR_KEY, label, COLOUR_BACK);
	kp_text_copy(buf + at, size - at, (const char *)text); /* the other lines */
	return (const uint8_t *)buf;
}

/* Whether two buttons of a set can be on the card together: not two states of one place (Siege and Tank Mode), nor a
 * lifted building's button and a landed one's. */
static int shown_together(const uint8_t *a, const uint8_t *b)
{
	return kp_le_u16(a) != kp_le_u16(b)
		&& kp_ui_condition_lifted(kp_le_u32(a + 4)) == kp_ui_condition_lifted(kp_le_u32(b + 4));
}

int kp_ui_layout_bind(const KpUi *ui, KpUiKeyLayout *l, uint16_t command, int letter, uint16_t *lost)
{
	int set, count = 0, i, k, taken = 0;
	*lost = 0;
	if (command == 0 || command >= KP_UI_LAYOUT_COMMANDS || !is_letter(letter)
		|| !is_letter(kp_ui_command_default(ui, command))) return 0;
	l->own[command] = (uint8_t)(letter == kp_ui_command_default(ui, command) ? 0 : letter);
	for (set = 0; set < ui->button_set_count; set++) {
		const uint8_t *first = kp_ui_button_set(ui, (uint16_t)set, NULL, &count);
		for (i = 0; first != NULL && i < count; i++) {
			const uint8_t *mine = first + (size_t)i * KP_UI_BUTTON_RECORD;
			if (kp_ui_button_command(mine) != command) continue;
			for (k = 0; k < count; k++) {
				const uint8_t *other = first + (size_t)k * KP_UI_BUTTON_RECORD;
				uint16_t c = kp_ui_button_command(other);
				if (c == command || c >= KP_UI_LAYOUT_COMMANDS || !shown_together(mine, other)) continue;
				if (kp_ui_command_key(ui, l, c, 0) != letter) continue;
				if (l->own[command] == 0 && l->own[c] == 0) continue; /* the original's own pair */
				l->own[c] = KP_UI_KEY_NONE;
				if (taken++ == 0) *lost = c;
			}
		}
	}
	return taken;
}

uint16_t kp_ui_layout_unbound(const KpUiKeyLayout *l)
{
	int c;
	for (c = 1; c < KP_UI_LAYOUT_COMMANDS; c++) {
		if (l->own[c] == KP_UI_KEY_NONE) return (uint16_t)c;
	}
	return 0;
}
