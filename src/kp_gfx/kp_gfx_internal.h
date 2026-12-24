/*
 * The narrow backend under kp_gfx's passes (ADR 0012 decision 3): named textures, render targets and programs, their
 * uploads, draws of a vertex count with the textures and constants bound, target copies and readback. The passes
 * (kp_gfx_passes.c) see nothing else; kp_gfx_gl.c implements it over GLES 3.0 / WebGL2 / desktop GL core, kp_gfx_gpu.c
 * over SDL_GPU (ADR 0028), kp_gfx_backend.c picks one.
 */
#ifndef KP_GFX_INTERNAL_H
#define KP_GFX_INTERNAL_H

#include "kp_gfx.h"

/* The textures. */
enum {
	KP_TEX_REMAP, KP_TEX_TABLES, KP_TEX_PAGES, KP_TEX_FRAMES, KP_TEX_IMAGE_DATA, KP_TEX_BARS, KP_TEX_SHEET, KP_TEX_MAP,
	KP_TEX_FOG_LEVELS, KP_TEX_FOG_DARK, KP_TEX_CANVAS, KP_TEX_BLEND, KP_TEX_CURSOR, KP_TEX_PALETTE, KP_TEX_TEXT_ATLAS,
	KP_TEX_TEXT_QUADS, KP_TEX_HD_DIFFUSE, KP_TEX_HD_TEAM, KP_TEX_HD_FRAMES, KP_TEX_HD_SHEET, KP_TEX_HD_MAP,
	KP_TEX_HD_COLORS, KP_TEX_HD_SLOTS, KP_TEX_HD_WATER, KP_TEX_HD_NORMAL_A, KP_TEX_HD_NORMAL_B, KP_TEX_HD_TONE,
	KP_TEX_UI_IDS, KP_TEX_UI_BELOW, KP_TEX_UI_ITEMS, KP_TEX_UI_ATLAS, KP_TEX_HD_EDGES, KP_TEX_VIDEO_Y, KP_TEX_VIDEO_CB,
	KP_TEX_VIDEO_CR, KP_TEX_HD_LIGHT, KP_TEX_HD_OCCLUSION, KP_TEX_HD_GLOW, KP_TEX_VIDEO_CAPTION, KP_TEX_GLOW_FIT,
	KP_TEXTURES
};
/* Their formats: one byte (an index), two bytes (index and opacity), four floats, one unsigned 16-bit integer, four
 * bytes (a colour), then the HD art's blocks, one format a codec of kp_present (KP_HD_CODEC_*: kp_gb_takes_blocks). */
enum { KP_FMT_R8, KP_FMT_RG8, KP_FMT_RGBA32F, KP_FMT_R16UI, KP_FMT_RGBA8, KP_FMT_RG16UI, KP_FMT_BLOCKS };
enum {
	KP_FMT_BC1 = KP_FMT_BLOCKS + KP_HD_CODEC_BC1,
	KP_FMT_BC3 = KP_FMT_BLOCKS + KP_HD_CODEC_BC3,
	KP_FMT_EAC_R11 = KP_FMT_BLOCKS + KP_HD_CODEC_EAC_R11,
	KP_FMT_EAC_RG11 = KP_FMT_BLOCKS + KP_HD_CODEC_EAC_RG11,
	KP_FMT_ETC2_RGB8 = KP_FMT_BLOCKS + KP_HD_CODEC_ETC2_RGB8,
	KP_FMT_ETC2_RGBA8 = KP_FMT_BLOCKS + KP_HD_CODEC_ETC2_RGBA8,
	KP_FMT_ASTC_4X4 = KP_FMT_BLOCKS + KP_HD_CODEC_ASTC_4X4,
	KP_FMT_ASTC_6X6 = KP_FMT_BLOCKS + KP_HD_CODEC_ASTC_6X6,
	KP_FMT_ASTC_8X8 = KP_FMT_BLOCKS + KP_HD_CODEC_ASTC_8X8,
	KP_FORMATS = KP_FMT_BLOCKS + KP_HD_CODECS
};
/* The render targets: the index target (R8, the palette index, with a 24-bit depth buffer: the images' ranks), its
 * copy, the RGB target of the sharp upscale (linear); the HD world (RGBA8, linear, with depth: the ranks; the logical
 * screen times the HD art's scale, kp_gb_hd_target); KP_TARGET_WINDOW the window's framebuffer. */
enum { KP_TARGET_INDEX, KP_TARGET_DEST, KP_TARGET_RGB, KP_TARGET_HD, KP_TARGETS, KP_TARGET_WINDOW = -1 };
/* The programs. */
enum {
	KP_PROG_TERRAIN, KP_PROG_IMAGES, KP_PROG_DEST, KP_PROG_DISTORT, KP_PROG_FOG, KP_PROG_UI,
	KP_PROG_PALETTE, KP_PROG_SHARP, KP_PROG_TEXT, KP_PROG_HD_TERRAIN, KP_PROG_HD_IMAGES, KP_PROG_HD_FOG,
	KP_PROG_HD_COMPOSITE, KP_PROG_VIDEO, KP_PROGRAMS
};
/* The constants (vec4 each). */
enum {
	KP_U_TERRAIN, KP_U_TERRAIN_SIZE, KP_U_VIEW, KP_U_WINDOW, KP_U_SLOT_BASE, KP_U_LOOKUPS, KP_U_FOG,
	KP_U_FOG_ORIGIN, KP_U_CURSOR, KP_U_BLEND, KP_U_SOURCE_SIZE, KP_U_HD, KP_U_WATER, KP_U_HD_CURSOR_RECT,
	KP_U_HD_CURSOR_SRC, KP_U_HD_CURSOR_LAYER, KP_U_ART, KP_U_UI_GAMMA, KP_U_VIDEO_YUV, KP_U_VIDEO_GB, KP_U_VIDEO_CHROMA,
	KP_U_HD_ATLAS, KP_U_LIGHT, KP_U_VIDEO_CAPTION, KP_UNIFORMS
};
/* The samplers' names and the textures they read (a target's colour: KP_SAMPLE_TARGET + target). */
enum {
	KP_S_TERRAIN_MAP, KP_S_TERRAIN_SHEET, KP_S_IMAGE_DATA, KP_S_FRAME_TABLE, KP_S_ATLAS, KP_S_REMAP, KP_S_BARS, KP_S_DEST,
	KP_S_TABLES, KP_S_FOG_LEVELS, KP_S_FOG_DARK, KP_S_UI_CANVAS, KP_S_UI_BLEND, KP_S_UI_CURSOR, KP_S_INDEX_TARGET,
	KP_S_RGB_TARGET, KP_S_PALETTE, KP_S_TEXT_ATLAS, KP_S_TEXT_QUADS, KP_S_HD_DIFFUSE, KP_S_HD_TEAM, KP_S_HD_FRAMES,
	KP_S_HD_SHEET, KP_S_HD_MAP, KP_S_HD_COLORS, KP_S_HD_TARGET, KP_S_HD_SLOTS, KP_S_HD_WATER, KP_S_HD_NORMAL_A,
	KP_S_HD_NORMAL_B, KP_S_HD_TONE, KP_S_UI_IDS, KP_S_UI_BELOW, KP_S_UI_ITEMS, KP_S_UI_ATLAS, KP_S_HD_EDGES, KP_S_VIDEO_Y,
	KP_S_VIDEO_CB, KP_S_VIDEO_CR, KP_S_HD_LIGHT, KP_S_HD_OCCLUSION, KP_S_HD_GLOW, KP_S_VIDEO_CAPTION, KP_S_GLOW_FIT,
	KP_SAMPLERS
};
#define KP_SAMPLE_TARGET 1000
/* The alpha of an HD colour row drawn in its colour alone (a selection row; 255 a team colour, 0 hallucination). */
#define KP_GFX_HD_SOLID_ALPHA 128
/* StarCraft: Remastered's light on the HD sprites (ADR 0013, docs/research/remastered.md): white, from the direction
 * (KP_HD_LIGHT_X, _Y, _Z), its highlights seen from an eye over the view at KP_HD_EYE_X and KP_HD_EYE_Y of its width
 * and height, KP_HD_EYE_Z logical pixels up, KP_HD_SHINE their specular exponent. */
#define KP_HD_LIGHT_X 200
#define KP_HD_LIGHT_Y 50
#define KP_HD_LIGHT_Z 500
#define KP_HD_EYE_X 0.5f
#define KP_HD_EYE_Y 0.25f
#define KP_HD_EYE_Z 500.0f
#define KP_HD_SHINE 16
/* How much of the light a sprite takes (mixed with its colour unlit).
 * TODO: StarCraft: Remastered's per-sprite amount (its shaders' data.z) comes from its executable, whose code is
 * encrypted: the whole light until it is known. */
#define KP_HD_LIGHT_AMOUNT 1.0
/* The vector text's quads per row of their texture (four texels each). */
#define KP_TEXT_QUADS_PER_ROW 256
/* The HD interface's items per row of their texture (KP_GFX_UI_ITEM_FLOATS / 4 texels each). */
#define KP_UI_ITEMS_PER_ROW 64

typedef struct {
	int sampler; /* KP_S_* */
	int texture; /* KP_TEX_*, or KP_SAMPLE_TARGET + KP_TARGET_* */
} KpGfxBinding;

/* Depth state of a draw (the test passes a greater rank). */
enum { KP_DEPTH_OFF, KP_DEPTH_GREATER };

typedef struct KpGfxBackend KpGfxBackend;

KpGfxBackend *kp_gb_new(const KpGfxApi *api, char *err, size_t err_size);
/* Frees the backend; lost: its context is gone, and its objects with it. */
void kp_gb_free(KpGfxBackend *b, int lost);
/* (Re)makes the texture (w x h x layers) with no contents; layers 0 a 2D texture. -1 when the context cannot make it
 * (out of memory, a size past its limits): the texture is then not made. */
int kp_gb_texture(KpGfxBackend *b, int tex, int format, int32_t w, int32_t h, int32_t layers);
/* Deletes the texture (not made any more). */
void kp_gb_drop(KpGfxBackend *b, int tex);
/* The textures kp_gb_texture could not make since the last call (a texture failing again at the same size counted
 * once), the last one described in msg. */
int kp_gb_take_failures(KpGfxBackend *b, char *msg, size_t size);
int kp_gb_has_texture(const KpGfxBackend *b, int tex, int32_t *w, int32_t *h);
/* Uploads a rectangle (rows of stride bytes; stride 0: tight) into a texture's layer. */
void kp_gb_upload(KpGfxBackend *b, int tex, int32_t layer, int32_t x, int32_t y, int32_t w, int32_t h, const void *data,
	size_t stride);
/* Sizes the targets (the index target, its copy and the RGB target are the logical screen's size). */
int kp_gb_targets(KpGfxBackend *b, int32_t w, int32_t h);
/* Binds a target with its viewport. */
void kp_gb_bind(KpGfxBackend *b, int target, int32_t vx, int32_t vy, int32_t vw, int32_t vh);
void kp_gb_clear(KpGfxBackend *b, float r, float gg, float bb, float a, int depth);
/* The constants of the next draws of a program. */
void kp_gb_uniform(KpGfxBackend *b, int prog, int u, float x, float y, float z, float w);
/* Draws vertices of a program with the bindings and the depth state (write: the depth mask); a texture or target not
 * made reads one zero texel of its sampler's type. */
void kp_gb_draw(KpGfxBackend *b, int prog, int32_t vertices, const KpGfxBinding *bind, int count, int depth, int write);
/* Blends the next draws' colour over the target by their alpha (on), or writes it (off, the default). */
void kp_gb_blend(KpGfxBackend *b, int on);
/* Blends the next draws' premultiplied colour over the target (the HD world: a colour with alpha 0 adds). */
void kp_gb_blend_premultiplied(KpGfxBackend *b);
/* Whether the context takes a block format's textures (KP_FMT_BC1 ... KP_FMT_ASTC_8X8); tried once each on a small
 * texture array. */
int kp_gb_takes_blocks(KpGfxBackend *b, int format);
/* Uploads one layer of blocks (w x h pixels, size bytes) into a texture of a block format. */
void kp_gb_upload_blocks(KpGfxBackend *b, int tex, int32_t layer, int32_t w, int32_t h, const void *data, size_t size);
/* Sizes the HD target (w x h, RGBA8 with depth); its colour is sampled linearly. A size it could not be made at is not
 * tried again (-1) until another size, or the other targets made again. */
int kp_gb_hd_target(KpGfxBackend *b, int32_t w, int32_t h);
/* Copies a target's colour into another of the same size. */
void kp_gb_copy(KpGfxBackend *b, int from, int to);
/* Reads a target's colour (RGBA8, rows bottom-up); -1 when it fails or the target is not made. */
int kp_gb_read(KpGfxBackend *b, int target, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t *out);
/* Whether the backend's objects still exist in the current context (0: the context lost them). */
int kp_gb_alive(const KpGfxBackend *b);
/* Every texture and target dropped (kp_gfx_reset): the backend to draw with from now on (b itself, or b freed and a
 * new one), NULL with err when none could be made (b freed). */
KpGfxBackend *kp_gb_reset(KpGfxBackend *b, char *err, size_t err_size);
/* Shows the frame drawn into the window, waiting until the window takes it: 1, or 0 when a shown window's swapchain
 * gave no image (a hidden window's frame counts as presented). show 0: the frame only ended, the window left as it is. */
int kp_gb_present(KpGfxBackend *b, int show);
/* The presents wait for the display's refresh (on) or not: 0, else -1 when the platform refuses. */
int kp_gb_vsync(KpGfxBackend *b, int on);
/* Waits until the GPU has done everything submitted (a benchmark's end). */
void kp_gb_finish(KpGfxBackend *b);
/* The API's version and the device's names (the start-up log). */
const char *kp_gb_version(const KpGfxBackend *b);

/* The programs' sources (kp_gfx_shaders.c): per KP_PROG_* its vertex and fragment shader, each compiled after
 * KP_GFX_ES_HEADER on GLES 3.0 / WebGL2, after "#version <glsl_version> core" on desktop GL. */
typedef struct {
	int prog;
	const char *vs, *fs;
} KpGfxProgramSource;
extern const KpGfxProgramSource KP_GFX_PROGRAMS[KP_PROGRAMS];
extern const char KP_GFX_ES_HEADER[];
/* The names the sources give the constants (KP_U_*) and the samplers (KP_S_*). */
extern const char *const KP_GFX_UNIFORM_NAMES[KP_UNIFORMS];
extern const char *const KP_GFX_SAMPLER_NAMES[KP_SAMPLERS];

/* The shader sources (kp_gfx_shaders.c). */
extern const char KP_GFX_FULLSCREEN_VS[], KP_GFX_TERRAIN_FS[], KP_GFX_WORLD_VS[], KP_GFX_WORLD_FS[], KP_GFX_DEST_FS[],
	KP_GFX_DISTORT_FS[], KP_GFX_FOG_FS[], KP_GFX_UI_FS[], KP_GFX_PALETTE_FS[], KP_GFX_SHARP_FS[], KP_GFX_TEXT_VS[],
	KP_GFX_TEXT_FS[], KP_GFX_HD_TERRAIN_FS[], KP_GFX_HD_WORLD_VS[], KP_GFX_HD_WORLD_FS[], KP_GFX_HD_FOG_FS[],
	KP_GFX_HD_COMPOSITE_FS[], KP_GFX_VIDEO_FS[];

#endif
