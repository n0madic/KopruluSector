/*
 * The HD interface (ADR 0013, stage R4d; ADR 0019, stage C6): StarCraft: Remastered's art for the canvas's items
 * (kp_ui's console pieces, frames and pictures) of the variant --graphics and the scale pick: laid out from a Remastered
 * install's files by the placement table (kp_hd_ui_scr.h), or a repack's ui.kpd opened from its head in the core. Each
 * frame the canvas's items are resolved to their HD frame and its rectangle on the logical screen, the frames not yet
 * in the atlas are read (the install's DDS images decoded; the repack's from its open group, fetched by ranges on the
 * web), decoded and placed there, and the item table goes to kp_gfx, which draws an item's image where the canvas's item
 * plane names it. A movie's item (a portrait, stage R4e) is drawn from its HD clip, Remastered's WebM (HD2's, else
 * HD's) by its own name, the install's or the repack's (its portraits' group): decoded on the CPU (kp_webm.c) into a
 * place of its own in the atlas, the SD movie's frame n the clip's frame n.
 */
#include "kp_app.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UI_ATLAS_LAYERS 4 /* at most: it grows as the frames shown need (kp_hd_ui_atlas_full) */
#define UI_ATLAS_SIZE_HD 4096  /* an atlas layer's side for the HD art (x4) */
#define UI_ATLAS_SIZE_HD2 2048 /* and for HD2 (x2) */
#define UI_LUMA_MIN (8.0f / 255.0f)
#define UI_LIGHT_SHARE 0.1  /* a tinted HD image's light texels: its brightest tenth */
#define UI_TINT_SHARE 0.01  /* a tinted SD frame's colours: those of at least 1% of its pixels */

static void clip_free(KpAppHdClip *cl)
{
	kp_fetch_free(cl->fetch);
	kp_webm_close(cl->movie);
	free(cl->bytes);
	memset(cl, 0, sizeof *cl);
}

void kp_hd_ui_free(KpApp *a)
{
	KpAppHdUi *u = &a->hd_ui;
	int failed[2], k;
	memcpy(failed, u->failed, sizeof failed); /* a variant not imported stays so */
	for (k = 0; k < KP_APP_HD_CLIPS; k++) clip_free(&u->clips[k]);
	for (k = 0; k < KP_APP_HD_UI_FETCHES; k++) kp_fetch_free(u->fetches[k]);
	free(u->failed_frames);
	free(u->head);
	kp_hd_ui_scr_free(&u->scr);
	kp_res_reader_free(u->reader);
	free(u->items);
	free(u->states);
	kp_hd_ui_atlas_free(&u->atlas);
	memset(u, 0, sizeof *u);
	memcpy(u->failed, failed, sizeof failed);
}

/* A repack's ui.kpd of the variant opened from its head in the core: 0, or -1 when the repack has none (logged when
 * it cannot be read). */
static int open_repack(KpApp *a, int variant)
{
	KpAppHdUi *u = &a->hd_ui;
	char name[160], why[256];
	uint64_t size;
	size_t n;
	KpError e;
	snprintf(name, sizeof name, KP_HD_UI_SCR_REPACK, kp_hd_scr_variant_name(variant));
	if (kp_app_repack_where(a, name, &u->source, &size) != 0) return -1;
	snprintf(name, sizeof name, KP_HD_UI_SCR_REPACK_HEAD, kp_hd_scr_variant_name(variant));
	e.msg[0] = 0;
	if (!(u->head = kp_res_raw_read(a->res, name, &n, why, sizeof why))
		|| kp_hd_ui_open(&u->index, u->head, n, (size_t)size, name, &e) != 0) {
		SDL_Log("hd ui: %s: %s", name, u->head ? e.msg : why[0] ? why : "not in the repack");
		return -1;
	}
	return 0;
}

/* The variant's layout from a Remastered install: 0, or -1 when the install holds none (logged when it cannot be
 * laid out). */
static int open_install(KpApp *a, int variant)
{
	KpAppHdUi *u = &a->hd_ui;
	KpError e;
	uint64_t t0 = SDL_GetTicksNS();
	if (!kp_hd_ui_scr_held(a->res, variant)) return -1;
	if (kp_hd_ui_scr_build(a->res, u->reader, &a->data.files, variant, &u->scr, &e) != 0) {
		SDL_Log("hd ui: %s", e.msg);
		return -1;
	}
	if (u->scr.skipped) {
		SDL_Log("hd ui: %d of Remastered's interface files are not those of the placement table (the first: %s): left "
			"in SD; regenerate the table with kp_convert hd-ui-table", (int)u->scr.skipped, u->scr.first_skipped);
	}
	u->index = u->scr.index;
	SDL_Log("hd ui: laid out from the install in %.1f ms", (double)(SDL_GetTicksNS() - t0) / 1e6);
	return 0;
}

/* The variant's interface opened from the source, its atlas made; -1 when it is not there. */
static int open_variant(KpApp *a, const char *variant)
{
	KpAppHdUi *u = &a->hd_ui;
	int v = kp_hd_scr_variant_of(variant), install = kp_res_install(a->res) == KP_RES_SOURCE_CASC;
	if (v < 0 || !(u->reader = kp_res_reader_new())) return -1;
	if ((install ? open_install(a, v) : open_repack(a, v)) != 0) return -1;
	if (kp_hd_ui_atlas_init(&u->atlas, u->index.scale == 4 ? UI_ATLAS_SIZE_HD : UI_ATLAS_SIZE_HD2, UI_ATLAS_LAYERS,
			u->index.frame_count + KP_APP_HD_CLIPS) != 0 /* the frames, then a place for each clip */
		|| !(u->failed_frames = (uint8_t *)calloc((size_t)(u->index.frame_count > 0 ? u->index.frame_count : 1), 1))) {
		return -1;
	}
	u->open = 1;
	snprintf(u->variant, sizeof u->variant, "%s", variant);
	u->gfx_generation = 0; /* kp_gfx's atlas is made on the first frame */
	SDL_Log("hd ui: StarCraft: Remastered's %s interface art (%s)", variant,
		install ? "the install's files" : "the repack's ui.kpd");
	return 0;
}

static int variant_index(const char *v) { return strcmp(v, "hd") == 0 ? 0 : 1; }

void kp_hd_ui_mode(KpApp *a, KpCanvas *c)
{
	KpAppHdUi *u = &a->hd_ui;
	const char *want = NULL, *v;
	int k, on;
	/* the first variant open or not known missing, of those the world can draw: its art never over the original's */
	for (k = 0; (v = kp_app_hd_variant(a, k)) != NULL; k++) {
		if (!kp_app_hd_variant_available(a, v)) continue;
		if ((u->open && strcmp(v, u->variant) == 0) || !u->failed[variant_index(v)]) {
			want = v;
			break;
		}
	}
	if (want && (!u->open || strcmp(want, u->variant) != 0)) {
		kp_hd_ui_free(a);
		if (open_variant(a, want) != 0) {
			kp_hd_ui_free(a);
			u->failed[variant_index(want)] = 1; /* not imported: not tried again */
		}
	} else if (!want && u->open) {
		kp_hd_ui_free(a);
	}
	on = u->open;
	/* the interface's image log; the cursor's frame drawn again into it */
	if (a->flow.view.ui && a->flow.view.ui->hd != on) {
		kp_ui_set_hd(a->flow.view.ui, on);
		a->cursor.key = -1;
	}
	if (c && (c->canvas.ids != NULL) != on) kp_ui_canvas_hd(&c->canvas, on);
	if (c) c->hd_ui = on ? &u->index : NULL;
}

/* A frame's image (its bytes, freed) decoded to RGBA8 (w x h), or NULL. */
static uint8_t *decode_frame(const KpHdUiFrame *f, uint8_t *data)
{
	uint8_t *rgba = NULL;
	if (f->format == KP_HD_UI_PNG) {
		SDL_Surface *s = SDL_LoadPNG_IO(SDL_IOFromConstMem(data, f->size), true), *c;
		int32_t r;
		if (s && (c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32)) != NULL) {
			if (c->w == f->w && c->h == f->h && (rgba = (uint8_t *)malloc((size_t)f->w * (size_t)f->h * 4)) != NULL) {
				for (r = 0; r < c->h; r++) {
					memcpy(rgba + (size_t)r * (size_t)f->w * 4, (const uint8_t *)c->pixels + (size_t)r * (size_t)c->pitch,
						(size_t)f->w * 4);
				}
			}
			SDL_DestroySurface(c);
		}
		if (s) SDL_DestroySurface(s);
	} else { /* BC blocks over the size rounded up to 4, cropped */
		int32_t w4 = (f->w + 3) / 4 * 4, h4 = (f->h + 3) / 4 * 4, r;
		size_t need = (size_t)(w4 / 4) * (size_t)(h4 / 4) * (f->format == KP_HD_UI_BC3 ? 16 : 8);
		uint8_t *full = (uint8_t *)malloc((size_t)w4 * (size_t)h4 * 4);
		if (full && f->size >= need && (rgba = (uint8_t *)malloc((size_t)f->w * (size_t)f->h * 4)) != NULL) {
			kp_bcn_decode(data, w4, h4, f->format == KP_HD_UI_BC3, full);
			for (r = 0; r < f->h; r++) memcpy(rgba + (size_t)r * (size_t)f->w * 4, full + (size_t)r * (size_t)w4 * 4, (size_t)f->w * 4);
		}
		free(full);
	}
	free(data);
	return rgba;
}

/* A frame's image read here (the install's, decoded; the repack's from its open group) as RGBA8, or NULL (logged). */
static uint8_t *frame_read(KpAppHdUi *u, int32_t frame, const KpHdUiFrame *f)
{
	uint8_t *data;
	KpError e;
	if (u->scr.head) {
		uint8_t *rgba = kp_hd_ui_scr_rgba(&u->scr, u->reader, frame, &e);
		if (!rgba) SDL_Log("hd ui: %s", e.msg);
		return rgba;
	}
	if (!(data = (uint8_t *)malloc(f->size ? f->size : 1))
		|| kp_res_reader_read(u->reader, &u->source.place, f->offset, data, f->size) != 0) {
		free(data);
		return NULL;
	}
	return decode_frame(f, data);
}

/* A frame of the web's repack on its way: its bytes' range in the variant's ui group beside the page. */
static KpFetch *frame_fetch(const KpAppHdUi *u, const KpHdUiFrame *f)
{
	uint64_t at = u->source.base + f->offset;
	return at + f->size <= UINT32_MAX ? kp_fetch_start(u->source.url, (uint32_t)at, f->size) : NULL;
}

/* A frame's image read (fetched on the web) and decoded to RGBA8 (*rgba): 1, 0 while it is on its way, -1 when it
 * cannot be read (not asked for again). A fetch no draw asked for since the last one (its frame no longer shown) gives
 * its place to a new one. */
static int frame_texels(KpAppHdUi *u, int32_t frame, const KpHdUiFrame *f, uint8_t **rgba)
{
	int32_t k, slot = -1;
	uint8_t *data;
	*rgba = NULL;
	if (u->failed_frames[frame]) return -1;
	if (!u->source.url[0]) {
		if ((*rgba = frame_read(u, frame, f)) != NULL) return 1;
		SDL_Log("hd ui: frame %d could not be read", (int)frame);
		u->failed_frames[frame] = 1;
		return -1;
	}
	for (k = 0; k < KP_APP_HD_UI_FETCHES && slot < 0; k++) {
		if (u->fetches[k] && u->fetch_frames[k] == frame) slot = k;
	}
	for (k = 0; k < KP_APP_HD_UI_FETCHES && slot < 0; k++) {
		if (u->fetches[k] && u->fetch_asked[k] + 1 < u->draws) { /* its frame no longer shown: dropped */
			kp_fetch_free(u->fetches[k]);
			u->fetches[k] = NULL;
		}
		if (!u->fetches[k] && (u->fetches[k] = frame_fetch(u, f)) != NULL) {
			u->fetch_frames[k] = frame;
			slot = k;
		}
	}
	if (slot >= 0) u->fetch_asked[slot] = u->draws;
	if (slot < 0 || kp_fetch_state(u->fetches[slot]) == KP_FETCH_PENDING) return 0; /* asked for later, or on its way */
	data = kp_fetch_take(u->fetches[slot], NULL);
	u->fetches[slot] = NULL;
	if (!data || !(*rgba = decode_frame(f, data))) {
		SDL_Log("hd ui: frame %d could not be read", (int)frame);
		u->failed_frames[frame] = 1;
		return -1;
	}
	return 1;
}

/* A colour's luminance (0 .. 255). */
static uint32_t luma(const uint8_t *rgb) { return (uint32_t)(77 * rgb[0] + 151 * rgb[1] + 28 * rgb[2]) >> 8; }

/* The luminance of an image's light texels: the UI_LIGHT_SHARE brightest of its opaque ones are at least this bright
 * (what a tinted frame's colour is divided by). */
static uint8_t light_luma(const uint8_t *rgba, int32_t w, int32_t h)
{
	uint64_t hist[256], n = 0, seen = 0;
	size_t k;
	int v;
	memset(hist, 0, sizeof hist);
	for (k = 0; k < (size_t)w * (size_t)h; k++) {
		const uint8_t *p = rgba + 4 * k;
		if (p[3] < 128) continue;
		hist[luma(p)]++;
		n++;
	}
	for (v = 255; v > 0; v--) {
		seen += hist[v];
		if ((double)seen >= UI_LIGHT_SHARE * (double)n) break;
	}
	return (uint8_t)v;
}

/* An item's HD frame and its image's rectangle on the logical screen and texels in the frame (x0, y0, x1, y1); 0 when
 * it has no HD art. */
static int resolve(const KpAppHdUi *u, const KpUiCanvasItem *it, int32_t *frame, float rect[4], float src[4],
	int *replaces, int *layered)
{
	int32_t first, count;
	int flags;
	KpHdUiFrame f;
	float s;
	if (kp_hd_ui_asset(&u->index, it->path, it->path_len, &first, &count, &flags) < 0 || it->frame < 0
		|| it->frame >= count) {
		return 0;
	}
	*frame = first + it->frame;
	kp_hd_ui_frame(&u->index, *frame, &f);
	s = (float)u->index.scale;
	kp_hd_ui_frame_place(u->index.scale, &f, it->x, it->y, rect);
	*replaces = (flags & KP_HD_UI_CONSOLE) != 0; /* a console piece: its own silhouette */
	*layered = kp_hd_ui_frame_wire(&f); /* a wireframe: its parts' layers side by side */
	src[0] = 0;
	src[1] = 0;
	src[2] = rect[2] * s;
	src[3] = (float)f.h;
	return src[2] <= (float)f.w;
}

/* An SD portrait movie's HD clip (kp_hd_ui_scr_clip_name: HD2's, else HD's) by its own name: read from a Remastered
 * install, or a repack's portraits' group (read now when it is open, fetched by its range on the web); NULL when the
 * source has none. */
static KpFetch *clip_fetch(KpApp *a, const char *path, size_t len)
{
	char name[KP_HD_UI_SCR_NAME], err[256];
	int casc = kp_res_install(a->res) == KP_RES_SOURCE_CASC, v;
	for (v = 0; v < KP_HD_SCR_VARIANTS; v++) {
		KpFetch *f;
		uint8_t *b;
		size_t got = 0;
		if (kp_hd_ui_scr_clip_name(path, len, v, name, sizeof name) != 0) return NULL;
		if (!casc && (f = kp_app_repack_fetch(a, name)) != NULL) return f;
		if (casc && (b = kp_res_raw_read(a->res, name, &got, err, sizeof err)) != NULL) return kp_fetch_done(b, got);
	}
	return NULL;
}

/* The atlas place of a movie's item with the item's frame of its HD clip in it, and the clip's rectangle on the
 * logical screen and texels: the clip's middle cut to the item's shape, filling it. NULL when the item is no movie
 * with a clip, or (*full set) the atlas has no room. */
static KpHdUiPlace *video(KpApp *a, const KpUiCanvasItem *it, float rect[4], float src[4], int *full)
{
	KpAppHdUi *u = &a->hd_ui;
	KpAppHdClip *cl = NULL;
	KpHdUiPlace *p;
	int32_t k, w, h;
	int fresh;
	float cut;
	if (it->w <= 0 || it->h <= 0 || it->path_len >= sizeof cl->path || it->path_len < 4
		|| SDL_strncasecmp(it->path + it->path_len - 4, ".smk", 4) != 0) { /* no movie's */
		return NULL;
	}
	for (k = 0; k < KP_APP_HD_CLIPS && !cl; k++) {
		if (strlen(u->clips[k].path) == it->path_len && memcmp(u->clips[k].path, it->path, it->path_len) == 0) {
			cl = &u->clips[k];
		}
	}
	if (!cl) { /* read into the slot shown longest ago (a clip that fails stays there unread) */
		cl = &u->clips[0];
		for (k = 1; k < KP_APP_HD_CLIPS; k++) {
			if (u->clips[k].used < cl->used) cl = &u->clips[k];
		}
		clip_free(cl);
		memcpy(cl->path, it->path, it->path_len);
		cl->uploaded = -1;
		cl->fetch = clip_fetch(a, it->path, it->path_len);
	}
	cl->used = ++u->clock;
	if (cl->fetch) { /* the clip on its way (fetched on the web) */
		if (kp_fetch_state(cl->fetch) == KP_FETCH_PENDING) return NULL;
		size_t got = 0;
		cl->bytes = kp_fetch_take(cl->fetch, &got);
		cl->size = (uint32_t)got;
		cl->fetch = NULL;
	}
	if (cl->bytes && !cl->movie) {
		char err[256];
		if (!(cl->movie = kp_webm_open(cl->bytes, cl->size, err, sizeof err)) || kp_webm_width(cl->movie) > KP_APP_HD_CLIP_MAX
			|| kp_webm_height(cl->movie) > KP_APP_HD_CLIP_MAX) {
			SDL_Log("hd ui: the HD portrait of %s could not be read%s%s", cl->path, cl->movie ? "" : ": ", cl->movie ? "" : err);
			kp_webm_close(cl->movie);
			cl->movie = NULL;
			free(cl->bytes);
			cl->bytes = NULL;
		}
	}
	if (!cl->movie) return NULL;
	w = (int32_t)kp_webm_width(cl->movie);
	h = (int32_t)kp_webm_height(cl->movie);
	if (!(p = kp_hd_ui_atlas_place(&u->atlas, u->index.frame_count + (int32_t)(cl - u->clips), KP_APP_HD_CLIP_MAX,
			  KP_APP_HD_CLIP_MAX, &fresh))) {
		*full = 1;
		return NULL;
	}
	if (fresh) cl->uploaded = -1;
	if (cl->uploaded != it->frame) {
		const uint8_t *rgba = it->frame >= 0 ? kp_webm_frame(cl->movie, (uint32_t)it->frame) : NULL;
		if (!rgba) return NULL;
		kp_gfx_ui_atlas_put(a->gfx, p->layer, p->x, p->y, w, h, rgba);
		cl->uploaded = it->frame;
	}
	rect[0] = (float)it->x;
	rect[1] = (float)it->y;
	rect[2] = (float)it->w;
	rect[3] = (float)it->h;
	src[0] = src[1] = 0;
	src[2] = (float)w;
	src[3] = (float)h;
	if ((float)w * (float)it->h > (float)h * (float)it->w) { /* wider than the item: its sides cut */
		cut = (float)h * (float)it->w / (float)it->h;
		src[0] = ((float)w - cut) / 2;
		src[2] = src[0] + cut;
	} else {
		cut = (float)w * (float)it->h / (float)it->w;
		src[1] = ((float)h - cut) / 2;
		src[3] = src[1] + cut;
	}
	return p;
}

void kp_hd_ui_draw(KpApp *a, KpCanvas *c)
{
	KpAppHdUi *u = &a->hd_ui;
	int32_t k, count;
	int full = 0;
	if (!c || !u->open || !c->canvas.ids) {
		kp_gfx_ui_items(a->gfx, NULL, 0);
		return;
	}
	if (u->gfx_generation != u->atlas.generation) { /* kp_gfx's atlas emptied with ours (or lost with a context) */
		while (kp_gfx_ui_atlas(a->gfx, u->atlas.size, u->atlas.layers) != 0 && u->atlas.layers > 1) {
			/* a grown texture the GPU could not make: back to the layers it held, the most from here on */
			u->atlas.layers_max = --u->atlas.layers;
			kp_hd_ui_atlas_reset(&u->atlas);
			SDL_Log("hd ui: the atlas could not take another layer: %d layers at most", (int)u->atlas.layers_max);
		}
		u->gfx_generation = u->atlas.generation;
	}
	u->draws++;
	kp_hd_ui_atlas_draw(&u->atlas);
	count = c->canvas.item_count;
	u->item_count = 0;
	if (count + 1 > u->item_cap) {
		float *grown = (float *)realloc(u->items, sizeof *grown * KP_GFX_UI_ITEM_FLOATS * (size_t)(count + 1));
		uint8_t *states;
		if (grown) u->items = grown;
		if (!grown || !(states = (uint8_t *)realloc(u->states, (size_t)(count + 1)))) {
			kp_gfx_ui_items(a->gfx, NULL, 0); /* this frame's items unknown to kp_gfx: the canvas in SD */
			return;
		}
		u->states = states;
		u->item_cap = count + 1;
	}
	memset(u->items, 0, sizeof *u->items * KP_GFX_UI_ITEM_FLOATS * (size_t)(count + 1));
	memset(u->states, KP_HD_UI_ITEM_WAITING, (size_t)(count + 1));
	u->item_count = count;
	for (k = 1; k <= count; k++) {
		const KpUiCanvasItem *it = &c->canvas.items[k];
		float *o = u->items + (size_t)k * KP_GFX_UI_ITEM_FLOATS, rect[4], src[4];
		int32_t frame;
		int fresh, replaces = 0, layered = 0;
		KpHdUiFrame f;
		KpHdUiPlace *p;
		uint8_t *rgba;
		o[2] = o[3] = 1; /* an unresolved item: a rectangle no point reaches past (t outside 0..1: SD) */
		o[0] = o[1] = -2;
		if (full) continue;
		if (!(p = video(a, it, rect, src, &full))) {
			int got;
			if (full) continue;
			if (!resolve(u, it, &frame, rect, src, &replaces, &layered)) {
				u->states[k] = KP_HD_UI_ITEM_NO_ART;
				continue;
			}
			kp_hd_ui_frame(&u->index, frame, &f);
			if (!kp_hd_ui_atlas_fits(&u->atlas, f.w, f.h)) { /* larger than a layer: no emptying places it */
				u->states[k] = KP_HD_UI_ITEM_NO_ART;
				continue;
			}
			rgba = NULL;
			if (u->atlas.places[frame].w == 0 && (got = frame_texels(u, frame, &f, &rgba)) <= 0) { /* SD meanwhile */
				if (got < 0) u->states[k] = KP_HD_UI_ITEM_FAILED;
				continue;
			}
			if (!(p = kp_hd_ui_atlas_place(&u->atlas, frame, f.w, f.h, &fresh))) {
				free(rgba);
				full = 1; /* emptied for the next frame */
				continue;
			}
			if (fresh && rgba) {
				kp_gfx_ui_atlas_put(a->gfx, p->layer, p->x, p->y, f.w, f.h, rgba);
				p->tint[0] = light_luma(rgba, f.w, f.h);
			}
			free(rgba);
		}
		u->states[k] = KP_HD_UI_ITEM_DRAWN;
		o[0] = rect[0];
		o[1] = rect[1];
		o[2] = rect[2];
		o[3] = rect[3];
		o[4] = (float)p->x + src[0];
		o[5] = (float)p->y + src[1];
		o[6] = (float)p->x + src[2];
		o[7] = (float)p->y + src[3];
		o[8] = replaces ? -1.0f - (float)p->layer : (float)p->layer;
		o[12] = (float)it->under;
		o[9] = -1;
		if (it->tiled && !layered) { /* its image again every SD frame's size from the first: all its tiles */
			o[13] = (float)it->w;
			o[14] = (float)it->h;
			o[16] = (float)it->x;
			o[17] = (float)it->y;
		}
		if (layered) { /* a wireframe: its parts' palette colours, three to a float (the outline: its brightest shade) */
			const uint8_t *pal = kp_gfx_palette_rgba(a->gfx);
			int s, outline = it->parts[KP_UI_WIRE_PARTS - 1];
			for (s = KP_UI_WIRE_PARTS; s < KP_UI_WIRE_COLOURS; s++) {
				if (luma(pal + 4 * it->parts[s]) > luma(pal + 4 * outline)) outline = it->parts[s];
			}
			o[9] = -2;
			o[13] = (float)(it->parts[0] | it->parts[1] << 8 | it->parts[2] << 16);
			o[14] = (float)(it->parts[3] | it->parts[4] << 8 | it->parts[5] << 16);
			o[15] = (float)outline;
		} else if (it->tinted) {
			/* the brightest colour the SD frame shows over the HD image's light texels: Remastered draws its grey
			 * icons through a colour ramp whose light end is the slice's bright colour (the SD frames are mostly its
			 * dark shades, so their mean colour made the icons dim) */
			const uint8_t *pal = kp_gfx_palette_rgba(a->gfx);
			float bright = (float)p->tint[0] / 255.0f;
			uint32_t total = 0;
			int s, ch, best = -1;
			for (s = 0; s < KP_UI_TINTS; s++) total += it->tint_count[s];
			for (s = 0; s < KP_UI_TINTS && it->tint_count[s]; s++) { /* a colour written more than in passing */
				if ((double)it->tint_count[s] < UI_TINT_SHARE * (double)total) continue;
				if (best < 0 || luma(pal + 4 * it->tint_index[s]) > luma(pal + 4 * it->tint_index[best])) best = s;
			}
			if (bright < UI_LUMA_MIN) bright = UI_LUMA_MIN;
			if (best >= 0) {
				for (ch = 0; ch < 3; ch++) o[9 + ch] = (float)pal[4 * it->tint_index[best] + ch] / 255.0f / bright;
			}
		}
	}
	if (full || u->cursor_full) {
		u->cursor_full = 0;
		if (kp_hd_ui_atlas_full(&u->atlas)) {
			SDL_Log("hd ui: the atlas grew to %d layers of %d", (int)u->atlas.layers, (int)u->atlas.layers_max);
		}
	}
	kp_gfx_ui_items(a->gfx, u->items, count);
}

/* A frame's texels read at once (the development checks); NULL while it is on its way (the web) or unreadable. */
static uint8_t *frame_now(KpAppHdUi *u, int32_t frame)
{
	KpHdUiFrame f;
	KpFetch *fetch;
	uint8_t *data;
	kp_hd_ui_frame(&u->index, frame, &f);
	if (u->failed_frames[frame]) return NULL;
	if (!u->source.url[0]) return frame_read(u, frame, &f);
	if (!(fetch = frame_fetch(u, &f))) return NULL;
	if (kp_fetch_state(fetch) == KP_FETCH_PENDING) {
		kp_fetch_free(fetch);
		return NULL;
	}
	data = kp_fetch_take(fetch, NULL);
	return data ? decode_frame(&f, data) : NULL;
}

void kp_hd_ui_coverage(KpApp *a, const KpCanvas *c, KpHdUiCoverage *out)
{
	KpAppHdUi *u = &a->hd_ui;
	const KpUiCanvas *v = &c->canvas;
	int32_t k, count = u->item_count, frames = u->index.frame_count;
	KpHdUiCovered *items = (KpHdUiCovered *)calloc((size_t)count + 1, sizeof *items);
	uint8_t **texels = (uint8_t **)calloc(frames > 0 ? (size_t)frames : 1, sizeof *texels);
	if (!items || !texels) {
		free(items);
		free(texels);
		kp_hd_ui_count_coverage(v, NULL, 0, out); /* every item's pixel waiting */
		return;
	}
	for (k = 1; k <= count; k++) { /* the item table's rectangles and tiles, the frames' texels for their alpha */
		const float *o = u->items + (size_t)k * KP_GFX_UI_ITEM_FLOATS;
		KpHdUiCovered *e = &items[k];
		KpHdUiFrame f;
		float rect[4], src[4];
		int32_t frame;
		int replaces, layered;
		e->state = u->states[k];
		e->replaces = o[8] < 0;
		memcpy(e->image.rect, o, sizeof e->image.rect);
		if (o[13] > 0 && o[9] > -1.5f) {
			e->image.tile_w = o[13];
			e->image.tile_h = o[14];
			e->image.tile_x = o[16];
			e->image.tile_y = o[17];
		}
		if (e->state != KP_HD_UI_ITEM_DRAWN || e->replaces
			|| !resolve(u, &v->items[k], &frame, rect, src, &replaces, &layered)) {
			continue; /* a portrait's clip: opaque */
		}
		if (!texels[frame]) texels[frame] = frame_now(u, frame);
		if (!texels[frame]) continue;
		kp_hd_ui_frame(&u->index, frame, &f);
		e->image.rgba = texels[frame];
		e->image.w = f.w;
		e->image.h = f.h;
		memcpy(e->image.src, src, sizeof e->image.src);
		e->image.wire = layered;
	}
	kp_hd_ui_count_coverage(v, items, count, out);
	for (k = 0; k < frames; k++) free(texels[k]);
	free(texels);
	free(items);
}

void kp_hd_ui_cursor(KpApp *a, int drawn)
{
	KpAppHdUi *u = &a->hd_ui;
	const KpUiImage *im;
	KpUiCanvasItem it;
	KpHdUiFrame f;
	KpHdUiPlace *p;
	float rect[4], src[4], at[4];
	int32_t frame;
	int fresh, replaces, layered;
	uint8_t *rgba = NULL;
	if (!drawn || !u->open || !a->flow.view.ui || !(im = kp_ui_image_last(a->flow.view.ui, a->cursor.pixels))) {
		kp_gfx_ui_cursor(a->gfx, NULL, NULL, 0);
		return;
	}
	memset(&it, 0, sizeof it);
	it.path = im->path;
	it.path_len = im->path_len;
	it.frame = im->frame;
	it.x = a->mouse_lx + a->cursor.dx + im->item[0];
	it.y = a->mouse_ly + a->cursor.dy + im->item[1];
	it.w = im->item[2];
	it.h = im->item[3];
	if (!resolve(u, &it, &frame, rect, src, &replaces, &layered) || layered) {
		kp_gfx_ui_cursor(a->gfx, NULL, NULL, 0);
		return;
	}
	kp_hd_ui_frame(&u->index, frame, &f);
	if (u->gfx_generation != u->atlas.generation || !kp_hd_ui_atlas_fits(&u->atlas, f.w, f.h)
		|| (u->atlas.places[frame].w == 0 && frame_texels(u, frame, &f, &rgba) <= 0)) {
		kp_gfx_ui_cursor(a->gfx, NULL, NULL, 0); /* the atlas is made on the next canvas frame, or the frame comes */
		return;
	}
	if (!(p = kp_hd_ui_atlas_place(&u->atlas, frame, f.w, f.h, &fresh))) {
		free(rgba);
		u->cursor_full = 1; /* emptied by the next canvas frame */
		kp_gfx_ui_cursor(a->gfx, NULL, NULL, 0);
		return;
	}
	if (fresh && rgba) kp_gfx_ui_atlas_put(a->gfx, p->layer, p->x, p->y, f.w, f.h, rgba);
	free(rgba);
	at[0] = (float)p->x + src[0];
	at[1] = (float)p->y + src[1];
	at[2] = (float)p->x + src[2];
	at[3] = (float)p->y + src[3];
	kp_gfx_ui_cursor(a->gfx, rect, at, (float)p->layer);
}

void kp_hd_ui_lost(KpApp *a)
{
	if (a->hd_ui.open) kp_hd_ui_atlas_reset(&a->hd_ui.atlas); /* its texels are gone with the context */
}
