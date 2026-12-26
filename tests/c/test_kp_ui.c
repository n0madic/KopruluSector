/* The interface layer kp_ui (ADR 0010) on its own: the UI timer queue of timer.cpp (atlas P43) on synthetic cases and
 * the original's timer passes of an emulator run, the text engine against the original's probes, the panels and the
 * console over a replayed game against the original's captures, the keys, the selection commands, the result dialogs,
 * the game menus and the console's work over native games. The console's host and the presentation's canvas and layout
 * are tested in test_hud.c, over the interface's C host (src/kp_app/kp_hud.h) and kp_present's canvas and layout. */
#include <ctype.h>

#include "kp_test_app.h"
#include "kp_test_ui.h"
#include "kp_ids.h"
#include "kp_kpf.h"
#include "kp_start.h"
#include "kp_text.h"

#include "../../src/kp_core/ui/kp_ui_text.h"

#define TERRAN01 "missions/terran/terran01"

static const char *const UI_FILES[] = { KP_T_DATA, NULL };
static const char *const GAME_FILES[] = { KP_T_DATA, TERRAN01, NULL };

/* --- the timer queue --- */

typedef struct {
	KpUiTimers q;
	char order[512];
} Queue;

static const char *owners_of(Queue *q)
{
	int32_t order[KP_UI_TIMERS];
	int n = kp_ui_timer_order(&q->q, order, KP_UI_TIMERS), k;
	size_t at = 0;
	q->order[0] = '\0';
	for (k = 0; k < n && at < sizeof q->order; k++) {
		const KpUiTimer *t = &q->q.nodes[order[k]];
		at += (size_t)snprintf(q->order + at, sizeof q->order - at, "%s%lld/%d", k ? " " : "", (long long)t->owner, (int)t->id);
	}
	return q->order;
}

static Queue *queue(KpT *T)
{
	Queue *q = (Queue *)calloc(1, sizeof *q);
	kp_t_ok(T, q != NULL, "out of memory");
	kp_t_defer(T, free, q);
	kp_ui_timers_init(&q->q);
	return q;
}

static void set(KpT *T, Queue *q, int64_t owner, uint16_t id, uint32_t period, int callback, uint32_t now)
{
	kp_t_ok(T, kp_ui_set_timer(&q->q, owner, id, period, callback, now) == 0, "timer pool full");
}

static void timers_sort_by_due_time(KpT *T)
{
	Queue *q = queue(T);
	set(T, q, 1, 1, 100, 0, 1000); /* due 1100 */
	set(T, q, 2, 1, 50, 0, 1000);  /* due 1050 */
	set(T, q, 3, 1, 50, 0, 1000);  /* due 1050: before the equal one */
	kp_t_eq_str(T, owners_of(q), "3/1 2/1 1/1", NULL);
}

typedef struct {
	int count;
	int64_t owner[16];
	uint16_t id[16];
	int callback[16];
	uint32_t period[16];
	Queue *q;
	KpT *T;
} Fired;

static void record_fire(void *ctx, int64_t owner, uint16_t id, int callback, uint32_t period)
{
	Fired *f = (Fired *)ctx;
	if (f->count < 16) {
		f->owner[f->count] = owner;
		f->id[f->count] = id;
		f->callback[f->count] = callback;
		f->period[f->count] = period;
	}
	f->count++;
}

static void timers_fire_when_strictly_late(KpT *T)
{
	Queue *q = queue(T);
	Fired f;
	int32_t order[KP_UI_TIMERS];
	memset(&f, 0, sizeof f);
	set(T, q, 1, 7, 100, 1, 1000);
	kp_t_eq(T, kp_ui_run_timers(&q->q, 1100, record_fire, &f), 0, "lateness 0 does not fire");
	kp_t_eq(T, kp_ui_run_timers(&q->q, 1101, record_fire, &f), 1, NULL);
	kp_t_eq(T, f.owner[0], 1, NULL);
	kp_t_eq(T, f.id[0], 7, NULL);
	kp_t_eq(T, f.callback[0] != 0, 1, NULL);
	kp_t_eq(T, f.period[0], 100, NULL);
	kp_ui_timer_order(&q->q, order, KP_UI_TIMERS);
	kp_t_eq(T, q->q.nodes[order[0]].last, 1101, "the next period starts at the pass's tick: missed periods are not caught up");
}

static void delete_next(void *ctx, int64_t owner, uint16_t id, int callback, uint32_t period)
{
	Fired *f = (Fired *)ctx;
	record_fire(ctx, owner, id, callback, period);
	if (owner == 2) kp_ui_delete_timer(&f->q->q, 1, 1); /* deletes the next node: the walk stops (0x4c5ae0) */
}

static void timers_replaced_by_own_work(KpT *T)
{
	Queue *q = queue(T);
	Fired f;
	memset(&f, 0, sizeof f);
	f.q = q;
	set(T, q, 1, 1, 10, 0, 0);
	set(T, q, 2, 1, 10, 0, 0);
	kp_ui_run_timers(&q->q, 20, delete_next, &f);
	kp_t_eq(T, f.count, 1, NULL);
	kp_t_eq(T, f.owner[0], 2, NULL);
	kp_t_eq_str(T, owners_of(q), "2/1", NULL);
}

static void stale_keys(void *ctx, int64_t owner, uint16_t id, int callback, uint32_t period)
{
	Fired *f = (Fired *)ctx;
	(void)owner;
	(void)callback;
	(void)period;
	if (id == 2) {
		kp_ui_delete_timer(&f->q->q, 5, 2); /* the active queue is empty now; 5/1 waits in the fired queue */
		set(f->T, f->q, 5, 1, 100, 0, 30);
	}
}

/* SetUiTimer stores its search keys only when the active queue is not empty (0x4c5975): with an empty active queue
 * during a pass, it searches the fired queue with the keys of the search before, here the delete's 5/2, so it misses
 * the fired node of 5/1 and makes a second one. */
static void timers_stale_search_keys(KpT *T)
{
	Queue *q = queue(T);
	Fired f;
	memset(&f, 0, sizeof f);
	f.q = q;
	f.T = T;
	set(T, q, 5, 1, 10, 0, 0);
	set(T, q, 5, 2, 20, 0, 0);
	kp_ui_run_timers(&q->q, 30, stale_keys, &f);
	kp_t_eq_str(T, owners_of(q), "5/1 5/1", NULL);
}

static void timers_delete_owner(KpT *T)
{
	Queue *q = queue(T);
	uint16_t id;
	for (id = 1; id <= 3; id++) set(T, q, 4, id, 100u * id, 0, 0);
	set(T, q, 5, 1, 100, 0, 0);
	kp_ui_delete_owner_timers(&q->q, 4);
	kp_t_eq_str(T, owners_of(q), "5/1", NULL);
}

/* A golden record: ["set", owner, id, period, callback, now], ["del", owner, id], ["delall", owner]. */
static void apply(KpT *T, Queue *q, const KpJson *r)
{
	const char *op = kp_json_str(kp_json_at(r, 0), "");
	int64_t a = kp_json_int(kp_json_at(r, 1), 0), b = kp_json_int(kp_json_at(r, 2), 0);
	if (strcmp(op, "set") == 0) {
		set(T, q, a, (uint16_t)b, (uint32_t)kp_json_int(kp_json_at(r, 3), 0), kp_json_int(kp_json_at(r, 4), 0) == 1,
			(uint32_t)kp_json_int(kp_json_at(r, 5), 0));
	} else if (strcmp(op, "del") == 0) {
		kp_ui_delete_timer(&q->q, a, (uint16_t)b);
	} else if (strcmp(op, "delall") == 0) {
		kp_ui_delete_owner_timers(&q->q, a);
	}
}

typedef struct {
	KpT *T;
	Queue *q;
	const KpJson *r;
	int k, n;
	const char *name;
} Replay;

static void replay_fire(void *ctx, int64_t owner, uint16_t id, int callback, uint32_t period)
{
	Replay *p = (Replay *)ctx;
	const KpJson *want = kp_json_at(kp_json_at(p->r, 2), p->k), *defer = kp_json_at(p->r, 3);
	int i;
	(void)callback;
	(void)period;
	p->k++;
	if (!want || kp_json_int(kp_json_at(want, 0), -1) != owner || kp_json_int(kp_json_at(want, 1), -1) != id) {
		kp_t_fail(p->T, "%s record %d (tick %lld): fire %d is %lld/%d, the original's %lld/%lld", p->name, p->n,
			(long long)kp_json_int(kp_json_at(p->r, 1), 0), p->k, (long long)owner, (int)id,
			(long long)kp_json_int(kp_json_at(want, 0), -1), (long long)kp_json_int(kp_json_at(want, 1), -1));
	}
	for (i = 0; i < kp_json_len(defer); i++) {
		const KpJson *d = kp_json_at(defer, i);
		if (kp_json_int(kp_json_at(d, 0), -1) == p->k - 1) apply(p->T, p->q, kp_json_at(d, 1));
	}
}

static void timers_replay_the_original(KpT *T)
{
	const char *name = "tests/golden/oracle/ui/timers_build_terran.json";
	const KpJson *g = kp_t_golden(T, name), *cases = kp_json_get(g, "cases");
	Queue *q = queue(T);
	int64_t fires = 0;
	int n;
	for (n = 0; n < kp_json_len(cases); n++) {
		const KpJson *r = kp_json_at(cases, n);
		if (strcmp(kp_json_str(kp_json_at(r, 0), ""), "pass") == 0) {
			Replay p;
			int fired;
			p.T = T;
			p.q = q;
			p.r = r;
			p.k = 0;
			p.n = n + 1;
			p.name = name;
			fired = kp_ui_run_timers(&q->q, (uint32_t)kp_json_int(kp_json_at(r, 1), 0), replay_fire, &p);
			if (fired != kp_json_len(kp_json_at(r, 2))) {
				kp_t_fail(T, "%s record %d: %d fired, the original %d", name, n + 1, fired, kp_json_len(kp_json_at(r, 2)));
			}
			fires += fired;
		} else {
			apply(T, q, r);
		}
	}
	kp_t_eq(T, fires, kp_json_field_int(g, "fires", -1), NULL);
}

/* --- the text engine (tests/golden/oracle/ui/text_cases.json, tools/oracle/export_text_cases.py) --- */

#define SENTINEL 0xa5

/* A font of the original data's interface by its name (FNTP's order: the decoded FNT and one NUL). */
static const uint8_t *font(KpT *T, const char *name, size_t *n)
{
	static const char *const NAMES[KP_UI_FNT_FONTS] = { "font8", "font10", "font14", "font16", "font16x" };
	const KpUiData *d = &kp_t_data(T)->ui;
	int k;
	for (k = 0; k < KP_UI_FNT_FONTS; k++) {
		if (strcmp(NAMES[k], name) == 0) {
			*n = d->fonts[k].size;
			return d->fonts[k].data;
		}
	}
	kp_t_fail(T, "no font %s", name);
}

/* A TBL of the original data's interface by its file's name (STAT, NETW, GLUA, GHST, TIPS, HELP), in UTF-8. */
static const uint8_t *table(KpT *T, const char *name, size_t *n)
{
	static const char *const NAMES[KP_UI_TBLS] = { "STAT", "NETW", "GLUA", "GHST", "TIPS", "HELP" };
	const KpUiData *d = &kp_t_data(T)->ui;
	int k;
	for (k = 0; k < KP_UI_TBLS; k++) {
		if (strcmp(NAMES[k], name) == 0) {
			*n = d->tbl[k].size;
			return d->tbl[k].data;
		}
	}
	kp_t_fail(T, "no table %s", name);
}

/* Hex digits into bytes (a NUL after them); the count. */
static size_t unhex(const char *h, uint8_t *out, size_t max)
{
	size_t n = 0;
	unsigned v;
	while (h[0] && h[1] && n + 1 < max && sscanf(h, "%2x", &v) == 1) {
		out[n++] = (uint8_t)v;
		h += 2;
	}
	out[n] = 0;
	return n;
}

/* The probe's context (export_text_cases.py): pen (5, 4), clip 2..120 x ..1000, the bottom extent at the pen. */
static void setup(KpT *T, KpUiText *t, const uint8_t *f, size_t n)
{
	kp_ui_text_init(t);
	kp_t_ok(T, kp_ui_text_select_font(t, f, n) == 0, "text: not an FNT image");
	t->x = 5;
	t->y = 4;
	t->clip_left = 2;
	t->clip_right = 120;
	t->clip_bottom = 1000;
	t->ext_bottom = 4;
	t->measuring = 1;
	t->wrap = 1;
	t->row = 0;
	t->previous_row = 1;
	t->spacing = 1;
}

/* String id of a TBL section ("" past its count). */
static const uint8_t *tbl_string(const uint8_t *blob, size_t size, int64_t id)
{
	uint32_t offset;
	id %= 65536;
	if (id == 0 || size < 2) return NULL;
	if (id - 1 >= kp_le_u16(blob)) return (const uint8_t *)"";
	offset = kp_le_u16(blob + 2 * id);
	return offset < size ? blob + offset : (const uint8_t *)"";
}

static void check_value(KpT *T, int n, const char *kind, const KpJson *c, const char *what, int64_t got, int64_t want)
{
	if (got != want) {
		KpBuf b;
		kp_buf_init(&b);
		kp_json_write(&b, kp_json_at(c, 1));
		kp_t_defer(T, free, b.data);
		kp_t_fail(T, "text case %d (%s %s): %s %lld, the original's %lld", n, kind, kp_buf_text(&b), what, (long long)got, (long long)want);
	}
}

static void text_matches_the_original_probes(KpT *T)
{
	const KpJson *g, *cases;
	size_t tfgm_n, tfnt_n;
	const uint8_t *tfgm, *tfnt; /* the probes' TFNT bank: the title's rows (export_text_cases.py) */
	int n, packets = 0, tbls = 0;
	uint8_t *buf;
	if (!kp_t_ready(T, "test_kp_ui.text_matches_the_original_probes", UI_FILES)) return;
	g = kp_t_golden(T, "tests/golden/oracle/ui/text_cases.json");
	tfgm = kp_t_data_117(T)->ui.font_rows.data; /* the probes ran over 1.17's texts and fonts */
	tfgm_n = kp_t_data(T)->ui.font_rows.size;
	tfnt = kp_t_data(T)->ui.title_font_rows.data;
	tfnt_n = kp_t_data(T)->ui.title_font_rows.size;
	cases = kp_json_get(g, "cases");
	buf = (uint8_t *)malloc(1 << 16);
	kp_t_ok(T, buf != NULL, "out of memory");
	kp_t_defer(T, free, buf);
	for (n = 0; n < kp_json_len(cases); n++) {
		const KpJson *c = kp_json_at(cases, n);
		const char *kind = kp_json_str(kp_json_at(c, 0), "");
#define C(k) kp_json_int(kp_json_at(c, k), 0)
#define S(k) kp_json_str(kp_json_at(c, k), "")
#define CHECK(what, got, want) check_value(T, n + 1, kind, c, what, (int64_t)(got), (int64_t)(want))
		KpUiText t;
		size_t fn;
		const uint8_t *f;
		if (strcmp(kind, "glyph") == 0) {
			f = font(T, S(1), &fn);
			setup(T, &t, f, fn);
			CHECK("offset", kp_ui_glyph(&t, (int)C(2)), C(3));
		} else if (strcmp(kind, "width") == 0) {
			f = font(T, S(1), &fn);
			setup(T, &t, f, fn);
			t.spacing = (uint8_t)C(3);
			CHECK("width", kp_ui_char_width(&t, (int)C(2)), C(4));
		} else if (strcmp(kind, "span") == 0) {
			f = font(T, S(1), &fn);
			setup(T, &t, f, fn);
			buf[0] = (uint8_t)C(2);
			buf[1] = 'A';
			buf[2] = 0;
			CHECK("consumed", kp_ui_text_span(&t, buf, 0, 3), C(5));
			CHECK("x", t.x, C(3));
			CHECK("bottom", t.ext_bottom, C(4));
		} else if (strcmp(kind, "wrap") == 0) {
			f = font(T, S(1), &fn);
			setup(T, &t, f, fn);
			t.clip_right = (int16_t)C(3);
			unhex(S(2), buf, 1 << 16);
			CHECK("consumed", kp_ui_find_line_break(&t, buf, 0), C(4));
			CHECK("x", t.x, C(5));
		} else if (strcmp(kind, "tbl") == 0) {
			size_t sn;
			const uint8_t *sec = table(T, S(1), &sn), *text = tbl_string(sec, sn, C(2));
			f = font(T, "font10", &fn);
			setup(T, &t, f, fn);
			CHECK("consumed", kp_ui_find_line_break(&t, text ? text : (const uint8_t *)"", 0), C(3));
			CHECK("x", t.x, C(4));
			tbls++;
		} else if (strcmp(kind, "tab") == 0) {
			f = font(T, S(1), &fn);
			setup(T, &t, f, fn);
			t.x = (int32_t)C(2);
			t.clip_left = (int16_t)C(3);
			t.clip_right = 32767;
			t.wrap = (int)C(4);
			CHECK("consumed", kp_ui_find_line_break(&t, (const uint8_t *)"A\tB\nREST", 0), C(5));
			CHECK("x", t.x, C(6));
		} else if (strcmp(kind, "lines") == 0) {
			int32_t count = 0;
			size_t consumed;
			f = font(T, S(1), &fn);
			setup(T, &t, f, fn);
			t.flags = (uint8_t)C(2);
			unhex(S(3), buf, 1 << 16);
			consumed = kp_ui_layout_lines(&t, buf, 0, &count);
			CHECK("consumed", consumed, C(4));
			CHECK("lines", count, C(5));
			CHECK("x", t.x, C(6));
			CHECK("y", t.y, C(7));
			CHECK("bounds left", t.ext_left, C(8));
			CHECK("bounds top", t.ext_top, C(9));
			CHECK("bounds right", t.ext_right, C(10));
			CHECK("bounds bottom", t.ext_bottom, C(11));
		} else if (strcmp(kind, "highlight") == 0) {
			size_t len;
			f = font(T, S(1), &fn);
			setup(T, &t, f, fn);
			t.highlight = 65;
			len = unhex(S(2), buf, 1 << 16);
			kp_ui_text_span(&t, buf, 0, len);
			CHECK("x", t.x, C(3));
			CHECK("bottom", t.ext_bottom, C(4));
		} else if (strcmp(kind, "valign") == 0) {
			int32_t y = (int32_t)C(2);
			f = font(T, "font8", &fn);
			setup(T, &t, f, fn);
			t.flags = (uint8_t)C(1);
			t.clip_bottom = 31;
			t.y = (int32_t)C(3);
			kp_ui_align_vertically(&t, &y);
			CHECK("y", y, C(4));
		} else if (strcmp(kind, "colour") == 0) {
			f = font(T, "font8", &fn);
			setup(T, &t, f, fn);
			kp_ui_select_color(&t, (int)C(1));
			CHECK("row", t.row, C(2));
			CHECK("previous", t.previous_row, C(3));
		} else if (strcmp(kind, "grey") == 0) {
			f = font(T, "font8", &fn);
			setup(T, &t, f, fn);
			t.measuring = 0;
			t.row = (int)C(2);
			buf[0] = (uint8_t)C(1);
			buf[1] = 0;
			kp_ui_text_span(&t, buf, 0, 2);
			CHECK("row", t.row, C(3));
			CHECK("previous", t.previous_row, C(4));
		} else if (strcmp(kind, "packets") == 0 || strcmp(kind, "zero") == 0) {
			int w, h, pad;
			const uint8_t *data, *bank;
			size_t data_n, bank_n;
			KpUiSurface s;
			uint8_t *pixels;
			if (strcmp(kind, "packets") == 0) {
				const uint8_t *ff = font(T, S(1), &fn);
				int64_t i = 8 + 4 * (C(2) - ff[4]);
				size_t off = (size_t)ff[i] + 256 * (size_t)ff[i + 1] + 65536 * (size_t)ff[i + 2];
				w = ff[off];
				h = ff[off + 1];
				pad = (int)C(4);
				data = ff + off + 4;
				data_n = fn - off - 4;
				bank = strcmp(S(3), "TFNT") == 0 ? tfnt : tfgm;
				bank_n = strcmp(S(3), "TFNT") == 0 ? tfnt_n : tfgm_n;
				packets++;
			} else {
				size_t len;
				w = (int)C(1);
				h = (int)C(2);
				pad = (int)C(3);
				len = unhex(S(4), buf, (1 << 16) - 96);
				memset(buf + len, 1, 96);
				data = buf;
				data_n = len + 96;
				bank = tfgm;
				bank_n = tfgm_n;
			}
			f = font(T, "font8", &fn);
			setup(T, &t, f, fn);
			kp_ui_text_set_rows(&t, bank, bank_n);
			s.w = w + pad;
			s.h = h;
			pixels = (uint8_t *)malloc((size_t)s.w * (size_t)s.h + 1);
			kp_t_ok(T, pixels != NULL, "out of memory");
			memset(pixels, SENTINEL, (size_t)s.w * (size_t)s.h);
			s.pixels = pixels;
			CHECK("consumed", kp_ui_plot_glyph(&t, &s, 0, 0, data, data_n, w, h), C(6));
			CHECK("crc", kp_crc32(pixels, (size_t)s.w * (size_t)s.h), C(5));
			free(pixels);
		}
#undef C
#undef S
#undef CHECK
	}
	kp_t_eq(T, packets, 4460, NULL);
	kp_t_eq(T, tbls, 1749, NULL);
}

/* --- the vector text's glyph log and the canvas (ADR 0011, 2026-10-26) --- */

#define VT_W 160
#define VT_H 24
#define VT_BACK 0x55

/* "Hello, world" in font10 at (4, 4) of a VT_W x VT_H surface, through a text state with the log (NULL: off). */
static void vt_draw(KpUi *ui, KpUiSurface *s, KpUiGlyphLog *log)
{
	KpUiText t;
	kp_ui_text_init(&t);
	kp_ui_text_select_font(&t, ui->font_files[1], ui->font_file_sizes[1]);
	kp_ui_text_set_rows(&t, ui->game_rows, ui->game_rows_size);
	t.target = s;
	t.log = log;
	kp_ui_draw_text(&t, 4, 4, (const uint8_t *)"Hello, world");
}

static KpUiSurface vt_sized(KpT *T, int32_t w, int32_t h, uint8_t back)
{
	KpUiSurface s;
	s.w = w;
	s.h = h;
	s.pixels = (uint8_t *)malloc((size_t)w * (size_t)h);
	kp_t_ok(T, s.pixels != NULL, "out of memory");
	kp_t_defer(T, free, s.pixels);
	memset(s.pixels, back, (size_t)w * (size_t)h);
	return s;
}

static KpUiSurface vt_surface(KpT *T, uint8_t back) { return vt_sized(T, VT_W, VT_H, back); }

static void vt_canvas_free(void *p)
{
	kp_ui_canvas_free((KpUiCanvas *)p);
	free(p);
}

/* A canvas of w x h freed when the test ends. */
static KpUiCanvas *vt_canvas(KpT *T, int32_t w, int32_t h)
{
	KpUiCanvas *c = (KpUiCanvas *)calloc(1, sizeof *c);
	kp_t_ok(T, c != NULL, "out of memory");
	kp_t_defer(T, vt_canvas_free, c);
	kp_t_ok(T, kp_ui_canvas_resize(c, w, h) == 0, "out of memory");
	return c;
}

/* The HD interface's item plane: each pixel takes the item of the draw that wrote it, a frame's items number from 1,
 * a change of items alone marks the canvas changed, and the plane follows a resize. */
static void canvas_hd_items_follow_the_draws(KpT *T)
{
	KpUiCanvas *c = vt_canvas(T, 8, 4);
	KpUiCanvasItem it;
	uint16_t a, b;
	memset(&it, 0, sizeof it);
	kp_t_eq(T, kp_ui_canvas_add_item(c, &it), 0, "no items without the plane");
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	kp_ui_canvas_begin(NULL, c);
	it.frame = 7;
	a = kp_ui_canvas_add_item(c, &it);
	it.frame = 9;
	b = kp_ui_canvas_add_item(c, &it);
	kp_t_ok(T, a == 1 && b == 2 && c->items[2].frame == 9, "numbered from 1");
	kp_ui_canvas_item(c, a);
	kp_ui_canvas_fill(c, 0, 0, 4, 4, 5);
	kp_ui_canvas_item(c, b);
	kp_ui_canvas_fill(c, 2, 0, 4, 2, 6);
	kp_ui_canvas_item(c, 0);
	kp_ui_canvas_fill(c, 6, 3, 1, 1, 7);
	kp_ui_canvas_end(c);
	kp_t_ok(T, c->ids[0] == 1 && c->ids[2] == 2 && c->ids[2 * 8 + 2] == 1 && c->ids[3 * 8 + 6] == 0, "the last draw's item");
	kp_ui_canvas_begin(NULL, c);
	kp_t_eq(T, c->item_count, 0, "a new frame's items");
	kp_ui_canvas_item(c, kp_ui_canvas_add_item(c, &it));
	kp_ui_canvas_fill(c, 0, 0, 4, 4, 5); /* the same pixels, another item */
	kp_ui_canvas_item(c, 0);
	kp_ui_canvas_fill(c, 2, 0, 4, 2, 6);
	kp_ui_canvas_fill(c, 6, 3, 1, 1, 7);
	kp_t_eq(T, kp_ui_canvas_end(c), 1, "changed by the items alone");
	kp_t_ok(T, c->ids[2] == 0 && c->ids[0] == 1, "the plane updated");
	kp_t_eq(T, kp_ui_canvas_resize(c, 16, 2), 0, "resized");
	kp_t_ok(T, c->ids != NULL && c->ids_next != NULL, "the plane kept");
	kp_t_eq(T, kp_ui_canvas_hd(c, 0), 0, "plane off");
	kp_t_ok(T, c->ids == NULL, "freed");
}

static void owners_free(void *p)
{
	KpUi *ui = (KpUi *)p;
	kp_ui_image_log_free(&ui->image_log);
	free(ui);
}

/* An image of the log written by hand: its rectangle, every pixel written with value. */
static void owners_image(KpT *T, KpUi *ui, const KpUiSurface *s, int32_t frame, const int32_t r[4], uint8_t value,
	int tinted)
{
	KpUiImageLog *log = &ui->image_log;
	KpUiImage *im;
	size_t n = (size_t)r[2] * (size_t)r[3], k;
	if (log->count == log->capacity) {
		log->capacity = log->capacity ? 2 * log->capacity : 4;
		log->images = (KpUiImage *)realloc(log->images, sizeof *log->images * (size_t)log->capacity);
		kp_t_ok(T, log->images != NULL, "out of memory");
	}
	im = &log->images[log->count++];
	memset(im, 0, sizeof *im);
	im->surface = s->pixels;
	im->surface_w = s->w;
	im->surface_h = s->h;
	im->path = "dlgs\\test.grp";
	im->path_len = strlen(im->path);
	im->frame = frame;
	im->x = im->item[0] = r[0];
	im->y = im->item[1] = r[1];
	im->w = im->item[2] = r[2];
	im->h = im->item[3] = r[3];
	im->values = (uint8_t *)malloc(n);
	im->mask = (uint8_t *)malloc(n);
	im->below = (uint16_t *)malloc(n * sizeof *im->below);
	kp_t_ok(T, im->values != NULL && im->mask != NULL && im->below != NULL, "out of memory");
	memset(im->values, value, n);
	memset(im->mask, 1, n);
	for (k = 0; k < n; k++) im->below[k] = KP_UI_BELOW_WRITTEN; /* nothing known under it */
	im->tinted = tinted;
	im->serial = ++log->serial;
}

/* A freed surface's images leave the log: the next surface made may get the same pointer, and a closed dialog's
 * buttons came back as frames on the dialog opened next. */
static void image_forget_drops_a_freed_surface(KpT *T)
{
	static const int32_t BUTTON[4] = { 1, 1, 6, 3 }, FRAME[4] = { 0, 0, 8, 8 };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiSurface dialog = vt_sized(T, 8, 8, 0), other = vt_sized(T, 8, 8, 0);
	KpUiFile file;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	owners_image(T, ui, &dialog, 0, FRAME, 3, 0);
	owners_image(T, ui, &other, 0, FRAME, 3, 0);
	owners_image(T, ui, &dialog, 1, BUTTON, 5, 0);
	memset(&file, 0, sizeof file);
	kp_ui_picture(ui, dialog.pixels, 8, 8, &file);
	kp_ui_picture(ui, other.pixels, 8, 8, &file);
	kp_ui_image_forget(ui, dialog.pixels);
	kp_t_eq(T, ui->image_log.count, 1, "the dialog's images went");
	kp_t_ok(T, ui->image_log.images[0].surface == other.pixels, "the other surface's image stays");
	kp_t_eq(T, ui->image_log.picture_count, 1, "the dialog's picture went");
	kp_t_ok(T, ui->image_log.pictures[0].pixels == other.pixels, "the other picture stays");
	kp_ui_image_forget(ui, NULL);
	kp_t_eq(T, ui->image_log.count, 1, "no surface, no change");
}

/* A surface freed while an image is drawn (its drawer holds the image's pointer): the surface's images are emptied in
 * place, the open one keeps its pixels, and all of them leave the log when it ends. */
static void image_forget_while_an_image_is_open(KpT *T)
{
	static const int32_t BUTTON[4] = { 1, 1, 6, 3 }, FRAME[4] = { 0, 0, 8, 8 };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiSurface dialog = vt_sized(T, 8, 8, 0), other = vt_sized(T, 8, 8, 0);
	KpUiImage *open;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	owners_image(T, ui, &dialog, 0, FRAME, 3, 0);
	owners_image(T, ui, &other, 0, FRAME, 3, 0);
	owners_image(T, ui, &dialog, 1, BUTTON, 5, 0);
	ui->image_log.images[2].written = 1;
	open = ui->image_log.open = &ui->image_log.images[2];
	kp_ui_image_forget(ui, dialog.pixels);
	kp_t_eq(T, ui->image_log.count, 3, "the open image keeps its place");
	kp_t_ok(T, open == &ui->image_log.images[2] && open->values != NULL, "and its pixels");
	kp_t_ok(T, kp_ui_image_last(ui, dialog.pixels) == NULL, "no image of the freed surface matches");
	kp_t_ok(T, ui->image_log.images[0].surface == NULL && ui->image_log.images[0].mask == NULL, "emptied");
	kp_ui_image_end(ui, open, 0);
	kp_t_eq(T, ui->image_log.count, 1, "the freed surface's images went");
	kp_t_ok(T, ui->image_log.images[0].surface == other.pixels, "the other surface's image stays");
	kp_t_eq(T, ui->image_log.forgotten, 0, NULL);
}

/* The owners of a composed surface: a smaller image lies over a larger one whose rectangle holds it when that one was
 * drawn first or the pixel is still the smaller one's (a wireframe under its panel recorded again with the wireframe's
 * pixels), with the larger one under it; a smaller image the larger one drew over later keeps only its own pixels (a
 * frame's piece under a portrait); a tinted image takes the plain background of its rectangle; a pixel no image wrote
 * has no item. */
static void image_owners_layer_by_area(KpT *T)
{
	enum { W = 16, H = 8 };
	static const int32_t PANEL[4] = { 0, 0, 12, 8 }, WIRE[4] = { 2, 2, 4, 4 }, ICON[4] = { 12, 2, 3, 3 },
		EDGE[4] = { 7, 5, 4, 1 };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface s = vt_sized(T, W, H, 0);
	const uint16_t *owners;
	KpUiImage *panel;
	int32_t x, y;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	kp_ui_canvas_begin(NULL, c);
	owners_image(T, ui, &s, 3, EDGE, 4, 0);  /* a frame's edge, drawn over by the panel but one pixel */
	owners_image(T, ui, &s, 1, WIRE, 5, 0);  /* the wireframe ... */
	owners_image(T, ui, &s, 0, PANEL, 9, 0); /* ... the panel recorded again over it with the wireframe's pixels */
	panel = &ui->image_log.images[ui->image_log.count - 1];
	for (y = WIRE[1]; y < WIRE[1] + WIRE[3]; y++) memset(panel->values + (size_t)y * PANEL[2] + WIRE[0], 5, WIRE[2]);
	owners_image(T, ui, &s, 2, ICON, 7, 1);  /* a tinted icon over a background drawn without the log */
	for (y = 0; y < PANEL[3]; y++) memset(s.pixels + (size_t)y * W, 9, PANEL[2]);
	for (y = WIRE[1]; y < WIRE[1] + WIRE[3]; y++) memset(s.pixels + (size_t)y * W + WIRE[0], 5, WIRE[2]);
	s.pixels[3 * W + 13] = 7; /* one pixel still the icon's, one the edge's */
	s.pixels[5 * W + 8] = 4;
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_ok(T, owners != NULL, "owners");
	if (owners == NULL) return;
	kp_t_eq(T, c->item_count, 4, "an item each");
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			uint16_t id = owners[y * W + x];
			int in_wire = x >= 2 && x < 6 && y >= 2 && y < 6, in_icon = x >= 12 && x < 15 && y >= 2 && y < 5;
			int frame = y == 5 && x == 8 ? 3 : in_wire ? 1 : in_icon ? 2 : x < 12 ? 0 : -1;
			kp_t_ok(T, frame < 0 ? id == 0 : id > 0 && c->items[id].frame == frame, "(%d, %d)'s item", (int)x,
				(int)y);
		}
	}
	{
		const KpUiCanvasItem *wire = &c->items[owners[2 * W + 2]], *icon = &c->items[owners[2 * W + 12]];
		kp_t_ok(T, wire->under > 0 && c->items[wire->under].frame == 0, "the panel under the wireframe");
		kp_t_eq(T, icon->under, 0, "nothing under the icon");
		kp_t_ok(T, c->items[c->items[owners[5 * W + 8]].under].frame == 0, "the edge over the panel");
	}
}

/* The pieces of one picture (a panel carried again by partial redraws, each piece with its clip's pixels) count as one
 * image under a smaller one: a wireframe drawn after them takes the pixels of both pieces in its rectangle, and a
 * tinted frame those of its whole GRP's rectangle past the SD frame's. */
static void image_owners_pieces_and_whole_grp(KpT *T)
{
	enum { W = 16, H = 8 };
	static const int32_t PANEL[4] = { 0, 0, W, H }, WIRE[4] = { 6, 2, 4, 4 };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface s = vt_sized(T, W, H, 9);
	const uint16_t *owners;
	KpUiImage *im;
	int32_t x, y, k;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	kp_ui_canvas_begin(NULL, c);
	for (k = 0; k < 2; k++) { /* the left and the right half */
		owners_image(T, ui, &s, 0, PANEL, 9, 0);
		im = &ui->image_log.images[ui->image_log.count - 1];
		for (y = 0; y < H; y++) memset(im->mask + (size_t)y * W + (k ? 0 : W / 2), 0, W / 2);
	}
	owners_image(T, ui, &s, 1, WIRE, 5, 1); /* a tinted frame whose GRP is two pixels wider each side */
	im = &ui->image_log.images[ui->image_log.count - 1];
	for (y = 0; y < WIRE[3]; y++) memset(im->mask + (size_t)y * WIRE[2] + 1, 0, 2); /* its middle columns not drawn */
	im->canvas[0] = WIRE[0] - 2;
	im->canvas[1] = WIRE[1];
	im->canvas[2] = WIRE[2] + 4;
	im->canvas[3] = WIRE[3];
	for (y = WIRE[1]; y < WIRE[1] + WIRE[3]; y++) {
		s.pixels[y * W + WIRE[0]] = 5;
		s.pixels[y * W + WIRE[0] + 3] = 5;
	}
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_ok(T, owners != NULL, "owners");
	if (owners == NULL) return;
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			int in_grp = x >= WIRE[0] - 2 && x < WIRE[0] + WIRE[2] + 2 && y >= WIRE[1] && y < WIRE[1] + WIRE[3];
			uint16_t id = owners[y * W + x];
			kp_t_ok(T, id > 0 && c->items[id].frame == (in_grp ? 1 : 0), "(%d, %d)'s item", (int)x, (int)y);
		}
	}
	kp_t_ok(T, c->items[c->items[owners[2 * W + 7]].under].frame == 0, "the panel under the wireframe");
}

/* A dialog's background tiled from frames (kp_ui_tile_frame): the tiles drawn after the serial become one tiled image
 * per frame, a frame drawn before it stays apart, and the composed surface has an item per frame, repeating. */
static void image_tiles_make_one_image_per_frame(KpT *T)
{
	enum { W = 32, H = 16, TILE = 8 };
	static const int FRAMES[2][4] = { { 0, 1, 1, 2 }, { 3, 4, 4, 5 } };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface s = vt_sized(T, W, H, 0);
	const uint16_t *owners;
	const KpUiImage *im;
	const KpUiCanvasItem *it;
	uint32_t after;
	int32_t x, y, k, r[4];
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	r[0] = 8;
	r[1] = 0;
	r[2] = r[3] = TILE;
	owners_image(T, ui, &s, 1, r, 99, 0); /* frame 1 before the tiling (its pixels drawn over) */
	after = ui->image_log.serial;
	for (y = 0; y < 2; y++) {
		for (x = 0; x < 4; x++) {
			r[0] = x * TILE;
			r[1] = y * TILE;
			owners_image(T, ui, &s, FRAMES[y][x], r, (uint8_t)(10 + FRAMES[y][x]), 0);
			for (k = 0; k < TILE; k++) memset(s.pixels + (size_t)(y * TILE + k) * W + (size_t)x * TILE, 10 + FRAMES[y][x], TILE);
		}
	}
	kp_ui_image_tiles(ui, &s, after, TILE, TILE);
	kp_t_eq(T, ui->image_log.count, 7, "the earlier frame and one image per tiled frame");
	im = &ui->image_log.images[2];
	kp_t_ok(T, im->frame == 1 && im->tiled && im->x == 8 && im->w == 16 && im->h == TILE && im->item[0] == 8
		&& im->item[2] == TILE, "frame 1's tiles: one image over both, its item the first tile's");
	kp_t_ok(T, !ui->image_log.images[0].tiled && ui->image_log.images[0].w == TILE, "the earlier frame apart");
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_ok(T, owners != NULL, "owners");
	if (owners == NULL) return;
	kp_t_eq(T, c->item_count, 6, "an item per frame");
	it = &c->items[owners[12 * W + 20]];
	kp_t_ok(T, it->frame == 4 && it->tiled && it->x == 8 && it->w == TILE, "the second frame 4 tile: the repeating item");
	kp_t_eq(T, owners[12 * W + 12], owners[12 * W + 20], "both frame 4 tiles one item");
}

/* Plain frames on one grid (a menu button's middle drawn every 8 pixels) compose into one repeating item; one off the
 * grid and a tinted one keep their own. */
static void image_owners_merge_a_grid(KpT *T)
{
	enum { W = 40, H = 8 };
	static const int32_t R[4][4] = { { 0, 0, 8, 4 }, { 8, 0, 8, 4 }, { 4, 4, 8, 4 }, { 24, 4, 8, 4 } };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface s = vt_sized(T, W, H, 3);
	const uint16_t *owners;
	int32_t k;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	kp_ui_canvas_begin(NULL, c);
	for (k = 0; k < 4; k++) owners_image(T, ui, &s, 5, R[k], 3, k == 3);
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_ok(T, owners != NULL, "owners");
	if (owners == NULL) return;
	kp_t_eq(T, owners[0], owners[12], "the two on the grid: one item");
	kp_t_ok(T, c->items[owners[0]].tiled && c->items[owners[0]].x == 0, "repeating from the first");
	kp_t_ok(T, owners[4 * W + 4] != owners[0] && !c->items[owners[4 * W + 4]].tiled, "off the grid: its own");
	kp_t_ok(T, owners[4 * W + 24] != owners[0] && c->items[owners[4 * W + 24]].tinted, "tinted: its own");
}

/* Under an HD console piece (its item set) a pixel of the game view's layer drawn first (the placement) stays, with
 * the piece's item; without the piece the console's pixel covers it. */
static void console_keeps_the_view_layer_under_hd(KpT *T)
{
	enum { W = 4, H = 2 };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface layer = vt_sized(T, W, H, 0);
	KpUiCanvasItem it;
	uint16_t piece;
	int hd;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, free, ui);
	ui->console = vt_sized(T, W, H, 9);
	layer.pixels[1] = 4;
	memset(&it, 0, sizeof it);
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	for (hd = 0; hd < 2; hd++) {
		kp_ui_canvas_begin(NULL, c);
		kp_ui_canvas_layer(ui, c, &layer, 0, 0);
		piece = hd ? kp_ui_canvas_add_item(c, &it) : 0;
		kp_ui_canvas_item(c, piece);
		kp_ui_canvas_console(ui, c, 0, 0, 0, W);
		kp_ui_canvas_item(c, 0);
		kp_ui_canvas_end(c);
		kp_t_ok(T, c->pixels[2 * 1] == (hd ? 4 : 9) && c->pixels[2 * 1 + 1] == (hd ? KP_UI_CANVAS_OVERLAY_A : 255),
			"the layer's pixel %s", hd ? "kept" : "covered");
		kp_t_ok(T, c->ids[1] == piece && c->pixels[2 * 2] == 9 && c->ids[2] == piece, "the piece's item over both");
	}
}

/* An item drawn over another item's pixels (a dialog's button over the console) takes it as the item under it when
 * its own surface gave it none, and keeps the one its surface gave. */
static void items_over_items_lie_over_them(KpT *T)
{
	KpUiCanvas *c = vt_canvas(T, 8, 2);
	KpUiCanvasItem it;
	uint16_t console, button, icon;
	memset(&it, 0, sizeof it);
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	kp_ui_canvas_begin(NULL, c);
	console = kp_ui_canvas_add_item(c, &it);
	button = kp_ui_canvas_add_item(c, &it);
	it.under = button;
	icon = kp_ui_canvas_add_item(c, &it);
	kp_ui_canvas_item(c, console);
	kp_ui_canvas_fill(c, 0, 0, 8, 2, 5);
	kp_ui_canvas_item(c, button);
	kp_ui_canvas_fill(c, 2, 0, 4, 2, 6);
	kp_ui_canvas_item(c, icon);
	kp_ui_canvas_fill(c, 3, 0, 2, 2, 7);
	kp_ui_canvas_item(c, 0);
	kp_ui_canvas_fill(c, 7, 0, 1, 1, 8); /* no item: nothing to link */
	kp_ui_canvas_end(c);
	kp_t_eq(T, c->items[button].under, console, "the button over the console");
	kp_t_eq(T, c->items[icon].under, button, "the icon keeps its surface's");
	kp_t_eq(T, c->items[console].under, 0, "the console over nothing");
}

/* A blit carrying its source's images with the log full: the source, the oldest image, is dropped for the new one,
 * and the carry stops there (the source is not read past the log: ASan) with the log under its limit. */
static void image_blit_with_a_full_log(KpT *T)
{
	static const int32_t R[4] = { 0, 0, 2, 2 };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiSurface src = vt_sized(T, 4, 4, 3), dst = vt_sized(T, 4, 4, 0), other = vt_sized(T, 4, 4, 0);
	int32_t rect[4] = { 0, 0, 2, 2 }, k;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	owners_image(T, ui, &src, 0, R, 3, 0); /* the source's image, the oldest */
	for (k = 1; k < KP_UI_IMAGES_MAX; k++) owners_image(T, ui, &other, k, R, 1, 0);
	kp_t_eq(T, ui->image_log.count, KP_UI_IMAGES_MAX, "the log full");
	kp_ui_image_blit(ui, &src, &dst, 0, 0, rect, 0);
	kp_t_eq(T, ui->image_log.count, KP_UI_IMAGES_MAX - 1, "the source dropped, nothing carried");
	kp_t_ok(T, kp_ui_image_last(ui, dst.pixels) == NULL && kp_ui_image_last(ui, src.pixels) == NULL, "no image of either");
}

/* The latest image of a path on surface s: its index in the log, -1 none. */
static int32_t image_of(const KpUi *ui, const KpUiSurface *s, const char *path)
{
	int32_t k;
	for (k = ui->image_log.count - 1; k >= 0; k--) {
		const KpUiImage *im = &ui->image_log.images[k];
		if (im->surface == s->pixels && im->path_len == strlen(path) && memcmp(im->path, path, im->path_len) == 0) {
			return k;
		}
	}
	return -1;
}

/* What the owners of s (composed now) give as lying under the picture's pixels: the background's values (known), or
 * nothing known; the picture's keyed pixel, which it does not write, is the background's (nothing known under it),
 * which the picture's item may take lying over it (KP_UI_BELOW_UNDER). */
static void check_below(KpT *T, KpUi *ui, KpUiCanvas *c, const KpUiSurface *s, const uint8_t *back, int known,
	const char *what)
{
	enum { W = 8, H = 4, PX = 2, PY = 1, PW = 4, PH = 2 };
	int32_t x, y;
	kp_ui_canvas_begin(NULL, c);
	kp_t_ok(T, kp_ui_image_owners(ui, c, s, s->pixels, NULL, 0, 0) != NULL, "%s: owners", what);
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			int pic = x >= PX && y >= PY && x < PX + PW && y < PY + PH, keyed = x == PX && y == PY;
			uint16_t want = pic && known && !keyed ? (uint16_t)(KP_UI_BELOW_KNOWN | back[y * W + x]) : 0, got;
			got = ui->image_log.below[y * W + x];
			if (keyed) got &= (uint16_t)~KP_UI_BELOW_UNDER;
			kp_t_eq(T, got, want, "%s: under (%d, %d)", what, (int)x, (int)y);
		}
	}
}

/* What lay under a picture's pixels (KpUiImage.below, KpUiCanvas.below): StarCraft: Remastered draws a picture's HD
 * art over what lies beneath it, so its translucent texels show the background, not the picture's own SD pixel (the
 * briefing's TutBtn.pcx over its background showed its own SD through 4,368 pixels). A picture blitted over a
 * background picture keeps the background's values; drawn again in pieces (a partial repaint: the background's piece
 * first) it keeps them, and the background's piece knows nothing under it, not the picture it was drawn over; a blit
 * carries them; the canvas composes them with the pixels' items; a fill before the picture leaves nothing known, until
 * a repaint draws the background's piece under the picture's (the episode's pHist.pcx corners showed their SD). */
static void pictures_keep_what_lay_under_them(KpT *T)
{
	enum { W = 8, H = 4, PX = 2, PY = 1, PW = 4, PH = 2 };
	static const int16_t BACK[4] = { 0, 0, W - 1, H - 1 }, PIC[4] = { 0, 0, PW - 1, PH - 1 };
	static const int16_t BACK_PIECE[4] = { PX, PY, PX + 1, PY + PH - 1 }, PIC_PIECE[4] = { 0, 0, 1, PH - 1 };
	static const int32_t ALL[4] = { 0, 0, W, H };
	static const char BACK_PATH[] = "glue\\PalCs\\Backgnd.pcx", PIC_PATH[] = "glue\\campaign\\pHist.pcx";
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface s = vt_sized(T, W, H, 0), back = vt_sized(T, W, H, 0), pic = vt_sized(T, PW, PH, 3);
	KpUiSurface copy = vt_sized(T, W, H, 0);
	KpUiFile back_file, pic_file;
	const KpUiImage *im;
	int32_t k, x, y;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	ui->text.target = &s;
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	for (k = 0; k < W * H; k++) back.pixels[k] = (uint8_t)(10 + k);
	pic.pixels[0] = 0; /* keyed: not written */
	memset(&back_file, 0, sizeof back_file);
	memset(&pic_file, 0, sizeof pic_file);
	back_file.path = BACK_PATH;
	back_file.path_len = strlen(BACK_PATH);
	pic_file.path = PIC_PATH;
	pic_file.path_len = strlen(PIC_PATH);
	kp_ui_picture(ui, back.pixels, W, H, &back_file);
	kp_ui_picture(ui, pic.pixels, PW, PH, &pic_file);
	kp_ui_blit_opaque(ui, 0, 0, back.pixels, W, H, BACK);
	kp_ui_blit_transparent(ui, PX, PY, pic.pixels, PW, PH, PIC);
	kp_t_eq(T, ui->image_log.count, 2, "the background and the picture");
	check_below(T, ui, c, &s, back.pixels, 1, "the picture over the background");
	kp_t_eq(T, ui->image_log.below[PY * W + PX], KP_UI_BELOW_UNDER, "the keyed pixel the picture's item took: the background's");
	/* the canvas: the dialog's pixels with their items and what lay under them */
	ui->controls[0].bitmap = s;
	kp_ui_canvas_begin(NULL, c);
	kp_ui_canvas_dialog(ui, c, 0, 0, 0);
	kp_ui_canvas_end(c);
	for (k = 0; k < W * H; k++) {
		kp_t_eq(T, c->below[k], ui->image_log.below[k], "the canvas's plane at (%d, %d)", (int)(k % W), (int)(k / W));
	}
	kp_t_eq(T, c->below[(PY + 1) * W + PX + 1], KP_UI_BELOW_KNOWN | back.pixels[(PY + 1) * W + PX + 1], "the background's");
	/* a partial repaint: the background's piece, then the picture's */
	kp_ui_blit_opaque(ui, PX, PY, back.pixels, W, H, BACK_PIECE);
	k = image_of(ui, &s, BACK_PATH);
	kp_t_ok(T, k >= 0 && ui->image_log.images[k].w == 2, "the background's piece");
	if (k < 0) return;
	im = &ui->image_log.images[k];
	for (y = 0; y < PH; y++) {
		for (x = 0; x < 2; x++) {
			kp_t_eq(T, im->below[y * im->w + x], KP_UI_BELOW_WRITTEN, "nothing under the background's piece (%d, %d), not the picture",
				(int)x, (int)y);
		}
	}
	kp_ui_blit_transparent(ui, PX, PY, pic.pixels, PW, PH, PIC_PIECE);
	check_below(T, ui, c, &s, back.pixels, 1, "the picture drawn again in pieces");
	/* a blit carries them */
	memcpy(copy.pixels, s.pixels, (size_t)W * H);
	kp_ui_image_blit(ui, &s, &copy, 0, 0, ALL, 0);
	check_below(T, ui, c, &copy, back.pixels, 1, "carried");
	/* a fill under the picture drawn again: nothing known under it */
	kp_ui_fill_rect(ui, PX, PY, PW, PH, 7);
	kp_ui_blit_transparent(ui, PX, PY, pic.pixels, PW, PH, PIC);
	kp_t_ok(T, (k = image_of(ui, &s, PIC_PATH)) >= 0, "the picture");
	if (k < 0) return;
	im = &ui->image_log.images[k];
	for (k = 0; k < PW * PH; k++) {
		kp_t_eq(T, im->below[k], k == 0 ? 0 : KP_UI_BELOW_WRITTEN, "nothing known under the picture over the fill (%d)", (int)k);
	}
	/* one repaint: the background's piece lies under the picture's, not what lay under the picture before it */
	ui->image_log.repaint = ui->image_log.serial + 1;
	kp_ui_blit_opaque(ui, PX, PY, back.pixels, W, H, BACK_PIECE);
	kp_ui_blit_transparent(ui, PX, PY, pic.pixels, PW, PH, PIC_PIECE);
	ui->image_log.repaint = 0;
	kp_t_ok(T, (k = image_of(ui, &s, PIC_PATH)) >= 0 && ui->image_log.images[k].w == 2, "the picture's piece");
	if (k < 0) return;
	im = &ui->image_log.images[k];
	for (y = 0; y < PH; y++) {
		for (x = 0; x < 2; x++) {
			uint16_t want = x == 0 && y == 0 ? 0
				: (uint16_t)(KP_UI_BELOW_WRITTEN | KP_UI_BELOW_KNOWN | back.pixels[(PY + y) * W + PX + x]);
			kp_t_eq(T, im->below[y * im->w + x], want, "the background's piece under the picture's (%d, %d)", (int)x, (int)y);
		}
	}
	kp_ui_image_forget(ui, s.pixels);
	kp_ui_image_forget(ui, copy.pixels);
}

/* A popup's background (the episode's pHist.pcx) is drawn on the popup's own bitmap, with nothing under it, and the
 * bitmap composited over its screen keyed (BlitDialogToScreen 0x4c5630): what lay under the background's pixels is the
 * screen's. Over a fill nothing is known; the screen's background piece drawn in the same present
 * (KpUiImageLog.repaint) lies under the background composited again, not what lay under its earlier copy (pHist's
 * bottom corners showed their own SD through the HD art's). */
static void popups_lie_over_their_screen(KpT *T)
{
	enum { W = 8, H = 4, PX = 2, PY = 1, PW = 4, PH = 2 };
	static const int16_t BACK_PIECE[4] = { PX, PY, PX + 1, PY + PH - 1 }, PIC[4] = { 0, 0, PW - 1, PH - 1 };
	static const int16_t POPUP[4] = { PX, PY, PX + PW - 1, PY + PH - 1 };
	static const char BACK_PATH[] = "glue\\PalCs\\Backgnd.pcx", PIC_PATH[] = "glue\\campaign\\pHist.pcx";
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiSurface s = vt_sized(T, W, H, 0), back = vt_sized(T, W, H, 0), popup = vt_sized(T, PW, PH, 0);
	KpUiSurface pic = vt_sized(T, PW, PH, 3);
	KpUiFile back_file, pic_file;
	const KpUiImage *im;
	int32_t round, k, x, y;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	for (k = 0; k < W * H; k++) back.pixels[k] = (uint8_t)(10 + k);
	memset(&back_file, 0, sizeof back_file);
	memset(&pic_file, 0, sizeof pic_file);
	back_file.path = BACK_PATH;
	back_file.path_len = strlen(BACK_PATH);
	pic_file.path = PIC_PATH;
	pic_file.path_len = strlen(PIC_PATH);
	kp_ui_picture(ui, back.pixels, W, H, &back_file);
	kp_ui_picture(ui, pic.pixels, PW, PH, &pic_file);
	ui->text.target = &s;
	kp_ui_fill_rect(ui, PX, PY, PW, PH, 7);
	for (round = 0; round < 2; round++) { /* two presents: the second repaints the screen's background piece */
		ui->image_log.repaint = ui->image_log.serial + 1;
		ui->text.target = &s;
		if (round == 1) kp_ui_blit_opaque(ui, PX, PY, back.pixels, W, H, BACK_PIECE);
		ui->text.target = &popup;
		kp_ui_blit_transparent(ui, 0, 0, pic.pixels, PW, PH, PIC);
		ui->text.target = &s;
		kp_ui_blit_clipped(ui, popup.pixels, PW, PH, 0, 0, POPUP, KP_UI_TRANSPARENT);
		ui->image_log.repaint = 0;
		kp_t_ok(T, (k = image_of(ui, &s, PIC_PATH)) >= 0, "present %d: the popup's background over the screen", (int)round);
		if (k < 0) return;
		im = &ui->image_log.images[k];
		for (y = 0; y < PH; y++) {
			for (x = 0; x < PW; x++) {
				uint16_t want = KP_UI_BELOW_WRITTEN;
				if (round == 1 && x < 2) want |= (uint16_t)(KP_UI_BELOW_KNOWN | back.pixels[(PY + y) * W + PX + x]);
				kp_t_eq(T, im->below[y * im->w + x], want, "present %d: under (%d, %d)", (int)round, (int)x, (int)y);
			}
		}
	}
	kp_ui_image_forget(ui, s.pixels);
	kp_ui_image_forget(ui, popup.pixels);
}

enum { NP_W = 640, NP_H = 480, NP_SCREEN = 0, NP_LABEL = 1, NP_POPUP = 2, NP_BACK = 5, NP_TEXT = 6, NP_PANEL = 7 };
enum { NP_TEXT_X = 150, NP_TEXT_Y = 150, NP_NESTED = 0x8000000 };

static void np_screen_draw(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4])
{
	KpUiSurface *t = ui->text.target;
	int32_t i, j;
	(void)c;
	(void)x;
	(void)y;
	for (j = clip[1]; j <= clip[3]; j++) {
		for (i = clip[0]; i <= clip[2]; i++) t->pixels[j * t->w + i] = NP_BACK;
	}
}

/* As a control's text does (DrawFlcButtonText 0x4c8650): plotted whole, wherever the repaint's rectangle lies. */
static void np_label_draw(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4])
{
	KpUiSurface *t = ui->text.target;
	(void)c;
	(void)x;
	(void)y;
	(void)clip;
	t->pixels[NP_TEXT_Y * t->w + NP_TEXT_X] = NP_TEXT;
}

/* A popup composited into its screen's bitmap (the episode's history over the campaign's menu): the canvas shows the
 * whole bitmap, so a repaint that touches a control under the popup (a rectangle of the popup's own buttons, the
 * episode button's large one) leaves its text, plotted whole, under the popup's pixels too. A screen without a popup
 * repaints only its rectangles; a popup with nothing to repaint draws nothing. */
static void popups_cover_text_plotted_past_a_repaint(KpT *T)
{
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiSurface screen = vt_sized(T, NP_W, NP_H, 0), panel = vt_sized(T, 200, 200, NP_PANEL);
	KpUiControl *s, *l, *p;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, free, ui);
	s = &ui->controls[NP_SCREEN];
	l = &ui->controls[NP_LABEL];
	p = &ui->controls[NP_POPUP];
	s->flags = l->flags = KP_UI_VISIBLE;
	s->right = NP_W - 1;
	s->bottom = NP_H - 1;
	s->bitmap = screen;
	s->draw = np_screen_draw;
	s->child = NP_LABEL;
	s->next = -1;
	l->right = 200;
	l->bottom = 200;
	l->draw = np_label_draw;
	l->next = -1;
	p->flags = KP_UI_VISIBLE | NP_NESTED;
	p->left = 100;
	p->top = 100;
	p->right = 299;
	p->bottom = 299;
	p->bitmap = panel;
	p->child = -1;
	p->next = NP_SCREEN;
	ui->open = NP_POPUP;
	kp_ui_add_dirty_rect(ui, 0, 0, NP_W - 1, NP_H - 1);
	kp_ui_present(ui);
	kp_t_eq(T, screen.pixels[NP_TEXT_Y * NP_W + NP_TEXT_X], NP_PANEL, "the whole screen painted: the popup over the text");
	kp_t_eq(T, screen.pixels[0], NP_BACK, "the screen's background");
	kp_t_eq(T, kp_ui_present(ui), 0, "nothing to repaint: nothing drawn");
	kp_ui_add_dirty_rect(ui, 0, 0, 15, 15); /* touches the label, far from its text and the popup */
	kp_ui_present(ui);
	kp_t_eq(T, screen.pixels[NP_TEXT_Y * NP_W + NP_TEXT_X], NP_PANEL, "a small repaint: the popup still over the text");
	ui->open = NP_SCREEN;
	screen.pixels[300 * NP_W + 300] = NP_TEXT; /* outside what the next repaint covers */
	kp_ui_add_dirty_rect(ui, 0, 0, 15, 15);
	kp_ui_present(ui);
	kp_t_eq(T, screen.pixels[300 * NP_W + 300], NP_TEXT, "no popup: only the rectangles repainted");
}

/* A flic button's overlay (kp_ui_image_movie) is an image of its movie's file and frame: a picture drawn over it later
 * lies over the movie's pixels (the episode's history panel, whose HD corners are transparent, over the episode
 * buttons' movies showed its own SD there); the images under it lose the pixels it wrote, and keyed, its index 0
 * writes nothing. Without the movie's file its pixels are no image's. */
static void movie_frames_are_images(KpT *T)
{
	enum { W = 8, H = 4, MW = 4, MH = 2, MX = 1, MY = 1, PX = 2 };
	static const int32_t ALL[4] = { 0, 0, W, H }, MOVIE[4] = { MX, MY, MX + MW, MY + MH }, ITEM[4] = { MX, MY, MW, MH };
	static const int16_t PIC[4] = { 0, 0, MW - 1, MH - 1 };
	static const char MOVIE_PATH[] = "glue\\campaign\\terr.smk", PIC_PATH[] = "glue\\campaign\\pHist.pcx";
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface s = vt_sized(T, W, H, 5), frame = vt_sized(T, MW, MH, 7), pic = vt_sized(T, MW, MH, 3);
	KpUiVideo v;
	KpUiFile pic_file;
	const KpUiImage *im;
	int32_t i, j, k;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	ui->text.target = &s;
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	owners_image(T, ui, &s, 0, ALL, 5, 0); /* the background */
	frame.pixels[0] = 0; /* keyed: not written */
	for (j = 0; j < MH; j++) {
		for (i = 0; i < MW; i++) {
			if (frame.pixels[j * MW + i] != 0) s.pixels[(MY + j) * W + MX + i] = frame.pixels[j * MW + i];
		}
	}
	memset(&v, 0, sizeof v);
	v.path = MOVIE_PATH;
	v.path_len = strlen(MOVIE_PATH);
	v.shown = 4;
	kp_ui_image_movie(ui, &v, &s, ITEM, MOVIE, &frame, 0, 0);
	k = image_of(ui, &s, MOVIE_PATH);
	kp_t_ok(T, k >= 0, "the movie's image");
	if (k < 0) return;
	im = &ui->image_log.images[k];
	kp_t_ok(T, im->frame == 4 && memcmp(im->item, ITEM, sizeof ITEM) == 0, "its frame %d and item", (int)im->frame);
	kp_t_ok(T, im->mask[0] == 0 && im->mask[1] == KP_UI_IMAGE_PIXEL, "its keyed pixel not written");
	kp_t_eq(T, im->below[1], KP_UI_BELOW_WRITTEN | KP_UI_BELOW_KNOWN | 5, "the background under it");
	im = &ui->image_log.images[0];
	kp_t_ok(T, im->mask[MY * W + MX] == KP_UI_IMAGE_PIXEL && im->mask[MY * W + MX + 1] == 0, "the background lost its pixels");
	/* a picture over the movie and past it */
	memset(&pic_file, 0, sizeof pic_file);
	pic_file.path = PIC_PATH;
	pic_file.path_len = strlen(PIC_PATH);
	kp_ui_picture(ui, pic.pixels, MW, MH, &pic_file);
	kp_ui_blit_opaque(ui, PX, MY, pic.pixels, MW, MH, PIC);
	kp_ui_canvas_begin(NULL, c);
	kp_t_ok(T, kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0) != NULL, "owners");
	for (i = PX; i < PX + MW; i++) {
		uint16_t want = (uint16_t)(KP_UI_BELOW_KNOWN | (i < MX + MW ? 7 : 5));
		kp_t_eq(T, ui->image_log.below[MY * W + i], want, "under the picture at (%d, %d)", (int)i, MY);
	}
	/* without the movie's file: no image, its pixels taken from the images */
	v.path = NULL;
	v.path_len = 0;
	k = ui->image_log.count;
	kp_ui_image_movie(ui, &v, &s, ITEM, MOVIE, NULL, 0, 0);
	kp_t_ok(T, ui->image_log.count <= k && image_of(ui, &s, MOVIE_PATH) < 0, "no movie's image");
	k = image_of(ui, &s, PIC_PATH);
	kp_t_ok(T, k >= 0 && ui->image_log.images[k].mask[0] == 0 && ui->image_log.images[k].mask[MW - 1] == KP_UI_IMAGE_PIXEL,
		"the picture lost the pixels it drew over");
	kp_ui_image_forget(ui, s.pixels);
}

/* A theme frame (DrawThemeFrame 0x4c3d60: the image begun, the frame blitted inside it) lies over what lay under it, as
 * a blit's picture does: the images under it lose its pixels only at its end, once it found what lay under them, and
 * keep what lay under those pixels (a plain erase in the draw left a dialog's frames with nothing known under them,
 * their translucent HD texels over their own SD). */
static void theme_frames_lie_over_what_lay_under_them(KpT *T)
{
	enum { W = 8, H = 4, FX = 2, FY = 1, FW = 4, FH = 2 };
	static const int16_t BACK[4] = { 0, 0, W - 1, H - 1 }, FRAME[4] = { FX, FY, FX + FW - 1, FY + FH - 1 };
	static const char BACK_PATH[] = "glue\\PalNl\\Backgnd.pcx", GRP_PATH[] = "dlgs\\terran.grp";
	static const uint8_t GRP_BYTES[8] = { 1, 0, FW, 0, FH, 0, 0, 0 }; /* a file the log knows by its bytes */
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiSurface s = vt_sized(T, W, H, 0), back = vt_sized(T, W, H, 0), frame = vt_sized(T, FW, FH, 3);
	KpUiFile back_file, grp;
	KpUiImage *open;
	const KpUiImage *im;
	int32_t k, x, y;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	ui->text.target = &s;
	for (k = 0; k < W * H; k++) back.pixels[k] = (uint8_t)(10 + k);
	frame.pixels[0] = 0; /* keyed: not written */
	memset(&back_file, 0, sizeof back_file);
	back_file.path = BACK_PATH;
	back_file.path_len = strlen(BACK_PATH);
	kp_ui_picture(ui, back.pixels, W, H, &back_file);
	kp_ui_blit_opaque(ui, 0, 0, back.pixels, W, H, BACK);
	memset(&grp, 0, sizeof grp);
	grp.path = GRP_PATH;
	grp.path_len = strlen(GRP_PATH);
	grp.data = GRP_BYTES;
	grp.size = sizeof GRP_BYTES;
	ui->grps = &grp;
	ui->grp_count = 1;
	open = kp_ui_image_begin(ui, GRP_BYTES, 0, FX, FY, FW, FH);
	kp_t_ok(T, open != NULL, "the frame's image");
	if (open == NULL) return;
	kp_ui_blit_clipped(ui, frame.pixels, FW, FH, 0, 0, FRAME, KP_UI_TRANSPARENT);
	kp_ui_image_end(ui, open, 0);
	kp_t_ok(T, (k = image_of(ui, &s, GRP_PATH)) >= 0, "the frame's image kept");
	if (k < 0) return;
	im = &ui->image_log.images[k];
	for (y = 0; y < FH; y++) {
		for (x = 0; x < FW; x++) {
			uint16_t want = x == 0 && y == 0 ? 0
				: (uint16_t)(KP_UI_BELOW_WRITTEN | KP_UI_BELOW_KNOWN | back.pixels[(FY + y) * W + FX + x]);
			kp_t_eq(T, im->below[y * FW + x], want, "the background under the frame's (%d, %d)", (int)x, (int)y);
		}
	}
	kp_t_ok(T, (k = image_of(ui, &s, BACK_PATH)) >= 0, "the background's image");
	if (k < 0) return;
	im = &ui->image_log.images[k];
	for (y = 0; y < FH; y++) {
		for (x = 0; x < FW; x++) {
			int32_t at = (FY + y) * W + FX + x;
			int keyed = x == 0 && y == 0;
			kp_t_eq(T, im->mask[at], keyed ? KP_UI_IMAGE_PIXEL : 0, "the background's pixel (%d, %d) the frame took", (int)x, (int)y);
			kp_t_eq(T, im->below[at], KP_UI_BELOW_WRITTEN, "what lay under the background (%d, %d) kept", (int)x, (int)y);
		}
	}
	kp_ui_image_forget(ui, s.pixels);
}

/* A keyed blit carrying its source's images (a popup's bitmap over its screen, BlitDialogToScreen 0x4c5630) leaves the
 * target's pixels under its source's index 0 to the target's images, also where the source's image wrote that 0 (a
 * picture drawn opaque on the popup): the copy took the screen's pixel there, with the screen's SD colour as what lay
 * under its transparent HD texel instead of the screen's HD art. */
static void keyed_blits_leave_the_pixels_they_skip(KpT *T)
{
	enum { W = 8, H = 4, PX = 2, PY = 1, PW = 4, PH = 2 };
	static const int16_t BACK[4] = { 0, 0, W - 1, H - 1 }, PIC[4] = { 0, 0, PW - 1, PH - 1 };
	static const int16_t POPUP[4] = { PX, PY, PX + PW - 1, PY + PH - 1 };
	static const char BACK_PATH[] = "glue\\PalCs\\Backgnd.pcx", PIC_PATH[] = "glue\\campaign\\pHist.pcx";
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface s = vt_sized(T, W, H, 0), back = vt_sized(T, W, H, 0), popup = vt_sized(T, PW, PH, 0);
	KpUiSurface pic = vt_sized(T, PW, PH, 3);
	KpUiFile back_file, pic_file;
	const uint16_t *owners;
	int32_t k, b;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	for (k = 0; k < W * H; k++) back.pixels[k] = (uint8_t)(10 + k);
	pic.pixels[0] = 0; /* drawn opaque: the picture's 0 */
	memset(&back_file, 0, sizeof back_file);
	memset(&pic_file, 0, sizeof pic_file);
	back_file.path = BACK_PATH;
	back_file.path_len = strlen(BACK_PATH);
	pic_file.path = PIC_PATH;
	pic_file.path_len = strlen(PIC_PATH);
	kp_ui_picture(ui, back.pixels, W, H, &back_file);
	kp_ui_picture(ui, pic.pixels, PW, PH, &pic_file);
	ui->text.target = &s;
	kp_ui_blit_opaque(ui, 0, 0, back.pixels, W, H, BACK);
	ui->text.target = &popup;
	kp_ui_blit_opaque(ui, 0, 0, pic.pixels, PW, PH, PIC);
	ui->text.target = &s;
	kp_ui_blit_clipped(ui, popup.pixels, PW, PH, 0, 0, POPUP, KP_UI_TRANSPARENT);
	kp_t_ok(T, (k = image_of(ui, &s, PIC_PATH)) >= 0, "the popup's picture carried");
	if (k < 0) return;
	kp_t_eq(T, ui->image_log.images[k].mask[0], 0, "the copy left the pixel its 0 did not write");
	kp_t_eq(T, ui->image_log.images[k].mask[1], KP_UI_IMAGE_PIXEL, "and took the others");
	kp_t_ok(T, (b = image_of(ui, &s, BACK_PATH)) >= 0 && ui->image_log.images[b].mask[PY * W + PX] == KP_UI_IMAGE_PIXEL,
		"the screen's picture kept it");
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_ok(T, owners != NULL, "owners");
	if (owners == NULL) return;
	kp_t_ok(T, owners[PY * W + PX + 1] != 0 && owners[PY * W + PX + 1] != owners[0], "the copy's pixel");
	/* the copy's item lies over the screen's picture there: its HD art under the copy's, not an SD colour */
	kp_t_eq(T, owners[PY * W + PX], owners[PY * W + PX + 1], "the copy's item over the screen's picture's pixel");
	kp_t_eq(T, ui->image_log.below[PY * W + PX], KP_UI_BELOW_UNDER, "the screen's picture's pixel under it");
	kp_ui_image_forget(ui, s.pixels);
	kp_ui_image_forget(ui, popup.pixels);
}

/* An image whose pixels all lie under glyphs of the original font stays in the log: they are still the image's under
 * the glyphs, which the vector text gives back to it (it was dropped as drawn over, its pixels SD from then on). */
static void images_under_glyphs_stay(KpT *T)
{
	enum { W = 8, H = 4 };
	static const int32_t STRIP[4] = { 0, 0, 2, 1 }, OFFSETS[2] = { 0, 1 };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface s = vt_sized(T, W, H, 4);
	uint8_t copy[W * H], vector[W * H];
	const uint16_t *owners;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	owners_image(T, ui, &s, 1, STRIP, 5, 0);
	kp_ui_image_text(ui, &s, OFFSETS, 2);
	s.pixels[0] = s.pixels[1] = 9; /* the glyphs' */
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_eq(T, ui->image_log.count, 1, "the image under the bitmap glyphs kept");
	kp_t_ok(T, owners != NULL && owners[0] == 0 && owners[1] == 0, "its pixels the glyphs'");
	memcpy(copy, s.pixels, sizeof copy); /* the vector text's copy: what lay under its glyphs */
	memset(vector, 0, sizeof vector);
	copy[0] = copy[1] = 5;
	vector[0] = vector[1] = 1;
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &s, copy, vector, 0, 0);
	kp_t_ok(T, owners != NULL && owners[0] != 0 && owners[1] != 0, "the vector text gives them back");
}

/* The audit's plane (KpUiCanvas.hd_plain) is the canvas's size while the item planes are on: the planes off or a
 * resize free it and a frame begun makes it again (a canvas grown with the planes off wrote past it). */
static void audit_plane_follows_the_canvas(KpT *T)
{
	KpUiCanvas *c = vt_canvas(T, 8, 4);
	c->hd_audit = 1;
	kp_ui_canvas_begin(NULL, c);
	kp_t_ok(T, c->hd_plain == NULL, "none without the item planes");
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "planes on");
	kp_ui_canvas_begin(NULL, c);
	kp_t_ok(T, c->hd_plain != NULL && c->hd_plain_size == 8 * 4, "the canvas's size");
	kp_t_eq(T, kp_ui_canvas_hd(c, 0), 0, "planes off");
	kp_t_ok(T, c->hd_plain == NULL && c->hd_plain_size == 0, "freed with them");
	kp_t_eq(T, kp_ui_canvas_resize(c, 16, 8), 0, "grown");
	kp_ui_canvas_begin(NULL, c);
	kp_ui_canvas_fill(c, 0, 0, 16, 8, 5); /* every pixel written (ASan: none past the plane) */
	kp_t_ok(T, c->hd_plain == NULL, "none while the planes are off");
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "planes on");
	kp_ui_canvas_begin(NULL, c);
	kp_t_eq(T, (int)c->hd_plain_size, 16 * 8, "made at the new size");
	kp_t_eq(T, kp_ui_canvas_resize(c, 4, 2), 0, "shrunk");
	kp_t_ok(T, c->hd_plain == NULL, "a resize frees it");
	kp_ui_canvas_begin(NULL, c);
	kp_ui_canvas_fill(c, 0, 0, 4, 2, 5);
	kp_t_eq(T, (int)c->hd_plain_size, 4 * 2, "made again");
	c->hd_audit = 0;
	kp_ui_canvas_begin(NULL, c);
	kp_t_ok(T, c->hd_plain == NULL, "none without the audit");
}

/* A fixed screen with its margins (kp_ui_canvas_screen) takes its dialog's owners once: its items are added once, the
 * development checks count its pixels drawn outside the log once; a margin pixel is black, opaque, with no item. */
static void screens_take_their_owners_once(KpT *T)
{
	enum { W = 8, H = 4, X = 2, CW = W + 2 * X };
	static const int32_t ALL[4] = { 0, 0, W, H };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, CW, H);
	KpUiSurface s = vt_sized(T, W, H, 5);
	int32_t items, unlogged, x, y;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	c->hd_audit = 1;
	owners_image(T, ui, &s, 1, ALL, 5, 0);
	s.pixels[W + 3] = 6; /* a draw outside the log */
	ui->controls[0].bitmap = s;
	kp_ui_canvas_begin(NULL, c);
	kp_ui_canvas_dialog(ui, c, 0, X, 0);
	kp_ui_canvas_end(c);
	items = c->item_count;
	unlogged = c->hd_unlogged;
	kp_t_ok(T, items > 0 && unlogged == 1, "the dialog alone: %d items, %d drawn outside the log", (int)items, (int)unlogged);
	kp_ui_canvas_begin(NULL, c);
	kp_ui_canvas_screen(ui, c, 0, X, 0);
	kp_ui_canvas_end(c);
	kp_t_eq(T, c->item_count, items, "the items once");
	kp_t_eq(T, c->hd_unlogged, unlogged, "counted once");
	kp_t_ok(T, c->ids[X] != 0 && c->ids[X + W - 1] != 0, "the screen's items");
	for (y = 0; y < H; y++) {
		for (x = 0; x < CW; x++) {
			const uint8_t *p = c->pixels + 2 * ((size_t)y * CW + (size_t)x);
			if (x >= X && x < X + W) continue;
			kp_t_ok(T, p[0] == 0 && p[1] == 255 && c->ids[(size_t)y * CW + (size_t)x] == 0,
				"margin (%d, %d): index %d, alpha %d, item %d", (int)x, (int)y, p[0], p[1],
				c->ids[(size_t)y * CW + (size_t)x]);
		}
	}
}

/* A pixel an image wrote stops being the image's once a draw outside the images writes it, even with the image's own
 * value (the minimap's pings under its terrain drawn again, a wireframe under its panel's fill): a fill takes its
 * rectangle, a keyed blit only its source's non-zero pixels; an image left with no pixel goes. */
static void plain_draws_erase_images(KpT *T)
{
	enum { W = 8, H = 4 };
	static const int32_t ALL[4] = { 0, 0, W, H }, LEFT[4] = { 0, 0, 4, 4 };
	static const int16_t SRC[4] = { 0, 0, 1, 1 };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface s = vt_sized(T, W, H, 5), key = vt_sized(T, 2, 2, 5);
	const uint16_t *owners;
	int32_t x, y;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	ui->text.target = &s;
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	owners_image(T, ui, &s, 1, ALL, 5, 0);
	kp_ui_fill_rect(ui, 0, 0, 2, H, 5); /* the image's value, written by a fill */
	key.pixels[0] = 0; /* a keyed blit writes (3, 2), (2, 3) and (3, 3) */
	kp_ui_blit_transparent(ui, 2, 2, key.pixels, key.w, key.h, SRC);
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_ok(T, owners != NULL, "owners");
	if (owners == NULL) return;
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			int erased = x < 2 || (y >= 2 && x < 4 && !(x == 2 && y == 2));
			kp_t_eq(T, owners[y * W + x] != 0, !erased, "(%d, %d) the image's", (int)x, (int)y);
		}
	}
	owners_image(T, ui, &s, 2, LEFT, 5, 0);
	kp_t_eq(T, ui->image_log.count, 2, "two images");
	kp_ui_fill_rect(ui, 0, 0, 4, 4, 5);
	kp_t_eq(T, ui->image_log.count, 1, "the one written over whole gone");
	kp_t_eq(T, ui->image_log.images[0].frame, 1, "the other kept");
}

/* The development checks' audit (KpUiCanvas.hd_audit) counts an image's pixels a draw outside the image log changed:
 * such a draw (written here by hand) leaves the image's HD art where it wrote the image's own value, which the audit
 * cannot see, so it counts the pixels it wrote with another value; a fill (kp_ui_image_erase) and a later image are the
 * log's. The audit reads the surface, not the pixels composed from it (where the vector text put back what lay under
 * its glyphs). The plain background a tinted image takes is marked plain (SD by design under its HD art). */
static void draws_outside_the_log_are_audited(KpT *T)
{
	enum { W = 8, H = 4 };
	static const int32_t ALL[4] = { 0, 0, W, H }, RIGHT[4] = { 4, 0, 4, H }, ICON[4] = { 0, 0, 2, 2 };
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiCanvas *c = vt_canvas(T, W, H);
	KpUiSurface s = vt_sized(T, W, H, 5);
	const uint16_t *owners;
	int32_t x, y;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	ui->hd = 1;
	ui->text.target = &s;
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	owners_image(T, ui, &s, 1, ALL, 5, 0);
	s.pixels[0] = 6; /* a draw outside the log: (0, 0) another value, (1, 0) the image's */
	s.pixels[1] = 5;
	kp_ui_fill_rect(ui, 2, 0, 1, H, 7); /* the log's: erased */
	for (y = 0; y < H; y++) { /* a later image over the right half, as its draw wrote it */
		for (x = RIGHT[0]; x < W; x++) s.pixels[y * W + x] = 9;
	}
	owners_image(T, ui, &s, 2, RIGHT, 9, 0);
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_eq(T, c->hd_unlogged, 0, "not counted without the audit");
	c->hd_audit = 1;
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_ok(T, owners != NULL, "owners");
	if (owners == NULL) return;
	kp_t_eq(T, c->hd_unlogged, 1, "the pixel the draw outside the log changed");
	kp_t_eq(T, strcmp(c->hd_unlogged_paths, "dlgs\\test.grp:1"), 0, "its image named: %s", c->hd_unlogged_paths);
	kp_t_ok(T, owners[0] == 0 && owners[1] != 0, "(1, 0), the same value, still the image's (what the audit witnesses)");
	{ /* the vector text's copy, where a glyph's pixel holds what lay under it: the bitmap holds the image's value */
		uint8_t copy[W * H], vector[W * H];
		memcpy(copy, s.pixels, sizeof copy);
		memset(vector, 0, sizeof vector);
		copy[W + 5] = 1;
		vector[W + 5] = 1;
		kp_ui_canvas_begin(NULL, c);
		(void)kp_ui_image_owners(ui, c, &s, copy, vector, 0, 0);
		kp_t_eq(T, c->hd_unlogged, 1, "a glyph's pixel the vector text put back is no draw outside the log");
	}
	/* a tinted image over the plain background of its rectangle: the pixels it took are plain */
	kp_ui_image_log_free(&ui->image_log);
	memset(s.pixels, 3, (size_t)W * H);
	s.pixels[0] = 4;
	owners_image(T, ui, &s, 3, ICON, 4, 1);
	memset(ui->image_log.images[0].mask, 0, 4);
	ui->image_log.images[0].mask[0] = KP_UI_IMAGE_PIXEL;
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_ok(T, owners != NULL, "owners");
	if (owners == NULL) return;
	for (y = 0; y < ICON[3]; y++) {
		for (x = 0; x < ICON[2]; x++) {
			kp_t_ok(T, owners[y * W + x] != 0, "(%d, %d) the icon's", (int)x, (int)y);
			kp_t_eq(T, ui->image_log.plain[y * W + x], x != 0 || y != 0, "(%d, %d) plain", (int)x, (int)y);
		}
	}
	kp_t_eq(T, c->hd_unlogged, 0, "no draw outside the log");
}

/* A glyph of the original font plotted over an image (StarCraft: Remastered draws its text over the art) shows its own
 * colours: its pixels are no image's, also those where it wrote the image's value (here every body pixel: the image
 * and the background are the font's body colour); the vector text, which puts back what lay under its glyphs, gives
 * those pixels back to the image; a blit carries the glyphs' marks with the image. */
static void glyphs_lie_over_images(KpT *T)
{
	static const int32_t ALL[4] = { 0, 0, VT_W, VT_H };
	static const int32_t WHOLE[4] = { 0, 0, VT_W, VT_H };
	KpOracleUi *u;
	KpUi *ui;
	KpUiCanvas *c;
	KpUiSurface ref, s, copy, *saved;
	uint8_t body, none, vector[VT_W * VT_H], under[VT_W * VT_H];
	const uint16_t *owners;
	int32_t p, glyph_pixels = 0, same = 0, k;
	if (!kp_t_ready(T, "test_kp_ui.glyphs_lie_over_images", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	ui = u->ui;
	kp_t_ok(T, ui->game_rows_size > 8, "the game's colour rows");
	body = ui->game_rows[1];
	for (none = 1; none != 0; none++) { /* a background no glyph pixel has */
		for (k = 0; k < 8 && ui->game_rows[k] != none; k++) {}
		if (k == 8) break;
	}
	ref = vt_surface(T, none);
	vt_draw(ui, &ref, NULL);
	kp_ui_set_hd(ui, 1);
	kp_t_ok(T, ui->text.plotted != NULL, "the HD interface hears of the glyphs' pixels");
	s = vt_surface(T, body);
	owners_image(T, ui, &s, 0, ALL, body, 0);
	saved = ui->text.target;
	(void)kp_ui_text_select_font(&ui->text, ui->font_files[1], ui->font_file_sizes[1]);
	kp_ui_text_set_rows(&ui->text, ui->game_rows, ui->game_rows_size);
	ui->text.target = &s;
	kp_ui_draw_text(&ui->text, 4, 4, (const uint8_t *)"Hello, world");
	ui->text.target = saved;
	(void)kp_ui_text_select_font(&ui->text, NULL, 0);
	c = vt_canvas(T, VT_W, VT_H);
	kp_t_eq(T, kp_ui_canvas_hd(c, 1), 0, "plane on");
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &s, s.pixels, NULL, 0, 0);
	kp_t_ok(T, owners != NULL, "owners");
	if (owners == NULL) return;
	for (p = 0; p < VT_W * VT_H; p++) {
		int glyph = ref.pixels[p] != none;
		glyph_pixels += glyph;
		same += glyph && s.pixels[p] == body;
		kp_t_eq(T, owners[p] != 0, !glyph, "(%d, %d): %s", (int)(p % VT_W), (int)(p / VT_W), glyph ? "the glyph's"
			: "the image's");
		vector[p] = (uint8_t)glyph;
		under[p] = glyph ? body : s.pixels[p];
	}
	kp_t_ok(T, glyph_pixels > 0 && same > 0, "glyph pixels of the image's value: %d of %d", (int)same,
		(int)glyph_pixels);
	/* the vector text: what lay under each glyph pixel put back, the image's */
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &s, under, vector, 0, 0);
	kp_t_ok(T, owners != NULL, "owners");
	if (owners == NULL) return;
	for (p = 0; p < VT_W * VT_H; p++) kp_t_ok(T, owners[p] != 0, "(%d, %d) the image's", (int)(p % VT_W), (int)(p / VT_W));
	/* a blit carries the image and its glyphs' marks */
	copy = vt_surface(T, 0);
	memcpy(copy.pixels, s.pixels, (size_t)VT_W * VT_H);
	kp_ui_image_blit(ui, &s, &copy, 0, 0, WHOLE, 0);
	kp_ui_canvas_begin(NULL, c);
	owners = kp_ui_image_owners(ui, c, &copy, copy.pixels, NULL, 0, 0);
	kp_t_ok(T, owners != NULL, "owners of the copy");
	if (owners == NULL) return;
	for (p = 0; p < VT_W * VT_H; p++) {
		kp_t_eq(T, owners[p] != 0, ref.pixels[p] == none, "the copy's (%d, %d)", (int)(p % VT_W), (int)(p / VT_W));
	}
	kp_ui_image_forget(ui, s.pixels);
	kp_ui_image_forget(ui, copy.pixels);
}

/* A movie's frame shown is an image of its file and frame over its whole bitmap while the log is on; none before a
 * frame is shown or with the log off. */
static void video_image_logs_the_frame(KpT *T)
{
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	KpUiSurface s = vt_sized(T, 6, 4, 9);
	KpUiVideo v;
	const KpUiImage *im;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, owners_free, ui);
	memset(&v, 0, sizeof v);
	v.path = "portrait\\tmarine\\tmatlk00.smk";
	v.path_len = strlen(v.path);
	v.shown = -1;
	ui->hd = 1;
	kp_ui_video_image(ui, &v, &s);
	kp_t_eq(T, ui->image_log.count, 0, "no frame shown");
	v.shown = 3;
	ui->hd = 0;
	kp_ui_video_image(ui, &v, &s);
	kp_t_eq(T, ui->image_log.count, 0, "the log off");
	ui->hd = 1;
	kp_ui_video_image(ui, &v, &s);
	im = kp_ui_image_last(ui, s.pixels);
	kp_t_ok(T, im != NULL && im->frame == 3 && im->path_len == v.path_len && im->w == 6 && im->h == 4
		&& im->item[2] == 6 && im->item[3] == 4, "the frame over the bitmap");
	kp_ui_video_image(ui, &v, &s);
	kp_t_eq(T, ui->image_log.count, 1, "drawn again: the earlier one covered");
}

/* The log keeps each glyph's pen, byte and the pixels it wrote over the background, and the surface the original's
 * pixels; a glyph drawn again over itself keeps the background under it; a glyph painted over is no longer live. */
static void vector_text_logs_the_glyphs(KpT *T)
{
	KpOracleUi *u;
	KpUiGlyphLog *log;
	KpUiSurface plain, logged;
	size_t k;
	uint32_t j;
	if (!kp_t_ready(T, "test_kp_ui.vector_text_logs_the_glyphs", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	log = &u->ui->glyph_log;
	plain = vt_surface(T, VT_BACK);
	logged = vt_surface(T, VT_BACK);
	vt_draw(u->ui, &plain, NULL);
	vt_draw(u->ui, &logged, log);
	kp_t_ok(T, memcmp(plain.pixels, logged.pixels, VT_W * VT_H) == 0, "the log changed the surface");
	kp_t_eq(T, (int64_t)log->count, 11, "the glyphs of \"Hello,world\"");
	for (k = 0; k < log->count; k++) {
		const KpUiGlyph *g = &log->glyphs[k];
		kp_t_eq(T, g->code, (int64_t)"Hello,world"[k], NULL);
		kp_t_ok(T, g->pen_y == 4 && (k == 0 ? g->pen_x == 4 : g->pen_x > log->glyphs[k - 1].pen_x), "glyph %d's pen",
			(int)k);
		kp_t_ok(T, !g->wrapped && !g->dead && !g->part && g->count > 0 && kp_ui_glyph_live(log, g, &logged),
			"glyph %d live", (int)k);
		for (j = g->first; j < g->first + g->count; j++) kp_t_eq(T, log->under[j], VT_BACK, "the background under it");
	}
	vt_draw(u->ui, &logged, log); /* again over itself, its background kept */
	kp_t_eq(T, (int64_t)log->count, 22, NULL);
	for (k = 0; k < 11; k++) kp_t_ok(T, log->glyphs[k].dead, "glyph %d drawn over", (int)k);
	for (k = 11; k < 22; k++) {
		const KpUiGlyph *g = &log->glyphs[k];
		for (j = g->first; j < g->first + g->count; j++) kp_t_eq(T, log->under[j], VT_BACK, "the background inherited");
	}
	{ /* a surface at a freed one's address with fewer rows holds none of its glyphs (none of them is read) */
		KpUiSurface shorter = logged;
		shorter.h = 4;
		kp_t_ok(T, !kp_ui_glyph_live(log, &log->glyphs[11], &shorter), "a shorter surface at its address");
	}
	for (j = 0; j < VT_H; j++) memset(logged.pixels + VT_W * j, VT_BACK, 10); /* the first glyph painted over */
	kp_t_ok(T, !kp_ui_glyph_live(log, &log->glyphs[11], &logged), "a glyph painted over");
	kp_ui_glyph_log_prune(log, 0);
	kp_t_eq(T, (int64_t)log->count, 11, "the dead glyphs pruned");
}

/* With the vector text on, the canvas takes the live glyphs out of a surface it composes (what lay under them in their
 * place) and lists them at their canvas pens; a later draw over a glyph drops it or cuts it to the rectangles of its
 * box the draw left uncovered.
 * Off, the canvas keeps the glyphs' pixels and lists none. */
static void vector_text_takes_the_glyphs_out_of_the_canvas(KpT *T)
{
	KpOracleUi *u;
	KpUi *ui;
	KpUiCanvas *c;
	KpUiSurface s;
	KpUiCanvasGlyph first[11];
	uint8_t codes[256];
	int32_t k, x, y, inked = 0, cut, wide, line;
	if (!kp_t_ready(T, "test_kp_ui.vector_text_takes_the_glyphs_out_of_the_canvas", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	ui = u->ui;
	c = vt_canvas(T, 200, 40);
	memset(codes, 1, sizeof codes);
	s = vt_surface(T, 0); /* a layer: index 0 transparent */
	kp_ui_set_vector_text(ui, 1, 1, codes);
	vt_draw(ui, &s, &ui->glyph_log);
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_layer(ui, c, &s, 10, 5);
	kp_ui_canvas_text_end(ui, c);
	kp_ui_canvas_end(c);
	kp_t_eq(T, c->glyph_count, 11, NULL);
	for (k = 0; k < c->glyph_count; k++) {
		kp_t_ok(T, c->glyphs[k].whole && c->glyphs[k].y == 9 && c->glyphs[k].x == 10 + ui->glyph_log.glyphs[k].pen_x,
			"glyph %d at its canvas pen", (int)k);
	}
	memcpy(first, c->glyphs, sizeof first);
	for (y = 0; y < 40; y++) {
		for (x = 0; x < 200; x++) inked += c->pixels[2 * (y * 200 + x) + 1] != 0;
	}
	kp_t_eq(T, inked, 0, "the glyphs' pixels left the canvas");
	/* a fill over the first four glyphs and the left part of the fifth ("Hell" and the o's left column) */
	cut = c->glyphs[4].x + c->glyphs[4].box[2] + 1;
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_layer(ui, c, &s, 10, 5);
	kp_ui_canvas_fill(c, 0, 0, cut, 40, 7);
	kp_ui_canvas_text_end(ui, c);
	kp_ui_canvas_end(c);
	kp_t_eq(T, c->glyph_count, 7, "the covered glyphs dropped");
	kp_t_ok(T, !c->glyphs[0].whole && c->glyphs[0].clip[0] >= cut, "the o cut where the fill ends");
	for (k = 1; k < c->glyph_count; k++) kp_t_ok(T, c->glyphs[k].whole, "glyph %d uncovered", (int)k + 4);
	/* a line across a glyph (a popup's frame over the menu's text, the user's report of 2026-11-13): the glyph is
	 * listed once on each side, neither piece over the line (its uncovered pixels' box held the line) */
	for (k = 1, wide = 0; k < 11; k++) {
		if (first[k].box[0] > first[wide].box[0]) wide = k;
	}
	line = first[wide].x + first[wide].box[2] + first[wide].box[0] / 2;
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_layer(ui, c, &s, 10, 5);
	kp_ui_canvas_fill(c, line, 0, 1, 40, 7);
	kp_ui_canvas_text_end(ui, c);
	kp_ui_canvas_end(c);
	kp_t_eq(T, c->glyph_count, 12, "the glyph across the line listed twice");
	for (k = 0, cut = 0; k < c->glyph_count; k++) {
		const KpUiCanvasGlyph *g = &c->glyphs[k];
		if (g->code != first[wide].code || g->x != first[wide].x) continue;
		kp_t_ok(T, !g->whole && (g->clip[2] <= line || g->clip[0] >= line + 1), "piece %d beside the line: %d..%d",
			(int)cut, (int)g->clip[0], (int)g->clip[2]);
		cut++;
	}
	kp_t_eq(T, cut, 2, "the pieces of the glyph across the line");
	/* off: the bitmaps */
	kp_ui_set_vector_text(ui, 1, 0, codes);
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_layer(ui, c, &s, 10, 5);
	kp_ui_canvas_text_end(ui, c);
	kp_ui_canvas_end(c);
	kp_t_eq(T, c->glyph_count, 0, NULL);
	inked = 0;
	for (y = 0; y < 40; y++) {
		for (x = 0; x < 200; x++) inked += c->pixels[2 * (y * 200 + x) + 1] != 0;
	}
	kp_t_ok(T, inked > 0, "the bitmaps on the canvas");
	kp_ui_set_vector_text(ui, 0, 0, NULL);
	kp_t_ok(T, ui->text.log == NULL && ui->glyph_log.count == 0, "recording off frees the log");
}

/* A translucent dialog's own text (the game menu's buttons, the user's report of 2026-11-14) lies on the background the
 * dialog blended: its glyphs are whole, not cut to their FNT pixels' shape (the cut kept a 1-pixel column of the stem of
 * т and г where the vector glyph, laid out elsewhere in its word, had none). A translucent draw after the text still
 * blends it: the glyphs under it are listed in the blended colours. */
static void vector_text_on_a_translucent_dialog_is_whole(KpT *T)
{
	KpOracleUi *u;
	KpUi *ui;
	KpUiCanvas *c;
	KpUiSurface dialog, veil;
	uint8_t codes[256], rgb[768], colour = 200, fill;
	int32_t k, n;
	if (!kp_t_ready(T, "test_kp_ui.vector_text_on_a_translucent_dialog_is_whole", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	ui = u->ui;
	c = vt_canvas(T, 200, 40);
	memset(codes, 1, sizeof codes);
	for (n = 0; n < 256; n++) rgb[3 * n] = rgb[3 * n + 1] = rgb[3 * n + 2] = (uint8_t)n;
	kp_t_ok(T, kp_ui_game_effects(ui, rgb, NULL) == 0, "the effect tables");
	ui->effects.colour[0] = colour;
	kp_ui_set_vector_text(ui, 1, 1, codes);
	dialog = vt_surface(T, colour); /* the dialog's background: its blend colour */
	vt_draw(ui, &dialog, &ui->glyph_log);
	veil = vt_surface(T, colour);
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_fill(c, 0, 0, 200, 40, 7);
	kp_ui_canvas_translucent(ui, c, &dialog, 10, 5);
	kp_ui_canvas_text_end(ui, c);
	kp_ui_canvas_end(c);
	kp_t_eq(T, c->glyph_count, 11, "each glyph listed once");
	fill = c->glyphs[0].fill;
	for (k = 0; k < c->glyph_count; k++) {
		kp_t_ok(T, c->glyphs[k].whole, "glyph %d whole on its dialog's blended background", (int)k);
		kp_t_eq(T, c->glyphs[k].fill, fill, "glyph %d in its own colour", (int)k);
	}
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_fill(c, 0, 0, 200, 40, 7);
	kp_ui_canvas_translucent(ui, c, &dialog, 10, 5);
	kp_ui_canvas_translucent(ui, c, &veil, 10, 5);
	kp_ui_canvas_text_end(ui, c);
	kp_ui_canvas_end(c);
	kp_t_eq(T, c->glyph_count, 11, "each glyph listed once under the veil");
	for (k = 0; k < c->glyph_count; k++) {
		kp_t_ok(T, c->glyphs[k].whole, "glyph %d whole under the veil", (int)k);
		kp_t_eq(T, c->glyphs[k].fill, c->tint_row[fill], "glyph %d in the blended colour", (int)k);
	}
	kp_ui_set_vector_text(ui, 0, 0, NULL);
}

/* The edit box's caret ({4, glyph, 1} after the text) is drawn without advancing the pen, and the glyph log keeps it so:
 * the vector layout reads a glyph that advances as one more letter of the last word and moves the line's letters. */
static void vector_text_logs_the_caret_without_advance(KpT *T)
{
	KpOracleUi *u;
	KpUi *ui;
	KpUiGlyphLog *log;
	KpUiSurface s;
	KpUiText t;
	uint8_t codes[256];
	const uint8_t text[] = { 'H', 'e', 'l', 'l', 'o', 4, 'H', 1, 0 };
	size_t k;
	if (!kp_t_ready(T, "test_kp_ui.vector_text_logs_the_caret_without_advance", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	ui = u->ui;
	log = &ui->glyph_log;
	memset(codes, 1, sizeof codes);
	kp_ui_set_vector_text(ui, 1, 1, codes);
	s = vt_surface(T, 0);
	kp_ui_text_init(&t);
	kp_ui_text_select_font(&t, ui->font_files[1], ui->font_file_sizes[1]);
	kp_ui_text_set_rows(&t, ui->game_rows, ui->game_rows_size);
	t.target = &s;
	t.log = log;
	t.highlight = 'H';
	(void)kp_ui_draw_text(&t, 4, 4, text);
	kp_t_eq(T, (int64_t)log->count, 6, "the text's five glyphs and the caret");
	for (k = 0; k < 5; k++) kp_t_ok(T, log->glyphs[k].advance > 0, "glyph %lu advances", (unsigned long)k);
	kp_t_eq(T, log->glyphs[5].advance, 0, "the caret does not advance");
	kp_t_eq(T, log->glyphs[5].pen_x, log->glyphs[4].pen_x + log->glyphs[4].advance, "the caret at the pen after the text");
}

/* A blit carries its source's glyphs into its target (a glue popup into its screen): they are the target's, at their
 * place there, with what lay under them blitted alike; the target's glyphs it wrote over keep only their other pixels
 * (a part, cut where the blit begins); a translucent blit over glyphs leaves them a part in the blended colours. */
static void vector_text_follows_a_blit(KpT *T)
{
	KpOracleUi *u;
	KpUi *ui;
	KpUiGlyphLog *log;
	KpUiSurface screen, popup, veil;
	const KpUiGlyphSurface *sf;
	KpUiCanvas *c;
	uint8_t codes[256], rgb[768], colour = 200;
	int16_t rect[4] = { 60, 10, 159, 33 };
	uint32_t k, own = 0, cut = 0, copied = 0, tinted = 0, j;
	int32_t pens[11];
	int n;
	if (!kp_t_ready(T, "test_kp_ui.vector_text_follows_a_blit", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	ui = u->ui;
	log = &ui->glyph_log;
	memset(codes, 1, sizeof codes);
	kp_ui_set_vector_text(ui, 1, 1, codes);
	screen = vt_sized(T, 200, 40, VT_BACK);
	popup = vt_sized(T, 100, 24, 0x33);
	vt_draw(ui, &screen, log);
	vt_draw(ui, &popup, log);
	for (n = 0; n < 11; n++) pens[n] = log->glyphs[11 + n].pen_x;
	ui->text.target = &screen;
	kp_ui_blit_clipped(ui, popup.pixels, popup.w, popup.h, 0, 0, rect, 0);
	sf = kp_ui_glyph_surface(log, screen.pixels, screen.w);
	kp_t_ok(T, sf != NULL, "the screen's glyphs");
	for (k = sf->head; k != KP_UI_GLYPH_NONE; k = log->glyphs[k].next) {
		const KpUiGlyph *g = &log->glyphs[k];
		if (g->dead) continue;
		kp_t_ok(T, kp_ui_glyph_live(log, g, &screen), "glyph %u live on the screen", k);
		if (g->pen_y == 4 + 10) { /* the popup's, at its place on the screen, the popup's background under them */
			kp_t_ok(T, !g->part && g->pen_x == pens[copied] + 60, "the popup's glyph %u's pen", copied);
			for (j = g->first; j < g->first + g->count; j++) kp_t_eq(T, log->under[j], 0x33, "the popup's background");
			copied++;
		} else if (g->part) { /* the screen's own beside the popup: above its row 10 or left of its column 60 */
			kp_t_ok(T, g->clip[3] <= 10 || g->clip[2] <= 60, "glyph %u cut where the popup begins", k);
			cut++;
		} else {
			own++;
		}
	}
	kp_t_eq(T, copied, 11, "the popup's glyphs on the screen");
	kp_t_ok(T, cut > 0 && own > 0, "the screen's glyphs cut (%u) and whole (%u)", cut, own);
	c = vt_canvas(T, 200, 40);
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_layer(ui, c, &screen, 0, 0);
	kp_ui_canvas_text_end(ui, c);
	kp_t_eq(T, c->glyph_count, (int64_t)(own + cut + copied), "all of them on the canvas");
	/* a translucent veil of one colour over the popup's glyphs blends them (BlitSingleColourBlend) */
	for (n = 0; n < 256; n++) rgb[3 * n] = rgb[3 * n + 1] = rgb[3 * n + 2] = (uint8_t)n;
	kp_t_ok(T, kp_ui_game_effects(ui, rgb, NULL) == 0, "the effect tables");
	ui->effects.colour[0] = colour;
	veil = vt_sized(T, 100, 24, colour);
	kp_ui_blit_clipped(ui, veil.pixels, veil.w, veil.h, 0, 0, rect, KP_UI_TRANSLUCENT);
	for (k = sf->head; k != KP_UI_GLYPH_NONE; k = log->glyphs[k].next) {
		const KpUiGlyph *g = &log->glyphs[k];
		if (g->dead || g->pen_y != 14) continue;
		kp_t_ok(T, g->part && kp_ui_glyph_live(log, g, &screen), "glyph %u blended", k);
		kp_t_eq(T, g->fill, kp_ui_single_colour(ui, 0, colour, log->glyphs[11].fill), "in the blended colour");
		tinted++;
	}
	kp_t_eq(T, tinted, 11, "the popup's glyphs under the veil");
	ui->text.target = NULL;
}

/* A translucent popup blitted over its screen's text (the game type popup over the main menu's "Multiplayer" and
 * "Exit", the user's report of 2026-11-30): no listed piece of a glyph lies over a pixel of its opaque frame, neither
 * one beyond the popup's edge nor one under its blend colour, and a glyph across a frame line shows on both sides. */
static void vector_text_stays_under_a_popups_frame(KpT *T)
{
	enum { W = 200, H = 40, X = 6, Y = 8, PW = 120, PH = 26 };
	KpOracleUi *u;
	KpUi *ui;
	KpUiCanvas *c;
	KpUiSurface screen, popup;
	uint8_t codes[256], rgb[768], colour = 200, frame = 7;
	KpUiGlyph o;
	int16_t rect[4];
	int32_t k, n, x, y, left, line, floor_y;
	int before = 0, after = 0;
	if (!kp_t_ready(T, "test_kp_ui.vector_text_stays_under_a_popups_frame", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	ui = u->ui;
	c = vt_canvas(T, W, H);
	memset(codes, 1, sizeof codes);
	for (n = 0; n < 256; n++) rgb[3 * n] = rgb[3 * n + 1] = rgb[3 * n + 2] = (uint8_t)n;
	kp_t_ok(T, kp_ui_game_effects(ui, rgb, NULL) == 0, "the effect tables");
	ui->effects.colour[0] = colour;
	kp_ui_set_vector_text(ui, 1, 1, codes);
	screen = vt_sized(T, W, H, VT_BACK);
	vt_draw(ui, &screen, &ui->glyph_log); /* at (4, 4): glyph 1 and glyph 7 are 'e' and 'o' */
	/* the popup's left edge through glyph 1, a line across glyph 7, a floor under both through the text's rows */
	o = ui->glyph_log.glyphs[7];
	left = ui->glyph_log.glyphs[1].pen_x + ui->glyph_log.glyphs[1].box[2] + ui->glyph_log.glyphs[1].box[0] / 2;
	line = o.pen_x + o.box[2] + o.box[0] / 2;
	floor_y = o.pen_y + o.box[3] + o.box[1] - 2;
	kp_t_ok(T, line > left && line - left < PW && floor_y > 0 && floor_y < PH, "the frame inside the popup");
	popup = vt_sized(T, PW, PH, colour);
	for (y = 0; y < PH; y++) popup.pixels[PW * y] = popup.pixels[PW * y + line - left] = frame;
	for (x = 0; x < PW; x++) popup.pixels[PW * floor_y + x] = frame;
	rect[0] = (int16_t)left;
	rect[1] = 0;
	rect[2] = (int16_t)(left + PW - 1);
	rect[3] = PH - 1;
	ui->text.target = &screen;
	kp_ui_blit_clipped(ui, popup.pixels, PW, PH, 0, 0, rect, KP_UI_TRANSLUCENT);
	ui->text.target = NULL;
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_layer(ui, c, &screen, X, Y);
	kp_ui_canvas_text_end(ui, c);
	kp_ui_canvas_end(c);
	for (k = 0; k < c->glyph_count; k++) {
		const KpUiCanvasGlyph *g = &c->glyphs[k];
		int32_t r[4];
		r[0] = g->x + g->box[2];
		r[1] = g->y + g->box[3];
		r[2] = r[0] + g->box[0];
		r[3] = r[1] + g->box[1];
		if (!g->whole) {
			if (g->clip[0] > r[0]) r[0] = g->clip[0];
			if (g->clip[1] > r[1]) r[1] = g->clip[1];
			if (g->clip[2] < r[2]) r[2] = g->clip[2];
			if (g->clip[3] < r[3]) r[3] = g->clip[3];
		}
		for (y = r[1]; y < r[3]; y++) {
			for (x = r[0]; x < r[2]; x++) {
				int32_t px = x - X - left, py = y - Y;
				int inside = px >= 0 && px < PW && py >= 0 && py < PH;
				kp_t_ok(T, !inside || popup.pixels[PW * py + px] != frame, "'%c' over the popup's frame at (%d, %d)",
					(int)g->code, (int)(x - X), (int)(y - Y));
			}
		}
		if (g->code == o.code && g->x == X + o.pen_x) {
			before |= r[2] <= X + line;
			after |= r[0] > X + line;
		}
	}
	kp_t_ok(T, before && after, "the glyph across the line on both sides of it");
	kp_ui_set_vector_text(ui, 0, 0, NULL);
}

/* A glyph larger than the log's direct box is wrapped (a bitmap) and safe to record; a font with no cap height (no
 * 'H') keeps its glyphs' bitmaps on the canvas. */
static void vector_text_keeps_odd_fonts_bitmaps(KpT *T)
{
	enum { BIG = 40, SMALL = 6, TABLE = 8 + 2 * 4 };
	KpOracleUi *u;
	KpUi *ui;
	KpUiText t;
	KpUiSurface s;
	KpUiCanvas *c;
	uint8_t *font, codes[256];
	const uint8_t *saved;
	size_t size = TABLE + 4 + SMALL * SMALL + 4 + BIG * BIG, saved_size, at;
	int32_t x, inked = 0;
	if (!kp_t_ready(T, "test_kp_ui.vector_text_keeps_odd_fonts_bitmaps", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	ui = u->ui;
	font = (uint8_t *)calloc(1, size);
	kp_t_ok(T, font != NULL, "out of memory");
	kp_t_defer(T, free, font);
	memcpy(font, "FONT", 4);
	font[4] = 'A'; /* 'A' a small glyph, 'B' a 40 x 40 one: no 'H' */
	font[5] = 'B';
	font[6] = font[7] = BIG;
	at = TABLE;
	font[8] = (uint8_t)at;
	font[at] = font[at + 1] = SMALL;
	memset(font + at + 4, 1, SMALL * SMALL); /* every pixel mask 1 */
	at += 4 + SMALL * SMALL;
	font[12] = (uint8_t)at;
	font[13] = (uint8_t)(at >> 8);
	font[at] = font[at + 1] = BIG;
	memset(font + at + 4, 1, BIG * BIG);
	memset(codes, 1, sizeof codes);
	saved = ui->font_files[1];
	saved_size = ui->font_file_sizes[1];
	ui->font_files[1] = font;
	ui->font_file_sizes[1] = size;
	kp_ui_set_vector_text(ui, 1, 1, codes);
	kp_t_ok(T, !ui->vector_font_ok[1] && ui->vector_font_ok[0], "no cap height without an 'H'");
	s = vt_sized(T, 120, 60, 0);
	kp_ui_text_init(&t);
	kp_t_eq(T, kp_ui_text_select_font(&t, font, size), 0, NULL);
	kp_ui_text_set_rows(&t, ui->game_rows, ui->game_rows_size);
	t.target = &s;
	t.log = &ui->glyph_log;
	kp_ui_draw_text(&t, 4, 4, (const uint8_t *)"AB");
	kp_t_eq(T, (int64_t)ui->glyph_log.count, 2, NULL);
	kp_t_ok(T, !ui->glyph_log.glyphs[0].wrapped && ui->glyph_log.glyphs[1].wrapped, "the 40 x 40 glyph wrapped");
	c = vt_canvas(T, 120, 60);
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_layer(ui, c, &s, 0, 0);
	kp_ui_canvas_text_end(ui, c);
	kp_ui_canvas_end(c);
	kp_t_eq(T, c->glyph_count, 0, "no vector glyphs");
	for (x = 0; x < 120 * 60; x++) inked += c->pixels[2 * x + 1] != 0;
	kp_t_eq(T, inked, SMALL * SMALL + BIG * BIG, "both bitmaps on the canvas");
	ui->font_files[1] = saved;
	ui->font_file_sizes[1] = saved_size;
	kp_ui_set_vector_text(ui, 0, 0, NULL);
}

/* The canvas lists the tooltip's glyphs inside its box: a glyph past the box's right edge stays out, one it cuts is
 * clipped. While the vector text is off, the log keeps the live glyphs of the surfaces composed. */
static void vector_text_keeps_to_the_tooltip_box(KpT *T)
{
	KpOracleUi *u;
	KpUi *ui;
	KpUiCanvas *c;
	KpUiTooltip *tip;
	uint8_t codes[256];
	int32_t k, x, y, w, h, inside = 0, cut = 0;
	size_t logged;
	if (!kp_t_ready(T, "test_kp_ui.vector_text_keeps_to_the_tooltip_box", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	ui = u->ui;
	memset(codes, 1, sizeof codes);
	kp_ui_set_vector_text(ui, 1, 1, codes);
	kp_ui_font_set(ui, 1);
	kp_ui_tooltip_init(ui);
	kp_ui_tooltip_text(ui, 10, 10, (const uint8_t *)"Hello, world");
	tip = &ui->tooltip;
	kp_t_ok(T, kp_ui_tooltip(ui, &x, &y, &w, &h) != NULL && ui->glyph_log.count == 11, "the tooltip's glyphs");
	tip->w = 30; /* the box cut short */
	c = vt_canvas(T, 200, 60);
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_tooltip(ui, c, 0, 0);
	kp_ui_canvas_text_end(ui, c);
	for (k = 0; k < c->glyph_count; k++) {
		const KpUiCanvasGlyph *g = &c->glyphs[k];
		kp_t_ok(T, g->x + g->box[2] < 30, "glyph %d starts inside the box", (int)k);
		if (g->whole) inside++;
		else cut++, kp_t_ok(T, g->clip[2] <= 30, "glyph %d clipped at the box", (int)k);
	}
	kp_t_ok(T, inside > 0 && inside + cut < 11, "the glyphs inside (%d), cut (%d)", (int)inside, (int)cut);
	/* recording with the vector text off: the composed surfaces' live glyphs stay in the log */
	kp_ui_set_vector_text(ui, 1, 0, codes);
	logged = ui->glyph_log.count;
	for (k = 0; k < 200; k++) {
		kp_ui_canvas_begin(ui, c);
		kp_ui_canvas_tooltip(ui, c, 0, 0);
		kp_ui_canvas_text_end(ui, c);
	}
	kp_t_eq(T, (int64_t)ui->glyph_log.count, (int64_t)logged, "the glyphs kept while off");
	kp_ui_set_vector_text(ui, 0, 0, NULL);
}

/* --- interfaces over the converted data --- */

static void theme(KpT *T, KpUi *ui, int race)
{
	kp_t_ok(T, kp_ui_apply_theme(ui, kp_oracle_race_theme(race)) == 0, "ui: no GRP %s", kp_oracle_race_theme(race));
}

static uint32_t dialog_crc(const KpUi *ui, int32_t d)
{
	const KpUiSurface *s = &ui->controls[d].bitmap;
	return s->pixels ? kp_crc32(s->pixels, (size_t)s->w * (size_t)s->h) : 0;
}

/* The panels kp_ui draws against the original's (tests/golden/oracle/ui/panels.json, tools/oracle/export_ui_panels.py):
 * the CRC-32 of each panel's surface equals that of the capture's crop at the dialog's rectangle (ADR 0011, level 2). */
static void panels_equal_the_original(KpT *T)
{
	const KpJson *cases;
	int k, checked = 0;
	if (!kp_t_ready(T, "test_kp_ui.panels_equal_the_original", UI_FILES)) return;
	cases = kp_json_get(kp_t_golden(T, "tests/golden/oracle/ui/panels.json"), "cases");
	kp_t_data_117(T); /* the captures are of 1.17's console */
	for (k = 0; k < kp_json_len(cases); k++) {
		const KpJson *c = kp_json_at(cases, k);
		int mark = kp_t_mark(T);
		if (strcmp(kp_json_str(kp_json_at(c, 3), ""), "rez\\stat_f10.bin") == 0) {
			KpOracleUi *u = kp_t_ui(T, 0);
			int race = (int)kp_json_int(kp_json_at(c, 2), 0);
			int32_t d;
			const KpUiControl *ctl;
			kp_ui_font_set(u->ui, 1);
			theme(T, u->ui, race);
			kp_t_ok(T, kp_ui_load_console(u->ui, race) == 0, "ui: no console art");
			d = kp_ui_create_menu_button(u->ui);
			kp_t_ok(T, d >= 0, "%s", u->ui->error);
			ctl = &u->ui->controls[d];
			kp_t_eq(T, ctl->left, kp_json_int(kp_json_at(c, 5), -1), "left");
			kp_t_eq(T, ctl->top, kp_json_int(kp_json_at(c, 6), -1), "top");
			kp_t_eq(T, ctl->right, kp_json_int(kp_json_at(c, 7), -1), "right");
			kp_t_eq(T, ctl->bottom, kp_json_int(kp_json_at(c, 8), -1), "bottom");
			kp_ui_paint_dialog(u->ui, d);
			if (dialog_crc(u->ui, d) != (uint32_t)kp_json_int(kp_json_at(c, 9), -1)) {
				kp_t_fail(T, "%s frame %lld: %s differs from the original's", kp_json_str(kp_json_at(c, 0), ""),
					(long long)kp_json_int(kp_json_at(c, 1), 0), kp_json_str(kp_json_at(c, 3), ""));
			}
			checked++;
		}
		kp_t_release(T, mark);
	}
	kp_t_ok(T, checked > 0, NULL);
}

/* --- the console over a replayed game (kp_oracle_ui.h's hud replay over tests/golden/oracle/ui/hud_*.json) --- */

typedef struct {
	KpT *T;
	const KpJson *golden;
	const char *name;
	int checked;
	void (*on_frame)(void *ud, KpHudReplay *r, int64_t frame);
	void *ud;
} Hud;

static void free_replay(void *p)
{
	KpHudReplay *r = (KpHudReplay *)p;
	if (r->game.g || r->ui.ui) kp_hud_replay_free(r);
	free(r);
}

static void free_log(void *p)
{
	kp_hud_log_free((KpHudLog *)p);
	free(p);
}

/* A console replay of the run name (its hud golden and its scenario golden) to the frames, input taken. */
static int hud_glyph_log;     /* hud_run's interfaces record the vector text's glyph log */
static size_t hud_glyphs;     /* the glyphs they recorded */
static int hud_image_log;     /* and the HD interface's image log */
static int32_t hud_images;    /* the images they hold at the end */

static void hud_run(KpT *T, const char *name, const int64_t *frames, int count, const KpHudObservers *obs)
{
	char path[512];
	KpHudLog *log = (KpHudLog *)calloc(1, sizeof *log);
	KpHudReplay *r = (KpHudReplay *)calloc(1, sizeof *r);
	KpHudReplayOpts *opts = (KpHudReplayOpts *)calloc(1, sizeof *opts);
	KpError err;
	kp_t_ok(T, log && r && opts, "out of memory");
	kp_t_defer(T, free, opts);
	snprintf(path, sizeof path, "tests/golden/oracle/ui/hud_%s.json", name);
	kp_hud_log_from_golden(log, kp_t_golden(T, path));
	kp_t_defer(T, free_log, log);
	snprintf(path, sizeof path, "tests/golden/oracle/scenarios/%s.json", name);
	opts->golden = kp_t_golden(T, path);
	opts->hud = log;
	opts->frames = frames;
	opts->frame_count = count;
	opts->input = 1;
	if (kp_hud_replay_start(r, ".", opts, obs, &err) != 0) {
		free(r);
		kp_t_fail(T, "%s", err.msg);
	}
	kp_t_defer(T, free_replay, r);
	kp_t_guard(T, r->game.g);
	if (hud_glyph_log) kp_ui_set_vector_text(r->ui.ui, 1, 0, NULL);
	if (hud_image_log) kp_ui_set_hd(r->ui.ui, 1);
	kp_t_ok(T, kp_hud_replay_run(r, &err) == 0, "%s", err.msg);
	hud_glyphs += r->ui.ui->glyph_log.count;
	hud_images += r->ui.ui->image_log.count;
}

typedef struct {
	KpT *T;
	const KpJson *panels;
	const char *name;
	int checked;
} Panels;

static void panels_frame(void *ud, KpHudReplay *r, int64_t frame)
{
	Panels *p = (Panels *)ud;
	KpT *T = p->T;
	KpUi *ui = r->ui.ui;
	int32_t d;
	int k;
	for (k = 0; k < kp_json_len(p->panels); k++) { /* the tooltip of the frame */
		const KpJson *tip = kp_json_at(p->panels, k);
		if (kp_json_int(kp_json_at(tip, 0), -1) != frame || strcmp(kp_json_str(kp_json_at(tip, 1), ""), "tooltip") != 0) continue;
		{
			int32_t x = -1, y = -1, w = 0, h = 0, row;
			const KpUiSurface *t = kp_ui_tooltip(ui, &x, &y, &w, &h);
			uint32_t crc = 0;
			int shown = t && w > 0 && h > 0 && w <= t->w && h <= t->h;
			if (!shown) x = y = -1, w = h = 0;
			kp_t_eq(T, x, kp_json_int(kp_json_at(tip, 2), -2), "the tooltip's left");
			kp_t_eq(T, y, kp_json_int(kp_json_at(tip, 3), -2), "its top");
			kp_t_eq(T, x + w - 1, kp_json_int(kp_json_at(tip, 4), -2), "its right");
			kp_t_eq(T, y + h - 1, kp_json_int(kp_json_at(tip, 5), -2), "its bottom");
			for (row = 0; shown && row < h; row++) crc = kp_crc32_update(crc, t->pixels + (size_t)row * (size_t)t->w, (size_t)w);
			if (crc != (uint32_t)kp_json_int(kp_json_at(tip, 6), -1)) {
				kp_t_fail(T, "%s frame %lld: the tooltip differs from the original's", p->name, (long long)frame);
			}
			p->checked++;
		}
	}
	for (d = ui->open; d >= 0; d = ui->controls[d].next) {
		const KpUiControl *c = &ui->controls[d];
		char name[128];
		if (!(c->bin >= 0 && c->bin < ui->bin_count)) continue;
		snprintf(name, sizeof name, "%.*s", (int)ui->bins[c->bin].name_len, ui->bins[c->bin].name);
		for (k = 0; k < kp_json_len(p->panels); k++) {
			const KpJson *w = kp_json_at(p->panels, k);
			if (kp_json_int(kp_json_at(w, 0), -1) != frame || strcmp(kp_json_str(kp_json_at(w, 1), ""), name) != 0) continue;
			kp_t_eq(T, c->left, kp_json_int(kp_json_at(w, 2), -1), "%s's left", name);
			kp_t_eq(T, c->top, kp_json_int(kp_json_at(w, 3), -1), "%s's top", name);
			kp_t_eq(T, c->right, kp_json_int(kp_json_at(w, 4), -1), "%s's right", name);
			kp_t_eq(T, c->bottom, kp_json_int(kp_json_at(w, 5), -1), "%s's bottom", name);
			if (dialog_crc(ui, d) != (uint32_t)kp_json_int(kp_json_at(w, 6), -1)) {
				kp_t_fail(T, "%s frame %lld: %s differs from the original's", p->name, (long long)frame, name);
			}
			p->checked++;
			break;
		}
	}
}

/* The console over a replayed game: the golden twin of tools/ui_check.py, a few short runs whose console dialogs
 * equal the original's crops. */
static void hud_panels(KpT *T)
{
	static const char *const RUNS[] = { "train_terran", "zerg_morph", "protoss_build", "tooltips" };
	size_t r;
	int checked = 0;
	if (!kp_t_ready(T, "test_kp_ui.hud_panels_equal_the_original", UI_FILES)) return;
	for (r = 0; r < sizeof RUNS / sizeof RUNS[0]; r++) {
		char path[256];
		const KpJson *panels;
		int64_t frames[512];
		int count = 0, k, i, mark = kp_t_mark(T);
		KpHudObservers obs;
		Panels p;
		snprintf(path, sizeof path, "tests/golden/oracle/ui/hud_%s.json", RUNS[r]);
		if (!kp_t_has(T, path)) continue;
		kp_t_data_117(T); /* the captures are of 1.17's console and texts */
		panels = kp_json_get(kp_t_golden(T, path), "panels");
		for (k = 0; k < kp_json_len(panels); k++) { /* the frames, in order */
			int64_t f = kp_json_int(kp_json_at(kp_json_at(panels, k), 0), 0);
			for (i = 0; i < count && frames[i] != f; i++) {
			}
			if (i == count && count < 512) frames[count++] = f;
		}
		for (k = 1; k < count; k++) { /* sorted (insertion) */
			int64_t f = frames[k];
			for (i = k; i > 0 && frames[i - 1] > f; i--) frames[i] = frames[i - 1];
			frames[i] = f;
		}
		memset(&obs, 0, sizeof obs);
		p.T = T;
		p.panels = panels;
		p.name = RUNS[r];
		p.checked = 0;
		obs.on_frame = panels_frame;
		obs.ud = &p;
		hud_run(T, RUNS[r], frames, count, &obs);
		kp_t_eq(T, p.checked, kp_json_len(panels), "%s: every captured panel is one Koprulu draws", RUNS[r]);
		checked += p.checked;
		kp_t_release(T, mark);
	}
	if (checked == 0) kp_t_log(T, "SKIP test_kp_ui.hud_panels_equal_the_original: no hud goldens");
}

static void hud_panels_equal_the_original(KpT *T) { hud_panels(T); }

/* The vector text's glyph log (ADR 0011, 2026-10-26) changes no pixel of the console: its panels still equal the
 * original's with the log recording, and it recorded their glyphs. */
static void hud_glyph_log_off(void *unused)
{
	(void)unused;
	hud_glyph_log = 0;
}

static void hud_panels_hold_with_the_glyph_log(KpT *T)
{
	hud_glyph_log = 1;
	kp_t_defer(T, hud_glyph_log_off, NULL); /* off when a check fails */
	hud_glyphs = 0;
	hud_panels(T);
	hud_glyph_log = 0;
	if (kp_t_has(T, "tests/golden/oracle/ui/hud_train_terran.json")) kp_t_ok(T, hud_glyphs > 0, "no glyph recorded");
}

static void hud_image_log_off(void *unused)
{
	(void)unused;
	hud_image_log = 0;
}

/* The console's panels equal the original's with the HD interface's image log recording (it only watches the
 * drawing), and it holds images. */
static void hud_panels_hold_with_the_image_log(KpT *T)
{
	hud_image_log = 1;
	kp_t_defer(T, hud_image_log_off, NULL);
	hud_images = 0;
	hud_panels(T);
	hud_image_log = 0;
	if (kp_t_has(T, "tests/golden/oracle/ui/hud_train_terran.json")) kp_t_ok(T, hud_images > 0, "no image recorded");
}

typedef struct {
	KpT *T;
	int checked;
} Check;

static void keys_frame(void *ud, KpHudReplay *r, int64_t frame)
{
	Check *c = (Check *)ud;
	KpT *T = c->T;
	KpUi *ui = r->ui.ui;
	uint8_t first[KP_UI_COMMAND_BYTES];
	size_t size;
	int64_t speed = kp_scalar(r->game.g, KP_SPEED);
	int got;
	(void)frame;
	kp_t_ui_take_commands(ui, NULL, &size);
	kp_ui_window_char(ui, 45, 0);
	got = kp_t_ui_take_commands(ui, first, &size);
	kp_t_eq(T, got, speed > 0 ? 1 : 0, NULL);
	if (speed > 0) {
		kp_t_eq(T, (int64_t)size, 2, NULL);
		kp_t_eq(T, first[0], 0x0f, NULL);
		kp_t_eq(T, first[1], speed - 1, NULL);
	}
	kp_t_eq(T, kp_ui_window_key(ui, 1, 0x11, 0), 1, NULL);
	kp_t_eq(T, kp_ui_window_key(ui, 1, 0x31, 0), 0, "Ctrl+1: the accelerator's key has no WM_CHAR");
	kp_ui_window_key(ui, 0, 0x31, 0);
	kp_ui_window_key(ui, 0, 0x11, 0);
	kp_t_ui_take_commands(ui, first, &size);
	kp_t_eq(T, (int64_t)size, 3, NULL);
	kp_t_ok(T, first[0] == 0x13 && first[1] == 0 && first[2] == 1, "the control group's command");
	c->checked = 1;
}

/* The window's keyboard goes through the accelerator tables (TranslateAcceleratorA, ACCL): '-' is the game speed's
 * command (40058 -> {0x0f, speed - 1}), Ctrl+1 assigns control group 1 ({0x13, 0, 1}), a plain key is a key event. */
static void keys_translate_through_the_accelerators(KpT *T)
{
	static const int64_t FRAMES[1] = { 20 };
	KpHudObservers obs;
	Check c;
	if (!kp_t_ready(T, "test_kp_ui.keys_translate_through_the_accelerators", UI_FILES)) return;
	if (!kp_t_has(T, "tests/golden/oracle/ui/hud_tooltips.json")) return;
	memset(&obs, 0, sizeof obs);
	c.T = T;
	c.checked = 0;
	obs.on_frame = keys_frame;
	obs.ud = &c;
	hud_run(T, "tooltips", FRAMES, 1, &obs);
	kp_t_eq(T, c.checked, 1, NULL);
}

/* A replay's card buttons (statbtnn.bin): their states (ReplayButtonSlowerState 0x480ea0, FasterState 0x480f30,
 * PauseState 0x480f90; 0 outside a replay) and the speed command 0x56 {paused, speed, multiplier} each sends
 * (ReplayButtonSlower 0x480e50, Faster 0x480ee0, Pause 0x480f70): past Fastest the multiplier doubles up to 16, below
 * it halves first; while paused Slower and Faster are disabled and send nothing. */
#define REPLAY_SLOWER_STATE 0x480ea0
#define REPLAY_FASTER_STATE 0x480f30
#define REPLAY_PAUSE_STATE 0x480f90
#define REPLAY_SLOWER 0x480e50
#define REPLAY_FASTER 0x480ee0
#define REPLAY_PAUSE 0x480f70
static void replay_buttons_frame(void *ud, KpHudReplay *r, int64_t frame)
{
	static const struct {
		int64_t speed, multiplier, paused;
		int slower, faster;                   /* the states */
		uint32_t button;                      /* pressed */
		int sent;                             /* a command sent: its paused, speed, multiplier */
		int64_t s_paused, s_speed, s_multiplier;
	} CASES[] = {
		{ 6, 1, 0, 1, 1, REPLAY_FASTER, 1, 0, 6, 2 },   /* Fastest: the multiplier doubles */
		{ 6, 16, 0, 1, -1, REPLAY_FASTER, 1, 0, 6, 16 }, /* at 16 it stays (the button disabled) */
		{ 6, 4, 0, 1, 1, REPLAY_SLOWER, 1, 0, 6, 2 },   /* over Fastest Slower halves it first */
		{ 6, 1, 0, 1, 1, REPLAY_SLOWER, 1, 0, 5, 1 },   /* then the speed goes down */
		{ 0, 1, 0, -1, 1, REPLAY_FASTER, 1, 0, 1, 1 },  /* Slowest: Slower disabled */
		{ 4, 1, 1, -1, -1, REPLAY_SLOWER, 0, 0, 0, 0 }, /* paused: nothing */
		{ 4, 1, 1, -1, -1, REPLAY_PAUSE, 1, 0, 4, 1 },  /* Play resumes */
		{ 4, 1, 0, 1, 1, REPLAY_PAUSE, 1, 1, 4, 1 },    /* Pause */
	};
	Check *c = (Check *)ud;
	KpT *T = c->T;
	KpUi *ui = r->ui.ui;
	KpGame *g = r->game.g;
	uint8_t first[KP_UI_COMMAND_BYTES];
	size_t size;
	int64_t speed = kp_scalar(g, KP_SPEED), multiplier = g->replay_multiplier, paused = g->replay_paused;
	int replay = g->w->replay, k;
	(void)frame;
	kp_t_eq(T, kp_ui_button_condition(ui, REPLAY_PAUSE_STATE, 0, g->local_player, 0), 0, "no replay: hidden");
	g->w->replay = 1;
	for (k = 0; k < (int)(sizeof CASES / sizeof CASES[0]); k++) {
		kp_scalar_set(g, KP_SPEED, CASES[k].speed);
		g->replay_multiplier = CASES[k].multiplier;
		g->replay_paused = CASES[k].paused;
		kp_t_eq(T, kp_ui_button_condition(ui, REPLAY_SLOWER_STATE, 0, g->local_player, 0), CASES[k].slower,
			"case %d: Slower's state", k);
		kp_t_eq(T, kp_ui_button_condition(ui, REPLAY_FASTER_STATE, 0, g->local_player, 0), CASES[k].faster,
			"case %d: Faster's state", k);
		kp_t_eq(T, kp_ui_button_condition(ui, REPLAY_PAUSE_STATE, 0, g->local_player, 0), 1, "case %d: Pause's", k);
		kp_t_ui_take_commands(ui, NULL, &size);
		kp_ui_button_action(ui, CASES[k].button, 0, 0);
		kp_t_eq(T, kp_t_ui_take_commands(ui, first, &size), CASES[k].sent, "case %d: commands", k);
		if (!CASES[k].sent) continue;
		kp_t_eq(T, (int64_t)size, 10, "case %d: 0x56's size", k);
		kp_t_eq(T, first[0], 0x56, "case %d", k);
		kp_t_eq(T, first[1], CASES[k].s_paused, "case %d: paused", k);
		kp_t_eq(T, kp_le_u32(first + 2), CASES[k].s_speed, "case %d: speed", k);
		kp_t_eq(T, kp_le_u32(first + 6), CASES[k].s_multiplier, "case %d: multiplier", k);
	}
	g->w->replay = replay;
	kp_scalar_set(g, KP_SPEED, speed);
	g->replay_multiplier = multiplier;
	g->replay_paused = paused;
	c->checked = 1;
}

static void replay_buttons_send_the_speed_command(KpT *T)
{
	static const int64_t FRAMES[1] = { 20 };
	KpHudObservers obs;
	Check c;
	if (!kp_t_ready(T, "test_kp_ui.replay_buttons_send_the_speed_command", UI_FILES)) return;
	if (!kp_t_has(T, "tests/golden/oracle/ui/hud_tooltips.json")) return;
	memset(&obs, 0, sizeof obs);
	c.T = T;
	c.checked = 0;
	obs.on_frame = replay_buttons_frame;
	obs.ud = &c;
	hud_run(T, "tooltips", FRAMES, 1, &obs);
	kp_t_eq(T, c.checked, 1, NULL);
}

/* The game's events to the interface, as the replay's frames hand them over */
static void events_to_ui(KpGame *g, KpUi *ui)
{
	KpEvent e;
	while (kp_event_take(g, &e)) kp_ui_game_event(ui, e.kind, e.a, e.b, e.c, e.text);
}

/* A deselection of the game with the local selection the given units (the game's selection put back after) */
static void deselect_to(KpGame *g, KpUi *ui, const int64_t *units, int n)
{
	int64_t kept[KP_SLOTS];
	memcpy(kept, g->local_selection, sizeof kept);
	memset(g->local_selection, 0, sizeof g->local_selection);
	memcpy(g->local_selection, units, (size_t)n * sizeof units[0]);
	kp_selection_sent(g);
	memcpy(g->local_selection, kept, sizeof kept);
	events_to_ui(g, ui);
}

static void deselections_frame(void *ud, KpHudReplay *r, int64_t frame)
{
	Check *c = (Check *)ud;
	KpT *T = c->T;
	KpGame *g = r->game.g;
	KpUi *ui = r->ui.ui;
	int64_t own[KP_UNITS], n, mirror[KP_SLOTS];
	int count = 0;
	uint8_t first[KP_UI_COMMAND_BYTES];
	size_t size;
	(void)frame;
	for (n = 1; n <= KP_UNITS; n++) {
		if (g->u.hp[n] > 0 && g->u.owner[n] == 0 && (g->u.type[n] == 106 || g->u.type[n] == 7 || g->u.type[n] == 0)) own[count++] = n;
	}
	kp_t_eq(T, count, 3, NULL);
	events_to_ui(g, ui);
	kp_t_ui_take_commands(ui, NULL, &size);
	memcpy(mirror, g->net_mirror, sizeof mirror);
	kp_selection_mirror_set(g, NULL, 0);
	deselect_to(g, ui, own, 3);
	kp_t_eq(T, kp_t_ui_take_commands(ui, first, &size), 1, NULL);
	kp_t_eq(T, first[0], 0x09, "three new units: one select command");
	kp_t_eq(T, first[1], 3, NULL);
	kp_t_eq(T, (int64_t)first[2] | (int64_t)first[3] << 8, (int64_t)(uint16_t)kp_unit_ref(g, own[2]),
		"the last unit first, by its reference");
	deselect_to(g, ui, own, 2);
	kp_t_eq(T, kp_t_ui_take_commands(ui, first, &size), 1, NULL);
	kp_t_eq(T, first[0], 0x0b, "one of three out: a remove command");
	kp_t_eq(T, (int64_t)size, 4, NULL);
	kp_selection_gone(g, own[0]);
	kp_t_ok(T, g->net_mirror[0] == own[1] && g->net_mirror[1] == 0, "the removed unit out of the mirror at once, the last in its place");
	deselect_to(g, ui, &own[1], 1);
	kp_t_eq(T, kp_t_ui_take_commands(ui, first, &size), 0, "the mirror lost the removed unit already");
	memcpy(g->net_mirror, mirror, sizeof mirror);
	c->checked = 1;
}

/* The game's deselections reach the network as the selection commands SendSelectionCommands 0x474130 makes inside the
 * step against the game's mirror of the network's selection, each deselection its own (KP_EVENT_SELECTION_COMMAND);
 * a removed unit leaves the mirror at once (0x472100), with no command of its own. */
static void game_deselections_send_selection_commands(KpT *T)
{
	static const int64_t FRAMES[1] = { 20 };
	KpHudObservers obs;
	Check c;
	if (!kp_t_ready(T, "test_kp_ui.game_deselections_send_selection_commands", UI_FILES)) return;
	if (!kp_t_has(T, "tests/golden/oracle/ui/hud_tooltips.json")) return;
	memset(&obs, 0, sizeof obs);
	c.T = T;
	c.checked = 0;
	obs.on_frame = deselections_frame;
	obs.ud = &c;
	hud_run(T, "tooltips", FRAMES, 1, &obs);
	kp_t_eq(T, c.checked, 1, NULL);
}

/* --- the interface's dialogs over native games --- */

#define KEY_DOWN 0
#define KEY_UP 2
#define LEFT_DOWN 4
#define LEFT_UP 5
#define RIGHT_DOWN 7
#define IDLE 13
#define CHAR 15
#define COMMAND 16
#define VICTORY 3
#define SCORE_ROW_FIRST 13       /* gluscore.bin: row r's controls from 13 + 6r (the inset, the name, ...) */
#define SCORE_ROW_CONTROLS 6
#define SCORE_TAB_STRUCTURES 5   /* the tabs 3..6: Overview, Units, Structures, Resources */
#define SCORE_SETTLE_FRAMES 400  /* 6.4 s of 16 ms frames */
#define DEFEAT 2

static KpOracleGame *terran01(KpT *T) { return kp_t_game(T, TERRAN01, 0, 0, NULL); }

/* The result dialogs (kp_ui_result.c, atlas P41): the victory's OK (its hotkey V) leaves exit code 6; the defeat's
 * 20-second timer without an answer leaves 7 and destroys the dialog; EndGame closes the modeless dialog. */
static void result_dialogs_leave_exit_codes(KpT *T)
{
	KpOracleUi *u;
	int32_t d;
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.result_dialogs_leave_exit_codes", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 1);
	u->ui->now = 1000;
	d = kp_ui_show_result(u->ui, VICTORY);
	kp_t_ok(T, d >= 0, NULL);
	kp_t_eq(T, u->ui->modeless, d, NULL);
	kp_t_eq(T, kp_ui_show_result(u->ui, VICTORY), -1, "once");
	kp_t_eq_str(T, kp_t_ui_bin(u->ui, d, name, sizeof name), "rez\\wmission.bin", NULL);
	kp_t_ui_input(u->ui, KEY_DOWN, 0x56, 0);
	kp_t_ui_input(u->ui, CHAR, 0x76, 0);
	kp_t_ui_input(u->ui, KEY_UP, 0x56, 0);
	u->ui->now = 1100;
	kp_t_ui_input(u->ui, IDLE, 320, 240); /* the scheduled press releases */
	kp_t_eq(T, u->ui->game_exit, 6, NULL);
	kp_ui_end_game(u->ui);
	kp_t_eq(T, u->ui->modeless, -1, NULL);

	u = kp_t_ui(T, 0);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 0);
	u->ui->now = 1000;
	d = kp_ui_show_result(u->ui, DEFEAT);
	kp_t_eq_str(T, kp_t_ui_bin(u->ui, d, name, sizeof name), "rez\\lmission.bin", NULL);
	kp_ui_tick(u->ui, 21000); /* exactly 20 s: not yet late */
	kp_t_eq(T, u->ui->game_exit, 0, NULL);
	kp_ui_tick(u->ui, 21001);
	kp_t_eq(T, u->ui->game_exit, 7, NULL);
	kp_t_eq(T, u->ui->modeless, -1, NULL);
}

typedef struct {
	KpUi *ui;
	uint32_t now;
} Clock;

static void frames(Clock *c, int n)
{
	int k;
	for (k = 0; k < n; k++) {
		c->now += 16;
		c->ui->now = c->now;
		kp_ui_tick(c->ui, c->now);
		kp_t_ui_idle(c->ui);
		kp_ui_present(c->ui);
	}
}

static void hud(KpT *T, KpUi *ui, KpGame *g)
{
	kp_t_ok(T, kp_ui_hud_create(ui, g, NULL) == 0, "ui: the console: %s", ui->error);
}

static void score_game(KpT *T, KpUi *ui, KpGame *g, int result, uint32_t elapsed)
{
	KpUiScoreData d;
	(void)T;
	kp_ui_score_data(ui, g, result, "Player", elapsed, &d);
	kp_ui_score_open(ui, &d);
}

/* Only a layout host's -1 is a panel's point: a host that never answers (the UI oracle's) keeps the original's console
 * art, and its -1 is no panel (the placement's preview follows its pointer as the original's). */
static void panel_point_is_the_layouts(KpT *T)
{
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, free, ui);
	ui->input.over_console = -1;
	kp_t_ok(T, !kp_ui_on_panel(ui), "no layout: no panel");
	kp_ui_set_over_console(ui, -1);
	kp_t_ok(T, kp_ui_on_panel(ui), "the layout's panel");
	kp_ui_set_over_console(ui, 1);
	kp_t_ok(T, !kp_ui_on_panel(ui), "the console's art on none of its panels");
	kp_ui_set_over_console(ui, 0);
	kp_t_ok(T, !kp_ui_on_panel(ui), "the game view");
}

/* --- a cut or damaged GRP of a mod's --- */

#define GRP_W 8                    /* one-row and two-row frames of this width, their offsets below */
#define GRP_MARK 0xee              /* the bytes after the file's end: a transparent run of 110, or a colour */
#define GRP_REPEAT (0x40 | GRP_W)  /* a packet: the next byte GRP_W times */

/* A bare interface that draws into a surface of its own, the colours as they are. */
static KpUi *drawing_ui(KpT *T, KpUiSurface *t, uint8_t *pixels, int32_t w, int32_t h)
{
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	int k;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, free, ui);
	for (k = 0; k < 256; k++) ui->remap[k] = (uint8_t)k;
	memset(pixels, 0, (size_t)w * (size_t)h);
	t->w = w;
	t->h = h;
	t->pixels = pixels;
	ui->text.target = t;
	return ui;
}

/* The file in a block of its own size: the sanitizers' build sees a read past its end that draws nothing. */
static uint8_t *exact_file(KpT *T, const uint8_t *data, size_t size)
{
	uint8_t *p = (uint8_t *)malloc(size);
	kp_t_ok(T, p != NULL, "out of memory");
	kp_t_defer(T, free, p);
	memcpy(p, data, size);
	return p;
}

/* Whatever a GRP says (DrawGrpFrameRemapped 0x405e1e's packets), its drawing reads none of the bytes after the file's end:
 * a frame of two rows, the first whole, the second cut in a run, in its colour, at its start, its offset past the end, or
 * the table of the rows itself cut. The first row is drawn, of the second the pixels the file has, and nothing of what lies
 * after the end. */
static void a_cut_grp_draws_nothing_past_its_end(KpT *T)
{
	enum { ROW0 = 18, ROW1 = 20, SIZE = 0x200, FIRST = 5, SECOND = 6 };
	/* the rows drawn whole; the second one's pixels that are in the file */
	static const struct { const char *name; uint16_t row1; uint8_t packet; size_t size; int rows, left; } CASES[] = {
		{ "a cut literal run", ROW1 - 14, GRP_W, ROW1 + 4, 1, 3 },
		{ "a repeat with no colour", ROW1 - 14, GRP_REPEAT, ROW1 + 1, 1, 0 },
		{ "a row that starts at the end", ROW1 - 14, GRP_REPEAT, ROW1, 1, 0 },
		{ "a row's offset past the end", 0x100, GRP_REPEAT, ROW1 + 2, 1, 0 },
		{ "a row of empty runs", ROW1 - 14, 0, ROW1 + 1, 1, 0 },
		{ "a cut table of the rows", ROW1 - 14, GRP_REPEAT, 17, 0, 0 },
	};
	static const int32_t CROPS[3][4] = { { 0, 0, GRP_W, 2 }, { 3, 0, GRP_W - 3, 2 }, { 2, 0, 3, 2 } };
	uint8_t grp[SIZE], pixels[GRP_W * 2];
	size_t c, n;
	for (c = 0; c < sizeof CASES / sizeof CASES[0]; c++) {
		for (n = 0; n < sizeof CROPS / sizeof CROPS[0]; n++) {
			const int32_t *crop = CROPS[n];
			KpUiSurface t;
			KpUi *ui = drawing_ui(T, &t, pixels, GRP_W, 2);
			int x, y, wrong = 0;
			size_t k;
			for (k = 0; k < SIZE; k++) grp[k] = k & 1 ? GRP_MARK : GRP_REPEAT; /* a packet that draws, if it is read */
			memset(grp, 0, ROW0);
			kp_le_put16(grp, 1);
			kp_le_put16(grp + 2, GRP_W);
			kp_le_put16(grp + 4, 2);
			grp[8] = GRP_W;
			grp[9] = 2;
			kp_le_put32(grp + 10, 14);
			kp_le_put16(grp + 14, ROW0 - 14);
			kp_le_put16(grp + 16, CASES[c].row1);
			grp[ROW0] = GRP_REPEAT;
			grp[ROW0 + 1] = FIRST;
			if (CASES[c].size > ROW1) grp[ROW1] = CASES[c].packet;
			memset(grp + ROW1 + 1, SECOND, (size_t)CASES[c].left);
			kp_ui_draw_grp_rle(ui, 0, 0, grp, CASES[c].size, 0, crop);
			for (y = 0; y < 2; y++) {
				for (x = 0; x < GRP_W; x++) {
					int want = x >= crop[2] ? 0 : y < CASES[c].rows ? FIRST : y == 1 && crop[0] + x < CASES[c].left ? SECOND : 0;
					wrong += pixels[y * GRP_W + x] != want;
				}
			}
			kp_t_eq(T, wrong, 0, "%s, from column %d: wrong pixels", CASES[c].name, crop[0]);
			kp_ui_draw_grp_rle(ui, 0, 0, exact_file(T, grp, CASES[c].size), CASES[c].size, 0, crop);
		}
	}
}

/* GetGrpPixel 0x47c110 (the dialogs' border colour: dlgs\tile.grp's frame 4) reads none of them either. */
static void a_cut_tile_grp_gives_no_colour(KpT *T)
{
	enum { FRAMES = 5, FRAME = 4, ROWS = 6 + 8 * FRAMES, SIZE = 0x200 };
	static const struct { const char *name; uint16_t row; uint8_t packet; size_t size; int colour; } CASES[] = {
		{ "a repeat", 2, 0x41, ROWS + 4, 7 }, { "a literal", 2, 1, ROWS + 4, 7 },
		{ "a repeat with no colour", 2, 0x41, ROWS + 3, 0 }, { "a literal with no colour", 2, 1, ROWS + 3, 0 },
		{ "a row's offset past the end", 0x100, 0x41, ROWS + 4, 0 },
	};
	size_t c, k;
	for (c = 0; c < sizeof CASES / sizeof CASES[0]; c++) {
		static const char PATH[] = "dlgs\\tile.grp";
		uint8_t grp[SIZE];
		KpUiFile file;
		KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
		kp_t_ok(T, ui != NULL, "out of memory");
		kp_t_defer(T, free, ui);
		for (k = 0; k < SIZE; k++) grp[k] = k & 1 ? GRP_MARK : 0x41;
		memset(grp, 0, ROWS);
		kp_le_put16(grp, FRAMES);
		kp_le_put16(grp + 2, 1);
		kp_le_put16(grp + 4, 1);
		grp[6 + 8 * FRAME + 2] = grp[6 + 8 * FRAME + 3] = 1;
		kp_le_put32(grp + 6 + 8 * FRAME + 4, ROWS);
		kp_le_put16(grp + ROWS, CASES[c].row);
		grp[ROWS + 2] = CASES[c].packet;
		if (CASES[c].size > ROWS + 3) grp[ROWS + 3] = 7;
		file.path = PATH;
		file.path_len = sizeof PATH - 1;
		file.data = grp;
		file.size = CASES[c].size;
		ui->grps = &file;
		ui->grp_count = 1;
		kp_ui_border_colour(ui, 0);
		kp_t_eq(T, ui->effects.colour[0], CASES[c].colour, "%s", CASES[c].name);
		file.data = exact_file(T, grp, CASES[c].size);
		kp_ui_border_colour(ui, 0);
	}
}

/* A console that cannot be made (no console art) leaves no live mark and no game input procedures: a ready room's
 * capture would install them later for a game its Cancel ends (kp_ui_install_game_input refuses without the mark). */
static void failed_console_leaves_no_game_input(KpT *T)
{
	KpOracleUi *u;
	KpOracleGame *game;
	int count;
	if (!kp_t_ready(T, "test_kp_ui.failed_console_leaves_no_game_input", GAME_FILES)) return;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 1);
	game = terran01(T);
	count = u->ui->pcx_count;
	u->ui->pcx_count = 0; /* the console's PCX gone */
	kp_t_ok(T, kp_ui_hud_create(u->ui, game->g, NULL) != 0, "no console");
	u->ui->pcx_count = count;
	kp_t_eq(T, u->ui->hud.live, 0, "no live mark");
	kp_t_ok(T, u->ui->input.proc[KP_UI_IDLE] == NULL, "no game procedure left");
	kp_ui_install_game_input(u->ui);
	kp_t_ok(T, u->ui->input.proc[KP_UI_IDLE] == NULL, "none installed for a game without its console");
	(void)kp_ui_hud_create(u->ui, NULL, NULL); /* the game detached */
}

/* One interface runs the glue's games one after another (the product): a new game's console forgets the last game's
 * exit code, its result dialog's answer and its paused seconds, and the score's seconds leave the paused ones out. */
static void next_game_forgets_the_last_result(KpT *T)
{
	KpOracleUi *u;
	KpOracleGame *game;
	Clock c;
	if (!kp_t_ready(T, "test_kp_ui.next_game_forgets_the_last_result", GAME_FILES)) return;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 1);
	c.ui = u->ui;
	c.now = 1000;
	u->ui->now = c.now;
	game = terran01(T);
	hud(T, u->ui, game->g);
	kp_ui_window_key(u->ui, 1, 0x79, 0); /* F10: the game menu pauses the game */
	kp_ui_window_key(u->ui, 0, 0x79, 0);
	frames(&c, 10);
	kp_t_ok(T, u->ui->modeless >= 0, "the game menu");
	c.now += 5000;
	kp_ui_window_key(u->ui, 1, 0x1b, 0); /* Escape: back to the game 5 s later */
	kp_ui_window_char(u->ui, 27, 0);
	kp_ui_window_key(u->ui, 0, 0x1b, 0);
	frames(&c, 10);
	kp_t_eq(T, u->ui->modeless, -1, NULL);
	kp_t_ok(T, kp_ui_show_result(u->ui, VICTORY) >= 0, NULL);
	kp_t_ui_input(u->ui, KEY_DOWN, 0x56, 0);
	kp_t_ui_input(u->ui, CHAR, 0x76, 0);
	kp_t_ui_input(u->ui, KEY_UP, 0x56, 0);
	frames(&c, 10);
	kp_t_eq(T, u->ui->game_exit, 6, NULL);
	kp_ui_end_game(u->ui);
	score_game(T, u->ui, game->g, VICTORY, 20);
	kp_t_eq(T, u->ui->score.data.elapsed, 15, "the 5 paused seconds left out");
	game = terran01(T);
	hud(T, u->ui, game->g);
	kp_t_eq(T, u->ui->game_exit, 0, NULL);
	kp_t_ok(T, kp_ui_show_result(u->ui, DEFEAT) >= 0, "the next game's result dialog");
	kp_ui_end_game(u->ui);
	score_game(T, u->ui, game->g, DEFEAT, 20);
	kp_t_eq(T, u->ui->score.data.elapsed, 20, "no paused seconds of the last game");
}

/* EndGame 0x443db0's ResetInputHandlers 0x43f330: the game's input procedures leave with the game, so the glue's idle
 * events and clicks after end_game reach no procedure of the freed game. */
static void end_game_resets_the_input_procedures(KpT *T)
{
	static const int64_t EVENTS[6][3] = { { IDLE, 320, 240 }, { LEFT_DOWN, 100, 100 }, { LEFT_UP, 100, 100 },
		{ RIGHT_DOWN, 100, 100 }, { CHAR, 0x61, 0 }, { COMMAND, 0, 0 } };
	KpOracleGame *game;
	KpOracleUi *u;
	size_t size;
	int k;
	if (!kp_t_ready(T, "test_kp_ui.end_game_resets_the_input_procedures", GAME_FILES)) return;
	game = terran01(T);
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 1);
	u->ui->now = 1000;
	hud(T, u->ui, game->g);
	kp_t_ui_input(u->ui, IDLE, 320, 240);
	kp_ui_end_game(u->ui);
	for (k = 0; k < 6; k++) kp_t_ui_input(u->ui, (int)EVENTS[k][0], EVENTS[k][1], EVENTS[k][2]);
	kp_t_eq(T, kp_t_ui_take_commands(u->ui, NULL, &size), 0, NULL);
}

/* The host's side of DeleteSaveFile 0x498b30 for the save dialog's test: the names asked, the answer given. */
typedef struct {
	int calls, result;
	char name[32];
} Deletes;

static int test_delete_save(void *host, const char *name)
{
	Deletes *d = (Deletes *)host;
	d->calls++;
	snprintf(d->name, sizeof d->name, "%s", name);
	return d->result;
}

/* A press and release at the centre of control id of the top dialog, then the frames its release takes. */
static void dialog_click(KpT *T, Clock *c, int16_t id)
{
	KpUi *ui = c->ui;
	int32_t d = ui->open, k = d >= 0 ? kp_ui_find_control(ui, d, id) : -1, x, y;
	if (k < 0) {
		kp_t_fail(T, "no control %d", id);
		return;
	}
	x = ui->controls[d].left + (ui->controls[k].left + ui->controls[k].right) / 2;
	y = ui->controls[d].top + (ui->controls[k].top + ui->controls[k].bottom) / 2;
	kp_t_ui_input(ui, 3, x, y);
	kp_t_ui_input(ui, LEFT_DOWN, x, y);
	kp_t_ui_input(ui, LEFT_UP, x, y);
	frames(c, 10);
}

/* The in-game save dialog's file that stays (ConfirmDeleteSaveCallback 0x49ae00, ConfirmOverwriteSaveCallback
 * 0x49b010): DeleteSaveFile 0x498b30 answering 0 shows an OK box with network.tbl string 1 (the delete) or 2 (the
 * overwrite) and the save's name, sends no save, keeps the name in the list and opens the save dialog again after it;
 * a delete done drops the name. */
static void save_dialog_reports_a_file_that_stays(KpT *T)
{
	enum { ID_OK = -2, ID_LIST = 1, ID_DELETE = 3 };
	KpOracleGame *game;
	KpOracleUi *u;
	KpUi *ui;
	Deletes del;
	Clock c;
	char name[128], want[256];
	size_t size;
	int pass;
	if (!kp_t_ready(T, "test_kp_ui.save_dialog_reports_a_file_that_stays", GAME_FILES)) return;
	game = terran01(T);
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	ui = u->ui;
	kp_ui_font_set(ui, 1);
	theme(T, ui, 1);
	ui->now = 1000;
	hud(T, ui, game->g);
	c.ui = ui;
	c.now = 1000;
	memset(&del, 0, sizeof del);
	ui->delete_save = test_delete_save;
	ui->host = &del;
	snprintf(ui->menus.saves[0], sizeof ui->menus.saves[0], "alpha");
	snprintf(ui->menus.saves[1], sizeof ui->menus.saves[1], "beta");
	ui->menus.save_count = 2;
	kp_ui_save_dialog(ui, 0);
	frames(&c, 10);
	kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\savegame.bin", NULL);
	(void)kp_t_ui_take_commands(ui, NULL, &size);
	for (pass = 0; pass < 2; pass++) { /* the delete, then the overwrite */
		int32_t list = kp_ui_find_control(ui, ui->open, ID_LIST);
		kp_t_ok(T, list >= 0, "the list");
		kp_ui_list_select(ui, list, 0);
		frames(&c, 2);
		dialog_click(T, &c, pass == 0 ? ID_DELETE : ID_OK);
		kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\okcancel.bin", "asked first");
		dialog_click(T, &c, ID_OK);
		kp_t_eq(T, del.calls, pass + 1, "the host asked to delete");
		kp_t_eq_str(T, del.name, "alpha", NULL);
		kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\ok.bin", "the error box");
		kp_ui_format(want, sizeof want, kp_ui_tbl(ui, KP_UI_NETWORK, pass + 1), (const uint8_t *)"alpha", 0, 0);
		kp_t_ok(T, want[0] != 0, "network.tbl string %d", pass + 1);
		kp_t_eq_str(T, ui->box.text, want, "network.tbl string %d with the name", pass + 1);
		kp_t_eq(T, kp_t_ui_take_commands(ui, NULL, &size), 0, "no save sent");
		dialog_click(T, &c, ID_OK);
		kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\savegame.bin", "the save dialog again");
		kp_t_eq(T, ui->menus.save_count, 2, "the name kept");
		kp_t_eq_str(T, ui->menus.saves[0], "alpha", NULL);
	}
	del.result = 1;
	kp_ui_list_select(ui, kp_ui_find_control(ui, ui->open, ID_LIST), 0);
	frames(&c, 2);
	dialog_click(T, &c, ID_DELETE);
	dialog_click(T, &c, ID_OK);
	kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\savegame.bin", "a delete done: the dialog again");
	kp_t_eq(T, ui->menus.save_count, 1, "the name dropped");
	kp_t_eq_str(T, ui->menus.saves[0], "beta", NULL);
}

/* The save dialog's name as typed: its text, and Ok enabled as the key filter enables it (kp_ui_save_name_key). */
static void name_typed(KpUi *ui, const char *text)
{
	enum { ID_OK = -2, ID_EDIT = 2 };
	kp_ui_edit_set_text(ui, kp_ui_find_control(ui, ui->open, ID_EDIT), (const uint8_t *)text);
	kp_ui_set_enabled(ui, kp_ui_find_control(ui, ui->open, ID_OK), 1);
}

/* A network game's save name travels as the original's does (SendSaveGameCommand 0x4740e0): windows-1252 bytes, the
 * NUL within 28, so a 1.17 seat reads it and the turn's split (its NUL within 0x1c bytes) takes it; a name with a
 * character windows-1252 lacks is refused at Ok with network.tbl's "Invalid character." (Koprulu's: the original's
 * ANSI edit box takes none). A single player's name stays UTF-8. */
static void network_save_names_are_windows_1252(KpT *T)
{
	enum { ID_OK = -2, NET_INVALID_CHARACTER = 0x58 };
	KpOracleGame *game;
	KpOracleUi *u;
	KpUi *ui;
	Clock c;
	char name[128];
	uint8_t cmd[KP_UI_COMMAND_BYTES];
	size_t size;
	int net;
	if (!kp_t_ready(T, "test_kp_ui.network_save_names_are_windows_1252", GAME_FILES)) return;
	game = terran01(T);
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	ui = u->ui;
	kp_ui_font_set(ui, 1);
	theme(T, ui, 1);
	ui->now = 1000;
	hud(T, ui, game->g);
	c.ui = ui;
	c.now = 1000;
	/* 0 a single player's, 1 a network game's, 2 a multiplayer game no menu chose (--seats: its hub's dispatcher) */
	for (net = 0; net < 3; net++) {
		ui->menus.multiplayer = net == 1;
		game->g->setup.multiplayer = net == 2;
		kp_ui_save_dialog(ui, 0);
		frames(&c, 10);
		(void)kp_t_ui_take_commands(ui, NULL, &size);
		name_typed(ui, "Caf\303\251");
		dialog_click(T, &c, ID_OK);
		kp_t_eq(T, kp_t_ui_take_commands(ui, cmd, &size), 1, "the save sent (%d)", net);
		kp_t_ok(T, size >= 5 && strcmp((const char *)cmd + 5, net ? "Caf\351" : "Caf\303\251") == 0,
			net ? "a multiplayer game's name in windows-1252 (%d)" : "a single player's name in UTF-8 (%d)", net);
		ui->save.sent = 0; /* the next save without the network's wait */
	}
	game->g->setup.multiplayer = 0;
	ui->menus.multiplayer = 1;
	kp_ui_save_dialog(ui, 0);
	frames(&c, 10);
	name_typed(ui, "\320\241\320\265\320\271\320\262");
	dialog_click(T, &c, ID_OK);
	kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\ok.bin", "a name windows-1252 cannot hold");
	kp_t_eq_str(T, ui->box.text, (const char *)kp_ui_tbl(ui, KP_UI_NETWORK, NET_INVALID_CHARACTER), "Invalid character");
	kp_t_eq(T, kp_t_ui_take_commands(ui, NULL, &size), 0, "no save sent");
	ui->menus.multiplayer = 0;
}

/* A replace's Ok deletes the old file before the save command goes (ConfirmOverwriteSaveCallback 0x49b010), so a
 * multiplayer game refuses a listed name windows-1252 cannot hold (a single player's save of the same ID) before it asks:
 * the file stays. A single player's game replaces it. */
static void a_network_save_replaces_no_name_it_cannot_send(KpT *T)
{
	enum { ID_OK = -2, NET_INVALID_CHARACTER = 0x58 };
	static const char NAME[] = "\320\234\320\270\321\201\321\201\320\270\321\217 5"; /* Russian for "Mission 5" */
	int net;
	if (!kp_t_ready(T, "test_kp_ui.a_network_save_replaces_no_name_it_cannot_send", GAME_FILES)) return;
	/* 0 a single player's, 1 a network game's, 2 a multiplayer game no menu chose (--seats) */
	for (net = 0; net < 3; net++) {
		KpGame *g = terran01(T)->g;
		KpUi *ui = kp_t_ui(T, KP_ORACLE_UI_STRINGS)->ui;
		Deletes del;
		Clock c;
		char name[128];
		size_t size;
		kp_ui_font_set(ui, 1);
		theme(T, ui, 1);
		ui->now = 1000;
		hud(T, ui, g);
		c.ui = ui;
		c.now = 1000;
		memset(&del, 0, sizeof del);
		del.result = 1;
		ui->delete_save = test_delete_save;
		ui->host = &del;
		snprintf(ui->menus.saves[0], sizeof ui->menus.saves[0], "%s", NAME);
		ui->menus.save_count = 1;
		ui->menus.multiplayer = net == 1;
		g->setup.multiplayer = net == 2;
		kp_ui_save_dialog(ui, 0);
		frames(&c, 10);
		(void)kp_t_ui_take_commands(ui, NULL, &size);
		name_typed(ui, NAME);
		dialog_click(T, &c, ID_OK);
		kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), net ? "rez\\ok.bin" : "rez\\okcancel.bin",
			"the answer to the listed name (%d)", net);
		if (net) {
			kp_t_eq_str(T, ui->box.text, (const char *)kp_ui_tbl(ui, KP_UI_NETWORK, NET_INVALID_CHARACTER),
				"Invalid character (%d)", net);
		}
		dialog_click(T, &c, ID_OK);
		kp_t_eq(T, del.calls, net == 0, "the old file deleted (%d)", net);
		kp_t_eq(T, ui->menus.save_count, net != 0, "the listed name (%d)", net);
		kp_t_eq(T, kp_t_ui_take_commands(ui, NULL, &size), net == 0, "the save sent (%d)", net);
	}
}

/* --- the score's Save Replay (kp_ui_replay_save.c, replay.cpp: atlas P28) --- */

#define SCORE_SAVE_REPLAY 61     /* gluscore.bin: Save Replay */
#define REPLAY_ID_OK (-2)
#define REPLAY_ID_CANCEL (-3)
#define REPLAY_ID_LIST 1
#define REPLAY_ID_EDIT 2
#define REPLAY_ID_DELETE 3
#define REPLAY_ID_TITLE 4
#define GLU_SAVE_REPLAY_TITLE 0xb3
#define GLU_REPLAY_SAVED 0xb1
#define NET_DELETE_FAILED 1
#define NET_REPLACE 3
#define NET_DELETE 4
#define NET_FORBIDDEN 0x11
#define NET_REPLAY_NOT_SAVED 0x65
#define REPLAY_FILES 8

/* The host's replays folder for the save-replay dialog: its files, whether a name's file is there, the copies' and
 * deletes' answers and the names asked last. */
typedef struct {
	const char *files[REPLAY_FILES];
	int file_count, exists, copy_result, delete_result, copies, deletes;
	char copied[32], deleted[32];
} Replays;

static void test_list_replays(void *host, KpUi *ui)
{
	const Replays *r = (const Replays *)host;
	int k;
	for (k = 0; k < r->file_count; k++) kp_ui_replay_listed(ui, r->files[k]);
}

static int test_replay_exists(void *host, const char *name)
{
	(void)name;
	return ((const Replays *)host)->exists;
}

static int test_copy_last_replay(void *host, const char *name)
{
	Replays *r = (Replays *)host;
	r->copies++;
	snprintf(r->copied, sizeof r->copied, "%s", name);
	return r->copy_result;
}

static int test_delete_replay(void *host, const char *name)
{
	Replays *r = (Replays *)host;
	r->deletes++;
	snprintf(r->deleted, sizeof r->deleted, "%s", name);
	return r->delete_result;
}

/* A score screen after terran01's victory, its campaign row (0x526524) and loaded-save flag (0x66b410) as given, its
 * slide-in and count-up done. */
static void custom_score(KpT *T, KpUi *ui, KpGame *g, Clock *c, int64_t mission, int from_save, int replay)
{
	KpUiScoreData d;
	kp_ui_score_data(ui, g, VICTORY, "Player", 20, &d);
	d.mission = mission;
	d.from_save = from_save;
	d.replay = replay;
	kp_t_ok(T, kp_ui_score_open(ui, &d) >= 0, "the score screen");
	c->ui = ui;
	c->now = ui->now;
	frames(c, SCORE_SETTLE_FRAMES);
}

static int32_t score_button(KpUi *ui) { return kp_ui_find_control(ui, ui->score.dialog, SCORE_SAVE_REPLAY); }

/* SaveReplayButtonProc 0x4620c0's code 0: Save Replay is disabled after a replay, a loaded save or a campaign mission,
 * enabled after any other (a custom) game. */
static void save_replay_is_a_custom_games(KpT *T)
{
	static const struct {
		int64_t mission;
		int from_save, replay, enabled;
	} CASES[] = { { 0, 0, 0, 1 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
	KpOracleUi *u;
	KpOracleGame *game;
	Clock c;
	size_t k;
	if (!kp_t_ready(T, "test_kp_ui.save_replay_is_a_custom_games", GAME_FILES)) return;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	game = terran01(T);
	hud(T, u->ui, game->g);
	kp_ui_end_game(u->ui);
	for (k = 0; k < sizeof CASES / sizeof CASES[0]; k++) {
		int32_t b;
		custom_score(T, u->ui, game->g, &c, CASES[k].mission, CASES[k].from_save, CASES[k].replay);
		b = score_button(u->ui);
		kp_t_ok(T, b >= 0, "Save Replay");
		kp_t_eq(T, !(u->ui->controls[b].flags & KP_UI_DISABLED), CASES[k].enabled,
			"mission %lld, a save %d, a replay %d", (long long)CASES[k].mission, CASES[k].from_save, CASES[k].replay);
		kp_ui_end_dialog(u->ui, u->ui->score.dialog);
	}
	{
		KpUiScoreData d;
		kp_ui_score_data(u->ui, game->g, VICTORY, "Player", 20, &d);
		kp_t_ok(T, d.mission != 0, "terran01's score data: its campaign row");
	}
}

static void type_char(Clock *c, uint16_t ch)
{
	kp_t_ui_input(c->ui, CHAR, ch, 0);
	frames(c, 1);
}

static const char *edit_text(KpUi *ui)
{
	int32_t e = kp_ui_find_control(ui, ui->open, REPLAY_ID_EDIT);
	return e >= 0 && ui->controls[e].text != NULL ? (const char *)ui->controls[e].text : "";
}

static int enabled(KpUi *ui, int16_t id)
{
	int32_t k = kp_ui_find_control(ui, ui->open, id);
	return k >= 0 && !(ui->controls[k].flags & KP_UI_DISABLED);
}

/* RunSaveReplayDialog 0x4809d0 over a custom game's score: rez\savegame.bin nested in the score screen in the glue's
 * translucent frame, the replays folder's names (EnumerateReplayFiles 0x4803d0: the extension cut at the last dot,
 * LastReplay and names of 28 characters or more left out), the first row's name in the edit; a typed name (network.tbl
 * 17's characters dropped) clears the selection and Delete; OK copies LastReplay.rep to it and relabels the button
 * (gluAll 0xb1) disabled; an existing name asks network.tbl 3 first (Cancel: nothing copied); a failed copy shows
 * network.tbl 0x65; the name LastReplay is saved without a copy. Koprulu's Delete asks network.tbl 4 about the selected
 * row, a failure shows network.tbl 1, the dialog opens again after either. */
static void save_replay_dialog_names_a_replay(KpT *T)
{
	KpOracleUi *u;
	KpOracleGame *game;
	KpUi *ui;
	Replays r;
	Clock c;
	char name[128], want[256];
	const uint8_t *forbidden;
	int32_t d, list, b;
	int pass;
	if (!kp_t_ready(T, "test_kp_ui.save_replay_dialog_names_a_replay", GAME_FILES)) return;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	ui = u->ui;
	game = terran01(T);
	hud(T, ui, game->g);
	kp_ui_end_game(ui);
	memset(&r, 0, sizeof r);
	r.files[0] = "beta.rep";
	r.files[1] = "LastReplay.rep";
	r.files[2] = "alpha.rep";
	r.files[3] = "a.b.rep";
	r.files[4] = "abcdefghijklmnopqrstuvwxyz12.rep"; /* 28 characters */
	r.files[5] = "lastreplay.rep";                   /* the skip is case-sensitive */
	r.file_count = 6;
	r.copy_result = r.delete_result = 1;
	ui->list_replays = test_list_replays;
	ui->replay_exists = test_replay_exists;
	ui->copy_last_replay = test_copy_last_replay;
	ui->delete_replay = test_delete_replay;
	ui->host = &r;
	custom_score(T, ui, game->g, &c, 0, 0, 0);

	dialog_click(T, &c, SCORE_SAVE_REPLAY);
	d = ui->open;
	kp_t_eq_str(T, kp_t_ui_bin(ui, d, name, sizeof name), "rez\\savegame.bin", "the save-replay dialog");
	kp_t_ok(T, (ui->controls[d].flags & (0x2000000u | KP_UI_TRANSLUCENT)) == (0x2000000u | KP_UI_TRANSLUCENT),
		"translucent in set B");
	kp_t_eq(T, ui->effects.level[1], kp_ui_effect_level(80), "set B at 80 %%");
	kp_t_ok(T, ui->controls[d].image != NULL && ui->replay_save.tile_file.size > 0, "the race's frame");
	kp_t_eq_str(T, (const char *)ui->controls[kp_ui_find_control(ui, d, REPLAY_ID_TITLE)].text,
		(const char *)kp_ui_tbl(ui, KP_UI_GLUALL, GLU_SAVE_REPLAY_TITLE), "the title");
	list = kp_ui_find_control(ui, d, REPLAY_ID_LIST);
	kp_t_eq(T, kp_ui_list_count(ui, list), 4, "beta, alpha, a.b, lastreplay");
	kp_t_eq_str(T, (const char *)kp_ui_list_text(ui, list, 0), "beta", NULL);
	kp_t_eq_str(T, (const char *)kp_ui_list_text(ui, list, 2), "a.b", "cut at the last dot");
	kp_t_eq_str(T, (const char *)kp_ui_list_text(ui, list, 3), "lastreplay", NULL);
	kp_t_eq(T, kp_ui_list_selection(ui, list), 0, "the first row");
	kp_t_eq_str(T, edit_text(ui), "beta", "its name in the edit");
	kp_t_ok(T, enabled(ui, REPLAY_ID_OK) && enabled(ui, REPLAY_ID_DELETE), "OK and Delete");
	kp_t_ok(T, ui->controls[kp_ui_find_control(ui, d, REPLAY_ID_DELETE)].flags & KP_UI_VISIBLE, "Delete shown");

	/* a typed name */
	dialog_click(T, &c, REPLAY_ID_EDIT);
	forbidden = kp_ui_tbl(ui, KP_UI_NETWORK, NET_FORBIDDEN);
	kp_t_ok(T, forbidden != NULL && forbidden[0] != 0, "network.tbl 17");
	type_char(&c, forbidden[0]);
	kp_t_eq_str(T, edit_text(ui), "beta", "a forbidden character dropped");
	type_char(&c, 'x');
	kp_t_eq_str(T, edit_text(ui), "betax", NULL);
	kp_t_eq(T, kp_ui_list_selection(ui, list), KP_UI_LIST_NONE, "the selection cleared");
	kp_t_ok(T, !enabled(ui, REPLAY_ID_DELETE) && enabled(ui, REPLAY_ID_OK), "Delete off, OK on");
	dialog_click(T, &c, REPLAY_ID_OK);
	kp_t_eq(T, r.copies, 1, "LastReplay copied");
	kp_t_eq_str(T, r.copied, "betax", NULL);
	kp_t_eq(T, ui->open, ui->score.dialog, "the score screen");
	b = score_button(ui);
	kp_t_eq_str(T, (const char *)ui->controls[b].text, (const char *)kp_ui_tbl(ui, KP_UI_GLUALL, GLU_REPLAY_SAVED),
		"Replay Saved");
	kp_t_ok(T, ui->controls[b].flags & KP_UI_DISABLED, "and disabled");

	/* an existing name: the question first */
	r.exists = 1;
	for (pass = 0; pass < 2; pass++) { /* Cancel, then OK */
		kp_t_ok(T, kp_ui_replay_save_open(ui, 1, 1) >= 0, "the dialog again");
		frames(&c, 2);
		kp_ui_list_select(ui, kp_ui_find_control(ui, ui->open, REPLAY_ID_LIST), 1);
		frames(&c, 2);
		kp_t_eq_str(T, edit_text(ui), "alpha", "the row's name");
		dialog_click(T, &c, REPLAY_ID_OK);
		kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\okcancel.bin", "asked first");
		kp_ui_format(want, sizeof want, kp_ui_tbl(ui, KP_UI_NETWORK, NET_REPLACE), (const uint8_t *)"alpha", 0, 0);
		kp_t_eq_str(T, ui->box.text, want, "network.tbl 3 with the name");
		dialog_click(T, &c, pass == 0 ? REPLAY_ID_CANCEL : REPLAY_ID_OK);
		kp_t_eq(T, r.copies, 1 + pass, pass == 0 ? "no copy" : "copied over");
		kp_t_eq(T, ui->open, ui->score.dialog, "the score screen");
	}
	kp_t_eq_str(T, r.copied, "alpha", NULL);

	/* a copy that fails */
	r.exists = 0;
	r.copy_result = 0;
	(void)kp_ui_replay_save_open(ui, 1, 1);
	frames(&c, 2);
	dialog_click(T, &c, REPLAY_ID_OK);
	kp_t_eq(T, r.copies, 3, NULL);
	kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\ok.bin", "the failure's box");
	kp_t_eq_str(T, ui->box.text, (const char *)kp_ui_tbl(ui, KP_UI_NETWORK, NET_REPLAY_NOT_SAVED), "network.tbl 0x65");
	dialog_click(T, &c, REPLAY_ID_OK);
	kp_t_eq(T, ui->open, ui->score.dialog, "the score screen");

	/* LastReplay itself: saved, nothing copied */
	(void)kp_ui_replay_save_open(ui, 1, 1);
	frames(&c, 2);
	kp_ui_edit_set_text(ui, kp_ui_find_control(ui, ui->open, REPLAY_ID_EDIT), (const uint8_t *)"lastREPLAY  ");
	dialog_click(T, &c, REPLAY_ID_OK);
	kp_t_eq(T, r.copies, 3, "no copy");
	kp_t_eq(T, ui->open, ui->score.dialog, NULL);
	kp_t_eq_str(T, ui->replay_save.name, "lastREPLAY", "the trailing spaces trimmed");

	/* Koprulu's Delete: Cancel, a failure, a delete */
	for (pass = 0; pass < 3; pass++) {
		(void)kp_ui_replay_save_open(ui, 0, 0);
		frames(&c, 2);
		kp_ui_list_select(ui, kp_ui_find_control(ui, ui->open, REPLAY_ID_LIST), 1);
		frames(&c, 2);
		r.delete_result = pass == 2;
		dialog_click(T, &c, REPLAY_ID_DELETE);
		kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\okcancel.bin", "asked first");
		kp_ui_format(want, sizeof want, kp_ui_tbl(ui, KP_UI_NETWORK, NET_DELETE), (const uint8_t *)"alpha", 0, 0);
		kp_t_eq_str(T, ui->box.text, want, "network.tbl 4 with the selected name");
		dialog_click(T, &c, pass == 0 ? REPLAY_ID_CANCEL : REPLAY_ID_OK);
		kp_t_eq(T, r.deletes, pass, "the host asked to delete");
		if (pass == 1) {
			kp_t_eq_str(T, r.deleted, "alpha", NULL);
			kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\ok.bin", "the failure's box");
			kp_ui_format(want, sizeof want, kp_ui_tbl(ui, KP_UI_NETWORK, NET_DELETE_FAILED),
				(const uint8_t *)"alpha", 0, 0);
			kp_t_eq_str(T, ui->box.text, want, "network.tbl 1 with the name");
			dialog_click(T, &c, REPLAY_ID_OK);
		}
		kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\savegame.bin", "the dialog again");
		kp_t_eq(T, kp_ui_list_selection(ui, kp_ui_find_control(ui, ui->open, REPLAY_ID_LIST)), 0, "its first row");
		dialog_click(T, &c, REPLAY_ID_CANCEL);
		kp_t_eq(T, ui->open, ui->score.dialog, "Cancel: the score screen");
	}

	/* no replays: no name, OK and Delete off */
	r.file_count = 0;
	(void)kp_ui_replay_save_open(ui, 2, 0);
	frames(&c, 2);
	kp_t_eq_str(T, edit_text(ui), "", NULL);
	kp_t_ok(T, !enabled(ui, REPLAY_ID_OK) && !enabled(ui, REPLAY_ID_DELETE), "OK and Delete off");
	dialog_click(T, &c, REPLAY_ID_CANCEL);
	kp_t_eq(T, r.copies + r.deletes, 3 + 2, "nothing more asked of the host");
}


/* The HD interface draws the save-replay dialog's race frame with dlgs\\tile.grp's HD art, the file it was made from
 * (StarCraft: Remastered has no glue\\pal<r><d|v>\\tile.grp): its tiles are images of that path over the dialog's
 * picture, the repeated ones tiled. */
static void save_replay_frame_is_dlgs_tiles_in_hd(KpT *T)
{
	KpOracleUi *u;
	KpOracleGame *game;
	KpUi *ui;
	Replays r;
	Clock c;
	const uint8_t *picture;
	int32_t k, images = 0, tiled = 0;
	if (!kp_t_ready(T, "test_kp_ui.save_replay_frame_is_dlgs_tiles_in_hd", GAME_FILES)) return;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	ui = u->ui;
	game = terran01(T);
	hud(T, ui, game->g);
	kp_ui_end_game(ui);
	memset(&r, 0, sizeof r);
	ui->list_replays = test_list_replays;
	ui->host = &r;
	custom_score(T, ui, game->g, &c, 0, 0, 0);
	ui->hd = 1;
	dialog_click(T, &c, SCORE_SAVE_REPLAY);
	picture = ui->controls[ui->open].image;
	kp_t_ok(T, picture != NULL, "the dialog's picture");
	for (k = 0; k < ui->image_log.count; k++) {
		const KpUiImage *im = &ui->image_log.images[k];
		if (im->surface != picture) continue;
		kp_t_ok(T, im->path && im->path_len == sizeof "dlgs\\tile.grp" - 1 && memcmp(im->path, "dlgs\\tile.grp", im->path_len) == 0,
			"of dlgs\\tile.grp");
		images++;
		tiled += im->tiled;
	}
	kp_t_ok(T, images > 0 && tiled > 0, "the frame's images, its edges and centre tiled (%d, %d)", images, tiled);
}
/* glue\pal<r><d|v>\tile.grp from dlgs\tile.grp: only the frames' pixels of colours 42 and 41 change, to the background's
 * two colours (Zd 160 and 151, Pv 145 and 134); the header and the line offsets stay. */
static void glue_tile_grp_recolours_the_frame(KpT *T)
{
	static const uint8_t TO[2][2] = { { 160, 151 }, { 145, 134 } };
	static const int BACKGROUNDS[2] = { 0, 5 };
	KpOracleUi *u;
	const KpUiFile *tile;
	uint8_t out[KP_UI_GLUE_TILE];
	size_t k, n;
	int b, changed;
	if (!kp_t_ready(T, "test_kp_ui.glue_tile_grp_recolours_the_frame", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	tile = kp_ui_file(u->ui->grps, u->ui->grp_count, "dlgs\\tile.grp");
	kp_t_ok(T, tile != NULL, "dlgs\\tile.grp");
	if (tile == NULL) return;
	for (b = 0; b < 2; b++) {
		n = kp_ui_glue_tile_grp(tile->data, tile->size, BACKGROUNDS[b], out, sizeof out);
		kp_t_eq(T, (int64_t)n, (int64_t)tile->size, "background %d: the GRP's size", BACKGROUNDS[b]);
		changed = 0;
		for (k = 0; k < n; k++) {
			if (out[k] == tile->data[k]) continue;
			changed++;
			kp_t_ok(T, (tile->data[k] == 42 && out[k] == TO[b][0]) || (tile->data[k] == 41 && out[k] == TO[b][1]),
				"byte %lu: %d to %d", (unsigned long)k, tile->data[k], out[k]);
		}
		kp_t_ok(T, changed > 0, "background %d: pixels recoloured", BACKGROUNDS[b]);
		kp_t_ok(T, memcmp(out, tile->data, 6 + 8 * (size_t)kp_le_u16(tile->data)) == 0, "the header and frames' records");
	}
	kp_t_eq(T, (int64_t)kp_ui_glue_tile_grp(tile->data, tile->size, 6, out, sizeof out), 0, "no seventh background");
	kp_t_eq(T, (int64_t)kp_ui_glue_tile_grp(tile->data, tile->size, 0, out, tile->size - 1), 0, "too small an output");
	kp_t_eq(T, (int64_t)kp_ui_glue_tile_grp(tile->data, 5, 0, out, sizeof out), 0, "no GRP");
}

/* The six recoloured frames equal 1.17's glue\pal<r><d|v>\tile.grp byte for byte (KP_TEST_ORIGINAL). */
static void glue_tile_grps_equal_the_originals(KpT *T)
{
	static const char *const NAMES[6] = { "glue\\palzd\\tile.grp", "glue\\paltd\\tile.grp", "glue\\palpd\\tile.grp",
		"glue\\palzv\\tile.grp", "glue\\paltv\\tile.grp", "glue\\palpv\\tile.grp" };
	KpFiles f;
	KpError err;
	uint8_t *tile, *want, out[KP_UI_GLUE_TILE];
	size_t tile_size = 0, want_size = 0, n;
	int b;
	kp_res_files(kp_t_install(T, "KP_TEST_ORIGINAL"), &f);
	tile = kp_files_need(&f, "dlgs\\tile.grp", &tile_size, &err);
	kp_t_ok(T, tile != NULL, "dlgs\\tile.grp: %s", err.msg);
	if (tile == NULL) return;
	kp_t_defer(T, free, tile);
	for (b = 0; b < 6; b++) {
		want = kp_files_need(&f, NAMES[b], &want_size, &err);
		kp_t_ok(T, want != NULL, "%s: %s", NAMES[b], err.msg);
		if (want == NULL) continue;
		n = kp_ui_glue_tile_grp(tile, tile_size, b, out, sizeof out);
		kp_t_eq(T, (int64_t)n, (int64_t)want_size, "%s's size", NAMES[b]);
		kp_t_ok(T, n == want_size && memcmp(out, want, n) == 0, "%s byte for byte", NAMES[b]);
		free(want);
	}
}

/* The host's check_save: refusal for every save (0: it loads), the save asked last. */
typedef struct {
	uint16_t refusal;
	int calls, index;
} Checks;

static uint16_t test_check_save(void *host, int index)
{
	Checks *k = (Checks *)host;
	k->calls++;
	k->index = index;
	return k->refusal;
}

/* The in-game load dialog's save that does not load (Koprulu's: the host reads it at Ok, saves do not migrate, ADR
 * 0021): an OK box with the gluAll string the host names (66 unreadable, 67 another version), no load sent, the load
 * dialog again after it; a save that loads sends its load (SendLoadGameCommand 0x473f30). */
static void load_dialog_refuses_a_save_that_does_not_load(KpT *T)
{
	enum { ID_OK = -2, ID_LIST = 1, CMD_LOAD = 0x07 };
	KpOracleGame *game;
	KpOracleUi *u;
	KpUi *ui;
	Checks chk;
	Clock c;
	char name[128];
	uint8_t first[KP_UI_COMMAND_BYTES];
	size_t size;
	int pass;
	if (!kp_t_ready(T, "test_kp_ui.load_dialog_refuses_a_save_that_does_not_load", GAME_FILES)) return;
	game = terran01(T);
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	ui = u->ui;
	kp_ui_font_set(ui, 1);
	theme(T, ui, 1);
	ui->now = 1000;
	hud(T, ui, game->g);
	c.ui = ui;
	c.now = 1000;
	memset(&chk, 0, sizeof chk);
	ui->check_save = test_check_save;
	ui->host = &chk;
	snprintf(ui->menus.saves[0], sizeof ui->menus.saves[0], "alpha");
	snprintf(ui->menus.saves[1], sizeof ui->menus.saves[1], "beta");
	ui->menus.save_count = 2;
	kp_ui_save_dialog(ui, 1);
	frames(&c, 10);
	kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\loadgame.bin", NULL);
	(void)kp_t_ui_take_commands(ui, NULL, &size);
	for (pass = 0; pass < 2; pass++) { /* unreadable, then another version */
		const uint8_t *want;
		chk.refusal = (uint16_t)(66 + pass);
		want = kp_ui_tbl(ui, KP_UI_GLUALL, chk.refusal);
		kp_t_ok(T, want != NULL && want[0] != 0, "gluAll string %d", chk.refusal);
		kp_ui_list_select(ui, kp_ui_find_control(ui, ui->open, ID_LIST), 1);
		frames(&c, 2);
		dialog_click(T, &c, ID_OK);
		kp_t_eq(T, chk.calls, pass + 1, "the host asked at Ok");
		kp_t_eq(T, chk.index, 1, "for beta's row");
		kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\ok.bin", "the box");
		kp_t_eq_str(T, ui->box.text, want != NULL ? (const char *)want : "", "gluAll string %d", chk.refusal);
		kp_t_eq(T, kp_t_ui_take_commands(ui, NULL, &size), 0, "no load sent");
		dialog_click(T, &c, ID_OK);
		kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\loadgame.bin", "the load dialog again");
		kp_t_eq(T, ui->menus.save_count, 2, "the list kept");
	}
	chk.refusal = 0;
	kp_ui_list_select(ui, kp_ui_find_control(ui, ui->open, ID_LIST), 1);
	frames(&c, 2);
	dialog_click(T, &c, ID_OK);
	kp_t_eq(T, kp_t_ui_take_commands(ui, first, &size), 1, "a save that loads: its load sent");
	kp_t_ok(T, size > 5 && first[0] == CMD_LOAD && first[1] == 1 && strcmp((const char *)first + 5, "beta") == 0,
		"the load of beta's row");
	/* a load the host could not make after the check: the unreadable box over the game */
	kp_ui_load_failed(ui);
	frames(&c, 10);
	kp_t_eq_str(T, kp_t_ui_bin(ui, ui->open, name, sizeof name), "rez\\ok.bin", "the box after a failed load");
	kp_t_eq_str(T, ui->box.text, (const char *)kp_ui_tbl(ui, KP_UI_GLUALL, 66), NULL);
	dialog_click(T, &c, ID_OK);
	kp_t_ok(T, !ui->box.open, "closed by its OK");
}

/* The view the interface moved to, or 0. */
static int take_camera(KpUi *ui, int32_t *x, int32_t *y)
{
	if (!ui->input.camera_moved) return 0;
	ui->input.camera_moved = 0;
	*x = ui->input.screen_x;
	*y = ui->input.screen_y;
	return 1;
}

static int64_t max64(int64_t a, int64_t b) { return a > b ? a : b; }
static int64_t min64(int64_t a, int64_t b) { return a < b ? a : b; }

/* The game's first view (HandleStartLocationRecord 0x46a280, InitScreenPosition 0x445810): the local player's start
 * location's tile less (10, 6) for the original's 640 x 400 view, less half a wider view's tiles, clamped to the map. */
static void first_view_on_the_start_location(KpT *T)
{
	KpOracleGame *og;
	KpGame *g;
	KpOracleUi *u;
	int64_t sx, sy, wx, wy;
	int32_t x = 0, y = 0;
	if (!kp_t_ready(T, "test_kp_ui.first_view_on_the_start_location", GAME_FILES)) return;
	og = terran01(T);
	g = og->g;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	u->ui->now = 1000;
	hud(T, u->ui, g);
	sx = g->players.start_x[g->local_player];
	sy = g->players.start_y[g->local_player];
	kp_ui_start_screen(u->ui);
	kp_t_ok(T, take_camera(u->ui, &x, &y), "the start's view");
	wx = min64(max64(0, sx / 32 - 10) * 32, g->map_w * 32 - 640);
	wy = min64(max64(0, sy / 32 - 6) * 32, (g->map_h - 12) * 32 + 8);
	kp_t_eq(T, x, wx - wx % 8, NULL);
	kp_t_eq(T, y, wy - wy % 8, NULL);
	kp_ui_set_view(u->ui, 1024, 496);
	kp_ui_start_screen(u->ui);
	kp_t_ok(T, take_camera(u->ui, &x, &y), "the wide view's start");
	wx = min64(max64(0, sx / 32 - 16) * 32, g->map_w * 32 - 1024);
	wy = min64(max64(0, sy / 32 - 7) * 32, (g->map_h - 12) * 32 + 8 - 96);
	kp_t_eq(T, x, wx - wx % 8, NULL);
	kp_t_eq(T, y, wy - wy % 8, NULL);
}

/* Text is UTF-8; a byte that is no sequence reads as windows-1252, a bijection of the 256 bytes (ADR 0016). */
static void text_reads_utf8_and_windows_1252_bytes(KpT *T)
{
	static const uint8_t MIXED[] = { 'a', 0xc3, 0xa9, 0x92, 0xe2, 0x82, 0xac, 0xd0, 'b', 0xf0, 0x9f, 0x98, 0x80, 0 };
	static const struct {
		int32_t cp;
		size_t past;
	} WANT[] = { { 'a', 1 }, { 0xe9, 3 }, { 0x2019, 4 }, { 0x20ac, 7 }, { 0xd0, 8 }, { 'b', 9 }, { 0x1f600, 13 } };
	uint8_t bytes[KP_TEXT_UTF8_MAX];
	char out[16], back[16];
	size_t at = 0, k;
	int b;
	for (b = 0; b < 256; b++) {
		int32_t cp = kp_text_from_byte((uint8_t)b);
		kp_t_eq(T, kp_text_byte(cp), b, "byte %d", b);
	}
	kp_t_eq(T, kp_text_from_byte(0x92), 0x2019, NULL);
	kp_t_eq(T, kp_text_from_byte(0x81), 0x81, "undefined in Windows: its C1 control");
	kp_t_eq(T, kp_text_byte(0x041b), -1, "no slot");
	kp_t_eq(T, kp_text_byte(-1), -1, NULL);
	for (k = 0; k < sizeof WANT / sizeof WANT[0]; k++) {
		kp_t_eq(T, kp_text_next(MIXED, KP_TEXT_NUL_TERMINATED, &at), WANT[k].cp, "character %d", (int)k);
		kp_t_eq(T, (int64_t)at, (int64_t)WANT[k].past, "past character %d", (int)k);
	}
	kp_t_eq(T, MIXED[at], 0, "the end");
	kp_t_eq(T, (int64_t)kp_text_chars(MIXED), 7, NULL);
	kp_t_eq(T, (int64_t)kp_text_prev(MIXED, 3), 1, "before the 2 bytes' next");
	kp_t_eq(T, (int64_t)kp_text_prev(MIXED, 7), 4, NULL);
	kp_t_eq(T, (int64_t)kp_text_prev(MIXED, 0), 0, NULL);
	kp_t_eq(T, (int64_t)kp_text_floor(MIXED, 6), 4, "inside the euro");
	kp_t_eq(T, (int64_t)kp_text_floor(MIXED, 7), 7, "a start stays");
	kp_t_eq(T, (int64_t)kp_text_copy(out, 3, "a\303\251b"), 1, "no half a character");
	kp_t_eq_str(T, out, "a", NULL);
	kp_t_eq(T, (int64_t)kp_text_copy(out, 4, "a\303\251b"), 3, NULL);
	kp_t_eq(T, (int64_t)kp_text_copy_chars(out, sizeof out, "\303\251\303\251x", 2), 4, "2 characters of 2 bytes");
	kp_t_eq_str(T, out, "\303\251\303\251", NULL);
	kp_t_eq(T, (int64_t)kp_text_copy_chars(out, sizeof out, "abc", 9), 3, "fewer than the limit");
	kp_t_eq(T, (int64_t)kp_text_copy_chars(out, 3, "a\303\251b", 9), 1, "no half a character at the buffer's end");
	kp_t_eq_str(T, out, "a", NULL);
	kp_t_eq(T, (int64_t)kp_text_copy_chars(out, sizeof out, "a\351b", 2), 2, "a stray byte is a character");
	kp_t_eq(T, (int64_t)kp_text_encode(0xe9, bytes), 2, NULL);
	kp_t_eq(T, (int64_t)kp_text_encode(0x20ac, bytes), 3, NULL);
	kp_t_eq(T, (int64_t)kp_text_encode(0x1f600, bytes), 4, NULL);
	kp_t_eq(T, (int64_t)kp_text_encode(0xd800, bytes), 0, "a surrogate");
	kp_t_eq(T, (int64_t)kp_text_from_legacy("K\351\222", out, sizeof out), 6, NULL);
	kp_t_eq_str(T, out, "K\303\251\342\200\231", NULL);
	kp_t_eq(T, (int64_t)kp_text_to_legacy(out, back, sizeof back), 3, NULL);
	kp_t_eq_str(T, back, "K\351\222", "the way back");
	kp_t_eq(T, (int64_t)kp_text_from_legacy("\351\351", out, 4), 2, "cut on a boundary");
	kp_t_eq(T, (int64_t)kp_text_to_legacy("a\320\233b", back, sizeof back), 2, "no byte: left out");
	kp_t_eq(T, (int64_t)kp_text_to_legacy_or("a\320\233b\303\251", back, sizeof back, KP_TEXT_LEGACY_DEFAULT), 4,
		"no byte: the network's default character");
	kp_t_eq_str(T, back, "a?b\351", NULL);
	kp_t_eq(T, (int64_t)kp_text_to_legacy_or("\320\232\320\276", back, sizeof back, KP_TEXT_LEGACY_DEFAULT), 2,
		"a name of characters windows-1252 lacks is not left empty");
}

/* kp_ascii_*: only ASCII's letters fold (the C locale's _stricmp, with no C library locale between), so a UTF-8 or
 * windows-1252 byte compares as itself and orders above every ASCII one. */
static void ascii_compares_fold_only_ascii_letters(KpT *T)
{
	char key[32];
	kp_t_ok(T, kp_ascii_lower('A') == 'a' && kp_ascii_lower('Z') == 'z' && kp_ascii_lower('@') == '@'
		&& kp_ascii_lower('[') == '[' && kp_ascii_lower('\xc9') == '\xc9', "'A'..'Z' alone fold");
	kp_t_eq(T, kp_ascii_casecmp("Zebra", "zEBRA"), 0, NULL);
	kp_t_ok(T, kp_ascii_casecmp("_", "a") < 0 && kp_ascii_casecmp("a", "_") > 0, "'_' (0x5f) before the folded 'a'");
	kp_t_ok(T, kp_ascii_casecmp("ab", "abc") < 0 && kp_ascii_casecmp("abc", "AB") > 0, "the shorter first");
	kp_t_ok(T, kp_ascii_casecmp("\xc3\x89", "\xc3\xa9") != 0, "a UTF-8 letter does not fold");
	kp_t_ok(T, kp_ascii_casecmp("\xc9", "z") > 0, "a windows-1252 byte above every ASCII one");
	kp_t_eq(T, kp_ascii_ncasecmp("COM1.txt", "com", 3), 0, "_strnicmp: the first n bytes");
	kp_t_eq(T, kp_ascii_ncasecmp("ab", "AB\0x", 4), 0, "both ended within n");
	kp_t_ok(T, kp_ascii_ncasecmp("a", "ab", 2) < 0, "one ended within n");
	kp_t_eq(T, kp_ascii_ncasecmp("a", "b", 0), 0, "no bytes compared");
	kp_t_ok(T, kp_ascii_ends_with("Map.SCX", ".scx") && kp_ascii_ends_with(".rep", ".REP"), NULL);
	kp_t_ok(T, !kp_ascii_ends_with("rep", ".rep") && !kp_ascii_ends_with("map.scm", ".scx"), NULL);
	kp_t_ok(T, kp_ascii_ends_with("map", "") && kp_ascii_ends_with("", ""), "every string ends in the empty one");
	kp_ascii_path_key("Rez\\GluScore.BIN", key, sizeof key);
	kp_t_ok(T, strcmp(key, "rez/gluscore.bin") == 0, "%s", key);
	kp_ascii_path_key("ABCDEFGHIJKLMNOPQRS", key, 5);
	kp_t_ok(T, strcmp(key, "abcd") == 0, "cut at size - 1: %s", key);
	snprintf(key, sizeof key, "Maps\\Replays\\LastReplay.REP");
	kp_ascii_path_key(key, key, sizeof key);
	kp_t_ok(T, strcmp(key, "maps/replays/lastreplay.rep") == 0, "in place: %s", key);
	kp_t_ok(T, kp_ascii_path_char('\\') == '/' && kp_ascii_path_char('/') == '/' && kp_ascii_path_char('Q') == 'q'
		&& kp_ascii_path_char('\xc9') == '\xc9' && kp_ascii_path_char(':') == ':', "only the separator and 'A'..'Z' change");
}

/* A character with no glyph has no width and its text goes on, in the drawing as in the measuring; a stray byte whose
 * slot is empty still stops the text where the original's engine did (ADR 0016). */
static void text_skips_a_character_with_no_glyph(KpT *T)
{
	KpUiText t;
	uint8_t *narrow;
	const uint8_t *f;
	size_t fn;
	int32_t a, b;
	if (!kp_t_ready(T, "test_kp_ui.text_skips_a_character_with_no_glyph", UI_FILES)) return;
	f = font(T, "font10", &fn);
	narrow = (uint8_t *)malloc(fn);
	kp_t_ok(T, narrow != NULL, "out of memory");
	kp_t_defer(T, free, narrow);
	memcpy(narrow, f, fn);
	narrow[5] = 0x7f; /* the FNT header's last code: none of the slots past ASCII */
	setup(T, &t, narrow, fn);
	a = kp_ui_char_width(&t, 'A');
	b = kp_ui_char_width(&t, 'B');
	kp_t_eq(T, kp_ui_text_width(&t, (const uint8_t *)"A\303\251B"), a + b, "the measuring");
	kp_t_eq(T, (int64_t)kp_ui_text_span(&t, (const uint8_t *)"A\303\251B", 0, 4), 4, "the drawing goes on");
	kp_t_eq(T, t.x, 5 + a + b, NULL);
	setup(T, &t, narrow, fn);
	kp_t_eq(T, (int64_t)kp_ui_text_span(&t, (const uint8_t *)"A\320\233B", 0, 4), 4, "a code point past the slots");
	kp_t_eq(T, t.x, 5 + a + b, NULL);
	setup(T, &t, narrow, fn);
	kp_t_eq(T, (int64_t)kp_ui_text_span(&t, (const uint8_t *)"A\351B", 0, 3), 1, "a stray byte stops it");
	kp_t_eq(T, t.x, 5 + a, NULL);
}

/* The score screen's roster holds what a profile's name holds: 24 characters of any width (ADR 0016). */
static void score_roster_holds_a_name_of_wide_characters(KpT *T)
{
	KpOracleUi *u;
	KpOracleGame *game;
	KpUiScoreData d;
	char name[2 * 25 + 1];
	const char *kept;
	int k;
	if (!kp_t_ready(T, "test_kp_ui.score_roster_holds_a_name_of_wide_characters", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	game = terran01(T);
	hud(T, u->ui, game->g);
	for (k = 0; k < 25; k++) memcpy(name + 2 * k, "\303\251", 3);
	kp_ui_score_data(u->ui, game->g, VICTORY, name, 20, &d);
	kept = d.roster[game->g->local_player].name;
	kp_t_eq(T, (int64_t)kp_text_chars((const uint8_t *)kept), 24, "the original's 24 characters");
	kp_t_eq(T, (int64_t)strlen(kept), 48, "each whole");
}

/* A tab that reorders the score screen's rows rebinds each row's name to another player through SetControlText 0x4c2820:
 * the names' controls repainted, their background with them, not the new text over the old (GitHub issue #5). */
static void score_tab_repaints_the_rows_names(KpT *T)
{
	KpOracleUi *u;
	KpOracleGame *game;
	KpUi *ui;
	KpUiScoreData d;
	Clock clock;
	int32_t dialog, tab, name;
	int r;
	if (!kp_t_ready(T, "test_kp_ui.score_tab_repaints_the_rows_names", UI_FILES)) return;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	ui = u->ui;
	game = terran01(T);
	hud(T, ui, game->g);
	kp_ui_end_game(ui);
	kp_ui_score_data(ui, game->g, VICTORY, "Player", 20, &d);
	kp_t_ok(T, d.count >= 2, "more than one row (%d)", d.count);
	kp_t_ok(T, kp_ui_score_open(ui, &d) >= 0, "the score screen");
	dialog = ui->score.dialog;
	clock.ui = ui;
	clock.now = ui->now;
	frames(&clock, SCORE_SETTLE_FRAMES); /* the slide-in and the Overview's count-up to their ends */
	for (r = 0; r < d.count; r++) {
		name = kp_ui_find_control(ui, dialog, (int16_t)(SCORE_ROW_FIRST + SCORE_ROW_CONTROLS * r + 1));
		kp_t_ok(T, name >= 0, "row %d's name", r);
		kp_t_ok(T, (ui->controls[name].flags & (KP_UI_VISIBLE | KP_UI_DIRTY)) == KP_UI_VISIBLE,
			"row %d's name shown and painted", r);
	}
	tab = kp_ui_find_control(ui, dialog, SCORE_TAB_STRUCTURES);
	kp_t_ok(T, tab >= 0, "the Structures tab");
	(void)kp_ui_send_user(ui, tab, KP_UI_CLOSE, 0);
	kp_t_eq(T, ui->score.tab, 2, "the Structures tab selected");
	for (r = 0; r < d.count; r++) {
		const KpUiControl *c;
		name = kp_ui_find_control(ui, dialog, (int16_t)(SCORE_ROW_FIRST + SCORE_ROW_CONTROLS * r + 1));
		c = &ui->controls[name];
		kp_t_ok(T, (c->flags & KP_UI_DIRTY) != 0, "row %d's name to repaint", r);
		kp_t_eq_str(T, (const char *)c->text, ui->score.data.roster[ui->score.rows[r].roster].name, "row %d's player", r);
	}
}

/* A pause kp_core takes itself (a trigger's Pause Game, the result dialog's) takes PauseGame 0x47cbb0's tick: the
 * interface's UnpauseGame 0x47cc10 later discounts the seconds since it, not since an older pause or the clock's start
 * (issue #4: the score screen's elapsed time 00:00). */
static void core_pause_takes_the_pause_tick(KpT *T)
{
	KpOracleUi *u;
	KpOracleGame *game;
	KpUi *ui;
	if (!kp_t_ready(T, "test_kp_ui.core_pause_takes_the_pause_tick", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	ui = u->ui;
	game = terran01(T);
	hud(T, ui, game->g);
	ui->paused_seconds = 0;
	ui->now = 100000;
	kp_scalar_set(game->g, KP_PAUSED, 1); /* TrigActPauseGame 0x4b6020 */
	kp_ui_game_event(ui, KP_EVENT_TRIGGER_PAUSE, 1, 0, 0, NULL);
	ui->now = 103500;
	kp_ui_unpause_game(ui, 1);
	kp_t_eq(T, (int64_t)ui->paused_seconds, 3, "the trigger's pause");
	ui->now = 200000;
	kp_scalar_set(game->g, KP_PAUSED, 1); /* TickResultDialogTimer 0x4be340 */
	kp_ui_game_event(ui, KP_EVENT_GAME_RESULT, VICTORY, 0, 0, NULL);
	kp_t_eq(T, (int64_t)ui->paused_seconds, 3, "the result dialog opens over no paused time");
	kp_t_eq(T, kp_scalar(game->g, KP_PAUSED), 1, "its game paused");
}

/* The canvas lists a glyph by its code point and a code point past 255 stays a code point: its byte slot says whether the
 * vector font draws it. */
static void vector_text_takes_code_points_past_a_byte(KpT *T)
{
	KpOracleUi *u;
	KpUi *ui;
	KpUiCanvas *c;
	KpUiSurface s;
	KpUiText t;
	uint8_t codes[256];
	int32_t k;
	if (!kp_t_ready(T, "test_kp_ui.vector_text_takes_code_points_past_a_byte", UI_FILES)) return;
	u = kp_t_ui(T, 0);
	ui = u->ui;
	c = vt_canvas(T, 200, 40);
	memset(codes, 1, sizeof codes);
	s = vt_surface(T, 0);
	kp_ui_set_vector_text(ui, 1, 1, codes);
	kp_ui_text_init(&t);
	kp_ui_text_select_font(&t, ui->font_files[1], ui->font_file_sizes[1]);
	kp_ui_text_set_rows(&t, ui->game_rows, ui->game_rows_size);
	t.target = &s;
	t.log = &ui->glyph_log;
	kp_ui_draw_text(&t, 4, 4, (const uint8_t *)"A\342\200\231\320\233\222B"); /* A, U+2019, U+041B, byte 0x92, B */
	kp_t_eq(T, (int64_t)ui->glyph_log.count, 4, "U+041B has no glyph yet");
	kp_t_eq(T, ui->glyph_log.glyphs[1].code, 0x2019, "the log keeps the code point");
	kp_t_eq(T, ui->glyph_log.glyphs[2].code, 0x2019, "a stray byte reads as the same");
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_layer(ui, c, &s, 10, 5);
	kp_ui_canvas_text_end(ui, c);
	kp_ui_canvas_end(c);
	kp_t_eq(T, c->glyph_count, 4, NULL);
	kp_t_eq(T, c->glyphs[1].code, 0x2019, NULL);
	codes[0x92] = 0;
	kp_ui_set_vector_text(ui, 1, 1, codes);
	kp_ui_draw_text(&t, 4, 4, (const uint8_t *)"A\342\200\231");
	kp_ui_canvas_begin(ui, c);
	kp_ui_canvas_layer(ui, c, &s, 10, 5);
	kp_ui_canvas_text_end(ui, c);
	kp_ui_canvas_end(c);
	for (k = 0; k < c->glyph_count; k++) kp_t_ok(T, c->glyphs[k].code != 0x2019, "the slot the vector font lacks stays a bitmap");
	kp_ui_set_vector_text(ui, 0, 0, NULL);
}

/* The original's bytes and their UTF-8 take the same glyphs; a code point in no font has no width and the text goes on
 * (a byte slot outside the font still ends a drawn text, as the original's). */
static void text_finds_glyphs_by_code_point(KpT *T)
{
	size_t fn;
	const uint8_t *f;
	KpUiText t;
	int32_t a, b, e_acute, quote;
	if (!kp_t_ready(T, "test_kp_ui.text_finds_glyphs_by_code_point", UI_FILES)) return;
	f = font(T, "font10", &fn);
	setup(T, &t, f, fn);
	a = kp_ui_char_width(&t, 'A');
	b = kp_ui_char_width(&t, 'B');
	e_acute = kp_ui_char_width(&t, 0xe9);
	quote = kp_ui_char_width(&t, 0x92);
	kp_t_ok(T, a > 0 && e_acute > 0 && quote > 0, "the font has them");
	kp_t_eq(T, kp_ui_text_width(&t, (const uint8_t *)"\303\251"), e_acute, "UTF-8");
	kp_t_eq(T, kp_ui_text_width(&t, (const uint8_t *)"\351"), e_acute, "the byte");
	kp_t_eq(T, kp_ui_text_width(&t, (const uint8_t *)"\342\200\231"), quote, "UTF-8 of byte 0x92");
	kp_t_eq(T, kp_ui_text_width(&t, (const uint8_t *)"\222"), quote, "byte 0x92");
	kp_t_eq(T, kp_ui_text_width(&t, (const uint8_t *)"A\320\233B"), a + b, "no glyph anywhere: no width");
	kp_t_ok(T, kp_ui_has_glyph(&t, 0xe9) && kp_ui_has_glyph(&t, 'A'), NULL);
	kp_t_ok(T, !kp_ui_has_glyph(&t, 0x041b) && !kp_ui_has_glyph(&t, 0x1b), NULL);
	kp_t_eq(T, (int64_t)kp_ui_text_fit_length(&t, (const uint8_t *)"A\303\251B", a + e_acute), 3, "whole characters");
	kp_t_eq(T, (int64_t)kp_ui_text_fit_length(&t, (const uint8_t *)"A\303\251B", a + e_acute - 1), 1, NULL);
	t.x = 0;
	t.clip_left = 0;
	t.clip_right = 32767;
	kp_t_eq(T, (int64_t)kp_ui_find_line_break(&t, (const uint8_t *)"\303\251A", 0), 3, "the whole line");
	kp_t_eq(T, t.x, e_acute + a, "its width");
	t.x = 0;
	t.wrap = 0;
	kp_t_eq(T, (int64_t)kp_ui_find_line_break(&t, (const uint8_t *)"\303\251A", 0), 3, "unwrapped too");
	kp_t_eq(T, t.x, e_acute + a, NULL);
}

/* IsInvalidFileName 0x408300 (the new ID's and the save's names): control bytes, network.tbl string 17's characters,
 * an empty name and the DOS device names before the first dot (strchr 0x4d0610: "nul.a.b" is refused). */
static void file_names_the_game_refuses(KpT *T)
{
	static const struct {
		const char *name;
		int invalid;
	} CASES[] = {
		{ "Kop", 0 }, { "my save 1", 0 }, { "console", 0 }, { "com10", 0 }, { "lpt", 0 }, { "con", 1 }, { "CON", 1 },
		{ "con.txt", 1 }, { "nul.a.b", 1 }, { "aux.b.txt", 1 }, { "a.nul", 0 }, { "a.b.con", 0 }, { "clock$", 1 }, { "a*b", 1 }, { "a/b", 1 }, { "a?", 1 }, { "", 1 },
		{ "a\1b", 1 }, { "c:name", 0 },
	};
	KpOracleUi *u;
	size_t k;
	if (!kp_t_ready(T, "test_kp_ui.file_names_the_game_refuses", UI_FILES)) return;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	for (k = 0; k < sizeof CASES / sizeof CASES[0]; k++) {
		kp_t_eq(T, kp_ui_invalid_file_name(u->ui, CASES[k].name, 28, 0) != 0, CASES[k].invalid, "%s", CASES[k].name);
	}
	kp_t_eq(T, kp_ui_invalid_file_name(u->ui, "dir/con", 28, 1) != 0, 1, NULL);
	kp_t_eq(T, kp_ui_invalid_file_name(u->ui, "dir/name", 28, 1) != 0, 0, NULL);
	kp_t_eq(T, kp_ui_invalid_file_name(u->ui, "abcdefghij", 5, 0) != 0, 1, "not terminated within the limit");
	kp_t_eq(T, kp_ui_invalid_file_name(u->ui, "\320\233\320\233\320\233\320\233", 5, 0) != 0, 0, "the limit counts characters");
	kp_t_eq(T, kp_ui_invalid_file_name(u->ui, "\320\233\320\233\320\233\320\233\320\233", 5, 0) != 0, 1, NULL);
}

/* A wider layout's game view (kp_ui_set_view, plan section 2a): the pointer over a unit right of the original's 640
 * columns chooses the unit's cursor (GetPointerCursorId 0x43e6d0's view rectangle), which the original's 640 x 400 view
 * leaves to the arrow. */
static void view_widens_the_game_area(KpT *T)
{
	KpOracleGame *og;
	KpGame *g;
	KpOracleUi *u;
	int64_t px = -1, py = -1, x, y, sx, sy, lx, ly;
	int k;
	if (!kp_t_ready(T, "test_kp_ui.view_widens_the_game_area", GAME_FILES)) return;
	og = terran01(T);
	g = og->g;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 1);
	u->ui->now = 1000;
	hud(T, u->ui, g);
	for (y = 64; y <= 64 * 32 && px < 0; y += 16) { /* a map point of a unit the local player owns */
		for (x = 700; x <= 64 * 32; x += 16) {
			int64_t n = kp_ui_pick_unit(u->ui, (int32_t)x, (int32_t)y);
			if (n != 0 && g->u.owner[n] == g->local_player) {
				px = x;
				py = y;
				break;
			}
		}
	}
	kp_t_ok(T, px >= 0, "a unit of the local player right of x 700");
	sx = px - 800;
	sy = max64(0, py - 200);
	lx = px - sx;
	ly = py - sy;
	for (k = 0; k < 2; k++) {
		if (k == 1) kp_ui_set_view(u->ui, 1024, 400);
		kp_ui_set_screen(u->ui, (int32_t)sx, (int32_t)sy);
		kp_ui_set_over_console(u->ui, 0);
		kp_t_ui_input(u->ui, 3, lx, ly); /* the mouse moves over the unit */
		kp_ui_cursor_update(u->ui, (int32_t)(lx * 640 / 1024), (int32_t)ly);
		kp_t_eq(T, u->ui->cursor, k == 0 ? 0 : 6, k == 0 ? "the original's view ends at x 639"
			: "the local player's unit (GetUnitHoverCursorId 0x43ea90)");
	}
}

/* A loaded save (kp_load) replaces the selection under the console: the console takes the loaded game's (its status
 * unit), and the network's mirror is the loaded game's row (the selection commands go by it). */
static void loaded_save_refreshes_the_console(KpT *T)
{
	KpOracleGame *og;
	KpGame *g;
	KpOracleUi *u;
	int64_t own[KP_UNITS], n, ref;
	uint8_t *bytes, *row;
	size_t size, row_size;
	KpError err;
	int count = 0, k;
	if (!kp_t_ready(T, "test_kp_ui.loaded_save_refreshes_the_console", GAME_FILES)) return;
	og = terran01(T);
	g = og->g;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 1);
	u->ui->now = 1000;
	hud(T, u->ui, g);
	for (n = 1; n <= KP_UNITS; n++) {
		if (g->u.owner[n] == g->local_player && g->u.type[n] == 0) own[count++] = n;
	}
	kp_t_ok(T, count >= 2, "two Marines of the local player");
	kp_select_locally(g, &own[0], 1);
	kp_ui_hud_frame(u->ui);
	kp_t_eq(T, u->ui->hud.status_unit, own[0], NULL);
	kp_t_ok(T, kp_save(g, og->name, og->identity, &bytes, &size, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, bytes);
	kp_select_locally(g, &own[1], 1);
	kp_ui_hud_frame(u->ui);
	kp_t_eq(T, u->ui->hud.status_unit, own[1], NULL);
	ref = kp_unit_ref(g, own[0]);
	kp_command_select(g, g->local_player, &ref, 1); /* the network's row the save keeps */
	kp_t_ok(T, kp_save(g, og->name, og->identity, &row, &row_size, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, row);
	ref = kp_unit_ref(g, own[1]);
	kp_command_select(g, g->local_player, &ref, 1);
	kp_t_ok(T, kp_load(g, bytes, size, og->name, og->identity, &err) == 0, "%s", err.msg);
	kp_ui_hud_frame(u->ui);
	kp_t_eq(T, u->ui->hud.status_unit, own[0], "the loaded game's selection");
	kp_t_ok(T, kp_load(g, row, row_size, og->name, og->identity, &err) == 0, "%s", err.msg);
	kp_ui_hud_frame(u->ui);
	kp_t_ok(T, g->net_mirror[0] != 0, "the network's mirror holds the loaded row");
	for (k = 0; k < 12; k++) kp_t_eq(T, g->net_mirror[k], g->selections[g->local_record][k], "the mirror's slot %d", k + 1);
}

/* A wider view centres a unit at its own centre (CenterScreenOnUnit 0x422b10 by tiles: 10, 6 of the original's
 * 640 x 400; 20, 10 of 1280 x 640). */
static void wide_view_centres_the_status_unit(KpT *T)
{
	KpOracleGame *og;
	KpGame *g;
	KpOracleUi *u;
	int64_t n, unit = 0;
	int32_t x = 0, y = 0;
	if (!kp_t_ready(T, "test_kp_ui.wide_view_centres_the_status_unit", GAME_FILES)) return;
	og = terran01(T);
	g = og->g;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 1);
	u->ui->now = 1000;
	hud(T, u->ui, g);
	kp_ui_set_view(u->ui, 1280, 640);
	for (n = 1; n <= KP_UNITS; n++) { /* a unit whose centred view stays inside the map's limits */
		int64_t tx = g->u.x[n] / 32, ty = g->u.y[n] / 32;
		if (g->u.type[n] < 228 && tx >= 21 && tx <= 43 && ty >= 11 && ty <= 50) {
			unit = n;
			break;
		}
	}
	kp_t_ok(T, unit != 0, "a unit away from the map's edges");
	kp_select_locally(g, &unit, 1);
	kp_ui_hud_frame(u->ui);
	kp_ui_set_screen(u->ui, 0, 0);
	kp_t_ui_input(u->ui, COMMAND, 40036, 0);
	kp_t_ok(T, take_camera(u->ui, &x, &y), "the view moved");
	kp_t_eq(T, x, (g->u.x[unit] / 32 - 20) * 32, NULL);
	kp_t_eq(T, y, (g->u.y[unit] / 32 - 10) * 32, NULL);
}

/* "Show Tips at Startup" opens the tips at a new game's start (RunGame 0x445310), not at a saved game's
 * (WasLoadedFromSave 0x499870), and the mark goes with that console (ClearLoadedFromSave 0x499880). */
static const char *console_tips(KpT *T, KpOracleUi **out, int from_save, char *name, size_t size)
{
	KpOracleGame *game = terran01(T);
	KpOracleUi *u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 1);
	u->ui->now = 1000;
	u->ui->options |= 0x100;
	if (from_save) u->ui->from_save = 1;
	hud(T, u->ui, game->g);
	*out = u;
	return u->ui->modeless >= 0 ? kp_t_ui_bin(u->ui, u->ui->modeless, name, size) : "";
}

static void tips_wait_for_a_new_game(KpT *T)
{
	KpOracleUi *u;
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.tips_wait_for_a_new_game", GAME_FILES)) return;
	kp_t_eq_str(T, console_tips(T, &u, 0, name, sizeof name), "rez\\tips_dlg.bin", "a new game's tips");
	kp_t_eq_str(T, console_tips(T, &u, 1, name, sizeof name), "", "none for a saved game");
	kp_ui_end_game(u->ui);
	hud(T, u->ui, terran01(T)->g);
	kp_t_eq_str(T, u->ui->modeless >= 0 ? kp_t_ui_bin(u->ui, u->ui->modeless, name, sizeof name) : "", "rez\\tips_dlg.bin",
		"the next new game's again");
}

typedef struct {
	KpT *T;
	KpUi *ui;
	Clock clock;
} Menu;

static void key(Menu *m, uint16_t vk, int ch, int n)
{
	kp_ui_window_key(m->ui, 1, vk, 0);
	if (ch) kp_ui_window_char(m->ui, (uint16_t)ch, 0);
	kp_ui_window_key(m->ui, 0, vk, 0);
	frames(&m->clock, n);
}

static const char *modeless(KpUi *ui, char *name, size_t size)
{
	return ui->modeless >= 0 ? kp_t_ui_bin(ui, ui->modeless, name, size) : "";
}

static Menu *game_menu(KpT *T, KpGame *g)
{
	Menu *m = (Menu *)calloc(1, sizeof *m);
	KpOracleUi *u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	kp_t_ok(T, m != NULL, "out of memory");
	kp_t_defer(T, free, m);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 1);
	m->T = T;
	m->ui = u->ui;
	m->clock.ui = u->ui;
	m->clock.now = 1000;
	u->ui->now = 1000;
	hud(T, u->ui, g);
	return m;
}

static void game_menus_quit_the_mission(KpT *T)
{
	KpOracleGame *og;
	Menu *m;
	KpUiSoundCommand commands[KP_UI_SOUND_COMMANDS];
	size_t n, k;
	int clicks = 0;
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.game_menus_quit_the_mission", GAME_FILES)) return;
	og = terran01(T);
	m = game_menu(T, og->g);
	frames(&m->clock, 5);
	key(m, 0x79, 0, 10); /* F10: the console's MENU */
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\gamemenu.bin", NULL);
	kp_t_eq(T, kp_scalar(og->g, KP_PAUSED), 1, NULL);
	m->ui->sound.device = 1;
	m->ui->sound.effects = 50;
	kp_ui_take_sound_commands(m->ui, commands, KP_UI_SOUND_COMMANDS);
	key(m, 0x4a, 'j', 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\objctdlg.bin", NULL);
	n = kp_ui_take_sound_commands(m->ui, commands, KP_UI_SOUND_COMMANDS);
	for (k = 0; k < n; k++) clicks += commands[k].type == 9 && commands[k].sound == 15;
	kp_t_eq(T, clicks, 1, "the fired button's UI click (GameDialogCallback 0x443f20, PlayUiClickSound 0x49e460)");
	key(m, 0x1b, 27, 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\gamemenu.bin", NULL);
	key(m, 0x45, 'e', 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\abrtmenu.bin", NULL);
	key(m, 0x51, 'q', 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\quit2mnu.bin", NULL);
	key(m, 0x51, 'q', 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "", NULL);
	kp_t_eq(T, m->ui->game_exit, 4, NULL);
	kp_t_eq(T, kp_scalar(og->g, KP_PAUSED), 0, NULL);
}

/* Our video options (koprulu\video.bin, in place of the original's rez\video.bin): opened from the options menu by
 * V; its option buttons show the host's choices and set them (each change counted in the serial the host follows),
 * the choices the host lacks are disabled, Cancel puts every choice back and OK counts a commit. */
static int32_t video_control(Menu *m, int16_t id) { return kp_ui_find_control(m->ui, m->ui->modeless, id); }
static int chosen(Menu *m, int16_t id) { return m->ui->controls[video_control(m, id)].words36[0] == 1; }

static void choose(Menu *m, int16_t id)
{
	(void)kp_ui_send_user(m->ui, video_control(m, id), KP_UI_CLOSE, 0); /* the option button's activation */
	frames(&m->clock, 2);
}

static void video_options_set_and_revert(KpT *T)
{
	KpOracleGame *og;
	Menu *m;
	KpUiVideoOptions *o;
	uint32_t serial;
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.video_options_set_and_revert", GAME_FILES)) return;
	og = terran01(T);
	m = game_menu(T, og->g);
	o = &m->ui->video_options;
	/* no x4 art, no TrueType fonts; SDL_GPU built, a desktop's window */
	o->available = KP_VIDEO_HAS_HD2 | KP_VIDEO_HAS_GPU | KP_VIDEO_HAS_FULLSCREEN;
	o->gpu_name = "Metal";
	frames(&m->clock, 5);
	key(m, 0x79, 0, 10); /* F10, Options, Video */
	key(m, 0x4f, 'o', 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\options.bin", NULL);
	key(m, 0x56, 'v', 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "koprulu\\video.bin", NULL);
	kp_t_ok(T, chosen(m, 10) && chosen(m, 20) && chosen(m, 30) && chosen(m, 40) && chosen(m, 60) && chosen(m, 70),
		"each choice Auto");
	kp_t_eq_str(T, (const char *)m->ui->controls[video_control(m, 72)].text, "Metal", "SDL_GPU's button the host's API");
	kp_t_ok(T, !(m->ui->controls[video_control(m, 72)].flags & KP_UI_DISABLED), "SDL_GPU offered");
	kp_t_ok(T, chosen(m, 52) && !chosen(m, 50), "the portraits animated");
	kp_t_ok(T, !(m->ui->controls[video_control(m, 12)].flags & KP_UI_DISABLED), "HD (2x) offered");
	kp_t_ok(T, (m->ui->controls[video_control(m, 13)].flags & KP_UI_DISABLED) != 0, "HD (4x) disabled");
	kp_t_ok(T, (m->ui->controls[video_control(m, 42)].flags & KP_UI_DISABLED) != 0, "the vector text disabled");
	kp_t_ok(T, !(m->ui->controls[video_control(m, 32)].flags & KP_UI_DISABLED), "HD (2x)'s water masks: animated water");
	kp_t_ok(T, (m->ui->controls[video_control(m, 62)].flags & KP_UI_DISABLED) != 0, "the lighting disabled");
	kp_t_ok(T, !(m->ui->controls[video_control(m, 61)].flags & KP_UI_DISABLED), "the sprites unlit offered");
	kp_t_ok(T, video_control(m, KP_VIDEO_ID_NOTE) >= 0, "the note is in the dialog");
	kp_t_ok(T, !(m->ui->controls[video_control(m, KP_VIDEO_ID_NOTE)].flags & KP_UI_VISIBLE),
		"an HD variant in the data: no note");
	serial = o->serial;
	choose(m, 12);
	kp_t_eq(T, o->graphics, KP_GRAPHICS_HD2, "HD (2x)");
	kp_t_ok(T, chosen(m, 12) && !chosen(m, 10), "one button of the group");
	choose(m, 22);
	kp_t_eq(T, o->fog, KP_FOG_SMOOTH, "the smooth fog");
	kp_t_ok(T, chosen(m, 12), "the art's group untouched");
	choose(m, 31);
	kp_t_eq(T, o->water, KP_WATER_STILL, "still water");
	choose(m, 50);
	kp_t_eq(T, m->ui->portrait.mode, KP_UI_PORTRAITS_NONE, "no portraits");
	choose(m, 61);
	kp_t_eq(T, o->lighting, KP_LIGHTING_OFF, "the sprites unlit");
	choose(m, 71);
	kp_t_eq(T, o->renderer, KP_RENDERER_GL, "OpenGL at the next start");
	kp_t_ok(T, (m->ui->controls[video_control(m, KP_VIDEO_ID_FULLSCREEN)].flags & KP_UI_VISIBLE) != 0
		&& !chosen(m, KP_VIDEO_ID_FULLSCREEN), "the full screen's box, a window's");
	choose(m, KP_VIDEO_ID_FULLSCREEN);
	kp_t_ok(T, o->fullscreen == 1 && chosen(m, KP_VIDEO_ID_FULLSCREEN), "full screen");
	choose(m, KP_VIDEO_ID_FULLSCREEN);
	kp_t_ok(T, o->fullscreen == 0 && !chosen(m, KP_VIDEO_ID_FULLSCREEN), "turned back");
	choose(m, KP_VIDEO_ID_FULLSCREEN);
	kp_t_eq(T, o->serial, serial + 9, "each change counted");
	key(m, 0x43, 'c', 10); /* Cancel */
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\options.bin", NULL);
	kp_t_ok(T, o->graphics == KP_VIDEO_AUTO && o->fog == KP_VIDEO_AUTO && o->water == KP_VIDEO_AUTO
		&& o->lighting == KP_VIDEO_AUTO && o->renderer == KP_VIDEO_AUTO && o->fullscreen == 0, "put back");
	kp_t_eq(T, m->ui->portrait.mode, KP_UI_PORTRAITS_ANIMATED, "the portraits put back");
	kp_t_ok(T, o->serial > serial + 9 && m->ui->options_committed == 0, "a change, no commit");
	/* the context takes the BC blocks */
	o->available = KP_VIDEO_HAS_HD2 | KP_VIDEO_HAS_LIGHTING | KP_VIDEO_HAS_GPU;
	key(m, 0x56, 'v', 10);
	kp_t_ok(T, !(m->ui->controls[video_control(m, 62)].flags & KP_UI_DISABLED), "the lighting offered");
	choose(m, 12);
	choose(m, 62);
	choose(m, 72);
	/* the window full screen by its own key or button under the dialog: its box follows, and Cancel's state */
	kp_ui_video_fullscreen(m->ui, 1);
	kp_t_ok(T, !(m->ui->controls[video_control(m, KP_VIDEO_ID_FULLSCREEN)].flags & KP_UI_VISIBLE),
		"no window to change (a phone): no box");
	kp_t_ok(T, chosen(m, KP_VIDEO_ID_FULLSCREEN) && m->ui->options_snapshot.video.fullscreen == 1, "the window's change");
	key(m, 0x4f, 'o', 10); /* OK: back to the game */
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "", NULL);
	kp_t_eq(T, o->graphics, KP_GRAPHICS_HD2, "kept");
	kp_t_eq(T, o->lighting, KP_LIGHTING_ON, "the lighting kept");
	kp_t_eq(T, o->renderer, KP_RENDERER_GPU, "SDL_GPU kept");
	kp_t_eq(T, o->fullscreen, 1, "the full screen kept");
	kp_t_eq(T, m->ui->options_committed, KP_UI_SECTION_VIDEO, "a commit");
	kp_t_eq(T, m->ui->gamma, KP_UI_GAMMA_DEFAULT, "the gamma untouched");
	o->available = 0; /* nothing imported: no HD art, no water masks; GL alone (a phone, the web) */
	o->gpu_name = NULL;
	key(m, 0x79, 0, 10);
	key(m, 0x4f, 'o', 10);
	key(m, 0x56, 'v', 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "koprulu\\video.bin", NULL);
	kp_t_ok(T, (m->ui->controls[video_control(m, 12)].flags & KP_UI_DISABLED) != 0, "HD (2x) disabled");
	kp_t_ok(T, (m->ui->controls[video_control(m, 32)].flags & KP_UI_DISABLED) != 0, "the animated water disabled");
	kp_t_ok(T, !(m->ui->controls[video_control(m, 31)].flags & KP_UI_DISABLED), "the still water offered");
	kp_t_ok(T, (m->ui->controls[video_control(m, 62)].flags & KP_UI_DISABLED) != 0, "no HD art: the lighting disabled");
	kp_t_ok(T, (m->ui->controls[video_control(m, 70)].flags & KP_UI_DISABLED) != 0
		&& (m->ui->controls[video_control(m, 71)].flags & KP_UI_DISABLED) != 0
		&& (m->ui->controls[video_control(m, 72)].flags & KP_UI_DISABLED) != 0, "GL alone: the renderer disabled");
	kp_t_eq_str(T, (const char *)m->ui->controls[video_control(m, 72)].text, "Vulkan", "the dialog's text");
	kp_t_ok(T, (m->ui->controls[video_control(m, KP_VIDEO_ID_NOTE)].flags & KP_UI_VISIBLE) != 0,
		"no HD variant: the note says why");
	key(m, 0x43, 'c', 10); /* Cancel, and the dialog again with the x4 art alone: the note stays hidden */
	o->available = KP_VIDEO_HAS_HD;
	key(m, 0x56, 'v', 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "koprulu\\video.bin", NULL);
	kp_t_ok(T, !(m->ui->controls[video_control(m, KP_VIDEO_ID_NOTE)].flags & KP_UI_VISIBLE), "x4 art alone: no note");
}

/* Each options dialog alike: everything changed under it stays at its OK with its section committed, and goes back at
 * Cancel and when the dialog closes with no answer, nothing committed. */
static void options_dialogs_keep_at_ok_alone(KpT *T)
{
	enum { END_OK, END_CANCEL, END_NO_ANSWER, ENDS };
	static const struct { int which; uint32_t section; } DIALOGS[5] = { { KP_UI_OPTIONS_SPEED, KP_UI_SECTION_SPEED },
		{ KP_UI_OPTIONS_SOUND, KP_UI_SECTION_SOUND }, { KP_UI_OPTIONS_VIDEO, KP_UI_SECTION_VIDEO },
		{ KP_UI_OPTIONS_TIPS, KP_UI_SECTION_TIPS },
		{ KP_UI_OPTIONS_HOTKEYS, KP_UI_SECTION_KEYS } };
	KpOracleGame *og;
	Menu *m;
	KpUi *ui;
	int d, end;
	if (!kp_t_ready(T, "test_kp_ui.options_dialogs_keep_at_ok_alone", GAME_FILES)) return;
	og = terran01(T);
	m = game_menu(T, og->g);
	ui = m->ui;
	ui->tip_index = 1; /* a valid one: the tips' opening takes 0 for the first */
	for (d = 0; d < 5; d++) {
		for (end = 0; end < ENDS; end++) {
			const uint32_t bits = ui->options, mouse = ui->mouse_scroll_speed, tip = ui->tip_index;
			const uint32_t gamma = ui->gamma, portrait = ui->portrait.mode, music = ui->sound.music;
			const int8_t fog = ui->video_options.fog;
			const uint8_t throttle = ui->cpu_throttle;
			const int64_t speed = kp_scalar(og->g, KP_SPEED);
			uint32_t now_tip;
			kp_ui_options_dialog(ui, DIALOGS[d].which);
			now_tip = ui->tip_index;
			ui->options ^= KP_UI_OPTION_SPEECH;
			ui->mouse_scroll_speed = mouse + 1;
			ui->sound.music = music + 1;
			ui->gamma = gamma + 1;
			ui->portrait.mode = portrait == 0 ? 1 : 0;
			ui->video_options.fog = (int8_t)(fog == KP_FOG_SMOOTH ? KP_VIDEO_AUTO : KP_FOG_SMOOTH);
			ui->cpu_throttle = !throttle;
			kp_scalar_set(og->g, KP_SPEED, speed + 1);
			if (end == END_NO_ANSWER) {
				kp_ui_close_modeless(ui, 1);
			} else {
				ui->result = end == END_OK ? -2 : -3;
				(void)kp_ui_send_user(ui, ui->modeless, KP_UI_CLOSE, 0);
			}
			kp_t_eq(T, ui->modeless, -1, "dialog %d end %d: closed", d, end);
			kp_t_eq(T, ui->options_pending, 0, "dialog %d end %d: answered", d, end);
			kp_t_eq(T, ui->options_committed, end == END_OK ? DIALOGS[d].section : 0, "dialog %d end %d: committed", d, end);
			if (end == END_OK) {
				kp_t_eq(T, ui->options, bits ^ KP_UI_OPTION_SPEECH, "dialog %d: OK keeps the box", d);
				kp_t_eq(T, ui->mouse_scroll_speed, mouse + 1, "dialog %d: OK keeps the scroll speed", d);
				kp_t_eq(T, ui->cpu_throttle, !throttle, "dialog %d: OK keeps the throttle", d);
				kp_t_ok(T, ui->video_options.fog != fog, "dialog %d: OK keeps the fog", d);
				ui->options = bits; /* the next end's start */
				ui->mouse_scroll_speed = mouse;
				ui->sound.music = music;
				ui->gamma = gamma;
				ui->portrait.mode = portrait;
				ui->video_options.fog = fog;
				ui->cpu_throttle = throttle;
				ui->tip_index = tip;
				kp_scalar_set(og->g, KP_SPEED, speed);
				ui->options_committed = 0;
			} else {
				kp_t_eq(T, ui->options, bits, "dialog %d end %d: the box back", d, end);
				kp_t_eq(T, ui->mouse_scroll_speed, mouse, "dialog %d end %d: the scroll speed back", d, end);
				kp_t_eq(T, ui->sound.music, music, "dialog %d end %d: the volume back", d, end);
				kp_t_eq(T, ui->gamma, gamma, "dialog %d end %d: the gamma back", d, end);
				kp_t_eq(T, ui->portrait.mode, portrait, "dialog %d end %d: the portraits back", d, end);
				kp_t_eq(T, ui->video_options.fog, fog, "dialog %d end %d: the fog back", d, end);
				kp_t_eq(T, ui->cpu_throttle, throttle, "dialog %d end %d: the throttle back", d, end);
				kp_t_eq(T, kp_scalar(og->g, KP_SPEED), speed, "dialog %d end %d: the speed back", d, end);
				if (DIALOGS[d].which == KP_UI_OPTIONS_TIPS) {
					kp_t_ok(T, now_tip != tip, "the tips stepped");
				}
				kp_t_eq(T, ui->tip_index, tip, "dialog %d end %d: the tip back", d, end);
			}
		}
	}
}

/* --- the hotkeys' layouts (kp_ui_hotkeys.c, ADR 0032) and their dialog (kp_ui_hotkey_dialog.c) --- */

#define UNIT_MARINE 0
#define SEND_STOP 0x1a /* the commands' bytes */
#define SEND_HOLD 0x2b
#define KEY_ENTER 0x0d
#define KEY_ESCAPE 0x1b
#define CELL(k) ((int16_t)(KP_HOTKEY_ID_CELLS + (k) - 1)) /* the card's cell 1..9 */
#define LAYOUT_ID(l) ((int16_t)(KP_HOTKEY_ID_LAYOUTS + (l)))

/* The host's keyboard: a German one (Y and Z change places), or none. */
static uint8_t german_label(void *host, uint8_t letter)
{
	(void)host;
	return (uint8_t)(letter == 'y' ? 'Z' : letter == 'z' ? 'Y' : letter - 'a' + 'A');
}

static uint8_t no_keyboard(void *host, uint8_t letter)
{
	(void)host;
	(void)letter;
	return 0;
}

/* A browser that does not tell the keyboard's letters: the US ones. */
static uint8_t us_label(void *host, uint8_t letter)
{
	(void)host;
	return (uint8_t)(letter - 'a' + 'A');
}

static int labels_us(void *host)
{
	(void)host;
	return 1;
}

static int64_t local_unit(KpGame *g, int type)
{
	int64_t n;
	for (n = g->lists[KP_LIST_ACTIVE].head; n > 0; n = kp_unit_get_next(g, n)) {
		if (kp_unit_get_owner(g, n) == g->local_player && kp_unit_get_type(g, n) == type) return n;
	}
	return 0;
}

/* The console with a unit of the type selected: its command card. */
static void select_type(Menu *m, KpGame *g, int type)
{
	int64_t n = local_unit(g, type);
	kp_t_ok(m->T, n != 0, "a unit of type %d", type);
	kp_select_locally(g, &n, 1);
	kp_ui_hud_frame(m->ui);
	frames(&m->clock, 5);
	(void)kp_t_ui_take_commands(m->ui, NULL, NULL);
}

/* A character from the key at a US letter's place (0: from no key, a text event alone): the byte of the command the
 * card sent, -1 none. */
static int card_key(Menu *m, uint16_t vk, int ch)
{
	uint8_t first[KP_UI_COMMAND_BYTES];
	size_t size = 0;
	int n;
	m->ui->keys.typed_vk = vk;
	kp_ui_window_char(m->ui, (uint16_t)ch, 0);
	m->ui->keys.typed_vk = 0;
	frames(&m->clock, 10);
	n = kp_t_ui_take_commands(m->ui, first, &size);
	return n > 0 ? first[0] : -1;
}

/* The command of a unit's cell (its first button there), 0 none. */
static uint16_t command_at(const KpUi *ui, int set, int cell)
{
	int count = 0, k;
	const uint8_t *r = kp_ui_button_set(ui, (uint16_t)set, NULL, &count);
	for (k = 0; r != NULL && k < count; k++, r += KP_UI_BUTTON_RECORD) {
		if ((int)kp_le_u16(r) == cell) return kp_ui_button_command(r);
	}
	return 0;
}

static void hotkeys_follow_the_layout(KpT *T)
{
	KpOracleGame *og;
	Menu *m;
	KpUi *ui;
	uint16_t move, stop, hold;
	if (!kp_t_ready(T, "test_kp_ui.hotkeys_follow_the_layout", GAME_FILES)) return;
	og = terran01(T);
	m = game_menu(T, og->g);
	ui = m->ui;
	select_type(m, og->g, UNIT_MARINE);
	move = command_at(ui, UNIT_MARINE, 1);
	stop = command_at(ui, UNIT_MARINE, 2);
	hold = command_at(ui, UNIT_MARINE, 5);
	kp_t_eq(T, ui->key_layout.layout, KP_UI_LAYOUT_STANDARD, "a new interface has the original's keys");
	kp_t_eq(T, card_key(m, 'S', 's'), SEND_STOP, "S stops");
	kp_t_eq(T, card_key(m, 0, 'S'), SEND_STOP, "with Shift or Caps Lock, by the character alone");
	kp_t_eq(T, card_key(m, KP_UI_VK_NO_LETTER, 's'), SEND_STOP, "from a sign's place (Dvorak's semicolon)");
	kp_t_eq(T, card_key(m, 'H', 'h'), SEND_HOLD, "H holds the position");
	kp_t_eq(T, card_key(m, 'W', 'w'), -1, "W is nothing");
	ui->key_layout.layout = KP_UI_LAYOUT_GRID;
	kp_t_eq(T, card_key(m, 'W', 'w'), SEND_STOP, "the grid's second place");
	kp_t_eq(T, card_key(m, 'S', 's'), SEND_HOLD, "and its fifth");
	kp_t_eq(T, card_key(m, 'H', 'h'), -1, "the string's key is no key");
	kp_t_eq(T, card_key(m, 'W', 'z'), SEND_STOP, "a French keyboard's key in W's place");
	kp_t_eq(T, card_key(m, 0, 'w'), SEND_STOP, "a character from no key: by itself");
	kp_t_eq(T, card_key(m, KP_UI_VK_NO_LETTER, 'w'), -1, "a letter in a sign's place (Dvorak's w is on the comma)");
	kp_t_eq(T, card_key(m, 'W', ','), SEND_STOP, "and the sign in W's place");
	ui->key_layout.layout = KP_UI_LAYOUT_WASD;
	kp_t_eq(T, card_key(m, 'T', 't'), SEND_STOP, "beside W, A, S and D: T");
	kp_t_eq(T, card_key(m, 'G', 'g'), SEND_HOLD, "G");
	kp_t_eq(T, card_key(m, 'S', 's'), -1, "S scrolls the map");
	ui->key_layout.layout = KP_UI_LAYOUT_CUSTOM;
	kp_t_eq(T, card_key(m, 'S', 's'), SEND_STOP, "nothing changed: the strings' keys");
	kp_t_eq(T, card_key(m, KP_UI_VK_NO_LETTER, 's'), SEND_STOP, "wherever the keyboard has them");
	ui->key_layout.own[stop] = 'x';
	kp_t_eq(T, card_key(m, 'X', 'x'), SEND_STOP, "the player's key");
	kp_t_eq(T, card_key(m, 'S', 's'), -1, "in place of the string's");
	kp_t_eq(T, card_key(m, 'Y', 'x'), SEND_STOP, "by the character, as the strings' keys");
	kp_t_eq(T, card_key(m, KP_UI_VK_NO_LETTER, 'x'), SEND_STOP, "from a sign's place too");
	/* left without a key in the custom layout: none there, the others' own as ever */
	ui->key_layout.own[stop] = KP_UI_KEY_NONE;
	kp_t_eq(T, card_key(m, 'S', 's'), -1, "a command without a key");
	ui->key_layout.layout = KP_UI_LAYOUT_STANDARD;
	kp_t_eq(T, card_key(m, 'S', 's'), SEND_STOP, "the string's key in the standard layout");
	ui->key_layout.layout = KP_UI_LAYOUT_GRID;
	kp_t_eq(T, card_key(m, 'W', 'w'), SEND_STOP, "its place's in the grid");
	ui->key_layout.layout = KP_UI_LAYOUT_CUSTOM;
	/* another language's string may have the player's key: the player's goes first (the strings' order has Move first) */
	ui->key_layout.own[stop] = (uint8_t)kp_ui_command_default(ui, move);
	kp_t_eq(T, card_key(m, 'M', kp_ui_command_default(ui, move)), SEND_STOP, "the player's key before a string's");
	ui->key_layout.layout = KP_UI_LAYOUT_STANDARD;
	kp_t_eq(T, card_key(m, 'S', 's'), SEND_STOP, "the standard layout leaves the player's keys out");
	kp_t_eq(T, kp_ui_command_key(ui, &ui->key_layout, hold, 5), 'h', NULL);
}

/* The texts of the card's buttons: the original's own in the standard layout, and where a layout changes a key, the
 * words with the key after them; the other lines stay. */
static void hotkey_texts_name_the_key(KpT *T)
{
	KpUiKeyLayout l;
	KpUi *ui;
	char buf[256], name[256];
	uint16_t stop, cancel = 0;
	const uint8_t *s, *text;
	int count = 0, k;
	if (!kp_t_ready(T, "test_kp_ui.hotkey_texts_name_the_key", GAME_FILES)) return;
	ui = game_menu(T, terran01(T)->g)->ui;
	ui->key_label = german_label;
	memset(&l, 0, sizeof l);
	stop = command_at(ui, UNIT_MARINE, 2);
	s = kp_ui_tbl(ui, KP_UI_STAT_TXT, stop);
	kp_t_ok(T, s[0] == 's' && strcmp((const char *)s + 2, "\003S\001top") == 0, "the string");
	kp_t_ok(T, kp_ui_command_text(ui, &l, stop, 2, buf, sizeof buf) == s + 2, "the original's bytes");
	l.layout = KP_UI_LAYOUT_CUSTOM;
	kp_t_ok(T, kp_ui_command_text(ui, &l, stop, 2, buf, sizeof buf) == s + 2, "an unchanged key: the same");
	l.own[stop] = 'y';
	kp_t_eq_str(T, (const char *)kp_ui_command_text(ui, &l, stop, 2, buf, sizeof buf), "Stop (\003Y\001)",
		"the player's key, the character typed");
	l.layout = KP_UI_LAYOUT_WASD;
	kp_t_eq_str(T, (const char *)kp_ui_command_text(ui, &l, stop, 3, buf, sizeof buf), "Stop (\003Z\001)",
		"a place's key as the keyboard prints it");
	l.layout = KP_UI_LAYOUT_GRID;
	kp_t_ok(T, kp_ui_command_text(ui, &l, stop, 5, buf, sizeof buf) == s + 2, "a place whose key is the string's");
	l.own[stop] = KP_UI_KEY_NONE;
	kp_t_eq_str(T, (const char *)kp_ui_command_text(ui, &l, stop, 2, buf, sizeof buf), "Stop (\003W\001)",
		"left without a key in the custom layout: its place's in the grid");
	l.layout = KP_UI_LAYOUT_STANDARD;
	kp_t_ok(T, kp_ui_command_text(ui, &l, stop, 2, buf, sizeof buf) == s + 2, "and the original's bytes in the standard one");
	l.layout = KP_UI_LAYOUT_CUSTOM;
	kp_t_eq_str(T, (const char *)kp_ui_command_text(ui, &l, stop, 2, buf, sizeof buf), "Stop", "no key to name");
	for (k = 0; k < 250 && cancel == 0; k++) {
		int i;
		const uint8_t *r = kp_ui_button_set(ui, (uint16_t)k, NULL, &count);
		for (i = 0; r != NULL && i < count; i++, r += KP_UI_BUTTON_RECORD) {
			if (kp_ui_command_default(ui, kp_ui_button_command(r)) == KP_UI_KEY_ESCAPE) cancel = kp_ui_button_command(r);
		}
	}
	kp_t_ok(T, cancel != 0, "a cancel");
	kp_t_eq(T, kp_ui_command_key(ui, &l, cancel, 9), KP_UI_KEY_ESCAPE, "Escape in every layout");
	text = kp_ui_command_text(ui, &l, cancel, 9, buf, sizeof buf);
	kp_t_ok(T, text == kp_ui_tbl(ui, KP_UI_STAT_TXT, cancel) + 2, "and its text the original's");
	(void)kp_ui_command_name(ui, stop, name, sizeof name);
	kp_t_eq_str(T, name, "Stop", "the name without the colours");
	(void)kp_ui_command_name(ui, stop, name, 4);
	kp_t_eq_str(T, name, "Sto", "cut at the buffer's end");
}

/* The view's columns and rows after the key held for 6 calls of UpdateMapScroll from the map's middle. */
static void held_scrolls(KpUi *ui, uint16_t vk, int32_t *dx, int32_t *dy)
{
	int32_t x, y;
	int k;
	kp_ui_set_screen(ui, 512, 512);
	x = ui->input.screen_x;
	y = ui->input.screen_y;
	kp_ui_window_key(ui, 1, vk, 0);
	for (k = 0; k < 6; k++) kp_ui_update_scroll(ui, 320, 240);
	kp_ui_window_key(ui, 0, vk, 0);
	kp_ui_update_scroll(ui, 320, 240); /* no key: the step back at 0 */
	*dx = ui->input.screen_x - x;
	*dy = ui->input.screen_y - y;
}

static void letters_scroll_the_map(KpT *T)
{
	static const struct { uint16_t vk, arrow; } KEYS[4] = { { 'W', 0x26 }, { 'A', 0x25 }, { 'S', 0x28 }, { 'D', 0x27 } };
	KpOracleGame *og;
	Menu *m;
	KpUi *ui;
	int32_t dx, dy, ax, ay;
	int k, layout;
	if (!kp_t_ready(T, "test_kp_ui.letters_scroll_the_map", GAME_FILES)) return;
	og = terran01(T);
	m = game_menu(T, og->g);
	ui = m->ui;
	frames(&m->clock, 5);
	for (k = 0; k < 4; k++) {
		held_scrolls(ui, KEYS[k].arrow, &ax, &ay);
		kp_t_ok(T, ax != 0 || ay != 0, "the arrow scrolls");
		for (layout = 0; layout < KP_UI_LAYOUTS; layout++) {
			ui->key_layout.layout = (uint8_t)layout;
			held_scrolls(ui, KEYS[k].vk, &dx, &dy);
			if (layout == KP_UI_LAYOUT_WASD) kp_t_ok(T, dx == ax && dy == ay, "%c as its arrow: %d, %d", KEYS[k].vk, dx, dy);
			else kp_t_ok(T, dx == 0 && dy == 0, "%c is no scroll key in layout %d", KEYS[k].vk, layout);
		}
		ui->key_layout.layout = KP_UI_LAYOUT_WASD;
		held_scrolls(ui, KEYS[k].arrow, &dx, &dy);
		kp_t_ok(T, dx == ax && dy == ay, "the arrows too");
	}
	kp_ui_window_key(ui, 1, 0x11, 0); /* Ctrl+S is the sound's */
	held_scrolls(ui, 'S', &dx, &dy);
	kp_ui_window_key(ui, 0, 0x11, 0);
	kp_t_ok(T, dx == 0 && dy == 0, "not with Ctrl");
	key(m, KEY_ENTER, KEY_ENTER, 5); /* the message line */
	kp_t_ok(T, kp_ui_edit_focused(ui), "a text is typed");
	held_scrolls(ui, 'D', &dx, &dy);
	kp_t_ok(T, dx == 0 && dy == 0, "a letter there");
	key(m, KEY_ESCAPE, KEY_ESCAPE, 5);
	held_scrolls(ui, 'D', &dx, &dy);
	kp_t_ok(T, dx > 0, "and a scroll key again after it");
}

/* A map smaller than the view (24 tiles wide under a 16:9 view, or low): its view stays at the map's corner on that axis,
 * whatever asks for another. */
static void a_map_smaller_than_the_view_stays_at_its_corner(KpT *T)
{
	enum { VIEW_W = 853, VIEW_H = 400, TILE_PX = 32, LAST_X = 639, LAST_Y = 479, ARROW_RIGHT = 0x27, ARROW_DOWN = 0x28 };
	/* each map's size in tiles and its last view: 12 tiles leave (H - 12) * 32 + 8 = 8 pixels to scroll down (0x543224) */
	static const int32_t MAPS[3][4] = { { 24, 8, 0, 0 }, { 1, 1, 0, 0 }, { 26, 12, 0, 8 } };
	KpGame *g;
	Menu *m;
	KpUi *ui;
	KpUiInput *p;
	size_t c;
	int k, dx, dy, icon;
	if (!kp_t_ready(T, "test_kp_ui.a_map_smaller_than_the_view_stays_at_its_corner", GAME_FILES)) return;
	g = terran01(T)->g;
	m = game_menu(T, g);
	ui = m->ui;
	p = &ui->input;
	frames(&m->clock, 5);
	kp_ui_set_view(ui, VIEW_W, VIEW_H);
	for (c = 0; c < sizeof MAPS / sizeof MAPS[0]; c++) {
		int w = MAPS[c][0], h = MAPS[c][1], x = MAPS[c][2], y = MAPS[c][3];
		g->map_w = w;
		g->map_h = h;
		kp_ui_set_screen(ui, 0, 0);
		kp_ui_set_screen_position(ui, TILE_PX, TILE_PX);
		kp_t_ok(T, p->screen_x == x && p->screen_y == y, "%d x %d: a view asked for: %d, %d", w, h, p->screen_x, p->screen_y);
		kp_ui_set_screen(ui, 0, 0);
		kp_ui_start_screen(ui);
		kp_t_ok(T, p->screen_x == x && p->screen_y <= y, "%d x %d: the first view: %d, %d", w, h, p->screen_x, p->screen_y);
		kp_ui_set_screen(ui, 0, 0);
		icon = kp_ui_edge_scroll(ui, LAST_X, LAST_Y, &dx, &dy);
		kp_t_ok(T, dx == 0 && dy == (y > 0) && (icon != 0) == (y > 0), "%d x %d: the edges scroll by %d, %d", w, h, dx, dy);
		kp_ui_window_key(ui, 1, ARROW_RIGHT, 0);
		kp_ui_window_key(ui, 1, ARROW_DOWN, 0);
		for (k = 0; k < 6; k++) kp_ui_update_scroll(ui, LAST_X / 2, LAST_Y / 2);
		kp_ui_window_key(ui, 0, ARROW_RIGHT, 0);
		kp_ui_window_key(ui, 0, ARROW_DOWN, 0);
		kp_ui_update_scroll(ui, LAST_X / 2, LAST_Y / 2);
		kp_t_ok(T, p->screen_x == x && p->screen_y == y, "%d x %d: after the arrows: %d, %d", w, h, p->screen_x, p->screen_y);
	}
}

/* A letter given to a command leaves those that had it beside it on a card without one, and no others. */
static void a_letter_leaves_its_command(KpT *T)
{
	KpUiKeyLayout l;
	KpUi *ui;
	uint16_t move, stop, hold, lost = 0, siege, tank = 0;
	int count = 0, k;
	const uint8_t *r;
	if (!kp_t_ready(T, "test_kp_ui.a_letter_leaves_its_command", GAME_FILES)) return;
	ui = game_menu(T, terran01(T)->g)->ui;
	memset(&l, 0, sizeof l);
	l.layout = KP_UI_LAYOUT_CUSTOM;
	move = command_at(ui, UNIT_MARINE, 1);
	stop = command_at(ui, UNIT_MARINE, 2);
	hold = command_at(ui, UNIT_MARINE, 5);
	kp_t_ok(T, kp_ui_layout_bind(ui, &l, stop, 'x', &lost) == 0 && l.own[stop] == 'x', "X given");
	kp_t_ok(T, l.own[move] == 0 && l.own[hold] == 0, "Move and Hold untouched");
	memset(l.own, 0, sizeof l.own);
	kp_t_ok(T, kp_ui_layout_bind(ui, &l, stop, 'm', &lost) > 0, "Move's letter");
	kp_t_eq(T, l.own[move], KP_UI_KEY_NONE, "Move has none");
	kp_t_eq(T, kp_ui_command_key(ui, &l, move, 1), 0, NULL);
	kp_t_ok(T, kp_ui_layout_unbound(&l) != 0, "a command without a key");
	(void)kp_ui_layout_bind(ui, &l, stop, 's', &lost);
	kp_t_eq(T, l.own[stop], 0, "the string's own letter again: no key of the player's");
	kp_t_eq(T, l.own[move], KP_UI_KEY_NONE, "Move still needs one");
	kp_t_eq(T, kp_ui_layout_bind(ui, &l, move, 'm', &lost), 0, "its own is free");
	kp_t_eq(T, l.own[move], 0, NULL);
	/* two states of one place are never on the card together: Siege Mode and Tank Mode have O in the original */
	memset(l.own, 0, sizeof l.own);
	siege = 0;
	for (k = 0; k < 40 && tank == 0; k++) {
		int i, j;
		r = kp_ui_button_set(ui, (uint16_t)k, NULL, &count);
		for (i = 0; r != NULL && i < count && tank == 0; i++) {
			for (j = i + 1; j < count && tank == 0; j++) {
				const uint8_t *a = r + (size_t)i * KP_UI_BUTTON_RECORD, *b = r + (size_t)j * KP_UI_BUTTON_RECORD;
				if (kp_le_u16(a) != kp_le_u16(b) || kp_ui_button_command(a) == kp_ui_button_command(b)) continue;
				siege = kp_ui_button_command(a);
				tank = kp_ui_button_command(b);
			}
		}
	}
	kp_t_ok(T, tank != 0, "two commands of one place");
	(void)kp_ui_layout_bind(ui, &l, siege, 'j', &lost);
	(void)kp_ui_layout_bind(ui, &l, tank, 'j', &lost);
	kp_t_ok(T, l.own[siege] == 'j' && l.own[tank] == 'j', "one letter for both");
	/* no key for what is no command, no letter or a cancel */
	memset(l.own, 0, sizeof l.own);
	kp_t_eq(T, kp_ui_layout_bind(ui, &l, 0, 'x', &lost) + kp_ui_layout_bind(ui, &l, stop, '1', &lost)
		+ kp_ui_layout_bind(ui, &l, KP_UI_LAYOUT_COMMANDS, 'x', &lost), 0, "nothing given");
	for (k = 0; k < KP_UI_LAYOUT_COMMANDS; k++) kp_t_ok(T, l.own[k] == 0, "command %d", k);
}

static uint8_t control_flag(Menu *m, int16_t id, uint32_t flag)
{
	return (m->ui->controls[video_control(m, id)].flags & flag) != 0;
}

static const char *control_text(Menu *m, int16_t id)
{
	const uint8_t *s = m->ui->controls[video_control(m, id)].text;
	return s ? (const char *)s : "";
}

static void open_hotkeys(Menu *m)
{
	char name[128];
	key(m, 0x79, 0, 10); /* F10, Options, Hotkeys */
	key(m, 0x4f, 'o', 10);
	key(m, 0x48, 'h', 10);
	kp_t_eq_str(m->T, modeless(m->ui, name, sizeof name), "koprulu\\hotkeys.bin", NULL);
}

static void hotkeys_dialog_changes_the_keys(KpT *T)
{
	KpOracleGame *og;
	Menu *m;
	KpUi *ui;
	uint16_t move, stop;
	int32_t network, hotkeys, top;
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.hotkeys_dialog_changes_the_keys", GAME_FILES)) return;
	og = terran01(T);
	m = game_menu(T, og->g);
	ui = m->ui;
	select_type(m, og->g, UNIT_MARINE);
	move = command_at(ui, UNIT_MARINE, 1);
	stop = command_at(ui, UNIT_MARINE, 2);
	/* no keyboard: the options menu is the original's */
	for (network = 0; network < 2; network++) {
		ui->key_label = network ? no_keyboard : NULL;
		key(m, 0x79, 0, 10);
		key(m, 0x4f, 'o', 10);
		kp_t_ok(T, video_control(m, 5) < 0, "no Hotkeys");
		key(m, 0x48, 'h', 10);
		kp_t_eq_str(T, modeless(ui, name, sizeof name), "rez\\options.bin", NULL);
		key(m, KEY_ESCAPE, KEY_ESCAPE, 10);
		key(m, KEY_ESCAPE, KEY_ESCAPE, 10);
		kp_t_eq_str(T, modeless(ui, name, sizeof name), "", NULL);
	}
	ui->key_label = german_label;
	key(m, 0x79, 0, 10);
	key(m, 0x4f, 'o', 10);
	network = video_control(m, 4);
	hotkeys = video_control(m, 5);
	kp_t_ok(T, hotkeys >= 0 && (ui->controls[hotkeys].flags & KP_UI_VISIBLE), "Hotkeys");
	top = ui->controls[network].top;
	kp_t_ok(T, !(ui->controls[network].flags & KP_UI_VISIBLE) && ui->controls[hotkeys].top == top, "in the hidden Network's place");
	key(m, 0x48, 'h', 10);
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "koprulu\\hotkeys.bin", NULL);
	/* the selected unit's card */
	kp_t_ok(T, chosen(m, LAYOUT_ID(KP_UI_LAYOUT_STANDARD)) && chosen(m, KP_HOTKEY_ID_RACES + 1), "Standard, Terran");
	kp_t_eq(T, ui->hotkeys.unit, UNIT_MARINE, "the selected Marine");
	kp_t_eq_str(T, control_text(m, CELL(1)), "\003M", "Move's key");
	kp_t_ok(T, control_flag(m, CELL(5), KP_UI_VISIBLE) && !control_flag(m, CELL(6), KP_UI_VISIBLE), "its five places and no more");
	kp_t_ok(T, control_flag(m, KP_HOTKEY_ID_DEFAULTS, KP_UI_DISABLED) && !control_flag(m, KP_HOTKEY_ID_FIND, KP_UI_VISIBLE), NULL);
	choose(m, LAYOUT_ID(KP_UI_LAYOUT_WASD));
	kp_t_eq_str(T, control_text(m, CELL(3)), "\003Z", "a German keyboard's key in Y's place");
	choose(m, LAYOUT_ID(KP_UI_LAYOUT_GRID));
	kp_t_eq_str(T, control_text(m, CELL(1)), "\003Q", NULL);
	choose(m, CELL(1));
	kp_t_eq_str(T, control_text(m, KP_HOTKEY_ID_MESSAGE), control_text(m, KP_HOTKEY_ID_TEXTS + KP_HOTKEY_TEXT_CHOOSE),
		"a place's key does not change");
	kp_t_eq(T, ui->hotkeys.waiting, 0, NULL);
	kp_t_eq(T, ui->key_layout.layout, KP_UI_LAYOUT_STANDARD, "nothing before OK");
	key(m, 0x43, 'c', 10); /* Cancel */
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "rez\\options.bin", NULL);
	kp_t_ok(T, ui->key_layout.layout == KP_UI_LAYOUT_STANDARD && ui->options_committed == 0, "Cancel keeps nothing");
	key(m, 0x48, 'h', 10);
	choose(m, LAYOUT_ID(KP_UI_LAYOUT_GRID));
	key(m, 0x4f, 'o', 10); /* OK: back to the game */
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "", NULL);
	kp_t_ok(T, ui->key_layout.layout == KP_UI_LAYOUT_GRID && ui->options_committed == KP_UI_SECTION_KEYS, "OK keeps the grid");
	ui->options_committed = 0;
	kp_t_eq(T, card_key(m, 'W', 'w'), SEND_STOP, "and the card has it");
	/* the custom layout: a command, then its letter */
	open_hotkeys(m);
	kp_t_ok(T, chosen(m, LAYOUT_ID(KP_UI_LAYOUT_GRID)), "the grid shown");
	choose(m, LAYOUT_ID(KP_UI_LAYOUT_CUSTOM));
	choose(m, CELL(2));
	kp_t_ok(T, ui->hotkeys.waiting && ui->hotkeys.command == stop, "Stop waits for its letter");
	kp_t_eq_str(T, control_text(m, KP_HOTKEY_ID_COMMAND), "Stop", NULL);
	key(m, KEY_ENTER, KEY_ENTER, 10);
	key(m, '7', '7', 10);
	kp_t_ok(T, ui->hotkeys.waiting, "Enter and a digit are no letters");
	key(m, KEY_ESCAPE, KEY_ESCAPE, 10);
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "koprulu\\hotkeys.bin", "Escape ends the wait alone");
	kp_t_ok(T, !ui->hotkeys.waiting && ui->hotkeys.draft.own[stop] == 0, NULL);
	choose(m, CELL(2));
	key(m, 'O', 'o', 10); /* OK's own hotkey */
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "koprulu\\hotkeys.bin", "the letter is the command's, not a button's");
	kp_t_eq(T, ui->hotkeys.draft.own[stop], 'o', NULL);
	kp_t_eq_str(T, control_text(m, CELL(2)), "\007O", "in the player's colour");
	key(m, 'D', 'd', 10);
	kp_t_eq(T, ui->hotkeys.draft.own[stop], 'o', "Defaults has no letter that a second try could press");
	choose(m, KP_HOTKEY_ID_DEFAULTS);
	kp_t_eq(T, ui->hotkeys.draft.own[stop], 0, "the defaults");
	/* a letter taken: its command has none, and there is no OK until it gets one */
	choose(m, CELL(2));
	key(m, 'M', 'm', 10);
	kp_t_eq_str(T, control_text(m, CELL(1)), "\006?", "Move has no key");
	kp_t_eq(T, ui->hotkeys.note, KP_HOTKEY_TEXT_TAKEN, NULL);
	kp_t_ok(T, control_flag(m, -2, KP_UI_DISABLED) && control_flag(m, KP_HOTKEY_ID_FIND, KP_UI_VISIBLE), "no OK, Find");
	key(m, 0x4f, 'o', 10);
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "koprulu\\hotkeys.bin", NULL);
	choose(m, KP_HOTKEY_ID_RACES + 2);
	kp_t_ok(T, ui->hotkeys.race == 2 && ui->hotkeys.command == 0, "the Protoss");
	while (kp_ui_layout_unbound(&ui->hotkeys.draft) != 0) {
		uint16_t lost = kp_ui_layout_unbound(&ui->hotkeys.draft);
		choose(m, KP_HOTKEY_ID_FIND);
		kp_t_ok(T, ui->hotkeys.waiting && ui->hotkeys.command == lost, "command %d found", lost);
		key(m, 'J', 'j', 10);
		kp_t_eq(T, ui->hotkeys.draft.own[lost], 'j', NULL);
	}
	key(m, 0x4f, 'o', 10);
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "", NULL);
	kp_t_ok(T, ui->key_layout.layout == KP_UI_LAYOUT_CUSTOM && ui->key_layout.own[stop] == 'm' && ui->key_layout.own[move] == 'j',
		"OK keeps the letters");
	kp_t_eq(T, card_key(m, 'M', 'm'), SEND_STOP, "and the card has them");
	/* the letter's repeats, its key still down, press no button */
	open_hotkeys(m);
	choose(m, CELL(2));
	kp_ui_window_key(ui, 1, 'C', 0);
	kp_ui_window_char(ui, 'c', 0);
	kp_ui_window_key(ui, 1, 'C', 1);
	kp_ui_window_char(ui, 'c', 1);
	frames(&m->clock, 10);
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "koprulu\\hotkeys.bin", "C held is not Cancel");
	kp_ui_window_key(ui, 0, 'C', 0);
	key(m, 0x43, 'c', 10);
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "rez\\options.bin", "a new press is");
	kp_t_eq(T, ui->key_layout.own[stop], 'm', "and keeps nothing");
}

/* A press of a button by the mouse: its focus, then its activation. */
static void press(Menu *m, int16_t id)
{
	kp_ui_focus_control(m->ui, video_control(m, id));
	choose(m, id);
}

/* A command left without a key: Find goes to it, and Enter after its letter is OK, no other button. Only the custom
 * layout waits for it: another's OK is there and keeps the player's letters, the lost one with them. */
static void hotkeys_dialog_gives_back_a_lost_key(KpT *T)
{
	KpOracleGame *og;
	Menu *m;
	KpUi *ui;
	uint16_t move, stop, hold;
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.hotkeys_dialog_gives_back_a_lost_key", GAME_FILES)) return;
	og = terran01(T);
	m = game_menu(T, og->g);
	ui = m->ui;
	ui->key_label = german_label;
	select_type(m, og->g, UNIT_MARINE);
	move = command_at(ui, UNIT_MARINE, 1);
	stop = command_at(ui, UNIT_MARINE, 2);
	hold = command_at(ui, UNIT_MARINE, 5);
	open_hotkeys(m);
	press(m, LAYOUT_ID(KP_UI_LAYOUT_CUSTOM));
	press(m, CELL(5));
	key(m, 'X', 'x', 10);
	press(m, CELL(2));
	key(m, 'M', 'm', 10); /* Move's */
	kp_t_ok(T, control_flag(m, -2, KP_UI_DISABLED), "no OK in the custom layout");
	kp_t_ok(T, strstr(control_text(m, KP_HOTKEY_ID_MESSAGE), "Move") != NULL, "the message names Move");
	press(m, LAYOUT_ID(KP_UI_LAYOUT_STANDARD));
	kp_t_ok(T, !control_flag(m, -2, KP_UI_DISABLED) && !control_flag(m, KP_HOTKEY_ID_FIND, KP_UI_VISIBLE),
		"the standard layout has every key: OK, and nothing to find");
	kp_t_eq(T, ui->hotkeys.note, KP_HOTKEY_TEXT_STANDARD, NULL);
	key(m, 'O', 'o', 10);
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "", "its OK");
	kp_t_eq(T, ui->options_committed, KP_UI_SECTION_KEYS, NULL);
	kp_t_eq(T, ui->key_layout.layout, KP_UI_LAYOUT_STANDARD, NULL);
	kp_t_ok(T, ui->key_layout.own[hold] == 'x' && ui->key_layout.own[stop] == 'm' && ui->key_layout.own[move] == KP_UI_KEY_NONE,
		"the player's letters wait");
	kp_t_eq(T, card_key(m, 'S', 's'), SEND_STOP, "and the card has the original's");
	kp_t_eq(T, card_key(m, 'H', 'h'), SEND_HOLD, NULL);
	open_hotkeys(m);
	kp_t_ok(T, !control_flag(m, -2, KP_UI_DISABLED), "OK in the standard layout");
	press(m, LAYOUT_ID(KP_UI_LAYOUT_CUSTOM));
	kp_t_ok(T, control_flag(m, -2, KP_UI_DISABLED), "none in the custom one again");
	kp_t_ok(T, strstr(control_text(m, KP_HOTKEY_ID_MESSAGE), "Move") != NULL, "and the message says why");
	press(m, CELL(2));
	key(m, KEY_ESCAPE, KEY_ESCAPE, 10);
	kp_t_ok(T, strstr(control_text(m, KP_HOTKEY_ID_MESSAGE), "Move") != NULL, "after a try given up too");
	press(m, KP_HOTKEY_ID_FIND);
	kp_t_ok(T, ui->hotkeys.waiting && ui->hotkeys.command == move, "Find");
	key(m, 'J', 'j', 10);
	kp_t_ok(T, !control_flag(m, KP_HOTKEY_ID_FIND, KP_UI_VISIBLE), "nothing more to find");
	kp_t_eq(T, ui->controls[ui->modeless].active, video_control(m, -2), "the focus on OK");
	key(m, KEY_ENTER, KEY_ENTER, 10);
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "", "Enter is OK");
	kp_t_eq(T, ui->key_layout.layout, KP_UI_LAYOUT_CUSTOM, NULL);
	kp_t_ok(T, ui->key_layout.own[hold] == 'x' && ui->key_layout.own[stop] == 'm' && ui->key_layout.own[move] == 'j',
		"with the player's letters");
}

/* Where the host cannot tell the keyboard's letters the message of the layouts by the place says whose they are. */
static void hotkeys_dialog_says_whose_letters(KpT *T)
{
	static const struct { int layout, told, us; } ROWS[] = {
		{ KP_UI_LAYOUT_GRID, KP_HOTKEY_TEXT_GRID, KP_HOTKEY_TEXT_GRID_US },
		{ KP_UI_LAYOUT_WASD, KP_HOTKEY_TEXT_WASD, KP_HOTKEY_TEXT_WASD_US },
		{ KP_UI_LAYOUT_CUSTOM, KP_HOTKEY_TEXT_CUSTOM, KP_HOTKEY_TEXT_CUSTOM },
		{ KP_UI_LAYOUT_STANDARD, KP_HOTKEY_TEXT_STANDARD, KP_HOTKEY_TEXT_STANDARD } };
	Menu *m;
	KpUi *ui;
	size_t k;
	int us;
	if (!kp_t_ready(T, "test_kp_ui.hotkeys_dialog_says_whose_letters", GAME_FILES)) return;
	m = game_menu(T, terran01(T)->g);
	ui = m->ui;
	ui->key_label = us_label;
	open_hotkeys(m);
	for (us = 0; us < 2; us++) {
		ui->key_labels_us = us ? labels_us : NULL;
		for (k = 0; k < sizeof ROWS / sizeof ROWS[0]; k++) {
			const char *text = control_text(m, (int16_t)(KP_HOTKEY_ID_TEXTS + (us ? ROWS[k].us : ROWS[k].told)));
			press(m, LAYOUT_ID(ROWS[k].layout));
			kp_t_ok(T, text[0] != 0, "layout %d has its text", ROWS[k].layout);
			kp_t_eq_str(T, control_text(m, KP_HOTKEY_ID_MESSAGE), text, "layout %d, %s", ROWS[k].layout, us ? "not told" : "told");
		}
	}
}

/* Every command that a letter given to another can leave without a key is on a card of the dialog: Find shows it, so
 * the player always gets back to an OK. */
static void hotkeys_dialog_finds_every_command(KpT *T)
{
	static uint8_t shown[KP_UI_LAYOUT_COMMANDS];
	KpOracleGame *og;
	Menu *m;
	KpUi *ui;
	KpUiHotkeyDialog *h;
	int race, c, letter, commands = 0, binds = 0;
	if (!kp_t_ready(T, "test_kp_ui.hotkeys_dialog_finds_every_command", GAME_FILES)) return;
	og = terran01(T);
	m = game_menu(T, og->g);
	ui = m->ui;
	h = &ui->hotkeys;
	ui->key_label = german_label;
	memset(shown, 0, sizeof shown);
	open_hotkeys(m);
	choose(m, LAYOUT_ID(KP_UI_LAYOUT_CUSTOM));
	for (race = 0; race < 3; race++) {
		int32_t list;
		int row, rows;
		choose(m, (int16_t)(KP_HOTKEY_ID_RACES + race));
		list = video_control(m, KP_HOTKEY_ID_UNITS);
		rows = kp_ui_list_count(ui, list);
		kp_t_ok(T, rows > 25, "race %d: %d units", race, rows);
		for (row = 0; row < rows; row++) {
			int page;
			kp_ui_list_select(ui, list, row);
			kp_t_eq(T, h->unit, kp_ui_list_data(ui, list, row), "race %d row %d", race, row);
			kp_t_ok(T, h->pages > 0, "race %d row %d: a card", race, row);
			for (page = 0; page < h->pages; page++) {
				int cells = 0;
				for (c = 0; c < KP_UI_CARD_CELLS; c++) {
					if (h->cells[c] == NULL) continue;
					cells++;
					shown[kp_ui_button_command(h->cells[c])] = 1;
				}
				kp_t_ok(T, cells > 0, "race %d row %d page %d: a command", race, row, page);
				if (h->pages > 1) (void)kp_ui_send_user(ui, video_control(m, KP_HOTKEY_ID_MORE), KP_UI_CLOSE, 0);
			}
			kp_t_eq(T, h->page, 0, "race %d row %d: the first card again", race, row);
		}
	}
	for (c = 1; c < KP_UI_LAYOUT_COMMANDS; c++) {
		commands += shown[c];
		for (letter = 'a'; shown[c] && letter <= 'z'; letter++) {
			KpUiKeyLayout l;
			uint16_t lost;
			int k;
			memset(&l, 0, sizeof l);
			l.layout = KP_UI_LAYOUT_CUSTOM;
			if (kp_ui_layout_bind(ui, &l, (uint16_t)c, letter, &lost) == 0) continue;
			binds++;
			for (k = 1; k < KP_UI_LAYOUT_COMMANDS; k++) {
				if (l.own[k] != KP_UI_KEY_NONE) continue;
				kp_t_ok(T, shown[k], "%c for \"%s\" takes the key of \"%s\", on no card of the dialog", letter,
					(const char *)kp_ui_tbl(ui, KP_UI_STAT_TXT, (uint32_t)c) + 2, (const char *)kp_ui_tbl(ui, KP_UI_STAT_TXT, (uint32_t)k) + 2);
			}
		}
	}
	kp_t_log(T, "%d commands on the dialog's cards, %d letters taken from another", commands, binds);
	kp_t_ok(T, commands > 150 && binds > 1000, "%d commands, %d letters", commands, binds);
}

/* A dialog's keyboard focus (gamemenu.bin): Tab walks its ring of children to the next focusable control and
 * Shift+Tab back (DialogCharInteract 0x4c1cb0, TabFocus 0x4c2220), the arrows the same (DialogDefaultInteract
 * 0x4c1470), and a hidden focus passes on to the next focusable control (ControlDefaultInteract 0x4c1e90 code 6). */
static int focusable(const KpUi *ui, int32_t k) { return (ui->controls[k].flags & 0x1a) == 0x18; }

static int32_t step(const KpUi *ui, const int32_t *ring, int count, int32_t from, int dir)
{
	int at = 0, n;
	for (n = 0; n < count; n++) {
		if (ring[n] == from) at = n;
	}
	for (n = 1; n <= count; n++) {
		int32_t k = ring[((at + dir * n) % count + count) % count];
		if (focusable(ui, k)) return k;
	}
	return -1;
}

static void dialog_keys_walk_the_focus(KpT *T)
{
	KpOracleGame *og;
	Menu *m;
	int32_t d, c, ring[256], first, second;
	int count = 0;
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.dialog_keys_walk_the_focus", GAME_FILES)) return;
	og = terran01(T);
	m = game_menu(T, og->g);
	frames(&m->clock, 5);
	key(m, 0x79, 0, 2); /* F10: the console's MENU */
	d = m->ui->modeless;
	kp_t_ok(T, d >= 0, "the game menu");
	kp_t_eq_str(T, kp_t_ui_bin(m->ui, d, name, sizeof name), "rez\\gamemenu.bin", NULL);
	for (c = m->ui->controls[d].child; c >= 0 && count < 256; c = m->ui->controls[c].next) ring[count++] = c;
	first = m->ui->controls[d].active;
	kp_t_ok(T, first >= 0 && focusable(m->ui, first), "the menu's focus");
	second = step(m->ui, ring, count, first, 1);
	kp_t_ok(T, second != first, "another focusable control");
	key(m, 0x09, '\t', 2);
	kp_t_eq(T, m->ui->controls[d].active, second, "Tab: the next");
	kp_ui_set_keys(m->ui, 1, 0, 0, 0);
	key(m, 0x09, '\t', 2);
	kp_ui_set_keys(m->ui, 0, 0, 0, 0);
	kp_t_eq(T, m->ui->controls[d].active, first, "Shift+Tab: back");
	key(m, 0x28, 0, 2);
	kp_t_eq(T, m->ui->controls[d].active, second, "the down arrow: the next");
	key(m, 0x25, 0, 2);
	kp_t_eq(T, m->ui->controls[d].active, first, "the left arrow: back");
	kp_ui_set_visible(m->ui, first, 0);
	kp_t_eq(T, m->ui->controls[d].active, second, "a hidden focus passes on");
}

/* --- the invalid region --- */

static void region_add(KpUi *ui, int l, int t, int r, int b)
{
	ui->region[ui->region_count][0] = (int16_t)l;
	ui->region[ui->region_count][1] = (int16_t)t;
	ui->region[ui->region_count][2] = (int16_t)r;
	ui->region[ui->region_count][3] = (int16_t)b;
	ui->region_count++;
}

static void region_cuts_overlapping_rects(KpT *T)
{
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	int16_t out[KP_UI_REGION][4];
	static uint8_t covered[KP_UI_SCREEN_H][KP_UI_SCREEN_W];
	int n, k, x, y, area = 0, overlaps = 0;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, free, ui);
	region_add(ui, 0, 0, 64, 64);
	region_add(ui, 32, 32, 96, 96);
	n = kp_ui_region(ui, out);
	kp_t_ok(T, n >= 2 && n < KP_UI_REGION, "the fragments of two overlapping squares");
	memset(covered, 0, sizeof covered);
	for (k = 0; k < n; k++) { /* inclusive rectangles: the fragments tile the union once */
		for (y = out[k][1]; y <= out[k][3]; y++) {
			for (x = out[k][0]; x <= out[k][2]; x++) {
				overlaps += covered[y][x]++;
				area++;
			}
		}
	}
	kp_t_eq(T, area, 64 * 64 + 64 * 64 - 32 * 32, "the union's area");
	kp_t_eq(T, overlaps, 0, "no pixel in two fragments");
	for (k = 1; k < n; k++) kp_t_ok(T, out[k - 1][3] <= out[k][3], "sorted by bottom");
}

/* A grid of thin crossing stripes cuts into thousands of fragments, past the ones kept in the struct: the region
 * still comes out sorted and capped at what PaintDialogLayer takes. */
static void region_grows_past_its_inline_fragments(KpT *T)
{
	KpUi *ui = (KpUi *)calloc(1, sizeof *ui);
	int16_t out[KP_UI_REGION][4];
	int n, k;
	kp_t_ok(T, ui != NULL, "out of memory");
	kp_t_defer(T, free, ui);
	for (k = 0; k < 64; k++) region_add(ui, 0, 6 * k, KP_UI_SCREEN_W, 6 * k + 3);
	for (k = 0; k < 64; k++) region_add(ui, 6 * k, 0, 6 * k + 3, KP_UI_SCREEN_H);
	n = kp_ui_region(ui, out);
	kp_t_eq(T, n, KP_UI_REGION - 1, "capped at 255 rectangles");
	for (k = 0; k < n; k++) {
		kp_t_ok(T, out[k][0] <= out[k][2] && out[k][1] <= out[k][3], "a rectangle with an area");
		if (k > 0) kp_t_ok(T, out[k - 1][3] <= out[k][3], "sorted by bottom");
	}
}

/* --- a network game's interface (phase N, stage N4) --- */

#define VK_RETURN 0x0d
#define VK_SHIFT_KEY 0x10
#define VK_CONTROL_KEY 0x11
#define TEXTBOX_ALL 2              /* the message line's modes: everyone, the allies, the chosen player */
#define TEXTBOX_ALLIES 3
#define TEXTBOX_CHOSEN 4
#define CHAT_EVERYONE 8            /* the chat's targets beside a player */
#define CHAT_ALLIES 9
#define MENU_SAVE 1                /* gamemenu.bin */
#define MENU_LOAD 2
#define MENU_PAUSE 7
#define MENU_RESUME 8
#define CMD_PAUSE 0x10
#define CMD_LATENCY 0x55
#define SAVE_COOLDOWN_MS 120000u   /* a network save's cooldown (NetworkGameMenuTimer 0x47b680) */
#define TIMEOUT_DROP 2             /* timeout.bin */
#define TIMEOUT_COUNTDOWN (-30)
#define TIMEOUT_FIRST_ROW (-10)
#define LATENCY_LOW 1              /* netdlg.bin's option buttons 1..3 */
#define LATENCY_HIGH 2
#define LATENCY_EXTRA 3
#define ALPHA 1                    /* the network game's two humans: terran01's human record, its rescuable's */
#define BETA 2

/* terran01 as a network game of Alpha (the seat) and Beta (kp_t_net_game). */
static KpGame *net_game(KpT *T, int64_t alpha_storm)
{
	KpGame *g = terran01(T)->g;
	kp_t_net_game(T, g, ALPHA, BETA, alpha_storm);
	return g;
}

/* The console of a network game over the host's hooks. */
static Menu *net_menu(KpT *T, KpGame *g, KpTNetHost *h)
{
	Menu *m = (Menu *)calloc(1, sizeof *m);
	KpOracleUi *u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	kp_t_ok(T, m != NULL, "out of memory");
	kp_t_defer(T, free, m);
	kp_ui_font_set(u->ui, 1);
	theme(T, u->ui, 1);
	kp_t_net_host(u->ui, h);
	m->T = T;
	m->ui = u->ui;
	m->clock.ui = u->ui;
	m->clock.now = 1000;
	u->ui->now = 1000;
	hud(T, u->ui, g);
	frames(&m->clock, 5);
	return m;
}

static int32_t in_modeless(Menu *m, int16_t id)
{
	int32_t c = m->ui->modeless >= 0 ? kp_ui_find_control(m->ui, m->ui->modeless, id) : -1;
	kp_t_ok(m->T, c >= 0, "no control %d in the dialog", id);
	return c;
}

static int shown(Menu *m, int32_t c) { return (m->ui->controls[c].flags & KP_UI_VISIBLE) != 0; }
static int usable(Menu *m, int32_t c) { return !(m->ui->controls[c].flags & KP_UI_DISABLED); }
static int checked(Menu *m, int32_t c) { return m->ui->controls[c].words36[0] != 0; }

/* A control's activation (its code 2), then the frames. */
static void activate(Menu *m, int32_t c)
{
	(void)kp_ui_send_user(m->ui, c, KP_UI_CLOSE, 0);
	frames(&m->clock, 4);
}

/* Enter with the modifier key held (0 none). */
static void enter(Menu *m, uint16_t modifier)
{
	if (modifier) kp_ui_window_key(m->ui, 1, modifier, 0);
	key(m, VK_RETURN, '\r', 2);
	if (modifier) kp_ui_window_key(m->ui, 0, modifier, 0);
}

/* A line typed in the open message line and sent. */
static void type_line(Menu *m, const char *text)
{
	for (; *text; text++) key(m, (uint16_t)toupper((unsigned char)*text), *text, 1);
	enter(m, 0);
}

/* The commands queued since the last take, each one's bytes. */
static int net_commands(KpUi *ui, uint8_t out[4][KP_UI_COMMAND_BYTES], size_t sizes[4])
{
	uint8_t buf[KP_UI_COMMAND_BYTES];
	size_t n;
	int count = 0;
	while ((n = kp_ui_take_command(ui, buf, sizeof buf)) != 0) {
		if (count < 4) {
			memcpy(out[count], buf, n);
			sizes[count] = n;
		}
		count++;
	}
	return count;
}

/* InitNetworkGameMenu 0x47b4c0 and NetworkGameMenuTimer 0x47b680: the menu does not pause a network game; Load hidden,
 * Save only for the lowest active Storm ID (0x4771e0) and disabled for two minutes after a save; Pause while the seat
 * has pauses and the game runs, its command 0x10. */
static void network_menu_follows_the_lowest_storm_id(KpT *T)
{
	KpGame *g;
	Menu *m;
	KpTNetHost h;
	uint8_t cmds[4][KP_UI_COMMAND_BYTES];
	size_t sizes[4];
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.network_menu_follows_the_lowest_storm_id", GAME_FILES)) return;
	g = net_game(T, 1);
	m = net_menu(T, g, &h);
	key(m, 0x79, 0, 10); /* F10 */
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\gamemenu.bin", NULL);
	kp_t_eq(T, kp_scalar(g, KP_PAUSED), 0, "a network game's menu does not pause it");
	kp_t_ok(T, !shown(m, in_modeless(m, MENU_LOAD)), "no Load");
	kp_t_ok(T, !shown(m, in_modeless(m, MENU_SAVE)), "Storm ID 1: no Save");
	kp_t_ok(T, shown(m, in_modeless(m, MENU_PAUSE)) && !shown(m, in_modeless(m, MENU_RESUME)), "Pause, no Resume");
	key(m, 0x1b, 27, 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "", NULL);
	g->setup.storm[ALPHA] = 0;
	g->setup.storm[BETA] = 1;
	key(m, 0x79, 0, 10);
	kp_t_ok(T, shown(m, in_modeless(m, MENU_SAVE)) && usable(m, in_modeless(m, MENU_SAVE)), "Storm ID 0 saves");
	m->ui->save.sent = 1;
	m->ui->save.sent_tick = m->clock.now;
	frames(&m->clock, 20);
	kp_t_ok(T, !usable(m, in_modeless(m, MENU_SAVE)), "the timer disables Save after a save");
	m->clock.now += SAVE_COOLDOWN_MS;
	frames(&m->clock, 20);
	kp_t_ok(T, usable(m, in_modeless(m, MENU_SAVE)), "and enables it two minutes later");
	(void)net_commands(m->ui, cmds, sizes);
	activate(m, in_modeless(m, MENU_PAUSE));
	kp_t_eq(T, net_commands(m->ui, cmds, sizes), 1, "Pause's command");
	kp_t_ok(T, sizes[0] == 1 && cmds[0][0] == CMD_PAUSE, "0x10");
	kp_t_eq(T, kp_scalar(g, KP_PAUSED), 0, "the game pauses by its command only");
	g->pauses[ALPHA] = 0;
	key(m, 0x79, 0, 10);
	kp_t_ok(T, m->ui->modeless < 0 || !shown(m, in_modeless(m, MENU_PAUSE)), "no pauses left: no Pause");
}

/* The message line of a network game (ToggleTextbox 0x4b3ba0, SendChatMessage 0x473be0): Enter opens it for the chat's
 * target (everyone by default outside Top vs Bottom), Shift for everyone, Ctrl for the allies (AddAlliesToRecipientMask:
 * the Storm IDs of the players the seat is allied to, itself among them); a chosen player's mode names the player in
 * its label (FormatWhisperLabel 0x4b3eb0) and sends to the dialog's recipients. */
static void network_chat_goes_to_its_recipients(KpT *T)
{
	KpGame *g;
	Menu *m;
	KpTNetHost h;
	uint16_t allies;
	if (!kp_t_ready(T, "test_kp_ui.network_chat_goes_to_its_recipients", GAME_FILES)) return;
	g = net_game(T, 0);
	m = net_menu(T, g, &h);
	kp_t_eq(T, m->ui->hud.chat_target, CHAT_EVERYONE, "everyone outside Top vs Bottom");
	enter(m, 0);
	kp_t_eq(T, m->ui->hud.textbox_mode, TEXTBOX_ALL, "Enter: to everyone");
	type_line(m, "hi");
	kp_t_eq(T, h.chats, 1, NULL);
	kp_t_eq_str(T, h.chat, "hi", NULL);
	kp_t_eq(T, h.recipients, 0xffff, "everyone");
	kp_set_alliance(g, ALPHA, BETA, 1);
	allies = kp_ui_ally_recipients(m->ui);
	kp_t_ok(T, (allies & 0x2) != 0 && (allies & ~0x3) == 0, "the ally's Storm ID (0x%x)", allies);
	enter(m, VK_CONTROL_KEY);
	kp_t_eq(T, m->ui->hud.textbox_mode, TEXTBOX_ALLIES, "Ctrl+Enter: to the allies");
	type_line(m, "go");
	kp_t_eq(T, h.recipients, allies, "the allies");
	enter(m, VK_SHIFT_KEY);
	kp_t_eq(T, m->ui->hud.textbox_mode, TEXTBOX_ALL, "Shift+Enter: to everyone");
	key(m, 0x1b, 27, 2); /* Escape: nothing sent */
	kp_t_eq(T, m->ui->hud.textbox_mode, 0, NULL);
	m->ui->hud.chat_target = BETA;
	m->ui->hud.chat_recipients = 0x3;
	enter(m, 0);
	kp_t_eq(T, m->ui->hud.textbox_mode, TEXTBOX_CHOSEN, "the chosen player");
	kp_t_ok(T, strstr(m->ui->hud.whisper, "Beta") != NULL, "the label names Beta: %s", m->ui->hud.whisper);
	type_line(m, "w");
	kp_t_eq(T, h.recipients, 0x3, "the chosen player and the sender");
	kp_t_eq(T, h.chats, 3, NULL);
}

/* WaitForLaggingPlayers 0x47a810's timeout.bin: open while a turn is late with a row per lagging player and the
 * countdown, Drop Players enabled at 0 and asking the drop; gone once the turn comes. */
static void timeout_dialog_counts_down_and_drops(KpT *T)
{
	KpGame *g;
	Menu *m;
	KpTNetHost h;
	int32_t row, countdown, drop;
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.timeout_dialog_counts_down_and_drops", GAME_FILES)) return;
	g = net_game(T, 0);
	m = net_menu(T, g, &h);
	h.lagging = 1;
	h.slots[0] = BETA;
	h.seconds = 45;
	kp_ui_net_wait(m->ui);
	frames(&m->clock, 2);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\timeout.bin", NULL);
	row = in_modeless(m, TIMEOUT_FIRST_ROW);
	countdown = in_modeless(m, TIMEOUT_COUNTDOWN);
	drop = in_modeless(m, TIMEOUT_DROP);
	kp_t_ok(T, shown(m, row) && strcmp((const char *)m->ui->controls[row].text, "Beta") == 0, "Beta's row");
	kp_t_ok(T, !shown(m, m->ui->controls[row].next), "one row");
	kp_t_ok(T, shown(m, countdown) && strcmp((const char *)m->ui->controls[countdown].text, "0:45") == 0, "0:45");
	kp_t_ok(T, !usable(m, drop), "no drop yet");
	h.seconds = 0;
	kp_ui_net_wait(m->ui);
	frames(&m->clock, 2);
	kp_t_ok(T, !shown(m, countdown) && usable(m, drop), "the countdown's end");
	activate(m, drop);
	kp_t_eq(T, h.drops, 1, "Drop Players");
	h.lagging = -1;
	kp_ui_net_wait(m->ui);
	frames(&m->clock, 2);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "", "the turn came");
}

/* InitVictoryDialog 0x4bd220 and OnVictoryDialogButton 0x4bd3c0: a network game's winner may stay on the map (Continue
 * Playing: network.tbl's 0x10 and the game goes on) or end the mission, Ok's text control -10's, in a draw -22's. A
 * replay's end and a single player's victory have their Ok alone. */
static void a_network_winner_may_continue_playing(KpT *T)
{
	enum { DRAW = 5, ID_OK = -2, ID_CONTINUE = 1, TEXT_END = -10, TEXT_OK = -22, NET_CONTINUES = 0x10 };
	static const struct { const char *name; int net, replay, result; int16_t ok_text; } CASES[] = {
		{ "a network victory", 1, 0, VICTORY, TEXT_END }, { "a network draw", 1, 0, DRAW, TEXT_OK },
		{ "a network game's replay", 1, 1, VICTORY, 0 }, { "a single player's victory", 0, 0, VICTORY, 0 },
	};
	size_t c;
	int k, said;
	if (!kp_t_ready(T, "test_kp_ui.a_network_winner_may_continue_playing", GAME_FILES)) return;
	for (c = 0; c < sizeof CASES / sizeof CASES[0]; c++) {
		KpGame *g = CASES[c].net ? net_game(T, 0) : terran01(T)->g;
		KpTNetHost h;
		Menu *m = CASES[c].net ? net_menu(T, g, &h) : game_menu(T, g);
		KpUi *ui = m->ui;
		const char *text;
		int offered = CASES[c].net && !CASES[c].replay;
		char name[128];
		g->w->replay = CASES[c].replay;
		kp_t_ok(T, kp_ui_show_result(ui, CASES[c].result) >= 0, "%s: the dialog", CASES[c].name);
		frames(&m->clock, 4);
		kp_t_eq_str(T, modeless(ui, name, sizeof name), "rez\\wmission.bin", "%s", CASES[c].name);
		kp_t_eq(T, shown(m, in_modeless(m, ID_CONTINUE)), offered, "%s: Continue Playing", CASES[c].name);
		if (!offered) continue;
		text = (const char *)ui->controls[in_modeless(m, CASES[c].ok_text)].text;
		kp_t_ok(T, text != NULL && text[0] != 0, "%s: control %d's text", CASES[c].name, CASES[c].ok_text);
		kp_t_eq_str(T, (const char *)ui->controls[in_modeless(m, ID_OK)].text, text, "%s: Ok's", CASES[c].name);
		activate(m, in_modeless(m, ID_CONTINUE));
		kp_t_eq_str(T, modeless(ui, name, sizeof name), "", "%s: the dialog closes", CASES[c].name);
		kp_t_ok(T, ui->game_exit == 0 && ui->result_answered, "%s: the game goes on, exit %d", CASES[c].name, ui->game_exit);
		text = (const char *)kp_ui_tbl(ui, KP_UI_NETWORK, NET_CONTINUES);
		for (k = 0, said = 0; k < KP_UI_LINES; k++) said |= strncmp((const char *)ui->lines.text[k], text, 17) == 0;
		kp_t_ok(T, said, "%s: the line \"%s\"", CASES[c].name, text);
	}
	{ /* Ok ends the mission as a single player's */
		KpTNetHost h;
		Menu *m = net_menu(T, net_game(T, 0), &h);
		(void)kp_ui_show_result(m->ui, VICTORY);
		frames(&m->clock, 4);
		activate(m, in_modeless(m, ID_OK));
		kp_t_eq(T, m->ui->game_exit, 6, "Ok's exit code");
	}
}

/* --- a team member's console (Team Melee: every member plays as its force's leader, 0x508d50, from its own record,
 * 0x508d54) --- */

#define MEMBER 0                   /* kp_t_team_setup's records: Storm ID 1's, a member; Storm ID 0's, the leader */
#define LEADER 1
#define CMD_SELECT 0x09

/* The unit selected and given to the control group by the record's commands. */
static void group_unit(KpGame *g, int64_t record, uint8_t group, int64_t unit)
{
	uint16_t ref = kp_ui_unit_ref(g, unit);
	uint8_t select[4], assign[3];
	select[0] = CMD_SELECT;
	select[1] = 1;
	select[2] = (uint8_t)ref;
	select[3] = (uint8_t)(ref >> 8);
	assign[0] = 0x13;
	assign[1] = 0;
	assign[2] = group;
	kp_execute_command(g, record, select, sizeof select);
	kp_execute_command(g, record, assign, sizeof assign);
}

/* The command 0x13 keeps a group in the row of the record that sent it, and the interface reads the seat's own row
 * (0x527140 + 0x508d54's: SelectControlGroupLocal 0x463ee0, CenterViewOnControlGroup 0x463d60, SelectRecentGroupOfUnit
 * 0x464030): a team member's number keys recall its groups, not its leader's. */
static void a_team_members_groups_are_its_own(KpT *T)
{
	enum { KEY_1 = 0x31, GROUP = 1, RECENT_GROUP = 12, FAR = 200, ALT = 2 };
	KpGameSetup s;
	KpTNetHost h;
	KpGame *g;
	Menu *m;
	KpUi *ui;
	int64_t units[2]; /* the member's, the leader's: both the leader's player's */
	int32_t x, y;
	int k, count;
	if (!kp_t_ready(T, "test_kp_ui.a_team_members_groups_are_its_own", GAME_FILES)) return;
	kp_t_team_setup(&s, KP_RACE_TERRAN, KP_RACE_TERRAN);
	g = kp_t_team_game(T, &s, 1)->g;
	kp_t_ok(T, g->local_record == MEMBER && g->local_player == LEADER, "the member's seat");
	m = net_menu(T, g, &h);
	ui = m->ui;
	for (k = 0; k < 2; k++) {
		int64_t off = k == MEMBER ? -FAR : FAR;
		units[k] = kp_unit_create(g, KP_TYPE_MARINE, g->map_w_px / 2 + off, g->map_h_px / 2 + off, LEADER);
		kp_t_ok(T, units[k] != 0, "Marine %d", k + 1);
		kp_unit_complete_in_place(g, units[k]);
	}
	group_unit(g, LEADER, GROUP, units[LEADER]);
	kp_t_ok(T, !kp_ui_group_held(ui, GROUP), "the leader's group is not the member's");
	key(m, KEY_1, '1', 1);
	kp_t_ok(T, g->local_selection[0] != units[LEADER], "its number key selects nothing");
	group_unit(g, MEMBER, GROUP, units[MEMBER]);
	kp_t_ok(T, kp_ui_group_held(ui, GROUP), "the member's own group");
	kp_ui_set_screen(ui, 0, 0);
	key(m, KEY_1, '1', 1);
	kp_t_eq(T, g->local_selection[0], units[MEMBER], "the number key selects it");
	key(m, KEY_1, '1', 1); /* the double tap */
	x = (int32_t)(g->u.x[units[MEMBER]] - ui->view_w / 2) & ~7;
	y = (int32_t)(g->u.y[units[MEMBER]] - ui->view_h / 2) & ~7;
	kp_t_ok(T, ui->input.screen_x == x && ui->input.screen_y == y, "the double tap centres on it: %d, %d, not %d, %d",
		ui->input.screen_x, ui->input.screen_y, x, y);
	/* Alt with a unit: the member's automatic group that holds it, by the member's stamps */
	g->groups[MEMBER][RECENT_GROUP][0] = kp_ui_unit_ref(g, units[MEMBER]);
	g->groups[MEMBER][RECENT_GROUP][1] = kp_ui_unit_ref(g, units[LEADER]);
	g->recent_stamps[MEMBER][RECENT_GROUP - 10] = 1;
	ui->input.keys[ALT] = 1;
	kp_ui_select_units(ui, &units[MEMBER], 1, 0);
	ui->input.keys[ALT] = 0;
	for (k = 0, count = 0; k < KP_SLOTS; k++) count += g->local_selection[k] != 0;
	kp_t_eq(T, count, 2, "Alt recalls the member's automatic group");
}

/* The console's race is the local race 0x5264c2, the seat's own record's (InitLocalPlayerAndChatTargets 0x443be0), not
 * its leader's; Terran in a replay. */
static void a_team_members_console_is_of_its_own_race(KpT *T)
{
	KpGameSetup s;
	int seat;
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.a_team_members_console_is_of_its_own_race", GAME_FILES)) return;
	kp_t_team_setup(&s, KP_RACE_ZERG, KP_RACE_PROTOSS); /* the member's, the leader's */
	for (seat = MEMBER; seat <= LEADER; seat++) {
		KpGame *g = kp_t_team_game(T, &s, seat == MEMBER)->g;
		KpTNetHost h;
		Menu *m = net_menu(T, g, &h);
		kp_t_ok(T, g->local_record == seat && g->local_player == LEADER, "record %d's seat", seat);
		kp_t_eq(T, kp_ui_local_race(m->ui), seat == MEMBER ? KP_RACE_ZERG : KP_RACE_PROTOSS, "record %d's race", seat);
		kp_t_eq_str(T, kp_t_ui_bin(m->ui, m->ui->hud.textbox, name, sizeof name),
			seat == MEMBER ? "rez\\ztextbox.bin" : "rez\\ptextbox.bin", "record %d's text box", seat);
		g->w->replay = 1;
		kp_t_eq(T, kp_ui_local_race(m->ui), KP_RACE_TERRAN, "a replay's");
	}
}

/* A network game's options menu has Network and, below it, Hotkeys, over no other control. */
static void network_options_have_the_hotkeys_below(KpT *T)
{
	KpTNetHost host;
	Menu *m;
	KpUi *ui;
	int32_t network, hotkeys, c;
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.network_options_have_the_hotkeys_below", GAME_FILES)) return;
	memset(&host, 0, sizeof host);
	host.lagging = -1;
	m = net_menu(T, terran01(T)->g, &host);
	ui = m->ui;
	ui->key_label = german_label;
	key(m, 0x79, 0, 10);
	key(m, 0x4f, 'o', 10);
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "rez\\options.bin", NULL);
	network = video_control(m, 4);
	hotkeys = video_control(m, 5);
	kp_t_ok(T, hotkeys >= 0 && (ui->controls[network].flags & ui->controls[hotkeys].flags & KP_UI_VISIBLE), "both shown");
	kp_t_ok(T, ui->controls[hotkeys].top > ui->controls[network].bottom, "Hotkeys below Network");
	for (c = ui->controls[ui->modeless].child; c >= 0; c = ui->controls[c].next) {
		const KpUiControl *k = &ui->controls[c], *h = &ui->controls[hotkeys];
		if (c == hotkeys || !(k->flags & KP_UI_VISIBLE)) continue;
		kp_t_ok(T, k->top > h->bottom || k->bottom < h->top || k->left > h->right || k->right < h->left, "over control %d", k->id);
	}
	key(m, 0x48, 'h', 10);
	kp_t_eq_str(T, modeless(ui, name, sizeof name), "koprulu\\hotkeys.bin", NULL);
}

/* The options' Network (netdlg.bin, 0x46f990): shown in a network game only, the current extra latency checked; OK
 * queues the checked level's command 0x55 (QueueLatencyCommand 0x476de0). */
static void network_options_queue_the_latency(KpT *T)
{
	KpGame *g;
	Menu *m;
	KpTNetHost h;
	uint8_t cmds[4][KP_UI_COMMAND_BYTES];
	size_t sizes[4];
	char name[128];
	if (!kp_t_ready(T, "test_kp_ui.network_options_queue_the_latency", GAME_FILES)) return;
	g = net_game(T, 0);
	m = net_menu(T, g, &h);
	h.latency = 1;
	key(m, 0x79, 0, 10);
	key(m, 0x4f, 'o', 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\options.bin", NULL);
	kp_ui_options_dialog(m->ui, KP_UI_OPTIONS_NETWORK);
	frames(&m->clock, 10);
	kp_t_eq_str(T, modeless(m->ui, name, sizeof name), "rez\\netdlg.bin", NULL);
	kp_t_ok(T, checked(m, in_modeless(m, LATENCY_HIGH)) && !checked(m, in_modeless(m, LATENCY_LOW)), "high latency checked");
	activate(m, in_modeless(m, LATENCY_EXTRA));
	kp_t_ok(T, checked(m, in_modeless(m, LATENCY_EXTRA)) && !checked(m, in_modeless(m, LATENCY_HIGH)), "one of the group");
	(void)net_commands(m->ui, cmds, sizes);
	key(m, 0x4f, 'o', 10);
	kp_t_eq(T, net_commands(m->ui, cmds, sizes), 1, "the latency command");
	kp_t_ok(T, sizes[0] == 2 && cmds[0][0] == CMD_LATENCY && cmds[0][1] == LATENCY_EXTRA - 1, "{0x55, 2}");
}

/* CaptureScoreRoster 0x461e00 of a network game: the humans' lobby names and Storm IDs, the computers "Computer"; the
 * rows sort by the Storm players' results (ComputeGameResults 0x477270). */
static void network_score_lists_the_storm_players(KpT *T)
{
	KpGame *g;
	Menu *m;
	KpTNetHost h;
	KpUiScoreData d;
	int k, alpha = -1, beta = -1;
	if (!kp_t_ready(T, "test_kp_ui.network_score_lists_the_storm_players", GAME_FILES)) return;
	g = net_game(T, 1);
	m = net_menu(T, g, &h);
	kp_ui_score_data(m->ui, g, VICTORY, "Player", 60, &d);
	kp_t_eq(T, d.network, 1, NULL);
	kp_t_eq(T, (int64_t)d.local_storm, 1, "Alpha's Storm ID");
	for (k = 0; k < KP_UI_SCORE_SLOTS; k++) {
		if (strcmp(d.roster[k].name, "Alpha") == 0) alpha = k;
		if (strcmp(d.roster[k].name, "Beta") == 0) beta = k;
	}
	kp_t_ok(T, alpha >= 0 && beta >= 0, "the lobby's names");
	kp_t_eq(T, (int64_t)d.roster[alpha].storm, 1, NULL);
	kp_t_eq(T, (int64_t)d.roster[beta].storm, 0, NULL);
}

/* A glue popup's button glows while the cursor is over it (UpdateFlcButtonHover 0x4c8760: the cursor relative to the
 * popup, 0x4c29d0, in the response rectangle, the popup away from the screen's origin), 15 a 30 ms step, and fades
 * when the cursor leaves (a kicking host's Ok of 2026-11-22, the "k" of its colour 1 dim). */
static void popup_button_glows_under_the_cursor(KpT *T)
{
	enum { ID_OK = 1, STEPS = 7, STEP_FRAMES = 2 };
	KpOracleUi *u;
	KpOracleGame *game;
	KpUi *ui;
	Clock c;
	char name[128];
	int32_t d, ok;
	int16_t x, y;
	if (!kp_t_ready(T, "test_kp_ui.popup_button_glows_under_the_cursor", GAME_FILES)) return;
	u = kp_t_ui(T, KP_ORACLE_UI_STRINGS);
	ui = u->ui;
	game = terran01(T);
	hud(T, ui, game->g);
	kp_ui_end_game(ui);
	custom_score(T, ui, game->g, &c, 0, 0, 0);
	kp_ui_menus_ok_cancel_popup(ui, (const uint8_t *)"Kick?", NULL);
	frames(&c, 10);
	d = ui->open;
	kp_t_eq_str(T, kp_t_ui_bin(ui, d, name, sizeof name), "rez\\glupokcancel.bin", "the popup on top");
	kp_t_ok(T, ui->controls[d].left > 0 && ui->controls[d].top > 0, "away from the screen's origin");
	ok = kp_ui_find_control(ui, d, ID_OK);
	kp_t_ok(T, ok >= 0, "its Ok");
	x = (int16_t)(ui->controls[d].left + (ui->controls[ok].left + ui->controls[ok].right) / 2);
	y = (int16_t)(ui->controls[d].top + (ui->controls[ok].top + ui->controls[ok].bottom) / 2);
	kp_t_eq(T, ui->controls[ok].glow, 0, "dark before the cursor comes");
	kp_t_ui_input(ui, 3, x, y);
	frames(&c, STEPS * STEP_FRAMES);
	kp_t_eq(T, ui->controls[ok].glow, 100, "lit under the cursor");
	kp_t_ui_input(ui, 3, ui->controls[d].left - 10, ui->controls[d].top - 10);
	frames(&c, STEPS * STEP_FRAMES);
	kp_t_eq(T, ui->controls[ok].glow, 0, "dark again once the cursor left");
}

static const KpTest TESTS[] = {
	{ "region_cuts_overlapping_rects", region_cuts_overlapping_rects, 0 },
	{ "region_grows_past_its_inline_fragments", region_grows_past_its_inline_fragments, 0 },
	{ "timers_sort_by_due_time", timers_sort_by_due_time, 0 },
	{ "timers_fire_when_strictly_late", timers_fire_when_strictly_late, 0 },
	{ "timers_replaced_by_own_work", timers_replaced_by_own_work, 0 },
	{ "timers_stale_search_keys", timers_stale_search_keys, 0 },
	{ "timers_delete_owner", timers_delete_owner, 0 },
	{ "timers_replay_the_original", timers_replay_the_original, 0 },
	{ "text_matches_the_original_probes", text_matches_the_original_probes, 0 },
	{ "canvas_hd_items_follow_the_draws", canvas_hd_items_follow_the_draws, 0 },
	{ "image_forget_drops_a_freed_surface", image_forget_drops_a_freed_surface, 0 },
	{ "image_forget_while_an_image_is_open", image_forget_while_an_image_is_open, 0 },
	{ "image_owners_layer_by_area", image_owners_layer_by_area, 0 },
	{ "plain_draws_erase_images", plain_draws_erase_images, 0 },
	{ "image_owners_pieces_and_whole_grp", image_owners_pieces_and_whole_grp, 0 },
	{ "glyphs_lie_over_images", glyphs_lie_over_images, 0 },
	{ "draws_outside_the_log_are_audited", draws_outside_the_log_are_audited, 0 },
	{ "video_image_logs_the_frame", video_image_logs_the_frame, 0 },
	{ "image_tiles_make_one_image_per_frame", image_tiles_make_one_image_per_frame, 0 },
	{ "image_owners_merge_a_grid", image_owners_merge_a_grid, 0 },
	{ "console_keeps_the_view_layer_under_hd", console_keeps_the_view_layer_under_hd, 0 },
	{ "items_over_items_lie_over_them", items_over_items_lie_over_them, 0 },
	{ "image_blit_with_a_full_log", image_blit_with_a_full_log, 0 },
	{ "pictures_keep_what_lay_under_them", pictures_keep_what_lay_under_them, 0 },
	{ "popups_lie_over_their_screen", popups_lie_over_their_screen, 0 },
	{ "popups_cover_text_plotted_past_a_repaint", popups_cover_text_plotted_past_a_repaint, 0 },
	{ "movie_frames_are_images", movie_frames_are_images, 0 },
	{ "theme_frames_lie_over_what_lay_under_them", theme_frames_lie_over_what_lay_under_them, 0 },
	{ "keyed_blits_leave_the_pixels_they_skip", keyed_blits_leave_the_pixels_they_skip, 0 },
	{ "images_under_glyphs_stay", images_under_glyphs_stay, 0 },
	{ "audit_plane_follows_the_canvas", audit_plane_follows_the_canvas, 0 },
	{ "screens_take_their_owners_once", screens_take_their_owners_once, 0 },
	{ "vector_text_logs_the_glyphs", vector_text_logs_the_glyphs, 0 },
	{ "vector_text_takes_the_glyphs_out_of_the_canvas", vector_text_takes_the_glyphs_out_of_the_canvas, 0 },
	{ "vector_text_on_a_translucent_dialog_is_whole", vector_text_on_a_translucent_dialog_is_whole, 0 },
	{ "vector_text_logs_the_caret_without_advance", vector_text_logs_the_caret_without_advance, 0 },
	{ "vector_text_follows_a_blit", vector_text_follows_a_blit, 0 },
	{ "vector_text_stays_under_a_popups_frame", vector_text_stays_under_a_popups_frame, 0 },
	{ "vector_text_keeps_odd_fonts_bitmaps", vector_text_keeps_odd_fonts_bitmaps, 0 },
	{ "vector_text_keeps_to_the_tooltip_box", vector_text_keeps_to_the_tooltip_box, 0 },
	{ "panels_equal_the_original", panels_equal_the_original, 0 },
	{ "hud_panels_equal_the_original", hud_panels_equal_the_original, 0 },
	{ "hud_panels_hold_with_the_glyph_log", hud_panels_hold_with_the_glyph_log, 0 },
	{ "hud_panels_hold_with_the_image_log", hud_panels_hold_with_the_image_log, 0 },
	{ "keys_translate_through_the_accelerators", keys_translate_through_the_accelerators, 0 },
	{ "replay_buttons_send_the_speed_command", replay_buttons_send_the_speed_command, 0 },
	{ "game_deselections_send_selection_commands", game_deselections_send_selection_commands, 0 },
	{ "result_dialogs_leave_exit_codes", result_dialogs_leave_exit_codes, 0 },
	{ "next_game_forgets_the_last_result", next_game_forgets_the_last_result, 0 },
	{ "panel_point_is_the_layouts", panel_point_is_the_layouts, 0 },
	{ "a_cut_grp_draws_nothing_past_its_end", a_cut_grp_draws_nothing_past_its_end, 0 },
	{ "a_cut_tile_grp_gives_no_colour", a_cut_tile_grp_gives_no_colour, 0 },
	{ "failed_console_leaves_no_game_input", failed_console_leaves_no_game_input, 0 },
	{ "end_game_resets_the_input_procedures", end_game_resets_the_input_procedures, 0 },
	{ "save_dialog_reports_a_file_that_stays", save_dialog_reports_a_file_that_stays, 0 },
	{ "network_save_names_are_windows_1252", network_save_names_are_windows_1252, 0 },
	{ "a_network_save_replaces_no_name_it_cannot_send", a_network_save_replaces_no_name_it_cannot_send, 0 },
	{ "save_replay_is_a_custom_games", save_replay_is_a_custom_games, 0 },
	{ "save_replay_dialog_names_a_replay", save_replay_dialog_names_a_replay, 0 },
	{ "save_replay_frame_is_dlgs_tiles_in_hd", save_replay_frame_is_dlgs_tiles_in_hd, 0 },
	{ "glue_tile_grp_recolours_the_frame", glue_tile_grp_recolours_the_frame, 0 },
	{ "glue_tile_grps_equal_the_originals", glue_tile_grps_equal_the_originals, 0 },
	{ "load_dialog_refuses_a_save_that_does_not_load", load_dialog_refuses_a_save_that_does_not_load, 0 },
	{ "first_view_on_the_start_location", first_view_on_the_start_location, 0 },
	{ "file_names_the_game_refuses", file_names_the_game_refuses, 0 },
	{ "text_reads_utf8_and_windows_1252_bytes", text_reads_utf8_and_windows_1252_bytes, 0 },
	{ "ascii_compares_fold_only_ascii_letters", ascii_compares_fold_only_ascii_letters, 0 },
	{ "text_finds_glyphs_by_code_point", text_finds_glyphs_by_code_point, 0 },
	{ "text_skips_a_character_with_no_glyph", text_skips_a_character_with_no_glyph, 0 },
	{ "score_roster_holds_a_name_of_wide_characters", score_roster_holds_a_name_of_wide_characters, 0 },
	{ "core_pause_takes_the_pause_tick", core_pause_takes_the_pause_tick, 0 },
	{ "score_tab_repaints_the_rows_names", score_tab_repaints_the_rows_names, 0 },
	{ "vector_text_takes_code_points_past_a_byte", vector_text_takes_code_points_past_a_byte, 0 },
	{ "view_widens_the_game_area", view_widens_the_game_area, 0 },
	{ "loaded_save_refreshes_the_console", loaded_save_refreshes_the_console, 0 },
	{ "wide_view_centres_the_status_unit", wide_view_centres_the_status_unit, 0 },
	{ "tips_wait_for_a_new_game", tips_wait_for_a_new_game, 0 },
	{ "game_menus_quit_the_mission", game_menus_quit_the_mission, 0 },
	{ "video_options_set_and_revert", video_options_set_and_revert, 0 },
	{ "options_dialogs_keep_at_ok_alone", options_dialogs_keep_at_ok_alone, 0 },
	{ "hotkeys_follow_the_layout", hotkeys_follow_the_layout, 0 },
	{ "hotkey_texts_name_the_key", hotkey_texts_name_the_key, 0 },
	{ "letters_scroll_the_map", letters_scroll_the_map, 0 },
	{ "a_map_smaller_than_the_view_stays_at_its_corner", a_map_smaller_than_the_view_stays_at_its_corner, 0 },
	{ "a_letter_leaves_its_command", a_letter_leaves_its_command, 0 },
	{ "hotkeys_dialog_changes_the_keys", hotkeys_dialog_changes_the_keys, 0 },
	{ "hotkeys_dialog_gives_back_a_lost_key", hotkeys_dialog_gives_back_a_lost_key, 0 },
	{ "hotkeys_dialog_says_whose_letters", hotkeys_dialog_says_whose_letters, 0 },
	{ "hotkeys_dialog_finds_every_command", hotkeys_dialog_finds_every_command, 0 },
	{ "dialog_keys_walk_the_focus", dialog_keys_walk_the_focus, 0 },
	{ "network_options_have_the_hotkeys_below", network_options_have_the_hotkeys_below, 0 },
	{ "network_menu_follows_the_lowest_storm_id", network_menu_follows_the_lowest_storm_id, 0 },
	{ "network_chat_goes_to_its_recipients", network_chat_goes_to_its_recipients, 0 },
	{ "timeout_dialog_counts_down_and_drops", timeout_dialog_counts_down_and_drops, 0 },
	{ "a_network_winner_may_continue_playing", a_network_winner_may_continue_playing, 0 },
	{ "a_team_members_groups_are_its_own", a_team_members_groups_are_its_own, 0 },
	{ "a_team_members_console_is_of_its_own_race", a_team_members_console_is_of_its_own_race, 0 },
	{ "network_options_queue_the_latency", network_options_queue_the_latency, 0 },
	{ "network_score_lists_the_storm_players", network_score_lists_the_storm_players, 0 },
	{ "popup_button_glows_under_the_cursor", popup_button_glows_under_the_cursor, 0 },
};
KP_SUITE(kp_suite_kp_ui, "test_kp_ui", TESTS);
