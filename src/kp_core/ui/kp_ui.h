/* The interface layer kp_ui (plan phase 9, ADR 0010): the original's interface rules that read the game or draw its
 * generators, outside the game's own state. Its clock is passed in (the emulator's virtual ticks in the oracle, the
 * frame's milliseconds in the product); it never reads a wall clock.
 *
 * This header starts with the UI timer queue of timer.cpp (atlas P43 0x4c5840..0x4c5b70): the deadline-sorted
 * queue of 28-byte nodes keyed by (owner control, u16 ID), the fired queue a pass moves them to, and the search keys
 * 0x6cf7a0/0x6cf7a4 that SetUiTimer only stores when the active queue is not empty. */
#ifndef KP_UI_H
#define KP_UI_H

#include <stddef.h>
#include <stdint.h>

#include "kp_kpf.h"
#include "kp_ui_text.h"
#include "kp_smk.h"
#include "kp_rng.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_UI_TIMERS 512 /* nodes; the original allocates them (SMemAlloc), a full pool fails the set */
#define KP_UI_NONE (-1)

/* A timer node: +0x04 owner, +0x08 callback (here a flag: the layer above calls the owner's callback), +0x0c last
 * fire tick, +0x10 period, +0x14 ID, +0x18 smoothed lateness (written, never read). */
typedef struct {
	int32_t next;
	int64_t owner;
	int callback;
	uint32_t last, period;
	uint16_t id;
	int32_t lateness;
} KpUiTimer;

/* An optional trace of the queue's operations for the oracle (the input log's tset, tdel, tdelall and tpass). */
#define KP_UI_TIMER_TRACE 16384
enum { KP_UI_TRACE_SET = 1, KP_UI_TRACE_DEL, KP_UI_TRACE_DELALL, KP_UI_TRACE_FIRE, KP_UI_TRACE_PASS };
struct KpUiControl;
typedef struct {
	uint8_t kind;
	int64_t owner;
	uint16_t id;
	uint32_t period, tick;
	int callback;
	int32_t bin, record;              /* the owner's BIN and record when the record was made (-1 none) */
} KpUiTimerRecord;
typedef struct {
	KpUiTimerRecord rec[KP_UI_TIMER_TRACE];
	int count;
	const struct KpUiControl *controls; /* the owners' controls (KP_UI_CONTROLS) */
} KpUiTimerTrace;

typedef struct {
	KpUiTimer nodes[KP_UI_TIMERS];
	KpUiTimerTrace *trace;            /* NULL: no trace */
	const uint32_t *set_ticks;        /* the oracle's clock: the original's GetTickCount at each SetUiTimer, in order */
	int set_tick_count, set_tick_next;
	int32_t active, fired, free_list; /* 0x6cf798, 0x6cf79c; the free nodes */
	int64_t key_owner;                /* 0x6cf7a0 */
	uint16_t key_id;                  /* 0x6cf7a4 */
	int in_pass;                      /* RunUiTimers runs (a callback is under way) */
	int suspend;                      /* a callback entered a modal loop: the pass waits for its end */
	struct { int32_t next; uint32_t now; int fired; } suspended[8]; /* the passes a modal loop interrupted */
	int suspended_count;
} KpUiTimers;

/* A fired timer's work: the callback (callback != 0) or the owner's user event 8 with the ID; ctx is the caller's. */
typedef void (*KpUiTimerFn)(void *ctx, int64_t owner, uint16_t id, int callback, uint32_t period);

void kp_ui_timers_init(KpUiTimers *t);
/* SetUiTimer 0x4c5960 at tick now: reuses the node of (owner, id), else allocates one; restarts its period from now.
 * Returns -1 when the pool is full. */
int kp_ui_set_timer(KpUiTimers *t, int64_t owner, uint16_t id, uint32_t period, int callback, uint32_t now);
/* DeleteUiTimer 0x4c58f0: removes the first node of (owner, id), active queue first. */
void kp_ui_delete_timer(KpUiTimers *t, int64_t owner, uint16_t id);
/* DeleteTimersOfOwner 0x4c5840: every node of the owner. */
void kp_ui_delete_owner_timers(KpUiTimers *t, int64_t owner);
/* RunUiTimers 0x4c5a20 at tick now: fires the due timers in order through fn, then sorts the fired ones back.
 * Returns the number fired. */
int kp_ui_run_timers(KpUiTimers *t, uint32_t now, KpUiTimerFn fn, void *ctx);
/* The pass a modal loop interrupted (a callback set t->suspend) goes on once the loop ended: the rest of its due
 * timers at its tick, then the fired ones sorted back. Returns the number fired. */
int kp_ui_resume_timers(KpUiTimers *t, KpUiTimerFn fn, void *ctx);
/* The milliseconds left at tick now before the active timer of (owner, id) fires: 1 and *ms, 0 without one. */
int kp_ui_timer_remaining(const KpUiTimers *t, int64_t owner, uint16_t id, uint32_t now, uint32_t *ms);
/* The active queue's nodes in order (for tests and saves): up to max node indexes into out; returns the count. */
int kp_ui_timer_order(const KpUiTimers *t, int32_t *out, int max);

/* --- the dialog framework (dlg.cpp, ctrl.cpp; atlas P42, P43) --- */

#define KP_UI_CONTROLS 2048
#define KP_UI_WIDGET_SIZE 60 /* a BIN widget record of ui.kpd DLGS */
#define KP_UI_FONTS 4      /* the font set's slots 0x6d3024..0x6d3030 */
#define KP_UI_VECTOR_FONTS 2 /* ui.kpd VFNT: the vector text's TrueType fonts (not the original's) */
#define KP_UI_THEMES 16
#define KP_UI_EVENT_TYPES 19
#define KP_UI_SCREEN_W 640  /* the original's screen */
#define KP_UI_EDITS 4       /* the edit controls open at once */
#define KP_UI_EDIT_SIZE 256
#define KP_UI_SCREEN_H 480
#define KP_UI_REGION 256     /* the invalid region's rectangles (0x6ce784; Storm's region gives up to 255) */

/* Control flags +0x18. */
#define KP_UI_DIRTY 0x1u
#define KP_UI_DISABLED 0x2u
#define KP_UI_OWNS_BIN 0x4u
#define KP_UI_VISIBLE 0x8u
#define KP_UI_EVENTS 0x10u
#define KP_UI_SHARED_BITMAP 0x20u
#define KP_UI_HOVER 0x80u
#define KP_UI_FOCUS_LINE 0x1000u
#define KP_UI_TRANSPARENT 0x2000u
#define KP_UI_NO_SPACING 0x10000u
#define KP_UI_HOTKEY_PREFIX 0x200u   /* the text's first byte is the hotkey */
#define KP_UI_PLAIN 0x20000u
#define KP_UI_TRANSLUCENT 0x40000u
#define KP_UI_DROPPED 0x100000u      /* a combo box dropped open: the paint pass draws it after its siblings */
#define KP_UI_NESTED 0x8000000u      /* a dialog composited into another dialog's bitmap (a glue popup) */
#define KP_UI_INITIALIZING 0x04000000u
#define KP_UI_PRESSED 0x40000000u
#define KP_UI_CONSUMED 0x80000000u

#define KP_UI_MOUSE_BUTTONS 0x2a /* the mouse state word 0x6d315c's buttons: left 2, right 8, middle 0x20 */

/* Event types (the window procedure 0x43f600, atlas P13) and user codes (type 14). */
enum {
	KP_UI_KEY_DOWN, KP_UI_KEY_REPEAT, KP_UI_KEY_UP, KP_UI_MOUSE_MOVE, KP_UI_LEFT_DOWN, KP_UI_LEFT_UP, KP_UI_LEFT_DOUBLE,
	KP_UI_RIGHT_DOWN, KP_UI_RIGHT_UP, KP_UI_RIGHT_DOUBLE, KP_UI_MIDDLE_DOWN, KP_UI_MIDDLE_UP, KP_UI_MIDDLE_DOUBLE,
	KP_UI_IDLE, KP_UI_USER, KP_UI_CHAR, KP_UI_COMMAND, KP_UI_WHEEL_UP, KP_UI_WHEEL_DOWN
};
enum {
	KP_UI_CREATE, KP_UI_DESTROY, KP_UI_CLOSE, KP_UI_ACTIVATE, KP_UI_HIT_TEST, KP_UI_FOCUS, KP_UI_FOCUS_LOST,
	KP_UI_RECENTRE, KP_UI_TIMER, KP_UI_MOUSE_ENTER, KP_UI_POST_LOAD, KP_UI_VALUE_CHANGED, KP_UI_CODE_12, KP_UI_SHOW,
	KP_UI_HIDE, KP_UI_SCROLL_UP, KP_UI_SCROLL_DOWN /* 15, 16: a scroll bar's position less or more 1 (0x4c9630) */
};

/* The console's state (status.cpp, statres.cpp; atlas P36, P37). */
#define KP_UI_SLOTS 12
/* The console's dialogs in CreateStatusUi 0x4a7d80's order. */
enum { KP_UI_HUD_PORTRAIT, KP_UI_HUD_LEADERBOARD, KP_UI_HUD_RESOURCES, KP_UI_HUD_STATUS, KP_UI_HUD_CARD, KP_UI_HUD_MENU,
	KP_UI_HUD_TEXTBOX, KP_UI_HUD_MINIMAP, KP_UI_HUD_DIALOGS };
typedef struct {
	int32_t resources;               /* 0x6ab3f4: the resource dialog (statres.bin) */
	int32_t shown_minerals, shown_gas; /* 0x6ab3f8, 0x6ab3fc: the animated values shown */
	char resource_text[8][32];       /* 0x6ab400 + 32 * control index */
	int64_t selection[KP_UI_SLOTS];  /* 0x6ab4c8: the selection's snapshot */
	int selection_count;             /* 0x6ab4c0 */
	int64_t status_unit;             /* 0x6ab4c4: the status panel's leader */
	int rebuild;                     /* 0x6ab4fc: rebuild the snapshot next frame */
	int live;                        /* the console and the game's input procedures stand (ui->game alone is also a ready room's) */
	int status_refresh, portrait_refresh, card_refresh; /* 0x6aab30, 0x6ab3a0, 0x6aaafc */
	int64_t selection_serial, refresh_serial; /* the game's counters as last seen (kp_ui_hud_frame) */
	uint32_t create_tick[KP_UI_HUD_DIALOGS]; /* the tick each console dialog is created at (0: ui->now), for the oracle */
	int32_t leaderboard;             /* 0x6ab270: the leaderboard dialog (statlb.bin) */
	int32_t textbox;                 /* 0x6be65c: the text box (<race>textbox.bin) */
	uint8_t textbox_mode;            /* 0x6be658: 0 closed, 1 a single player's message line; a network game's 2 to
	                                  * everyone, 3 to the allies, 4 to the message dialog's choice */
	uint8_t chat_target;             /* 0x529040: a network game's chat choice, a slot (a team game's force),
	                                  * KP_UI_CHAT_EVERYONE, KP_UI_CHAT_ALLIES (InitLocalPlayerAndChatTargets 0x443be0) */
	uint16_t chat_recipients;        /* 0x5264ba: the Storm IDs the message dialog's choice reaches */
	uint8_t message_choice, message_index; /* 0x6662ac, 0x6662ad: msgfltr.bin's choice and its list's row */
	char whisper[50];                /* 0x6be660: the whisper label (FormatWhisperLabel 0x4b3eb0) */
	uint8_t lb_state, lb_expanded;   /* 0x6ab274 (0 hidden, 1 values, 2 greed), 0x6ab278 */
	char lb_values[8][16];           /* 0x6ab280: a row's value (greed: its minerals) */
	char lb_gas[8][16];              /* 0x6ab300: a greed row's gas */
	int64_t replay_viewer;           /* 0x50d7d8: the player a replay's resource panel last showed (-1 none) */
} KpUiHud;

/* A movie as SVid plays it (storm.dll SVidPlayBegin 454, SVidPlayContinueSingle 457, SVidPlayEnd 458 over Smackw32):
 * decoded into the caller's bitmap, its frames timed by SmackWait (10 microsecond units of timeGetTime). */
typedef struct {
	int open;
	KpSmk smk;
	uint32_t next, period;           /* the Smack record's +0x420 (0xffffffff before the first wait), +0x424 */
	int ready;                       /* +0x41c: the frame is due */
	int loop;                        /* SVidPlayBegin's flag 0x40000: the last frame starts the movie again */
	uint8_t *zoom;                   /* flag 0x200 without full lines (bit 1): the caller's bitmap of twice the movie's
	                                  * size, each frame's rows doubled across into its even rows (scanline mode) */
	uint8_t *frame;                  /* the movie's own frame when zoomed */
	const char *path;                /* the HD interface (kp_ui_video_image): the movie's file and the frame shown
	                                  * last (-1 none), kept after its end (a still portrait) */
	size_t path_len;
	int32_t shown;
} KpUiVideo;

/* The console's portrait (statport.cpp; atlas P36 0x4a65d0..0x4a7420). */
typedef struct {
	int32_t dialog, control;         /* 0x6ab398, 0x6ab39c */
	KpUiVideo video;                 /* 0x6ab390 */
	int first;                       /* 0x6ab394 */
	uint8_t fade;                    /* 0x6ab3a1 */
	int fresh, talking, trigger;     /* 0x6ab38c, 0x6ab3cc, 0x6ab3d0 */
	uint8_t previous_talking;        /* 0x6ab3ec */
	uint32_t talk_sound;             /* 0x6ab3e8 */
	int release;                     /* a trigger portrait's time is over: the local player's trigger wait ends
	                                  * (0x4a7300 -> 0x4be3a0), which the caller does (kp_ui_take_release) */
	uint32_t static_draws;           /* the fade-in static's draws so far (for the oracle's diagnostics) */
	uint32_t mode;                   /* 0x50d7c8: 0 none, 1 still, 2 animated */
	KpRngPortrait rng;               /* 0x50d7cc */
	KpUiSurface bitmap, overlay;     /* 0x6ab3a4 (the movie's), 0x6ab3ac (game\<race>conover.pcx) */
	const uint8_t *hotkeys;          /* 0x6ab3e4 */
	int64_t camera_x, camera_y;      /* 0x527014, 0x527018: the last transmission's screen for the original's view (a
	                                  * talk with a ping), the hotkey's (kp_ui_view_target) */
} KpUiPortrait;

/* The console's minimap (minimap.cpp; atlas P24). */
#define KP_UI_PINGS 16
typedef struct {
	int active;                      /* the 16-byte records 0x671e98: +0 active, +4 x, +8 y, +0xc frame, +0xe colour */
	int32_t x, y;
	uint16_t frame;
	uint8_t colour;
	int32_t map_x, map_y;            /* the event's point on the map (ours: phase 10's tap on a ping) */
} KpUiPing;

typedef struct {
	int32_t dialog, control;         /* 0x671a8c, 0x671f98 (the image) */
	int32_t w, h;                    /* 0x671fb8, 0x671fbc */
	uint32_t divisor, shift;         /* 0x671fa8, 0x671fb0 */
	uint8_t *terrain, *image;        /* 0x671fcc, 0x671fd4 */
	uint8_t palette_map[256];        /* 0x672078 */
	int terrain_hidden;              /* 0x671a89 */
	int preview;                     /* the chat room's preview world is the image's (kp_ui_minimap_preview_world) */
	int colour_mode;                 /* 0x671a88 */
	int32_t hovered;                 /* 0x671f9c: the dialog's control under the cursor (-1 none) */
	int rebuild;                     /* 0x671fa2 */
	int64_t terrain_serial;          /* the game's minimap_terrain as last seen */
	int blink_phase, blinked;        /* 0x671a8a, 0x671a8b */
	uint16_t view_x, view_y;         /* 0x671fa0, 0x671fa4: the screen's tile last drawn */
	int16_t clip[4];                 /* 0x508bb0 */
	KpUiPing pings[KP_UI_PINGS];
	const uint8_t *mmni, *dark;      /* the tileset's minimap colours (KpTileset mmni); its dark.pcx (32 x 256) */
	size_t mmni_size;
	uint8_t player_colours[16];      /* 0x5290b6: game\tminimap.pcx after the map's colour slots */
	uint8_t colour_table[12];        /* 0x536722: the colour slot a moved row took (SetScoreColorIndex 0x461b70) */
	uint8_t colour_rows[12];         /* the loaded row each player row of 0x529056 and 0x5290b6 is (kp_ui_colour_rows) */
	uint8_t blink_rows[19 * 8];      /* 0x671fe0: game\tblink.pcx */
} KpUiMinimap;

/* The on-screen text lines (atlas P23 0x46a760..0x46b070): the 11-line message ring (0..10), line 11 (420, 24) and
 * the error line (12), drawn on the game screen's layer, not in a dialog. */
#define KP_UI_LINES 13
#define KP_UI_LINE_SIZE 436  /* twice the original's 218: UTF-8 (ADR 0016) */
typedef struct {
	uint8_t text[KP_UI_LINES][KP_UI_LINE_SIZE]; /* 0x66ff00 */
	uint32_t expiry[KP_UI_LINES];               /* 0x670a14 */
	uint8_t colour[KP_UI_LINES];                /* 0x670a48 */
	uint8_t flag[KP_UI_LINES];                  /* 0x670a58: 1 a trigger's text */
	uint8_t next;                               /* 0x670a12: the ring's next slot, its oldest line */
	uint16_t height, spacing;                   /* 0x670a6c, 0x670a68 */
	KpUiSurface layer;                          /* the lines over a transparent 640 x 480 (index 0) */
	int changed;                                /* the layer is out of date */
	int32_t columns;                            /* ours: the columns the ring is wrapped at (a narrow view's) */
} KpUiLines;

/* The sound effects (kp_ui_sound.c; snd.cpp, atlas P34, P35): the sound records 0x6a61d0, the DirectSound buffers (a
 * sound's cached one at its id, the temporary duplicates after them), the eight channels 0x6aa990, the calls the
 * oracle compares and the plays and stops for the caller's mixer. */
#define KP_UI_SFX 1144
#define KP_UI_BUFFERS (KP_UI_SFX + 32)
#define KP_UI_CHANNELS 8
#define KP_UI_PRELOAD 1024
#define KP_UI_SOUND_COMMANDS 64
#define KP_UI_SOUND_CALLS 64
#define KP_UI_PLAYED_EVENTS 8
#define KP_UI_EFFECTS_VOLUME 50       /* InitDefaultVolumes 0x49dfa0: the effects' and the music's percent */
#define KP_UI_MUSIC_VOLUME 25
#define KP_UI_VOLUME_MAX 100          /* the sound options' sliders, from 0 (InitSoundSlider 0x49f000) */
enum { KP_UI_SOUND_REJECTED, KP_UI_SOUND_QUEUED, KP_UI_SOUND_STARTED };   /* PlaySoundInternal's paths */
enum { KP_UI_SOUND_PLAY = 1, KP_UI_SOUND_STOP, KP_UI_SOUND_STREAM = 6, KP_UI_SOUND_STREAMS_STOP, KP_UI_SOUND_STREAM_SFX,
	KP_UI_SOUND_CLICK };
/* (KP_UI_SOUND_STREAM: a trigger's WAV, its map string id in sound, PlayStreamedSoundFile 0x49e810; the streams'
 * stop: StopAllStreamedSounds 0x49db50; KP_UI_SOUND_STREAM_SFX: an sfxdata file streamed, its id in sound,
 * PlayStreamedSfx 0x49e7c0; KP_UI_SOUND_CLICK: the UI click's own buffer, PlayUiClickSound 0x49e460) */
typedef struct {
	uint8_t used, playing;
	uint16_t sound;
	uint32_t size, start;            /* the data's bytes; the play's start (ms) */
	int32_t volume, pan;             /* SetVolume (hundredths of a decibel), SetPan */
} KpUiBuffer;
typedef struct {
	int16_t buffer;                  /* +0 (-1 none) */
	uint16_t unit_type;              /* +4 (0xffff none) */
	uint8_t flags, priority, release; /* +6, +7, +8 */
	uint32_t id;                     /* +0xc */
	int32_t volume, pan;             /* +0x10 (the attenuation), +0x14 */
} KpUiChannel;
typedef struct {
	uint32_t id;
	int32_t attenuation, pan, unit_type; /* unit type -1: no unit */
	int8_t path, result;
} KpUiSoundCall;
typedef struct {
	uint8_t type;                    /* KP_UI_SOUND_PLAY, KP_UI_SOUND_STOP */
	int8_t channel;
	uint16_t sound;
	int32_t volume, pan;
} KpUiSoundCommand;
typedef struct {
	uint8_t device;                  /* 0x6aa954: a DirectSound device */
	uint32_t effects, music;         /* 0x6d3140, 0x6d313c (percent) */
	uint32_t effects_saved, music_saved; /* 0x6aaa50, 0x6aa98c: the volumes the toggles (40039, 40038) turned off */
	int32_t master;                  /* 0x6aa96c: subtracted from every buffer's volume */
	uint8_t flags[KP_UI_SFX];        /* 0x51d8c8: sfxdata's flags and the runtime bits 0x04, 0x08 */
	uint32_t size[KP_UI_SFX], last_start[KP_UI_SFX], duration[KP_UI_SFX]; /* records +0, +4 (as -now), +8 */
	int16_t buffer[KP_UI_SFX];       /* +0xc: the cached buffer, -1 none */
	KpUiBuffer buffers[KP_UI_BUFFERS];
	KpUiChannel channels[KP_UI_CHANNELS];
	uint32_t cache_total, cache_limit; /* 0x6aa95c, 0x5093c4 */
	uint16_t evict_cursor;           /* 0x6aaa58 */
	uint16_t preload[KP_UI_PRELOAD]; /* 0x6aaa60 */
	int preload_count;
	KpUiSoundCall calls[KP_UI_SOUND_CALLS];
	int call_count;
	KpUiSoundCommand commands[KP_UI_SOUND_COMMANDS];
	int command_count;
	/* gamemap.cpp's answers (kp_ui_voice.c) */
	uint32_t previous;               /* 0x66697c: the last random answer */
	int64_t select_unit;             /* 0x66726c */
	uint32_t annoyed;                /* 0x667270 */
	uint32_t cooldown[3];            /* 0x667274 (the selection's), 0x667278, 0x66727c (under attack) */
	uint32_t tick_counter;           /* 0x667284 */
	uint8_t quiet;                   /* 0x667280 (EnterQuietMode 0x446930) */
	uint8_t voices;                  /* the interface plays the game's and its own sounds (an older oracle log
	                                  * without sound records gives them, their CRT draws and talks itself) */
	struct { int64_t unit; uint32_t duration, sound; uint8_t ping, colour; } talks[KP_UI_SOUND_CALLS];
	int talk_count;                  /* the talking requests (RequestUnitTalking 0x4a7200) since the last take */
	int32_t call_type;               /* the unit's type at the game's call while its event plays (-1: the unit's own) */
	struct { int64_t kind, a, b, c; } played[KP_UI_PLAYED_EVENTS];
	int played_count;                /* the game's sound events the interface played inside its own call to the game,
	                                  * skipped when the host passes them on */
} KpUiSound;

/* The music (kp_ui_music.c; modeless.cpp, atlas P24): the track table 0x508c58 and the stream's state. */
#define KP_UI_MUSIC_TRACKS 32
enum { KP_UI_SOUND_MUSIC = 3, KP_UI_SOUND_MUSIC_VOLUME, KP_UI_SOUND_MUSIC_STOP }; /* sound commands of channel -1 */
typedef struct {
	uint8_t kind[KP_UI_MUSIC_TRACKS], fade[KP_UI_MUSIC_TRACKS], next[KP_UI_MUSIC_TRACKS];
	uint32_t length_ms[KP_UI_MUSIC_TRACKS];
	int track_count;
	uint16_t track;                  /* 0x672580 */
	uint8_t open, playing, quiet;    /* 0x67257c (a stream), 0x67258c, 0x67258d */
	uint8_t resumed;                 /* 0x6aaa5c: the volume code's music is on (ApplyVolumeOptions 0x49ea60) */
	uint8_t absent;                  /* not the original's: the track asked for has no file yet (kp_ui_music_again) */
	int32_t volume, fading;          /* 0x672584 (the target), 0x672588 (the fade's) */
	uint8_t fade_active;             /* Win32 timer 3 */
	uint32_t fade_due, poll_due, start;
} KpUiMusic;

/* The tooltip box (kp_ui_tooltip.c; ctxthelp.cpp, atlas P06): its bitmap 0x5c9994 and screen layer 1. */
#define KP_UI_TOOLTIP_W 160
#define KP_UI_TOOLTIP_H 92
typedef struct {
	KpUiSurface bitmap;              /* 0x5c9994 */
	uint8_t pixels[KP_UI_TOOLTIP_W * KP_UI_TOOLTIP_H];
	uint8_t enabled, visible;        /* layer 1's enabled byte 0x6d0ba4; 0x5c999c */
	uint8_t changed;                 /* drawn or hidden since the caller last looked */
	int16_t x, y, w, h;              /* layer 1: 0x6d0ba6.. (640, 400 while hidden) */
	int16_t previous[4];             /* 0x6cf788: the rectangle PresentFrame invalidated last */
} KpUiTooltip;

/* The game options word 0x6d3148: the trigger texts shown without their "always" flag (subtitles; off in a fresh
 * profile, as the emulator's run has it). */
#define KP_UI_OPTION_SPEECH 0x001u      /* the sound options' check boxes: unit speech (the advisor's), acknowledgements, */
#define KP_UI_OPTION_ANSWERS 0x002u     /* building sounds */
#define KP_UI_OPTION_BUILDINGS 0x004u
#define KP_UI_OPTION_TIPS 0x100u        /* Show Tips at Startup */
#define KP_UI_OPTION_SUBTITLES 0x400u
#define KP_UI_OPTION_CHAT_COLOURS 0x1000u /* usechatcolors: a chat line in its sender's colour (0x46a860) */
#define KP_UI_OPTION_EXPANSION_INTRO 0x800u /* the first start plays the logo and the Brood War intro (RunMainLoop
                                             * 0x4679b0 clears it; set in a new profile) */
#define KP_UI_OPTIONS_KEPT (KP_UI_OPTION_SPEECH | KP_UI_OPTION_ANSWERS | KP_UI_OPTION_BUILDINGS | KP_UI_OPTION_TIPS \
	| KP_UI_OPTION_SUBTITLES) /* the dialogs' check boxes, kept between runs (the original's registry options 0x4ce530,
	                           * 0x4ce5a0; the remake's profile OPTS); the subtitles also the cinematics' */
#define KP_UI_OPTIONS_DEFAULT 7u        /* 0x4ce5a0's caller: 0x6d3148 |= 7, the three sound options on */
#define KP_UI_VIEW_W 640                /* the game view 0x666430 = {0, 0, 639, 399} */
#define KP_UI_VIEW_H 400
#define KP_UI_GAMMA_DEFAULT 100         /* LoadVideoSettings 0x4be790: "Gamma", "UnitPortraits" 2 */
#define KP_UI_GAMMA_MIN 60              /* GammaSliderProc 0x4be8d0 */
#define KP_UI_GAMMA_MAX 140
enum { KP_UI_PORTRAITS_NONE, KP_UI_PORTRAITS_STILL, KP_UI_PORTRAITS_ANIMATED }; /* 0x50d7c8 (the default animated) */
/* The video options' choices (our own dialog koprulu\video.bin, in place of the original's rez\video.bin; the colour
 * cycling it offered stays on): per radio group KP_VIDEO_AUTO (the art's or the scale's choice) or a value below. The
 * dialog changes them in ui->video_options, the host applies them (the world's art, the fog, the water, the text, the
 * lighting; the renderer at the dialog's OK). */
#define KP_VIDEO_AUTO (-1)
enum { KP_GRAPHICS_ORIGINAL, KP_GRAPHICS_HD2, KP_GRAPHICS_HD }; /* the original's indexed art, Remastered's x2, x4 */
enum { KP_FOG_ORIGINAL, KP_FOG_SMOOTH };                        /* the fog's style */
enum { KP_WATER_STILL, KP_WATER_ANIMATED };                     /* the water masks' animation */
enum { KP_VTEXT_ORIGINAL, KP_VTEXT_VECTOR };                    /* the FNT fonts' bitmaps, or vector glyphs */
enum { KP_LIGHTING_OFF, KP_LIGHTING_ON };                       /* the HD sprites' lighting layers */
enum { KP_RENDERER_GL, KP_RENDERER_GPU };                       /* the drawing's API: GL, or SDL_GPU (ADR 0028) */
/* video_options.available: the choices the host can honour, the others disabled (an imported HD variant, which the
 * animated water needs too for its water masks; the vector text's TrueType fonts; the HD art's lighting layers, which
 * need the context to take its BC blocks; SDL_GPU, built for the desktops alone, ADR 0028; the window's full screen,
 * the desktops' too: a phone's window and a page's are the screen, their check box hidden) */
#define KP_VIDEO_HAS_HD2 0x1u
#define KP_VIDEO_HAS_HD 0x2u
#define KP_VIDEO_HAS_VECTOR 0x4u
#define KP_VIDEO_HAS_LIGHTING 0x8u
#define KP_VIDEO_HAS_GPU 0x10u
#define KP_VIDEO_HAS_FULLSCREEN 0x20u
/* koprulu\video.bin's IDs (defs/ui/koprulu-dialogs.json): the gamma slider, then a radio group per choice whose first
 * button is Auto and each next one the group's next value (KP_VIDEO_CHOICE_ID); the portraits' group the modes from
 * none (KP_VIDEO_ID_PORTRAITS + KP_UI_PORTRAITS_*). A gap between the groups' IDs parts them (SelectOptionInGroup). */
#define KP_VIDEO_ID_GAMMA 1
#define KP_VIDEO_ID_GRAPHICS 10
#define KP_VIDEO_ID_FOG 20
#define KP_VIDEO_ID_WATER 30
#define KP_VIDEO_ID_FONT 40
#define KP_VIDEO_ID_PORTRAITS 50
#define KP_VIDEO_ID_LIGHTING 60
#define KP_VIDEO_ID_RENDERER 70 /* Auto, OpenGL, then SDL_GPU's (its text the host's API: gpu_name) */
#define KP_VIDEO_ID_LAST KP_VIDEO_ID_RENDERER
#define KP_VIDEO_GROUP_IDS 10 /* the IDs a group spans */
/* The dialog's hidden note why the HD art, the animated water and the lighting are disabled: shown when the data has no
 * HD variant (KP_VIDEO_HAS_HD2 and KP_VIDEO_HAS_HD both clear). Beyond the groups' IDs, so no option button's. */
#define KP_VIDEO_ID_NOTE 80
/* The dialog's hidden check box Full screen, shown where the window has the choice (KP_VIDEO_HAS_FULLSCREEN). */
#define KP_VIDEO_ID_FULLSCREEN 90
#define KP_VIDEO_CHOICE_ID(group, value) ((int16_t)((group) + 1 + (value)))
typedef struct {
	int8_t graphics, fog, water, font, lighting, renderer; /* KP_VIDEO_AUTO or the group's value */
	uint8_t fullscreen;                /* the window full screen (0 or 1): the open dialog's choice, taken at its OK;
	                                    * else the window's state (kp_ui_video_fullscreen) */
	uint8_t available;                 /* KP_VIDEO_HAS_* */
	const char *gpu_name;              /* SDL_GPU's button's text, the API the host would draw with ("Metal", "Vulkan");
	                                    * NULL keeps the dialog's */
	uint32_t serial;                   /* bumped at each change the dialog makes (a preview, a revert) */
} KpUiVideoOptions;
/* What the options dialogs change, put back unless their OK keeps it: the options block 0x6d3130's fields
 * (SnapshotOptions 0x47bd80: the game speed, the scroll speeds, the music and effects volumes, the tip index, the
 * option bits), 0x6aaa68's throttle, 0x6ca798's gamma, 0x6ca79c's portraits and our video choices. */
struct KpUiOptionsBlock {
	int32_t speed;
	uint32_t mouse_scroll, key_scroll, multi_mouse_scroll, multi_key_scroll, music, effects, tip, bits;
	uint32_t gamma, portrait;
	uint8_t cpu_throttle;
	KpUiVideoOptions video;
};
/* The dialogs whose OK the host has still to keep (ui->options_committed). */
#define KP_UI_SECTION_SPEED 0x1u
#define KP_UI_SECTION_SOUND 0x2u
#define KP_UI_SECTION_VIDEO 0x4u
#define KP_UI_SECTION_TIPS 0x8u
#define KP_UI_SECTION_KEYS 0x10u

/* The string tables of strings.kpd (GetTblString 0x4c13b0). */
enum { KP_UI_STAT_TXT, KP_UI_NETWORK, KP_UI_GLUALL, KP_UI_GLUHIST, KP_UI_TIPS, KP_UI_HELP, KP_UI_TBLS };
/* gluAll's refusals of a saved game (ValidateSaveFile 0x499750's statuses 1 and 2): check_save's answers */
#define KP_UI_GLUALL_SAVE_DAMAGED 66 /* "This saved game is unreadable because it is invalid or corrupted." */
#define KP_UI_GLUALL_SAVE_VERSION 67 /* "This saved game is unreadable because of a version mismatch." */

/* The 20-byte event record: user code, parameter, key, modifiers, type, cursor. */
typedef struct {
	uint32_t code, param;
	uint16_t key, mods, type;
	int16_t x, y;
} KpUiEvent;


typedef struct KpUi KpUi;

/* The accelerator tables (kp_ui_keys.c; LoadAccelerators 0x43f210): the game's (0x665e40: Local.dll 101 and the
 * executable's 113), the text entry's (0x665e44: 102) and the default (0x665e48: 103); ACCEL fVirt, key, cmd. */
#define KP_UI_ACCELS 256
enum { KP_UI_ACCEL_GAME, KP_UI_ACCEL_TEXT, KP_UI_ACCEL_DEFAULT, KP_UI_ACCEL_TABLES };
typedef struct {
	uint16_t fvirt[KP_UI_ACCELS], key[KP_UI_ACCELS], cmd[KP_UI_ACCELS];
	int count;
} KpUiAccelTable;
enum { KP_UI_HANDLER_GAME, KP_UI_HANDLER_DEFAULT }; /* the WM_COMMAND handlers 0x4487a0, 0x448f20 (0x665e30) */
#define KP_UI_VK_NO_LETTER 0xff      /* typed_vk: a key in no letter's place that has no virtual key here (Windows has none) */
typedef struct {
	KpUiAccelTable tables[KP_UI_ACCEL_TABLES];
	int active;                       /* 0x665de8 */
	int handler;                      /* 0x665e30 */
	int saved_active, saved_handler;  /* 0x665e4c, 0x665e50 (SaveAccelerators 0x43f180) */
	uint16_t typed_vk;                /* ours: the key of the character under way, by its US position (0: not known, no
	                                   * key brought it; KP_UI_VK_NO_LETTER: a sign's place); the layouts that go by
	                                   * the place take it (kp_ui_layout_letter) */
} KpUiKeys;
/* The command card's keys (kp_ui_hotkeys.c; not the original's, ADR 0032). A command is its button's string in
 * stat_txt.tbl, whose first byte is its key: the same in every set of buttons that has it. */
enum {
	KP_UI_LAYOUT_STANDARD,            /* the strings' keys: the original's */
	KP_UI_LAYOUT_GRID,                /* a letter for each place on the card: QWE, ASD, ZXC */
	KP_UI_LAYOUT_WASD,                /* the same with RTY, FGH, VBN; W, A, S and D scroll the map */
	KP_UI_LAYOUT_CUSTOM,              /* the strings' keys, but those the player gave */
	KP_UI_LAYOUTS
};
#define KP_UI_LAYOUT_COMMANDS 2048   /* the strings a layout knows (1.17 has 1547) */
#define KP_UI_KEY_NONE 1             /* own: the command's key went to another command. The dialog's OK takes no custom
                                      * layout with one; under another layout it waits there (and in the profile) */
#define KP_UI_KEY_ESCAPE 0x1b        /* a cancel's key, the same in every layout */
typedef struct {
	uint8_t layout;                   /* KP_UI_LAYOUT_* */
	uint8_t own[KP_UI_LAYOUT_COMMANDS]; /* the custom layout's letters 'a'..'z' by the command, 0: the string's */
} KpUiKeyLayout;
/* The hotkeys dialog (kp_ui_hotkey_dialog.c). */
#define KP_UI_CARD_CELLS 9
#define KP_UI_HOTKEY_PAGES 8
typedef struct {
	KpUiKeyLayout draft;              /* what its OK applies */
	uint8_t race;                     /* 0 Zerg, 1 Terran, 2 Protoss */
	uint8_t waiting;                  /* the next letter is the selected command's */
	uint8_t held;                     /* the letter given is still down: its repeats press nothing */
	uint8_t note;                     /* the message's text, KP_HOTKEY_TEXT_* */
	uint16_t unit;                    /* the unit type whose buttons it shows */
	uint16_t command;                 /* the selected command, 0 none */
	uint16_t lost;                    /* the command without a key that the message names, 0 none */
	uint8_t page, pages;              /* the card shown of the unit's */
	struct { uint16_t set; uint8_t lifted, nth; } page_of[KP_UI_HOTKEY_PAGES]; /* the nth of each cell's buttons */
	const uint8_t *cells[KP_UI_CARD_CELLS]; /* the card's button records, NULL none */
	char labels[KP_UI_CARD_CELLS][8], name[256], message[384];
} KpUiHotkeyDialog;

/* The in-game input (kp_ui_input.c; atlas P13, P16, P25, P41): the input procedures, the drag box, the key bytes
 * and the mouse and the commands the interface queues for the game (the network selection's mirror is the game's,
 * KpGame.net_mirror). */
#define KP_UI_COMMAND_BYTES 4096
#define KP_UI_COMMANDS 128
typedef void (*KpUiProc)(KpUi *ui, KpUiEvent *e);
/* The map's scrolling (kp_ui_scroll.c; scroll.cpp, atlas P34): the keys' and the edge's acceleration, the Center View
 * trigger's camera pan and the saved screen positions. */
#define KP_UI_SCROLL_SPEED 3          /* the options' default scroll speeds */
#define KP_UI_SPEED_MAX 6             /* the speed options' sliders, from 0 (InitSpeedSlider 0x49f240) */
typedef struct {
	uint32_t step;                    /* 0x6a5eec: the acceleration, 0..6 */
	int32_t dx, dy;                   /* 0x6a5ee4, 0x6a5ee8: the last direction */
	uint32_t suppressed;              /* 0x6a5ecc: the keys scrolled; the edge waits for the cursor to move */
	int32_t cursor_x, cursor_y;       /* 0x503220, 0x503224: the cursor's position GetEdgeScrollCursorId last saw */
	uint8_t pan;                      /* 0x6a5ed4: the camera pan's lock */
	uint8_t pan_release;              /* 0x6a5ed8 = 0x4be3a0: the pan's arrival ends the trigger wait */
	uint8_t release;                  /* it arrived (or a new pan replaced it): kp_ui_take_release's */
	uint8_t warp_cursor;              /* EndCameraPan 0x49be50 moved the cursor to the view's centre (320, 200): the
	                                   * caller's (the system cursor) */
	int32_t pan_x, pan_y;             /* 0x6a5edc, 0x6a5ee0: for the layout's view (pan_target) */
	int32_t target_x, target_y;       /* the trigger's target for the original's 640 x 400 view */
	int16_t saved[3][2];              /* 0x526550: the screen positions of F2..F4 */
	int32_t middle_x, middle_y;       /* 0x667294, 0x667298: the middle button's drag anchor */
} KpUiScroll;
typedef struct {
	KpUiProc proc[KP_UI_EVENT_TYPES]; /* 0x665df0 */
	KpUiProc left, right;             /* 0x66728c, 0x667290: the cursor mode's click handlers */
	void (*reset)(KpUi *ui);          /* 0x665dec */
	int box;                          /* 0x6ca720: the drag box is active */
	int16_t anchor_x, anchor_y;       /* the drag's anchor (screen) */
	int16_t box_left, box_top, box_right, box_bottom;
	uint8_t double_click;             /* 0x6ca730 */
	uint8_t keys[3];                  /* 0x665e68: Shift, Ctrl, Alt held */
	uint8_t vk[256];                  /* 0x665e58: the key-down bytes of the keys the events name (the scroll keys).
	                                   * A key pressed while a mouse button is held reaches the bytes but no event
	                                   * (0x43f600: kp_ui_window_key does it); the oracle's log has no record of it and
	                                   * no run of it presses one */
	uint16_t mouse_state;             /* 0x6d315c: KP_UI_MOUSE_BUTTONS held, bit 0 moved */
	int32_t screen_x, screen_y;       /* 0x543218, 0x54321c: the game view's top-left in map pixels */
	KpUiScroll scroll;
	uint8_t targeting;                /* 0x6be650 */
	uint8_t target_orders[3];         /* 0x6be651..: on a unit, on the ground, on a fogged unit */
	uint16_t minimap_cursor;          /* 0x667288 */
	uint16_t placement_parent;        /* add-on mode (0x6751f8): the parent's type (0x6751f0[0]), else 0 */
	uint8_t double_group;             /* 0x67264c: the group of the last recall (0xff none), for the double tap */
	uint32_t double_tick;             /* 0x672650 */
	int8_t over_console;              /* -1: IsPointOverConsole 0x43e890 tests the original's console art (a point in
	                                   * the original's coordinates: on a panel); 0, 1: the layout's answer for a point
	                                   * on none of its panels (the console's dialogs see it outside them) */
	uint8_t layout;                   /* a layout host answers over_console for its events: -1 is a panel's point */
	uint8_t camera_moved;             /* the interface moved the view (screen_x, screen_y; 0x40b450): the caller's */
	uint8_t reseed;                   /* a typed line reseeded the CRT generator with time(NULL) (0x40dee0): the
	                                   * caller's (kp_interface_crt_seed with its clock) */
	uint8_t commands[KP_UI_COMMAND_BYTES]; /* the queued commands (QueueGameCommand 0x485bd0), back to back */
	uint16_t command_size[KP_UI_COMMANDS];
	int command_count, command_first;
	size_t command_used;
} KpUiInput;
/* The building placement's preview (kp_ui_placebox.c; placebox.cpp, atlas P27): the bitmaps of the placed type (k 1)
 * and of an add-on's parent (k 0) with their ghosts and stippled cells, and screen layers 3 + k that show them. */
typedef struct {
	KpUiSurface bitmap[2];            /* 0x675200 + 8k (owned) */
	uint16_t type[2];                 /* 0x6751f0 */
	uint8_t cells[2][48];             /* 0x675188 + 48k: the validator's codes of the footprint's cells, rows of six */
	uint8_t drawn[2][48];             /* 0x675210 + 48k: the codes the cells were stippled with (0x0c: none yet) */
	int32_t x[2], y[2];               /* layers 3 + k: the bitmaps' places on the game view */
	uint8_t shown[2];                 /* the layers enabled */
	int64_t tile_x, tile_y;           /* 0x6751ec, 0x6751ee: the tile under the cursor */
	int64_t error;                    /* 0x6751fc: CheckPlacementAt 0x47db80 there */
	uint8_t positioned;               /* the pointer has placed the layers once (a panel's touch then leaves them) */
	uint8_t anchored;                 /* an add-on's preview put beside its parent, for the host to take once (phase 10) */
	int32_t anchor_x, anchor_y;       /* the view point of that preview */
} KpUiPlacement;
typedef struct KpUiControl KpUiControl;
struct KpGame;

/* A timer's callback (SetUiTimer's procedure, ECX = the owner); kp_ui_callback numbers them for the timer nodes. */
typedef void (*KpUiCallback)(KpUi *ui, int32_t owner);
#define KP_UI_CALLBACKS 32

/* A status control's record (lUser): the 12-byte one of InitStatusSlotRecord 0x4a2570 (+0 the GRP, +4 the frame, +6
 * the kind, +8 the ID), a selection box's 8-byte one (+0 the unit, +4 its type), a cargo box's or the wireframe's
 * unit. Units are game unit indexes (0 none). */
typedef struct {
	const uint8_t *grp;
	size_t grp_size;
	uint16_t frame, kind, id;
	int64_t unit;
} KpUiSlot;

/* Interact procedure +0x2a (fastcall control, event): nonzero = handled. Draw procedure +0x2e (control, x offset,
 * y offset, clip in dialog-local coordinates). */
typedef int (*KpUiInteract)(KpUi *ui, KpUiControl *c, KpUiEvent *e);
typedef void (*KpUiDraw)(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4]);

/* A control or dialog, the fields of its 86-byte BIN record as the original keeps them in place (atlas P19, P42).
 * Links are pool indexes (-1 none). A dialog's rectangle is on the screen; its children's are inside the dialog. */
struct KpUiControl {
	int32_t next;                 /* +0x00: the next sibling; for an open dialog the next one in the open list */
	int16_t left, top, right, bottom; /* +0x04 */
	uint16_t image_w, image_h;    /* +0x0c */
	uint8_t *image;               /* +0x10: the control's (or dialog's) image, e.g. the console art under it */
	const uint8_t *text;          /* +0x14 (NUL-terminated) */
	uint32_t flags;               /* +0x18 */
	uint16_t word1c, delay;       /* +0x1c, +0x1e */
	int16_t id;                   /* +0x20 */
	uint16_t type, wuser;         /* +0x22, +0x24 */
	uint32_t user;                /* +0x26 */
	KpUiInteract interact;        /* +0x2a */
	KpUiDraw draw;                /* +0x2e */
	int32_t parent;               /* +0x32 */
	uint16_t words36[4];          /* +0x36: a dialog's bitmap size; an option button's or check box's checked byte */
	int32_t active;               /* +0x3e: a dialog's focused control */
	int32_t child;                /* +0x42: a dialog's first child */
	int32_t hover;                /* +0x46 */
	uint16_t extra[4];            /* +0x46.. of a flic button */
	KpUiSurface bitmap;           /* a dialog's off-screen bitmap (+0x36), allocated by InitDialog */
	KpUiSlot slot;                /* a status control's record (lUser) */
	int owns_image;
	uint8_t console_capture;          /* its image a capture of the console art (kp_ui_capture_console) */
	/* identity for the oracle and the layout: the BIN's index in ui.kpd, the record index, the load number */
	int32_t bin, record, load;
	int used;
	int32_t clips;                /* a flic button's overlays (+0x42): the first of ui->flc, -1 none */
	int16_t glow, pan;            /* a flic button's +0x3e (0..100) and +0x40 */
	uint8_t text_format;          /* +0x4e */
	struct KpUiList *list;        /* a list box's items (type 12) */
	struct KpUiScrollBar *bar;    /* a scroll bar's or slider's state (types 6, 7) */
};

/* A dialog BIN of ui.kpd: its widget records and their count. */
typedef struct {
	const char *name;
	size_t name_len;
	const uint8_t *widgets, *smks;
	int widget_count, smk_count;
	int loads;
} KpUiBin;

typedef struct {
	const char *path;
	size_t path_len;
	const uint8_t *data;
	size_t size;
} KpUiFile;

/* A wireframe's parts as its GRP's indices (kp_ui_status.c's colour maps): four hit point parts, two shield parts and
 * the outline, whose colours the HD wireframe's layers take (StarCraft: Remastered's wirefram.dds.grp: a layer each,
 * the outline's the whole drawing); the outline's four shades follow (the HD outline takes the brightest). */
#define KP_UI_WIRE_PARTS 7
#define KP_UI_WIRE_HIT_POINTS 4 /* the hit point parts, first; the shield parts and the outline after them */
#define KP_UI_WIRE_OUTLINE 4
#define KP_UI_WIRE_COLOURS (KP_UI_WIRE_PARTS - 1 + KP_UI_WIRE_OUTLINE)
extern const uint8_t KP_UI_WIRE_INDEXES[KP_UI_WIRE_COLOURS];

/* The console's columns cut into three groups (kp_layout.c), as StarCraft: Remastered cuts its HD console: the
 * minimap, the status panel, the portrait with the menu button and the command card. */
#define KP_UI_CONSOLE_CUT_1 138
#define KP_UI_CONSOLE_CUT_2 408

/* The console's shape on a screen other than the original's (not the original's: ADR 0011, 2026-11-05; console.kpd, the
 * Python converter's emit/hd_ui.py): StarCraft: Remastered's pieces and the tiles of their wings at one cell per
 * logical pixel. A cell: 0 none, else 1 + its colour's place in the race's table, KP_UI_CONSOLE_FRINGE where the art
 * covers less than half the logical pixel (the HD art's edge: its silhouette, no SD pixel). x, y in the console PCX; a
 * tile repeats every period columns from x. */
#define KP_UI_CONSOLE_KIND "CONW"
#define KP_UI_CONSOLE_SCHEMA 1
#define KP_UI_CONSOLE_FRINGE 0x80
#define KP_UI_CONSOLE_COLOURS 127
enum { KP_UI_PIECE_LEFT, KP_UI_PIECE_CENTRE, KP_UI_PIECE_RIGHT, KP_UI_TILE_LEFT, KP_UI_TILE_RIGHT, KP_UI_PIECES };
typedef struct {
	int32_t x, y, w, h, period;
	const uint8_t *cells;
} KpUiConsolePiece;

#define KP_UI_TINTS 16 /* the indices a tinted image keeps (a colour map's slice: 16 entries) */
#define KP_UI_IMAGE_PIXEL 1      /* KpUiImage.mask: the image's pixel */
#define KP_UI_IMAGE_UNDER_TEXT 2 /* an image's pixel a glyph plotted over: the glyph's, unless the vector text put back
                                  * what lay under it */
#define KP_UI_BELOW_KNOWN 0x100  /* KpUiImage.below, KpUiCanvas.below: what lay under the pixel is known, the index in
                                  * the low byte */
#define KP_UI_BELOW_WRITTEN 0x200 /* KpUiImage.below: the image wrote the pixel (0: never) */
#define KP_UI_BELOW_UNDER 0x400  /* KpUiCanvas.below: the SD pixel is the item's under item's, which the item took lying
                                  * over it (kp_ui_image_owners), and what lay under is under that one's */
/* The HD interface's record of the images drawn on the interface's surfaces (not the original's: StarCraft:
 * Remastered's art, ADR 0013 R4d; kp_ui_images.c, kp_ui_set_hd): a frame of an SD interface file, its rectangle on the
 * surface and the pixels it wrote; a pixel is the image's while it holds what the image wrote. Blits carry them. */
typedef struct {
	const uint8_t *surface;       /* the surface's pixels (a key, never read) and size */
	int32_t surface_w, surface_h;
	const char *path;             /* the SD file (ui.kpd's path) and frame */
	size_t path_len;
	int32_t frame;
	int32_t x, y, w, h;           /* the frame's rectangle on the surface */
	int32_t item[4];              /* its item's rectangle on the surface (x, y, w, h): the frame's, or a picture's
	                               * whole (a console's part: the console's) */
	int32_t canvas[4];            /* a GRP frame's whole GRP rectangle on the surface (the frame's offset taken out) */
	uint8_t parts[KP_UI_WIRE_COLOURS]; /* a wireframe's parts' colours (the colour map's entries KP_UI_WIRE_INDEXES) */
	uint8_t *values;              /* w x h: what it wrote (written: mask) */
	uint8_t *mask;                /* w x h: KP_UI_IMAGE_PIXEL written, KP_UI_IMAGE_UNDER_TEXT written and a glyph of
	                               * the original font plotted over it since (kp_ui_image_text), 0 not its pixel */
	uint16_t *below;              /* w x h: what lay under each pixel it wrote (KP_UI_BELOW_WRITTEN, with
	                               * KP_UI_BELOW_KNOWN | the index where an image's pixel lay there; an earlier piece of
	                               * its own picture passes its own on), kept when a blit writes over the pixel, cleared
	                               * by a plain draw (kp_ui_image_erase) */
	int tinted;                   /* drawn through a colour map */
	int tiled;                    /* its frame drawn on every cell of a grid of the frame's size over its rectangle,
	                               * from item (a dialog's background, kp_ui_image_tiles) */
	uint8_t tint_index[KP_UI_TINTS]; /* its most written indices and their counts (the tint's colour) */
	uint32_t tint_count[KP_UI_TINTS];
	uint32_t serial;              /* the order of the draws */
	int written;
	int blitted;                  /* blits drew it (begun around them: a theme frame): the images under it lose the
	                               * pixels it wrote at its end, once it found what lay under them, but not what lay
	                               * under those pixels (kp_ui_image_blit's order) */
} KpUiImage;

/* A picture the interface decoded from a file (a PCX), recognised as the source of a blit (kp_ui_picture). */
#define KP_UI_PICTURES 64
typedef struct {
	const uint8_t *pixels;
	int32_t w, h;
	uint64_t sample;              /* a sparse hash of its pixels: a buffer reused at its address is not it */
	const KpUiFile *file;
} KpUiPicture;

#define KP_UI_IMAGES_MAX 4096 /* the images the log keeps: past it the oldest are dropped */
typedef struct {
	KpUiImage *images;
	int32_t count, capacity;
	uint32_t serial;
	KpUiPicture pictures[KP_UI_PICTURES];
	int32_t picture_count;
	KpUiImage *open;              /* the image being drawn (kp_ui_image_begin) */
	int forgotten;                /* images emptied while one was drawn (kp_ui_image_forget), to leave after it */
	uint16_t *owners;             /* a composed surface's owners (kp_ui_image_owners) */
	int32_t *writers;             /* and per pixel the image that wrote it (+1) */
	uint8_t *plain;               /* and with KpUiCanvas.hd_audit 1 where its owner took it from a plain draw */
	uint16_t *below;              /* and what lay under its owner's pixel (KpUiImage.below; 0 where its owner's value
	                               * is not there) */
	size_t owners_size;
	uint32_t repaint;             /* the serial kp_ui_present began at, 0 outside it: what it drew lies under what it
	                               * draws after, a popup composited over its screen too (find_below) */
	uint32_t dropped;             /* the images dropped for new ones with the log full (KP_UI_IMAGES_MAX) */
	uint8_t *found;               /* scratch, grown as needed: per pixel of an image whose below is found (find_below) */
	size_t found_size;
	int32_t *near;                /* and the images over an image's rectangle (find_below, kp_ui_image_text) */
	int32_t near_size;
} KpUiImageLog;

/* The command card (kp_ui_card.c; statcmd.cpp, atlas P35 0x4a0620..0x4a1950): its dialog, the button set it shows
 * (the current, the forced and the merged one), the order it highlights, its tooltip's costs and its art. */
#define KP_UI_BUTTON_SETS 250
#define KP_UI_SET_NONE 228
#define KP_UI_REWRITTEN 256
typedef struct {
	int32_t dialog;                  /* 0x6aaae8: rez\statbtn<race>.bin */
	uint16_t set, forced, merged;    /* 0x6aaaf0, 0x6aaaf8, 0x6aaaf4 (228 none) */
	uint8_t order, suborder;         /* 0x6aaaf2, 0x6aaaf3: the status unit's orders the highlight was made for */
	uint16_t highlight;              /* 0x6aab00: the highlighted icon */
	int32_t hovered;                 /* 0x6aaaec */
	uint16_t costs[8], level;        /* 0x6aab04.., the tooltip's cost line; its upgrade level */
	const KpUiFile *buttons, *icons; /* unit\cmdbtns\<race>cmdbtns.grp, cmdicons.grp */
	uint8_t slices[96];              /* 0x6aaa88: unit\cmdbtns\ticon.pcx, six remaps of 16 */
	/* A replay's panel (UpdateReplayInfoPanel 0x4a5640, UpdateReplayClock 0x480fb0): the speed the card was built
	 * for (SetReplaySpeed 0x481040 refreshes it), the shown seconds 0x508e38, the pause's blink 0x67cc80 and its
	 * last toggle 0x67cc8c, and the three texts 0x6ab138, 0x6ab1a0, 0x6ab208. */
	int64_t replay_speed, replay_multiplier, replay_paused, replay_seconds;
	int replay_blink;
	uint32_t replay_blink_at;
	uint8_t replay_text[3][100];
} KpUiCard;

/* A theme (CreateTheme 0x4c2ca0): the GRP and its metric words. */
typedef struct {
	const uint8_t *grp;
	size_t grp_size;
	uint16_t option_size, check_size, tile_piece, bar_piece; /* 0x6ce6ec, 0x6ce6f0, 0x6ce75c, 0x6ce760 */
	uint16_t up_w, up_h, track_h;    /* 0x6ce700, 0x6ce6f8: frame 16 (the up arrow); 0x6ce704: frame 29's height */
	uint16_t row_w, row_h, wide_row_w; /* 0x6ce714, 0x6ce718: frame 53 (a list's tall row); 0x6ce730: frame 77's width */
	uint16_t left_w, left_h, piece_w; /* 0x6ce6fc, 0x6ce6f4: frame 22 (the left arrow); 0x6ce708: frame 32's width */
	uint16_t thumb_w, thumb_h;       /* 0x6ce70c, 0x6ce710: frame 28 (a scroll bar's thumb) */
	uint16_t slider_piece;           /* 0x6ce74c: frame 92's width (a slider's track piece) */
	uint16_t slider_thumb_w, slider_thumb_h, tick_w; /* 0x6ce750, 0x6ce754: frame 99; 0x6ce758: frame 97's width */
	/* a combo box's (DrawComboBoxField 0x4c5b80, OpenComboBox 0x4c5f00): the tall rows' drop frame 35 (0x6ce71c,
	 * 0x6ce720), field frame 47's height (0x6ce72c) and arrow frame 50's width (0x6ce724); the other rows' drop frame 59
	 * (0x6ce738, 0x6ce73c), field frame 71's height (0x6ce748) and arrow frame 74's width (0x6ce740) */
	uint16_t combo_w, combo_h, field_h, arrow_w;
	uint16_t wide_combo_w, wide_combo_h, wide_field_h, wide_arrow_w;
} KpUiTheme;
/* A scroll bar's or slider's state (types 6, 7; scrlbar.cpp): the change callback +0x36 with lUser, the position and
 * range +0x3a.., the action's step +0x40 and flag +0x42, the page step +0x46, the repeat countdown +0x47, a slider's
 * thumb frame +0x48 and tick step +0x49, the dragged thumb's offset +0x4a. */
typedef void (*KpUiScrollChanged)(struct KpUi *ui, uint32_t user, int32_t value);
typedef struct KpUiScrollBar {
	KpUiScrollChanged changed;
	int16_t pos, min, max, step;
	uint32_t action;
	uint8_t page, countdown, thumb, tick;
	int16_t drag;
} KpUiScrollBar;
/* A list box's or combo box's items (lbox.cpp, atlas P43 0x4c5b80..0x4c7320): the three arrays of InitListBox 0x4c68c0
 * and the control's bytes +0x46.. (count, selection, row height, page, last top, the combo box's direction, top, hover,
 * the combo box's field). */
#define KP_UI_LIST_CAPACITY 254
#define KP_UI_LIST_NONE 0xff
typedef struct KpUiList {
	const uint8_t *text[KP_UI_LIST_CAPACITY];
	uint8_t *owned[KP_UI_LIST_CAPACITY]; /* a text duplicated by the flag KP_UI_LIST_OWNED */
	uint8_t flags[KP_UI_LIST_CAPACITY];
	uint32_t data[KP_UI_LIST_CAPACITY];
	uint8_t count, capacity, selected, page, last_top, top, hover; /* +0x46, +0x47, +0x48, +0x4a, +0x4b, +0x4d, +0x4e */
	int16_t row_h;                    /* +0x49 */
	uint8_t up;                       /* +0x4c: a combo box's list opens upward (bit 0) */
	int16_t field_top;                /* +0x50: a combo box's closed field's top */
	int32_t bar;                      /* +0x36: the vertical scroll bar (-1 none) */
	void (*draw_item)(KpUi *ui, KpUiControl *c, int index, const int16_t row[4], int32_t dx, int32_t dy); /* +0x52 */
} KpUiList;

/* The status panel (statdata.cpp, statwire.cpp; atlas P35..P37). */
typedef struct {
	int32_t panel;                   /* 0x6aab34: statdata.bin */
	uint8_t mode;                    /* 0x6aab31: the layout shown */
	int32_t hovered;                 /* 0x6aab38 */
	uint32_t hovered_user;           /* 0x6aab3c */
	int32_t wireframe;               /* 0x6ab528: the big wireframe control */
	int32_t hp[KP_UI_SLOTS];         /* 0x6aab68: the unit's HP ([0]), the multi-selection's; the cargo's from [1] */
	uint16_t energy;                 /* 0x6aab98: the energy's high byte */
	uint8_t progress;                /* 0x6aab9a: StatusNeedsProgressRefresh 0x4a5320 */
	uint16_t types[KP_UI_SLOTS];     /* 0x6aab9c: the multi-selection's types */
	int32_t shields;                 /* 0x6aabb4: shields >> 8 */
	uint16_t cargo[8];               /* 0x6aabb8: the cargo's unit references */
	uint32_t secondary;              /* 0x6aabc8: the hangar count, supply, resource amount or timer / 10 */
	uint16_t upgrades;               /* 0x6aabcc: the shown upgrade levels' sum */
	char slot_text[5][8];            /* 0x6aab40 (0x50d660) */
	char hp_text[32], energy_text[32]; /* 0x6ab0f4, 0x6ab114 */
	char lines[5][520];              /* 0x6aabd0, 0x6aacd8, 0x6aade0, 0x6aaee8, 0x6aaff0 */
	uint8_t ticon[96];               /* 0x6aaa88: unit\cmdbtns\ticon.pcx's first 96 pixels */
	uint8_t twire[24];               /* 0x6ab50c: game\twire.pcx's first 24 pixels */
	KpUiSurface bar_empty, bar_full; /* 0x6aab18, 0x6aab20: game\<race>pbrempt.pcx, pbrfull.pcx */
	const KpUiFile *cmdbtns, *cmdicons, *tranwire, *grpwire, *wirefram; /* 0x6aaa70, 0x6aaa74, 0x6aab28, 0x6aab2c,
	                                                                          0x6ab524 */
} KpUiStatus;

/* The blend tables of a palette (effects.cpp, kp_ui_effects.c): the glue's slots of weight 1, 2, 3, the game's slot 2
 * of weight 4 (StartDialogPaletteEffect 0x47bca0). */
#define KP_UI_EFFECT_SLOTS 3
#define KP_UI_EFFECT_ROW KP_UI_TEXT_ROWS /* DrawTextWithOpacity's row 0x6d06c8 */
enum { KP_UI_BLIT_COPY = 0, KP_UI_BLIT_KEYED = 1, KP_UI_BLIT_OPACITY = 3 };
typedef struct {
	uint8_t palette[1024];        /* 0x6cf7c0: the palette the tables were built for */
	uint8_t *tables[KP_UI_EFFECT_SLOTS];
	int built;                    /* a palette was given */
	uint8_t slot_built[KP_UI_EFFECT_SLOTS]; /* 0x6cfbc0 */
	int level[2];                 /* the single-colour sets A (0x6cfbc3) and B (0x6cfd24): their levels */
	uint8_t colour[2];            /* 0x50ef88, 0x50ef90: the colour each blends */
	uint8_t image_percent, combo_percent, dialog_percent; /* SetDialogEffectColors 0x4c4d50: 0x6ce77c, 0x6ce780 */
	uint8_t steady[256];          /* not the original's: each entry's nearest outside the game palette's cycles (itself
	                               * outside them; 0 none yet), the index of a translucent texel over the world */
} KpUiEffects;

#define KP_UI_RAND_LOG 4096
/* The score screen (gluscore.cpp, atlas P21 0x461940..0x463350): what it reads of the finished game (the roster
 * CaptureScoreRoster 0x461e00 keeps, the score arrays, the colour tables, the results and the elapsed seconds), its
 * rows and its tab. */
#define KP_UI_SCORE_SLOTS 8
#define KP_UI_NAME 97          /* a profile's name: 24 characters of UTF-8 (the original's 25 bytes) */
#define KP_UI_SAVE_NAME 109    /* a save's name: 27 characters of UTF-8 */
#define KP_UI_GLUE_TILE 1024   /* the save-replay dialog's frame GRP at most (dlgs\tile.grp's 470 bytes in 1.17) */
#define KP_UI_ROSTER_FORCE 117 /* a force's name on the score screen: 29 characters of UTF-8 (the original's 30 bytes) */
enum { KP_UI_SCORE_MINERALS, KP_UI_SCORE_GAS, KP_UI_SCORE_CUMULATIVE_GAS, KP_UI_SCORE_CUMULATIVE_MINERALS,
	KP_UI_SCORE_MEN_PRODUCED, KP_UI_SCORE_MEN_LOST, KP_UI_SCORE_MEN_KILLED, KP_UI_SCORE_UNIT_SCORE,
	KP_UI_SCORE_KILL_SCORE, KP_UI_SCORE_BUILDINGS_CONSTRUCTED, KP_UI_SCORE_BUILDINGS_LOST, KP_UI_SCORE_BUILDINGS_RAZED,
	KP_UI_SCORE_STRUCTURE_SCORE, KP_UI_SCORE_RAZING_SCORE, KP_UI_SCORE_ARRAYS };
typedef struct {
	char name[KP_UI_NAME], force[KP_UI_ROSTER_FORCE]; /* +0x00, +0x19 */
	uint32_t index, storm, type;     /* +0x38 the score index, +0x3c the Storm player, +0x40 the slot type (0 none) */
	uint8_t race;                    /* +0x44 */
} KpUiRosterEntry;
typedef struct {
	KpUiRosterEntry roster[KP_UI_SCORE_SLOTS]; /* 0x66c710, by slot */
	int count;                       /* 0x66ca6c: the listed entries */
	int32_t arrays[KP_UI_SCORE_ARRAYS][12];
	uint8_t colours[12], player_colours[8]; /* 0x536722, 0x5264fc */
	int result;                      /* ComputeGameResults 0x477270's local result: 1 victory, 2 defeat, 3 draw */
	int race;                        /* the local player's race (0 zerg, 1 terran, 2 protoss) */
	uint32_t local_storm, elapsed;   /* 0x508d58; GetElapsedSeconds 0x47a780 */
	int replay;                      /* 0x66b414 */
	int from_save;                   /* 0x66b410: the game was loaded from a save (the host's) */
	int network;                     /* a network game (0x672664): the Storm players' results below */
	uint8_t storm_results[8];        /* ComputeGameResults 0x477270 by Storm ID (0x66ca70): 1 win, 2 loss, 3 draw, 4 left */
	int64_t mission;                 /* 0x526524: the campaign mission, 0 a custom game */
} KpUiScoreData;
typedef struct {
	int valid, roster;               /* +0x14, +0x18 */
	int32_t value[4], counter[4], target[4], step[4]; /* the three columns, then the total */
	char text[4][16];
} KpUiScoreRow;
typedef struct {
	KpUiScoreData data;
	KpUiScoreRow rows[KP_UI_SCORE_SLOTS]; /* 0x66b430 */
	int32_t dialog, maxima[3];       /* 0x66b41c, 0x66b424 */
	int tab, index, theme;           /* 0x66b420; the score directory's index (race * 2 + victory) and its theme */
	const KpUiFile *icons;           /* 0x66c954: <dir>iScore.grp */
	uint8_t minimap[12];             /* 0x66ca5c: the first pixels of <dir>tminimap.pcx */
	KpUiSurface main, inset, box, untab; /* <dir>pMain.pcx, pInset.pcx, scorebox.pcx, untab.pcx */
	char elapsed_text[128];
	int answered;                    /* the dialog's result is in ui->result and result */
	int32_t result;                  /* its result: KP_UI_SCORE_OK, or -1 when the glue's exit closed it (GlueExitHook
	                                  * 0x458440) */
} KpUiScore;
#define KP_UI_SCORE_OK 7 /* the score screen's OK (RunScoreScreen 0x461940's result 7) */

/* The glue's loop and its menus (kp_ui_menus.c; glues.cpp 0x457510, glumain.cpp, glulogin.cpp, glupopup.cpp, the
 * campaign menus, the load screen; atlas P18..P21, P41): the screens' modal runs with their continuations, the
 * profiles and saved games the host lists, and the work a screen leaves the host (a mission, a cinematic, the exit). */
#define KP_UI_PROFILES 250
#define KP_UI_SAVES 254
#define KP_UI_MODALS 8
#define KP_UI_POPUP_TEXT 512 /* a popup's or a message box's text: the original's 256 bytes in UTF-8 */
/* RequestGameExit 0x444e00's codes (KpUi.game_exit): Exit Program, Quit Mission, Restart, the victory's, the defeat's */
#define KP_UI_EXIT_PROGRAM 2
#define KP_UI_EXIT_QUIT_MISSION 4
#define KP_UI_EXIT_RESTART 5
#define KP_UI_EXIT_VICTORY 6
#define KP_UI_EXIT_DEFEAT 7
#define KP_UI_ROOM_EXIT 100       /* a race ready room's result when the glue exits (PollBriefingReady 0x461120) */
#define KP_UI_ROOM_SKIP 19        /* a race ready room's Skip Tutorial (the button's ID): the campaign's next room */
typedef void (*KpUiModalDone)(KpUi *ui, int32_t result);
typedef struct {
	char name[KP_UI_NAME];
	uint32_t time;                   /* the record's +0x10: the list's order */
	uint32_t progress[6];            /* +0x28: the highest mission of original Zerg, Terran, Protoss, then expansion */
} KpUiProfile;
enum { KP_UI_MENU_NONE, KP_UI_MENU_STATE, KP_UI_MENU_EXIT, KP_UI_MENU_INTRO, KP_UI_MENU_CREDITS, KP_UI_MENU_MISSION,
	KP_UI_MENU_CINEMATIC, KP_UI_MENU_LOAD_SAVE, KP_UI_MENU_LANGUAGE, KP_UI_MENU_REPLAY, KP_UI_MENU_CUSTOM,
	KP_UI_MENU_NETWORK };
#define KP_UI_MAP_ENTRIES 254
#define KP_UI_MAP_FILE 128   /* an entry's file name, UTF-8 (the original's names below 32 bytes) */
#define KP_UI_MAP_NAME 132    /* a replay header's map name, a map's title: UTF-8 (32 bytes of the map's encoding) */
#define KP_UI_MAP_DIR 260    /* the listed folder under the screen's root, '/' between its names ("" the root) */
/* An entry's kind (entry +0x268: 0x80 a replay, 8 a folder, AddFolderEntry 0x45b080's ".." the folder above, 4 a
 * map: ScanMapDirectory 0x45c9a0's .scm, and .scx with Brood War; 1 a saved network game, listed in multiplayer) */
enum { KP_UI_ENTRY_REPLAY = 0, KP_UI_ENTRY_FOLDER, KP_UI_ENTRY_UP, KP_UI_ENTRY_MAP, KP_UI_ENTRY_SAVE };
/* Why a replay's playback is unverified (Koprulu's label in Load Replay's information fields, decision 4) */
enum {
	KP_UI_REPLAY_VERIFIED = 0,
	KP_UI_REPLAY_LOADS,     /* the game loaded saves */
	KP_UI_REPLAY_REVISION,  /* another simulation revision recorded it */
	KP_UI_REPLAY_DATA       /* other game data (the save identity's source hash) */
};
#define KP_UI_MAP_TITLE 125  /* Load Replay's information title: 31 characters of UTF-8 (the original's 32 bytes) */
#define KP_UI_MAP_DESCRIPTION 600 /* its description: the original's 300 bytes in UTF-8 */
#define KP_UI_MAP_TITLE_CHARS 31
/* An entry of the gluCustm screen's list (Load Replay's, Play Custom's; glumap.cpp's 0x544-byte entry): a replay as
 * LoadReplayEntryInfo 0x45d250 reads it (the host's list_entries), a map as LoadMapEntryInfo 0x45d870 and a saved game
 * as LoadSaveEntryInfo 0x45d5e0 read them (the host's load_entry, when the screen first shows its information or takes
 * it at Ok). */
#define KP_UI_SLOT_FLAGS 8
typedef struct {
	char file[KP_UI_MAP_FILE];    /* the name in the listed folder (a file's: the list's text; "" for the folder above) */
	uint8_t kind;                    /* KP_UI_ENTRY_*: a folder's other fields are 0 */
	uint8_t loaded;                  /* +0x258: the information read (a replay's by the list, a map's by load_entry) */
	char label[KP_UI_MAP_FILE + 2]; /* entry +0x08: the list's text (the file, "[folder]", "[Up One Level]"), set by
	                                    * the screen; the list keeps a pointer to it */
	uint8_t status;                  /* entry +0x25c: 0 read, 1 unreadable, 2 a Brood War replay without Brood War */
	uint16_t description;            /* an unreadable file's gluAll text (66 missing, 62 its name too long, 60, 63; a
	                                    * saved game's 66, 65, 67) */
	uint16_t save_title;             /* a saved game's gluAll title: 64 "Invalid Saved Game" until its file is found,
	                                    * then 47 "Saved Game" (also when it does not read) */
	char map[KP_UI_MAP_NAME];      /* a replay's or a saved game's game header +0x4d; a map's title +0x49 (its string,
	                                  * else the file) */
	char text[KP_UI_MAP_DESCRIPTION]; /* a map's description +0x69 (its string; "" none); a saved game's display name
	                                     * (its header +0x99) */
	uint16_t width, height, tileset; /* +0x472, +0x474, +0x476 */
	uint8_t players, computers, humans; /* +0x479 (a map's slots of owner types 3..7, a saved game's header +0x25),
	                                       * +0x47a, +0x47b */
	uint8_t game_players;            /* +0x478: a saved game's header +0x24, its players line */
	uint8_t slots;                   /* a replay's game header +0x25 (0x67ccd9 once its header is read: the slot count
	                                    * PublishMapInfo 0x45dfc0 gives the screen while a replay was read) */
	uint8_t user_select[KP_UI_SLOT_FLAGS]; /* +0x535: a map's slots whose race is User Select (0x673f08) */
	int8_t first_human;              /* a map's first slot of owner type 6 among 0..7 (-1 none) */
	uint32_t map_class;              /* +0x260: the map archive's class (0 an ordinary map), the host's map_class
	                                    * once a template that reads it is validated */
	uint16_t game_type, game_subtype; /* a replay's header +0x6d, +0x6f: its template's type and subtype */
	uint8_t unverified;              /* Koprulu's, from its KPRX tail: KP_UI_REPLAY_VERIFIED or why the playback is unverified */
} KpUiMapEntry;
/* Play Custom's state on the gluCustm screen (glucreat.cpp, atlas P18, P19): the game type and subtype lists, the
 * selected template, the remembered folder and map, the registry's choices, and what Ok leaves the host. */
#define KP_UI_TEMPLATE_TEXT 32           /* a template's name, label, subtype text (SRegLoadString's 32 bytes) */
#define KP_UI_SPEED_TEXT 64              /* a speed's name (SRegLoadString's 128 bytes; UTF-8) */
#define KP_UI_TEMPLATE_RECORD 32         /* the game template record 0x67293d..0x67295c (KP_TEMPLATE_SIZE) */
#define KP_UI_CUSTOM_RACES 8             /* the opponents' races 0x526547.. (KP_CUSTOM_RACES) */
typedef struct {
	int32_t type_list, subtype_list;     /* 0x668b6c, 0x668d7c (-1 none) */
	uint32_t game_type;                  /* 0x668c74: the type list's data, the type and its sub-byte << 8 */
	uint16_t subtype;                    /* 0x668e84 */
	uint8_t slots;                       /* 0x668a54: the selected entry's slot count (OnMapSlotCountChanged 0x455710) */
	uint8_t loading;                     /* 0x668f90: the slot controls follow the list's selection, not Ok's */
	uint8_t active;                      /* 0x668a5c: the screen runs */
	uint8_t visited;                     /* 0x669328: Play Custom opened before (its folder and map remembered) */
	char dir[KP_UI_MAP_DIR];             /* 0x668e88: Play Custom's folder */
	char last[KP_UI_MAP_FILE + 2];       /* 0x668d80: the list text of the map its Ok took */
	char preselect[KP_UI_MAP_FILE + 2];  /* 0x668c78: the name BuildMapList 0x45ba40 selects ("" none) */
	uint8_t type_label[KP_UI_TEMPLATE_TEXT + 2]; /* 0x669730: the subtype's label and ':' (control 14) */
	uint8_t record[KP_UI_TEMPLATE_RECORD]; /* 0x67293d: the selected template's record */
	uint8_t user_select[KP_UI_SLOT_FLAGS]; /* 0x673f08: the previewed map's User Select slots */
	uint8_t replay_read;                 /* 0x67cc90: the last entry read was a replay (LoadReplayEntryInfo 0x45d250) */
	uint8_t replay_slots;                /* 0x4805e0: that replay's slot count */
	int8_t header_human;                 /* the first human slot of the last map header read (0x6726d0's type 6) */
	int8_t local_slot;                   /* 0x508d50: the slot Ok's lobby gave the player (-1 none) */
	/* the registry's "Custom Type" and "Game Subtype" (SRegLoadString/SRegSaveString under "Starcraft"): the host
	 * keeps them between runs; changed is set when the screen saved one */
	char custom_type[KP_UI_TEMPLATE_TEXT], game_subtype[KP_UI_TEMPLATE_TEXT];
	/* multiplayer's: "Game Type" in place of "Custom Type", "Game Speed" (the speed's gluAll name: another language's
	 * reads as Normal) and the speed the game asks (0x668a64: the slider's, UpdateGameSpeedLabel 0x456680) */
	char net_type[KP_UI_TEMPLATE_TEXT], game_speed[KP_UI_SPEED_TEXT];
	uint8_t speed;
	uint8_t speed_text[2 * KP_UI_SPEED_TEXT]; /* 0x669330: the speed label's text */
	uint8_t registry_changed;
	/* Ok's game (KP_UI_MENU_CUSTOM): the entry, ApplyCustomGameRaces 0x455020's races (a melee template's local race
	 * and opponents', KP_UI_RACE_NONE for none; another template's local race, KP_UI_RACE_NONE when its list is
	 * hidden), and the template record the lobby takes */
	int32_t choice;
	uint8_t melee;
	uint8_t at_once;                     /* RunCreateGameScreen 0x455550: no ready room (not Use Map Settings, or a
	                                      * replay read) */
	int64_t local_race, races[KP_UI_CUSTOM_RACES];
} KpUiCreate;
#define KP_UI_RACE_NONE 7                /* KP_RACE_NONE: no race chosen */
/* The multiplayer screens' network (phase N, stage N3): Storm's providers and, behind them, the host's game code
 * (kp_app's KpNetGame). The screens call these hooks where the original calls Storm and its network glue (net_glue.cpp);
 * ui->net NULL (the oracles of the single-player path) leaves the main menu's Multiplayer unsupported. Texts are UTF-8. */
#define KP_UI_PROVIDERS 8
#define KP_UI_PROVIDER_TEXT 128
typedef struct {
	uint32_t id;                         /* node +0xc: 'UDPN' (Storm's provider identifier) */
	uint32_t flags;                      /* +8: the caps' flags & 2 */
	uint32_t max_players;                /* +0x10: min(the caps' maximum players, 8) */
	char name[KP_UI_PROVIDER_TEXT];      /* +0x14 */
	char description[KP_UI_PROVIDER_TEXT]; /* +0x94 */
} KpUiProvider;
/* A game of the provider's list (the fields of its game header the join screen reads: EnumNetworkGames 0x475570's
 * records, atlas P19 and P26) */
#define KP_UI_GAMES 64
#define KP_UI_ADDRESS 64 /* Koprulu's host address, its NUL included (kp_net.h's KP_NET_HOST) */
#define KP_UI_GAME_NAME 72   /* the header's 24 bytes as UTF-8 */
#define KP_UI_GAME_TITLE 96  /* the map title's 32 bytes as UTF-8 */
typedef struct {
	uint32_t id;                         /* +0: Storm's game ID */
	char name[KP_UI_GAME_NAME];          /* +4 */
	uint16_t width, height;              /* +0x20, +0x22 */
	uint8_t players, max_players, speed; /* +0x24, +0x25, +0x26 */
	uint8_t type, sub;                   /* +0x28, +0x29: the template's type and sub-byte */
	uint16_t subtype;                    /* +0x2a */
	uint8_t replay;                      /* +0x32 */
	char title[KP_UI_GAME_TITLE];        /* +0x4d */
} KpUiGame;
struct KpUiLobby;
struct KpUiPreview;
typedef struct KpUiNet {
	/* SNetEnumProviders (Storm 105): the providers in Storm's order (out[k]'s id, flags, maximum players, name and
	 * description as Storm gives them); their count */
	int (*providers)(void *host, KpUiProvider *out, int max);
	/* InitializeSelectedProvider 0x4bafa0 (InitNetworkProvider 0x4757e0): 1, or 0 when it failed (its network.tbl
	 * error is the host's to report: kp_ui_menus_net_error) */
	int (*select_provider)(void *host, uint32_t id);
	/* ResetNetworkProvider 0x475a20 (the connection screen's open) and ShutdownNetwork 0x477f60 (the login screen's
	 * Cancel in multiplayer) */
	void (*reset_provider)(void *host);
	void (*shutdown)(void *host);
	/* SetLocalPlayerName 0x475750 at the login screen's Ok (SelectLoginProfile 0x45a240): the chosen profile's name
	 * (UTF-8) as the player's on the network; NULL none */
	void (*player_name)(void *host, const char *name);
	/* EnumNetworkGames 0x475570 (SNetEnumGamesEx): the provider's games now, in the order Storm lists them; their
	 * count */
	int (*games)(void *host, KpUiGame *out, int max);
	/* JoinNetworkGame 0x475610 of a game the last games() listed: 1 joined (the chat room follows), 0 not (the host
	 * reported why), -1 Storm's handshake runs (the screen waits, its list and buttons disabled, until the host gives
	 * the answer: kp_ui_menus_join_done) */
	int (*join)(void *host, const KpUiGame *game);
	/* ClearGameList 0x475370: the listed games freed; with unhost, ClearGameListAndFlag 0x4755f0 (the host flag
	 * 0x672970 cleared too) */
	void (*clear_games)(void *host, int unhost);
	/* Koprulu's host by its address (phase N, stage N5; the join screen's Address and koprulu\address.bin, shown only
	 * when set_address is): the address the provider also asks for its game ("" none, at most KP_UI_ADDRESS - 1
	 * bytes into out), and a new one the player gave: 1 taken (its game joins the list), 0 it is no address or has none
	 * (the popup says so and stays), -1 its name is being looked up (the popup waits with Ok and the edit disabled
	 * until the host gives the answer: kp_ui_menus_address_found) */
	void (*address)(void *host, char *out, size_t size);
	int (*set_address)(void *host, const char *text);
	/* CreateGameFromEntry 0x45bfc0's multiplayer game of the Create Game screen's entry index (a map read and checked:
	 * the host builds the header from it, the player's name, the screen's template, its class and the speed) through
	 * CreateMultiplayerGame 0x475040: 0 created (the chat room follows), else Storm's error (SErrGetLastError; the
	 * screen's message by OnCreateGameOk 0x455240: 0x44 too many games, 0x4c6 the provider, any other) */
	uint32_t (*create_game)(void *host, struct KpUi *ui, int index, uint8_t speed);
	/* The chat room's lobby (glue state 3, kp_ui_lobby.c). InitJoinedLobby 0x474c60 when the room has started: 1, 0
	 * aborted (the room closes as Cancel's leave) */
	int (*lobby_enter)(void *host);
	/* PollLobby 0x474f00, one pass of the room's idle callback: KP_UI_LOBBY_REFRESH, KP_UI_LOBBY_START,
	 * KP_UI_LOBBY_MESSAGE (another message taken), or 0 (none) */
	int (*lobby_poll)(void *host);
	/* The lobby as the rows and labels read it now (the network glue's globals) */
	void (*lobby_view)(void *host, struct KpUiLobby *out);
	/* LayoutLobbySlots 0x451b50 in a replay's lobby: the network glue's slot (0x6726c8 + 8) that is neither a human
	 * nor closed becomes open */
	void (*lobby_open_slot)(void *host, int slot);
	/* LobbyMapPreviewTimer 0x450640's InitGameWorldForLobbyPreview 0x443850 (the lobby's map and every peer has it):
	 * 1 with the preview world in *out (the host's until lobby_preview_release), 0 when the map does not load (the
	 * host reported its fatal error 0x61); NULL: no preview world (the preview shows the dialog's background) */
	int (*lobby_preview)(void *host, struct KpUiPreview *out);
	void (*lobby_preview_release)(void *host); /* ReleaseLobbyPreviewWorld 0x443d70 */
	void (*lobby_abort)(void *host);   /* AbortNetworkGame 0x474e60 */
	void (*lobby_cancel)(void *host);  /* CancelLobby 0x4baf60 */
	void (*lobby_release)(void *host); /* ReleaseLobbySession 0x474c30: the room closed */
	/* LobbyCommand 0x4509d0's Start checks: 0 ready, else the gluAll string of the refusal; then StartLobbyGame
	 * 0x4baed0 */
	int (*lobby_start_check)(void *host);
	int (*lobby_start)(void *host);
	void (*lobby_chat)(void *host, const char *text); /* SendLobbyChatThunk 0x474fb0 (UTF-8) */
	/* The slot menus' requests (OnSlotTypeMenuSelect 0x4537c0): KP_UI_SLOT_* of a slot (a swap's target setup slot
	 * in target): 1 sent or queued, 0 refused */
	int (*lobby_slot)(void *host, int action, int slot, int target);
	/* The checks of BanLobbySlot 0x4bb000, CloseLobbySlot 0x4bb080, SetLobbySlotComputer 0x4bb0e0 and OpenLobbySlot
	 * 0x4bb290 before their confirmation: 0 refused, 1 to do, 2 to do once the player confirms the boot of the names
	 * written to names (ConfirmLobbySlotAction 0x451640's "%s": the humans' names separated by "\n\t", UTF-8) */
	int (*lobby_slot_check)(void *host, int action, int slot, char *names, size_t size);
	/* RequestLobbyRaceChange 0x453a00's CanSetSlotRace 0x447500 and RequestRaceChange 0x4baea0: 1 sent, 0 refused */
	int (*lobby_race)(void *host, int slot, int race);
	/* ForceHeaderInteract 0x453bc0: RequestTeamChange 0x4baeb0 (kind 1) or RequestForceChange 0x4bae80 (kind 2) */
	void (*lobby_force)(void *host, int kind, int force);
	/* SNetGetPlayerCaps (Storm 112) of a Storm ID: 1 with its latency in ms, 0 failed */
	int (*lobby_latency)(void *host, int storm, uint32_t *ms);
	/* SNetGetGameInfo (Storm 107) type 2: the game's password (UTF-8, "" none) */
	void (*lobby_password)(void *host, char *out, size_t size);
	/* The race ready room of a network game (kp_ui_briefing.c). PollLobby 0x474f00's step 3 once the room started the
	 * game: the room's glue state (8 Zerg, 9 Protoss, 7 another race) of a Use Map Settings game that resumes no save
	 * and plays no replay, 0 when the game starts at once */
	int (*ready_room)(void *host);
	void (*briefing_arm)(void *host);              /* ArmBriefingReady 0x475d10 (ReadyRoomPostLoad 0x460c80) */
	void (*briefing_start)(void *host, int abort); /* SendBriefingStart 0x475cc0: the 0x54, or Storm left */
	/* The network game's (phase N, stage N4). SendInGameChat 0x473be0 of a message line (UTF-8) to the Storm IDs of
	 * recipients (WORD 0x5264ba) */
	void (*game_chat)(void *host, const char *text, uint16_t recipients);
	int (*game_latency)(void *host); /* GetExtraLatency 0x4765f0: the turns of latency added, 0..2 */
	/* WaitForLaggingPlayers 0x47a810: -1 while no turn is overdue, else the lagging human slots in slot order (their
	 * count) and the countdown's seconds before Drop Players (0x675020) */
	int (*game_lagging)(void *host, int slots[8], uint32_t *seconds);
	void (*game_drop)(void *host); /* TimeoutDialogActivateCase 0x47aa68: ResolveDesync 0x47a630 */
	/* PollBriefingTurn 0x476b20: a turn step at most every 250 ms; 1 once every present player's 0x54 arrived */
	int (*briefing_poll)(void *host);
	void *host;
} KpUiNet;
/* PollLobby's results (ReceiveChatRoomMessage 0x471860's 0x4b: the rows changed; 0x53: the game starts); Koprulu's
 * KP_UI_LOBBY_MESSAGE: another message was taken, so the room makes another pass in the same frame (0: none was) */
#define KP_UI_LOBBY_REFRESH 0x4b
#define KP_UI_LOBBY_START 0x53
#define KP_UI_LOBBY_MESSAGE 1
/* The chat room's passes in one frame at most (kp_ui_lobby_idle): the original's modal loop makes a pass, and takes a
 * message, about 790 times a second (its recorded map transfer under the emulator), Koprulu's glue one a frame; 64 a
 * frame takes 3,840 a second at 60 frames and bounds a frame's work under a flood of messages */
#define KP_UI_LOBBY_PASSES 64
/* The slot menus' actions (the table 0x503b68's) */
enum { KP_UI_SLOT_NAME, KP_UI_SLOT_PUBLIC, KP_UI_SLOT_OPEN, KP_UI_SLOT_CLOSE, KP_UI_SLOT_COMPUTER, KP_UI_SLOT_BAN,
	KP_UI_SLOT_SWAP };
/* The lobby the chat room reads (the network glue's globals: the slots 0x6726c8, the setup records' types 0x673d50,
 * the forces 0x534890 and their names, the game header 0x6728d0, the local player's slot and Storm ID, the game's
 * template predicates). Names are UTF-8. */
#define KP_UI_LOBBY_SLOTS 12
#define KP_UI_LOBBY_PLAYERS 8
#define KP_UI_LOBBY_NAME 80  /* a player's 25 bytes */
#define KP_UI_LOBBY_FORCE_NAME 96 /* a force's 30 bytes */
typedef struct {
	int32_t storm;                       /* +4: -1 none */
	uint8_t type, race, force;           /* +8, +9, +0xa (KP_CTRL_*: the lobby's 5 computer, 6 open, 8 closed) */
	char name[KP_UI_LOBBY_NAME];         /* +0xb */
} KpUiLobbySlot;
/* The chat room's preview world as the lobby's minimap draws it (kp_preview.h builds it): the map's size and megatiles,
 * its tileset's MMNI, palette (768 RGB bytes) and cycled flags (256), and the neutral players' boxes in drawing order. */
struct KpPreviewUnit;
typedef struct KpUiPreview {
	int32_t map_w, map_h;
	const uint16_t *megatiles;
	const uint8_t *mmni;
	size_t mmni_size;
	const uint8_t *rgb, *cycled;
	const struct KpPreviewUnit *units;
	int unit_count;
} KpUiPreview;
typedef struct KpUiLobby {
	KpUiLobbySlot slots[KP_UI_LOBBY_SLOTS];
	uint8_t setup_types[KP_UI_LOBBY_SLOTS];   /* 0x673d50 + 36j */
	uint8_t forces[KP_UI_LOBBY_SLOTS];        /* 0x534890: the slots' forces, then the 4 force flags */
	char force_names[4][KP_UI_LOBBY_FORCE_NAME]; /* 0x53489c */
	uint8_t user_select[KP_UI_LOBBY_PLAYERS]; /* 0x673f08 */
	char game_name[KP_UI_GAME_NAME];          /* 0x6728d4 */
	char title[KP_UI_GAME_TITLE];             /* 0x67291d */
	uint16_t width, height;                   /* 0x6728f0, 0x6728f2 */
	uint8_t max_players, save_players, speed; /* 0x6728f5, 0x672903, 0x6728f6 */
	uint8_t type, sub;                        /* 0x6728f8, 0x6728f9: the template's key */
	uint16_t subtype;                         /* 0x6728fa */
	uint32_t save_id;                         /* 0x6728ec */
	int host;                                 /* 0x672970 */
	int local_slot, local_storm;              /* 0x508d50, 0x508d58 */
	int replay, save_open;                    /* 0x67cc90, 0x6a5e34 */
	int ums, team, top_vs_bottom, computers;  /* IsUseMapSettings 0x447db0, IsTeamGame 0x4b2d90, IsTopVsBottom
	                                           * 0x447e70, IsRestrictionMode1Or3 0x4476b0 */
	int top_size;                             /* GetTemplateSubtype 0x447c90: the top team's slots */
	uint8_t lobby_state;                      /* 0x672600 */
	uint32_t turn, transit;                   /* 0x672658, 0x672660: a request's deadline is turn + 4 transit */
	int map_ready;                            /* 0x666564: the map's header is the lobby's (a joiner's once loaded) */
	int transfer_done;                        /* 0x672960 = 0 or AllPeersHaveFile 0x440ba0 */
} KpUiLobby;
/* The connection screen's state (gluconn.cpp, atlas P18): the provider list 0x503d8c from its head (the reverse of
 * Storm's order), the selected provider and the state its OK leads to. */
typedef struct {
	KpUiProvider list[KP_UI_PROVIDERS];
	int count;
	uint32_t provider, previous;         /* 0x668a3c, 0x668a40 */
	int next_state;                      /* 0x668a48 */
	int32_t dialog;                      /* 0x668a38 (-1 none) */
	uint8_t name[KP_UI_PROVIDER_TEXT], players[KP_UI_PROVIDER_TEXT], hint[256]; /* controls 6, 7 and 13's buffers */
	uint8_t gateways;                    /* Koprulu's: the list has Battle.net, whose gateway panel the screen shows */
} KpUiConn;
/* The join screen's state (glujoin.cpp, atlas P19): the listed games (0x508d5c, the last enumeration's), the list's
 * nodes 0x508114 from its head (each game's text, its item and whether the last refresh saw it), the games appended
 * 0x66a8b4, the selected game's record 0x66a8b8 and the detail labels' buffers. */
#define KP_UI_GAME_TEXT 0x41
#define KP_UI_GAME_DETAIL 128
typedef struct {
	uint32_t id;                         /* +0x4c */
	char text[KP_UI_GAME_TEXT + KP_UI_GAME_NAME]; /* +8: the item's text (SStrPrintf of 0x41 bytes, here UTF-8) */
	uint8_t item;                        /* +0x54 */
	uint8_t seen;                        /* +0x50 */
} KpUiJoinNode;
typedef struct {
	KpUiGame games[KP_UI_GAMES];
	int game_count;
	KpUiJoinNode nodes[KP_UI_GAMES];
	int node_count;
	int appended;                        /* 0x66a8b4 */
	KpUiGame selected;                   /* 0x66a8b8 (zeroed: none) */
	int32_t dialog;                      /* 0x66a8b0 (-1 none) */
	uint8_t waiting;                     /* the screen waits for the join KpUiNet.join began (its -1) */
	uint8_t size[35];                    /* 0x66a948: "%ux%u" */
	uint8_t type_name[KP_UI_GAME_DETAIL], type_label[KP_UI_GAME_DETAIL], subtype[KP_UI_GAME_DETAIL];
} KpUiJoin;
/* The chat room (glue state 3; gluchat.cpp and gluchatslot.cpp, kp_ui_lobby.c, atlas P17 and P18): a row record of
 * the twelve at 0x6681b0 (0xb0 bytes each), then the room's state. */
#define KP_UI_CHAT_ROWS 12
#define KP_UI_CHAT_PERCENT 32
#define KP_UI_CHAT_SWAP_LABEL 160
#define KP_UI_CHAT_TEXT 512 /* a chat line's text (AddLobbyChatMessage's 152 bytes as UTF-8) */
/* AppendLobbyChatLine 0x451140's kinds: the own message, another player's, the system's (Storm ID 8) and a plain text
 * (-1) */
enum { KP_UI_CHAT_OWN, KP_UI_CHAT_PLAYER, KP_UI_CHAT_SYSTEM, KP_UI_CHAT_PLAIN };
typedef struct {
	uint8_t kind, before;                /* +0 (KP_UI_ROW_*), +4: the kind before a pending change */
	char name[KP_UI_LOBBY_FORCE_NAME];   /* +8 (65 bytes) */
	int32_t slot, storm;                 /* +0x4c, +0x50 */
	int32_t header_force;                /* +0x54 */
	uint8_t local_force;                 /* +0x58: +0x54 is the local player's force */
	uint8_t ums_force;                   /* +0x5c */
	uint8_t pending_kind, pending_swap;  /* +0x64, +0x68 */
	uint32_t deadline;                   /* +0x6c */
	uint8_t race, previous_race;         /* +0x70 (a header's force), +0x71 */
	uint8_t pending_race;                /* +0x74 (a header: joinable) */
	uint8_t percent;                     /* +0x78 */
	uint8_t percent_text[KP_UI_CHAT_PERCENT]; /* +0x79 */
	uint32_t latency;                    /* +0x9c */
	uint32_t bits;                       /* +0xa8 */
	int32_t control;                     /* +0xac: the row's first control */
} KpUiChatRow;
enum { KP_UI_ROW_NONE, KP_UI_ROW_TEAM, KP_UI_ROW_FORCE, KP_UI_ROW_3, KP_UI_ROW_REMOTE, KP_UI_ROW_LOCAL,
	KP_UI_ROW_COMPUTER, KP_UI_ROW_7, KP_UI_ROW_OPEN, KP_UI_ROW_CLOSED };
typedef struct {
	KpUiChatRow rows[KP_UI_CHAT_ROWS];
	uint8_t percents[KP_UI_LOBBY_PLAYERS]; /* 0x6689f4: by Storm ID */
	int32_t dialog, edit, list;          /* 0x667c04, 0x667c10, 0x667c14 (-1 none) */
	int32_t preview;                     /* 0x671a8c: the minimap preview's dialog (-1 none) */
	int polling;                         /* the idle callback +0x4a is LobbyUpdate 0x450d80 */
	int destroyed;                       /* 0x667c0c */
	int host_controls;                   /* 0x667c18: the Start controls show */
	int refresh;                         /* 0x667c1c */
	int leave;                           /* 0x667c20 */
	uint16_t leave_text;                 /* 0x667c24: its gluAll string */
	int32_t leave_result;                /* LeaveLobby 0x450980's dialog result, given once its popup ends */
	int password_refresh;                /* 0x667c28 */
	int slid_in;                         /* 0x667c2c */
	int preview_shown;                   /* 0x667c30 */
	int preview_state;                   /* 0x666560 */
	int disable_headers;                 /* 0x5039f8 */
	int hide_rows, locked;               /* 0x668a14, 0x668a18 */
	uint32_t header_deadline;            /* 0x668a1c */
	int local_force;                     /* 0x668a20 */
	int full_refresh, tvb_refresh;       /* 0x668a24, 0x668a28 */
	int countdown;                       /* 0x673f19: the count the Win32 timer 0x673f14 shows next */
	int countdown_timer;                 /* 0x673f14 */
	uint32_t countdown_due;
	KpUiLobby view;                      /* the lobby as the last refresh read it */
	uint8_t size[35];                    /* 0x667c4c */
	uint8_t label[KP_UI_GAME_DETAIL];    /* 0x667c70 */
	uint8_t subtype[KP_UI_GAME_DETAIL];  /* 0x667c90 */
	uint8_t type_name[KP_UI_GAME_DETAIL];
	uint8_t password[KP_UI_GAME_NAME];   /* 0x667c34 */
	uint8_t countdown_text[64];          /* 0x668090 */
	uint8_t swap_labels[KP_UI_LOBBY_PLAYERS][KP_UI_CHAT_SWAP_LABEL]; /* 0x668190 */
	int confirm_row, confirm_action;     /* the slot action ConfirmLobbySlotAction's popup asks for (-1 none) */
} KpUiChat;
#define KP_UI_LANGUAGES 16
#define KP_UI_LANGUAGE_ID 8      /* "ruRU" and its NUL */
#define KP_UI_LANGUAGE_NAME 64   /* a language's own name, UTF-8 */
/* The languages a player may choose (ADR 0016): the host lists the installed ones (each for the text, the speech or
 * both) and the current ones; the main menu's Language opens our koprulu\language.bin over them while more than one
 * is installed for either, and its OK with another choice ends the main menu with KP_UI_MENU_LANGUAGE. */
typedef struct {
	struct { char id[KP_UI_LANGUAGE_ID], name[KP_UI_LANGUAGE_NAME]; uint8_t text, speech; } list[KP_UI_LANGUAGES];
	int count;
	int text, speech;                /* the current ones (indices in list; -1 none) */
	int chosen_text, chosen_speech;  /* the popup's choice */
} KpUiLanguages;
typedef struct {
	int state;                       /* 0x66a274 */
	int action;                      /* what the ended screen leaves the host (KP_UI_MENU_*) */
	uint16_t mission, cinematic;     /* KP_UI_MENU_MISSION's, KP_UI_MENU_CINEMATIC's (0x526524, 0x50e0d0) */
	int32_t screen;                  /* the screen's dialog (-1 none) */
	/* the open modal runs: their dialog, continuation, interrupted pass, and the rest of the handler that opened one
	 * (kp_ui_modal_then) */
	struct { int32_t dialog; KpUiModalDone done; int suspended; KpUiCallback then; int32_t then_control; }
		modal[KP_UI_MODALS];
	int modal_count;
	int32_t popup;                   /* 0x66b0d8 */
	KpUiInteract popup_procs[8];     /* the popups' procedure arrays (0x508288, 0x5082b0, 0x5082a4, 0x5082b8, 0x5082dc) */
	int popup_proc_count;
	int32_t saved_result;            /* the interface's result a game mode or language popup keeps while it runs */
	/* the screens' dialogs, lists and choices, set as each screen opens (0 before, Load Replay's -1): login, campaign
	 * (its episode button kept across the history's OK popup), load, Load Replay */
	int32_t login_dialog, login_list, campaign_dialog, episode_result, load_dialog, load_list, create_dialog, map_list;
	char popup_text[KP_UI_POPUP_TEXT], popup_text2[KP_UI_POPUP_TEXT], edit_text[KP_UI_POPUP_TEXT]; /* 0x66b0f8, 0x66b1f8, 0x66b2f8 */
	const uint8_t *edit_extra;       /* 0x66b400 */
	int edit_max;
	/* Koprulu's address popup (koprulu\address.bin): the only characters typed, in place of FilterEditPopupChar's
	 * forbidden ones (NULL: the original's filter); edit_address: the prompt is the dialog's own text and Ok takes an
	 * empty text (no host) */
	const char *edit_allowed;
	uint8_t edit_address;
	uint8_t address_wait;            /* the address popup waits for the host's lookup (KpUiNet.set_address's -1) */
	KpUiSurface popup_image;         /* 0x66b3f8: the popup's background */
	KpUiProfile profiles[KP_UI_PROFILES]; /* 0x5081a0, in the list's order */
	int profile_count;
	int profiles_changed;            /* a profile was created or deleted: the host saves the list */
	char player[KP_UI_NAME];         /* 0x672690 */
	int expansion, multiplayer;      /* 0x536720, 0x672664 */
	char saves[KP_UI_SAVES][KP_UI_SAVE_NAME]; /* the saved games' names (glue\..\save) */
	int save_count;
	int32_t save_choice;             /* 0x66ad98: the save to load */
	KpUiMapEntry entries[KP_UI_MAP_ENTRIES]; /* the gluCustm screen's entries, in the list's order */
	int entry_count;
	int32_t replay_choice;           /* the replay Ok started (an index of entries) */
	KpUiCreate create;               /* Play Custom's */
	KpUiConn conn;                   /* the connection screen's */
	KpUiJoin join;                   /* the join screen's */
	KpUiChat chat;                   /* the chat room's */
	uint16_t refusal;                /* gluAll's string the load or Load Replay screen shows once it stood (0 none) */
	uint16_t net_error;              /* 0x6728bc: the deferred network.tbl report (StoreDeferredNetError 0x4748d0; 0 none) */
	char net_detail[KP_UI_POPUP_TEXT]; /* 0x6728c0: its detail ("" none) */
	uint8_t glue_exit;               /* 0x66a274 is 25: RequestGlueExit 0x457cf0 after a fatal network report, until
	                                  * GlueExitHook 0x458440 closed the screen (kp_ui_menus_tick) */
	char map_dir[KP_UI_MAP_DIR]; /* 0x668a68 under the root 0x668b70 (maps\replays, Play Custom's maps): the listed
	                              * folder */
	int32_t map_preview;          /* 0x66aef4: the entry whose information the 100 ms timer shows (-1 none) */
	uint32_t map_preview_due;     /* that timer's (PreviewMapEntry 0x45b970's Win32 timer 12 on the main window, not a
	                               * UI timer: kp_ui_menus_tick) */
	/* the shown entry's title +0x49 (32 bytes), description +0x69 and lines 0x669128, 0x6690a8..: UTF-8 (ADR 0016) */
	uint8_t map_title[KP_UI_MAP_TITLE], map_description[KP_UI_MAP_DESCRIPTION], map_lines[5][128];
	KpUiLanguages languages;         /* the host's (ours) */
	const uint8_t *campaign;         /* the profile's TABL (the bytes outlive the interface) */
	size_t campaign_size;
	int hints[3];                    /* 0x668a2c / 0x66a8a4: Zerg, Terran, Protoss */
	int race;                        /* the episode StartCampaignEpisode started */
	int32_t history_progress, history_row; /* 0x66b0ec, 0x66b0e4 */
	int history_table;
	char version[128];               /* 0x508620: the main menu's version label (kp_ui_menus.c's version_label) */
	uint32_t time_seed;              /* time(NULL) for the CRT's reseeds (the host's clock; the oracle's from its log) */
	const uint32_t *time_seeds;      /* the oracle's: the value of each reseeding burst in order */
	int time_seed_count, time_seed_next;
	struct { int pending, race, expansion; uint16_t mission; } warp; /* 0x66a878, 0x66a880, 0x66a884, 0x66a87c */
} KpUiMenus;

/* A flic button's overlay (flc.cpp): a node of the BIN's SMK list with its clip. */
#define KP_UI_FLC_CLIPS 64
#define KP_UI_VIDEO_TRACE 256
#define KP_UI_VIDEO_NAME 80
#define KP_UI_FLC_LOG 8192
typedef struct {
	int used;
	int32_t next;
	uint32_t flags;               /* +0x04 */
	uint16_t level;               /* +0x08: the fade level 0..100 */
	const char *name;             /* +0x0a */
	uint16_t x, y, w, h;          /* +0x12, +0x14, +0x16 */
	uint8_t *pixels;              /* +0x1a */
	KpUiVideo video;              /* +0x0e */
	int order;                    /* for the oracle: the clips numbered in their first continuation's order, -1 */
} KpUiFlcClip;

/* The glue's screens (glues.cpp, kp_ui_glue.c). */
#define KP_UI_SLIDES 16
#define KP_UI_CONTROLS_HIDDEN 64
typedef struct {
	int theme;                    /* 0x503e88: the theme on screen, -1 none */
	int dialog_theme;
	uint8_t palette[1024];        /* 0x666568 (R, G, B, 0) */
	uint32_t palette_serial;      /* bumped when the host should upload the palette (and fade in) */
	KpUiSurface background;       /* the cached background */
	uint8_t background_palette[1024];
	int background_theme;
	int nested;                   /* 0x66a284 */
	int32_t dialog;               /* 0x66a318 */
	struct { int16_t id; uint8_t dir; } desc[KP_UI_SLIDES]; /* 0x66a288: the slides */
	int desc_count;               /* 0x66a28c */
	int32_t slide_control[KP_UI_SLIDES];
	uint16_t slide_distance[KP_UI_SLIDES]; /* 0x66a2e0 */
	uint8_t slide_active[KP_UI_SLIDES];
	int slide_delay;              /* 0x66a30c: 20 ms ticks */
	int closing;                  /* 0x66a308 */
	int32_t hidden_from;          /* 0x66a310 */
	int32_t hidden[KP_UI_CONTROLS_HIDDEN]; /* 0x66a314: the controls the slide-in hid */
	int hidden_count;
	uint8_t slide_sound;          /* 0x5080c8 */
	uint32_t last_over;           /* 0x66a888 */
	int sounds_loaded;            /* 0x66a8a0 */
	KpRngCrt crt;                 /* the process's CRT generator before a game's seed (the menus' draws) */
	uint32_t rand_log[KP_UI_RAND_LOG]; /* for the oracle (ui->video_trace): its state before each draw */
	int rand_count;
} KpUiGlue;

/* A ready room's portrait slot (glubrfport.cpp: the 20-byte state of controls 15-18). */
typedef struct {
	KpUiVideo video;              /* +0x08 */
	uint8_t flags;                /* +0x0c: bit 0 talking, bit 1 pending show */
	uint16_t portrait;            /* +0x0e */
	uint8_t previous;             /* +0x10 */
	uint8_t off_x, off_y;         /* +0x11, +0x12 */
	KpUiSurface bitmap;           /* 120 x 112 */
} KpUiBriefSlot;

/* The ready room and its briefing (glurdy.cpp, kp_ui_briefing.c). */
#define KP_UI_BRIEF_LOG 4096
enum { KP_UI_ROOM_NONE, KP_UI_ROOM_TEXT, KP_UI_ROOM_OPEN };
typedef struct {
	int race;                     /* 0 zerg, 1 terran, 2 protoss */
	int stage;                    /* KP_UI_ROOM_*: the establishing text, the room */
	int32_t dialog;               /* 0x66b40c */
	int64_t current;              /* the dialog's lUser: the current record, -1 none */
	uint8_t wait;                 /* 0x667bac */
	KpUiSurface text;             /* 0x66b404 */
	KpUiSurface frames[4], talking_frames[4]; /* 0x667bc4, 0x667be4 */
	KpUiBriefSlot slots[4];
	int polling, ready, sent;     /* the idle callback PollBriefingReady 0x461120, Start's command 0x54 queued, sent */
	uint32_t ready_tick;          /* 0x6737ec: the last turn step */
	int32_t result;
	struct { int32_t record; uint8_t index, type, result; uint32_t tick; } log[KP_UI_BRIEF_LOG]; /* for the oracle */
	int log_count;
} KpUiBriefing;

/* A credits screen (credits.cpp, kp_ui_credits.c): its script, position controls and pending background. */
#define KP_UI_CREDITS_TEXT 4096
typedef struct {
	int32_t dialog, current;      /* rez\credits.bin, the current position control 0x5aef20 (-1 none) */
	const char *text;             /* the script (ui.kpd GFIL rez\<name>.txt): 0x5aef0c.. */
	char *owned;                  /* Show Credits' script made of the remake's pages and the game's (text points here) */
	const char *then;             /* the epilog's credits (rez\crdt_exp.txt, rez\crdt_lst.txt) after its text, NULL none */
	size_t size, at;
	char texts[7][KP_UI_CREDITS_TEXT]; /* the position controls' texts (SMemAlloc'd natively) */
	uint8_t fade_speed;           /* 0x5aef25 */
	uint32_t display_time;        /* 0x5aef28 */
	uint32_t deadline;            /* 0x5aef1c */
	int pending;                  /* 0x5aef24: a background waits for the next page */
	int aborted, done;            /* 0x5aef2c; the dialog closed */
	KpUiSurface background;
	uint8_t palette[1024];
} KpUiCredits;

/* The title screen (title.cpp, kp_ui_title.c): rez\titledlg.bin over glue\title\title.pcx while the start loads. */
typedef struct {
	int32_t dialog;               /* 0x6c46f4: -1 none */
	int32_t text;                 /* the loading text's control (child -10), -1 none */
	KpUiSurface shown, blank;     /* 0x6c46e4, 0x6c46ec: the background under the text with the text drawn, without */
	uint32_t toggle;              /* 0x6c46f8 */
	KpUiSurface background;       /* title.pcx, the dialog's image */
	int loaded;                   /* InitTitleScreen found its picture */
} KpUiTitle;

typedef void (*KpUiSoundHook)(KpUi *ui, int event);
/* A control's or a tooltip's (control -1) text that did not fit its clip (kp_ui_draw_text stopped at `at`): the width
 * report of a language (localization's stage L3) listens; NULL, nothing is told. */
typedef void (*KpUiTextCut)(void *ctx, KpUi *ui, int32_t control, const uint8_t *text, size_t at);

struct KpUi {
	const uint8_t *pool;
	size_t pool_size;
	KpUiBin *bins;
	int bin_count;
	KpUiFile *grps, *pcx, *glue_files, *ghosts;
	KpUiFile *locale_files;          /* a language's GFIL, read before the base's (kp_ui_set_locale) */
	int locale_file_count;
	int32_t *supplement_codes;       /* the glyph supplement's code points, ascending (kp_ui_set_locale) */
	int32_t supplement_code_count;
	char locale_problem[256];        /* the first part of a language refused, "" none: it logs once */
	char speech_problem[256];        /* the speech's sound records refused, "" none (kp_ui_set_locale) */
	KpUiTextCut text_cut;            /* told of a control's text that did not fit, NULL none */
	void *text_cut_ctx;
	int grp_count, pcx_count, glue_file_count; /* glue_files: ui.kpd GFIL, the glue's backgrounds, bitmaps and movies */
	int ghost_count;                 /* ui.kpd GHST: frame 0 of the buildings' GRPs, "ghost\\<images.dat id>" */
	uint8_t player_colours[12][8];   /* the players' colour rows for indices 8..15 (tunit.pcx; SetDrawColor 0x41d740) */
	const uint8_t *font_files[KP_UI_FNT_FONTS]; /* font8, font10, font14, font16, font16x */
	size_t font_file_sizes[KP_UI_FNT_FONTS];
	const uint8_t *game_rows;        /* tFontGam.pcx, 192 bytes */
	size_t game_rows_size;
	const uint8_t *title_rows;       /* glue\title\tFont.pcx, KP_UI_TITLE_FONT_ROWS bytes */
	size_t title_rows_size;
	const uint8_t *fonts[KP_UI_FONTS];
	size_t font_sizes[KP_UI_FONTS];
	KpUiText text;
	KpUiGlyphLog glyph_log;       /* the vector text's record of the plotted glyphs (kp_ui_set_vector_text) */
	KpUiImageLog image_log;       /* the HD interface's record of the images drawn (kp_ui_set_hd) */
	int hd;                       /* the image log is on */
	int vector_text;              /* the canvas puts the vector font's glyphs in the live glyphs' place */
	uint8_t vector_codes[256];    /* the byte slots the vector font draws (kp_text_byte of a glyph's code point) */
	const int32_t *vector_extra;  /* the code points without a slot it draws, ascending (kp_ui_set_vector_extra) */
	int32_t vector_extra_count;
	uint8_t vector_font_ok[KP_UI_FNT_FONTS]; /* the FNT fonts with a cap height (the vector font fits glyphs to it) */
	const uint8_t *vector_fonts[KP_UI_VECTOR_FONTS]; /* ui.kpd VFNT: the TrueType files (the text's, font16x's) */
	size_t vector_font_sizes[KP_UI_VECTOR_FONTS];
	int vector_font_count;
	KpUiTheme theme;              /* the applied theme */
	KpUiControl controls[KP_UI_CONTROLS];
	int32_t free_control;
	int32_t open;                 /* 0x6ce6d8: the open dialogs, topmost first */
	int32_t pending;              /* 0x6ce6d4: dialogs waiting for destruction */
	int32_t capture[KP_UI_EVENT_TYPES]; /* 0x6ce668 */
	struct {
		int32_t control;              /* -1 none */
		uint32_t deadline;
	} press[4];                       /* the press slots (SchedulePressRelease 0x4c3570): a hotkey's press shown */
	struct {
		int32_t control;              /* -1 free */
		uint8_t text[KP_UI_EDIT_SIZE];
		uint8_t cursor, scroll;       /* +0x37 (the cursor, the scroll's first byte) */
		uint8_t mode;                 /* +0x36: 0x01 modified, 0x10 insert, the high nibble the colour style */
		uint8_t margin_x, margin_y;   /* +0x38, +0x39 */
		uint8_t typing;               /* +0x3c: the mouse cursor hidden while typing */
		uint16_t avail;               /* +0x3a */
	} edits[KP_UI_EDITS];             /* the edit controls' state (edit.cpp allocates the texts) */
	int32_t open_count;           /* 0x6ce658 */
	int abort;                    /* 0x6ce660: a dialog closed during the message's dispatch (kp_ui_window_key) */
	int32_t result;               /* 0x6ce6dc: a dialog's result (the OK and Cancel IDs) */
	int16_t mouse_x, mouse_y;     /* 0x6d3154, 0x6d3158 */
	uint32_t now;                 /* the tick of the current call (the clock is passed in) */
	uint8_t remap[256];           /* 0x501021: the colour map of the RLE blitter (identity, 8..15 the player colour) */
	uint8_t ui_colours[26];       /* 0x6d2368: the UI colours' nearest palette indexes (0x4cccb0) */
	KpUiSurface console;          /* 0x6ab504: the console art of the game's race (LoadConsoleBitmap 0x4a7e20) */
	const KpUiFile *console_file; /* its PCX in ui.kpd (the HD interface's console pieces) */
	int console_whole;            /* its HD art is one picture, every group's frame 0 (a replay's nconsole.pcx), not
	                               * the races' three pieces, a group's frame each */
	int console_edges;            /* the minimap and the card in the screen's corners, the pieces' ornaments off it */
	const uint8_t *console_art;   /* console.kpd's CONW (kp_ui_set_console_art), or NULL */
	size_t console_art_size;
	KpUiConsolePiece console_pieces[KP_UI_PIECES]; /* the race's (.cells NULL: none, the original's console alone) */
	const uint8_t *console_colours;
	uint8_t *console_owners;      /* per console pixel the group it moves with + 1 (0: left out on a screen other than
	                               * the original's, outside its piece's silhouette), or NULL */
	int32_t console_owned_top;    /* the first of its rows with an owned pixel */
	const uint8_t *fluff;         /* FLUF: CreateFluffDialogs 0x4a5a40's lists 0x50d7b0 (u8 lists; per list u8 count, its
	                               * x, y, w, h as u16), or NULL */
	uint32_t fluff_size;
	int fluff_list;               /* 0x6ab26c: the game's list (the local race, 3 in a replay), -1 none */
	int32_t menu_button;          /* 0x6ab380: the menu button dialog (stat_f10.bin) */
	int32_t menu_hovered;            /* 0x6ab384: the menu button under the cursor (-1 none) */
	KpUiTimers timers;
	int16_t region[KP_UI_REGION][4]; /* 0x6ce784: the invalid rectangles, multiples of 16, right/bottom exclusive */
	int region_count;
	KpUiCallback callbacks[KP_UI_CALLBACKS];
	int callback_count;
	struct KpGame *game;          /* the game the console reads (kp_ui_hud_create); written only through the simulation's functions (ADR 0023). TODO: const once the local player's state (selection, the network's mirror, screen and placement scalars, crt, events) leaves KpGame */
	KpUiHud hud;
	KpUiStatus status;
	KpUiPortrait portrait;
	KpUiMinimap minimap;
	uint32_t options;                /* 0x6d3148: the game options word (KP_UI_OPTION_*) */
	uint32_t mouse_scroll_speed, key_scroll_speed; /* 0x6d3134, 0x6d3138: the options' scroll speeds, 0..6 */
	uint32_t multi_mouse_scroll_speed, multi_key_scroll_speed; /* 0x6d314c, 0x6d3150: the same in a multiplayer game
	                                  * (the registry's m_mscroll, m_kscroll; kp_ui_multiplayer) */
	uint32_t tip_index;              /* 0x6d3144 */
	uint8_t tips_automatic;          /* 0x6c46e0: the tips opened at a mission's start (the mission's tip) */
	uint32_t gamma;                  /* GetGamma 0x4cf870 (60..140; the host applies it to the palette) */
	KpUiVideoOptions video_options;  /* the video options' choices (the host applies them) */
	/* The game view in pixels: the original's 640 x 400 (0x666430, the screen above the console); a wider layout's view
	 * keeps that height and widens (plan section 2a; kp_ui_set_view) */
	int32_t view_w, view_h;
	uint8_t cpu_throttle;            /* 0x6aaa64 */
	struct KpUiOptionsBlock options_snapshot; /* the open options dialog's (+0x26) */
	uint8_t options_pending;         /* ours: the open options dialog has no answer yet; closed so, it is put back */
	uint32_t options_committed;      /* ours: the KP_UI_SECTION_* whose OK the host keeps (and clears) */
	KpUiKeyLayout key_layout;        /* ours: the command card's keys (the host's: the profile's) */
	KpUiHotkeyDialog hotkeys;        /* ours: the dialog that changes them */
	uint32_t speed_chosen;           /* ours: the game speed slider's at the speed dialog's last OK with a game + 1 (0: none yet) */
	uint8_t options_preview;         /* the snapshot's +0x26: idle events to the volumes' or the gamma's preview */
	uint16_t cursor;                 /* 0x665d74: the cursor's id (cursor\<name>.grp of the CURS table) */
	uint8_t cursor_theme;            /* the glue theme + 1 whose glue\<theme>\arrow.grp InitGlueDialog 0x457f00 set as the
	                                  * cursor's GRP (SetCursorGrp 0x43e5e0), 0 none: it stays until the id changes */
	uint32_t cursor_counter, cursor_next; /* 0x665d58, 0x665d5c: its animation counter and next tick */
	uint8_t cursor_hidden;           /* HideCursorLayer 0x43e590 / ShowCursorLayer 0x43e600: no cursor drawn */
	uint8_t cursor_locked;           /* 0x665d68 (IsCursorLocked 0x43e980): the cursor keeps its id and the map does
	                                  * not scroll (LockCursor, UnlockCursor 0x43ea30: the modeless dialogs) */
	uint8_t inactive;                /* !0x66fd24: the window is not the active application's (the map does not scroll) */
	uint8_t from_save;               /* 0x6a5e38 (WasLoadedFromSave 0x499870): the next console's game is a save's */
	KpUiLines lines;
	KpUiTooltip tooltip;
	KpUiSound sound;
	KpUiMusic music;
	const uint8_t *attenuation;      /* ui.kpd VOLT: 0x4efc00, an i32 per percent */
	int attenuation_count;
	KpUiKeys keys;
	int32_t modeless;                /* 0x672578: the modeless dialog over the game (-1 none) */
	KpUiScore score;
	KpUiMenus menus;
	uint8_t result_open, result_answered; /* 0x6ca73c, 0x6ca734: a result dialog shown, answered (the answer is
	                                       * forgotten at a new game's console, kp_ui_hud_create) */
	uint8_t result_kind;             /* the result it shows (KP_EVENT_GAME_RESULT's a) */
	uint8_t menu_depth;              /* 0x671a81: the in-game menus' nesting */
	struct {                         /* the in-game message boxes (okcancel.cpp) */
		char text[KP_UI_POPUP_TEXT], wait[KP_UI_POPUP_TEXT]; /* 0x675050, 0x675054 */
		void (*done)(struct KpUi *ui, int32_t result); /* 0x675060 */
		const KpUiFile *grp;         /* 0x67505c: a glue box's frame (RunOkBox 0x47acd0's argument) */
		uint8_t open;
	} box;
	/* 0x6a5e9e, 0x6a5e80: the save dialog's remembered row and name; 0x6a5ea0: the interface clock of the last save
	 * command (sent 0 before the first: GetTickCount is far past 120 s then) */
	struct { uint8_t index; char name[KP_UI_SAVE_NAME]; uint32_t sent_tick; int sent; } save;
	/* The save-replay dialog (kp_ui_replay_save.c, RunSaveReplayDialog 0x4809d0): its remembered row and name, the race
	 * and victory of its frame, the frame's GRP (0x67cc98's glue\pal<r><d|v>\tile.grp, made from dlgs\tile.grp; size 0
	 * none; its path dlgs\tile.grp's, whose HD art the HD interface draws), the list being filled and the name its Delete
	 * asks about (Koprulu's) */
	struct {
		uint8_t index;               /* 0x67cf19 */
		char name[KP_UI_SAVE_NAME];  /* 0x67cf1c */
		int race, victory;           /* 0x67cf3c, 0x67cf38 */
		uint8_t tile[KP_UI_GLUE_TILE];
		KpUiFile tile_file;
		int32_t list;                /* 0x67cc70: FillReplayList's list (-1 none) */
		char deleting[KP_UI_SAVE_NAME];
	} replay_save;
	int (*delete_save)(void *host, const char *name); /* DeleteSaveFile 0x498b30's DeleteFileA: the host deletes the
	                                                * save's file, 0 when it stays (NULL: deleted) */
	void (*delete_profile_saves)(void *host, const char *name); /* DeleteCharacterAndSaves 0x4baf70's DeleteProfileSaves
	                                                * 0x498a70: the host deletes the deleted ID's saved games (NULL
	                                                * none) */
	int (*list_entries)(void *host, struct KpUi *ui); /* ListMapDirectory 0x45bc70 over the screen's root (Load
	                                                * Replay's maps\\replays, Play Custom's maps: menus.state) and
	                                                * menus.map_dir: the host fills menus.entries, the folder above
	                                                * first below the root, then the folders, then the files (NULL:
	                                                * none) */
	void (*load_entry)(void *host, struct KpUi *ui, int index); /* LoadMapEntryInfo 0x45d870 of the map
	                                                * menus.entries[index]: the host fills its information and sets
	                                                * loaded (NULL: a map stays unread) */
	uint16_t (*check_map)(void *host, int index, int *local_slot); /* CreateGameFromEntry 0x45bfc0's reading of
	                                                * a map at Ok after the screen's own checks (the header read
	                                                * again, the player placed in the first open slot: *local_slot):
	                                                * 0 to start its game, else the gluAll text that refuses it (NULL:
	                                                * none) */
	uint32_t (*map_class)(void *host, struct KpUi *ui, int index); /* the class of the map menus.entries[index]
	                                                * (OpenMapArchive 0x469de0's, which LoadMapEntryInfo 0x45d870
	                                                * reads with the header): asked only when the chosen template
	                                                * reads it (ValidateGameTemplate 0x45b700), as a signed map's
	                                                * check reads its whole file (NULL: 0, an ordinary map) */
	const struct KpTemplates *templates;            /* the game templates Play Custom lists (the host's; NULL none) */
	uint16_t (*check_replay)(void *host, int index); /* CreateGameFromEntry 0x45bfc0's reading of a replay at Ok: 0
	                                                * to start it, else the gluAll text that refuses it */
	uint16_t (*check_save)(void *host, int index); /* Koprulu's reading of the saved game menus.saves[index] at the load
	                                                * screen's and the load dialog's Ok: 0 to load it, else the gluAll
	                                                * text that refuses it (KP_UI_GLUALL_SAVE_DAMAGED,
	                                                * KP_UI_GLUALL_SAVE_VERSION: the original lists only the saves
	                                                * ValidateSaveFile 0x499750 passes, Koprulu lists the profile's)
	                                                * (NULL: none) */
	/* Koprulu's Import on Load Replay and Play Custom and Export on Load Replay (defs/ui/koprulu-dialogs.json's
	 * extend; each shown only when set): the platform's file picker for the screen's kind of file (a .rep, a map) to
	 * copy into the listed folder (the host answers with kp_ui_file_imported), and for where the listed replay at index
	 * is written (a new name) */
	void (*import_file)(void *host);
	void (*export_replay)(void *host, int index);
	/* The save-replay dialog's files in the host's replays folder (replay.cpp, atlas P28): list_replays calls
	 * kp_ui_replay_listed with each .rep file's name (EnumerateReplayFiles 0x4803d0's search); replay_exists: the
	 * name's .rep is there (SaveReplayAs 0x4802c0's GetFileAttributesA); copy_last_replay: LastReplay.rep copied to the
	 * name's .rep (CopyLastReplayTo 0x47fe60), delete_replay: the name's .rep deleted (DeleteReplayFile 0x47ffc0), each 1,
	 * else 0. NULL: none listed, none there, nothing copied or deleted. */
	void (*list_replays)(void *host, struct KpUi *ui);
	int (*replay_exists)(void *host, const char *name);
	int (*copy_last_replay)(void *host, const char *name);
	int (*delete_replay)(void *host, const char *name);
	/* What the keyboard prints on the key at the US layout's letter ('a'..'z'), an ASCII character, a letter's capital;
	 * 0: no keyboard, the options menu has no hotkeys then. NULL: none ever (kp_ui_hotkeys.c). */
	uint8_t (*key_label)(void *host, uint8_t letter);
	/* 1: the host cannot tell what the keyboard prints, key_label's are a US keyboard's (NULL: it can). */
	int (*key_labels_us)(void *host);
	void *host;                      /* delete_save's, delete_profile_saves', list_entries', check_replay's, check_save's,
	                                  * import_file's, export_replay's and the replays' */
	const KpUiNet *net;              /* the multiplayer screens' network (NULL: none) */
#define KP_UI_SLOT_NAMES 8
	uint8_t slot_names[KP_UI_SLOT_NAMES][25]; /* a replay's player records' names (0x6726c8 +0x0b), the host's */
	struct {
		int32_t dialog;                  /* the alliance dialog, rez\allyfltr.bin or teamfltr.bin (-1 none) */
		uint16_t vision;                 /* 0x6662b0: the vision mask being edited */
		int reveal;                      /* control 25's state at the open: 0x67cc88 */
		uint8_t stances[12];             /* 0x6662a0: a network game's alliance bytes being edited */
	} ally;
	struct {
		int32_t dialog;                  /* 0x675010: timeout.bin (-1 none) */
		uint32_t seconds;                /* 0x675020 as last shown */
		char countdown[16];              /* 0x675030: "%d:%02d" */
		int lagging[8], lagging_count;   /* the lagging slots as last listed (the rows redrawn when they change) */
	} timeout;
	struct {
		int32_t dialog;                  /* 0x665dd4: rez\dlgFatal.bin (-1 none) */
		char text[KP_UI_POPUP_TEXT], detail[KP_UI_POPUP_TEXT]; /* 0x665dd8, 0x665ddc: the copies of its strings */
		uint8_t has_text, has_detail;    /* the strings given (the original's NULLs) */
		uint8_t exit;                    /* ours: a fatal report's exits wait for its end (the original's modal run) */
	} fatal;
	uint8_t addon_anchor;            /* a layout host's (phase 10): an add-on's preview starts beside its parent */
	void (*menu_handler)(struct KpUi *ui, int32_t dialog); /* 0x675068: the open in-game menu's handler */
	uint32_t pause_tick;             /* 0x675180: the interface clock at the pause (PauseGame 0x47cbb0) */
	uint32_t paused_seconds;         /* the seconds UnpauseGame 0x47cc10 took off the game's elapsed clock (0x47a620;
	                                  * kp_ui_score_data), 0 at a new game's console */
	uint16_t game_exit;              /* 0x666420: RequestGameExit 0x444e00's code for the host (0 none; 2 Exit Program,
	                                  * 4 Quit Mission, 5 Restart, 6 the victory's, 7 the defeat's; 0 again at a new
	                                  * game's console: KP_UI_EXIT_*) */
	KpUiInput input;
	KpUiPlacement placement;
	KpUiCard card;
	KpUiEffects effects;
	KpUiFlcClip flc[KP_UI_FLC_CLIPS];
	KpUiGlue glue;
	KpUiBriefing briefing;
	KpUiCredits credits;
	KpUiTitle title;
	const uint8_t *establishing;     /* ui.kpd ESTB: 0x4ebba8's {name, mission key} and the finale 0x4ebda8 last */
	size_t establishing_size;
	KpUiSoundHook ui_sound;          /* 0x6ce664: the controls' sound hook (SetControlSoundHook 0x4c3750) */
	const uint8_t *theme_fonts;      /* ui.kpd TFNT: the themes' colour banks, 48 bytes each */
	const uint8_t *theme_effects;    /* ui.kpd TEFF: the themes' tEffect.pcx pixels, theme_effect_size each */
	size_t theme_effect_size;
	int video_trace;                 /* the videos begun, for the oracle (kp_ui_video_begin), missing files too */
	char videos[KP_UI_VIDEO_TRACE][KP_UI_VIDEO_NAME];
	int video_count;
	struct { int32_t clip, result, shown, frame; } flc_log[KP_UI_FLC_LOG]; /* AdvanceFlicButton's continuations */
	uint32_t page_log[KP_UI_VIDEO_TRACE];  /* ShowNextCreditsPage's ticks */
	int page_log_count;
	struct { int32_t id, result, shown, frame; } bpc_log[KP_UI_FLC_LOG]; /* the briefing portraits' continuations */
	int bpc_log_count;
	const uint32_t *video_ticks;     /* the oracle's clock of the glue's movie continuations (the original's
	                                  * timeGetTime at each), in order; NULL: ui->now */
	int video_tick_count, video_tick_next;
	const uint32_t *page_deadlines;  /* the oracle's credits deadlines (GetTickCount after a page's fades plus its time) */
	int page_deadline_count, page_deadline_next;
	int flc_log_count, flc_orders;
	const uint8_t *portrait_rows;    /* portraits.kpd ROWS: per portdata row {idle first, mask, talking first, mask} */
	int portrait_row_count;
	KpUiFile *portrait_files;        /* portraits.kpd FILE, in SMKS order */
	int portrait_file_count;
	const uint8_t *sounds;           /* sounds.kpd SFX records (22 bytes each, by sfx id) */
	int sound_count;
	const uint8_t *status_layouts;   /* STLY: per unit type {u32 needsRefresh, u32 draw} of 0x50ba50 */
	int status_layout_count;
	const uint8_t *cheats;           /* the profile's CHEA (kp_ui_set_cheats) */
	size_t cheats_size;
	const uint8_t *button_sets;      /* BTNS (0x50ae98): per set u16 linked set, u16 count, the 20-byte buttons */
	uint32_t button_set_at[KP_UI_BUTTON_SETS]; /* each set's offset in button_sets */
	uint32_t rewritten[KP_UI_REWRITTEN];  /* PopulateCommandCard 0x4a1080: the records whose disabled string the
	                                       * requirement error 21 overwrote with 0x2fa (in the static table: for the
	                                       * process's life), as offsets in button_sets */
	int rewritten_count;
	int button_set_count;
	const uint8_t *tbl[KP_UI_TBLS];  /* strings.kpd's tables (KpUiData.tbl) */
	size_t tbl_size[KP_UI_TBLS];
	uint8_t tbl_wide[KP_UI_TBLS];    /* a language's table: u32 count and offsets (the original's u16) */
	char error[256];
};

/* A language's texts, glyphs and speech over the interface's base (ADR 0016; ADR 0019, stage C3: kp_locale.c builds
 * them from the data's own files), each part NULL or 0 for the base's. The bytes must outlive the interface. */
typedef struct {
	const uint8_t *tbl[KP_UI_TBLS]; /* KpUiData.tbl's order, u32 count and offsets */
	size_t tbl_size[KP_UI_TBLS];
	const uint8_t *dlgs, *pool;     /* KpUiDialogs' form, the base's dialogs */
	size_t dlgs_size, pool_size;
	const KpUiFile *files;          /* glue files over the base's (the credits' and the epilogues' rez\*.txt) */
	int file_count;
	const uint8_t *supplements[KP_UI_FNT_FONTS]; /* each FNT font's glyph supplement (kp_ui_text_add_supplement) */
	size_t supplement_sizes[KP_UI_FNT_FONTS];
	const KpUiFile *vector_fonts;   /* the regular and the wide TrueType font */
	int vector_font_count;
	const uint8_t *speech; /* the speech's SFX (u16 count, the records: kp_ui_data_speech_sounds; ADR 0019, stage C2) */
	size_t speech_size;
} KpUiLocale;

#define KP_UI_SOUND_RECORD 22 /* sounds.kpd SFX: u16 flags, format, channels, u32 rate, average bytes per second, u16 block,
                               * bits, u32 length */

/* kp_ui_new_data (kp_ui_data.h) makes a KpUi; kp_ui_free releases it. */
void kp_ui_free(KpUi *ui);
/* The language's parts over the interface's base (its KpUiData), read before the base part by part: a part that is
 * malformed or has other row counts or dialogs than the base's stays the base's, the first such in ui->locale_problem;
 * the speech's sound records likewise, in ui->speech_problem. */
void kp_ui_set_locale(KpUi *ui, const KpUiLocale *locale);
/* The game's font set (LoadFontSetGame 0x465c40: font8, font10, font16, font16x) or the glue's (0x465ce0: font10,
 * font14, font16, font16x), and the text colour rows of tFontGam.pcx (game) or a theme's tFont bank. */
void kp_ui_font_set(KpUi *ui, int game);
/* CreateTheme/ApplyTheme 0x4c2ca0/0x4c31d0 with a GRP of ui.kpd (dlgs\<race>.grp, glue\<theme>\Dlg.grp). */
int kp_ui_apply_theme(KpUi *ui, const char *grp_path);
const KpUiFile *kp_ui_file(const KpUiFile *files, int count, const char *path);
/* A glue file of ui.kpd GFIL by its archive path (case-insensitive), NULL when absent. */
const KpUiFile *kp_ui_glue_file(KpUi *ui, const char *path);
/* LoadDialog 0x4c33a0: the root's index, or -1 (unknown BIN or a full pool). */
int32_t kp_ui_load_dialog(KpUi *ui, const char *bin);
/* InitDialog 0x4c2a90 with an interact procedure or NULL. */
void kp_ui_init_dialog(KpUi *ui, int32_t dialog, KpUiInteract interact);
/* DestroyDialog: the user code 1 and the release of the dialog's controls. */
void kp_ui_destroy_dialog(KpUi *ui, int32_t dialog);
/* EndDialog 0x4c2b50 of a modeless dialog (no flag 0x4000000) that ends without a slide: its rectangle repainted
 * (MarkControlDirty 0x4c2840: a popup's was composited into the screen below it), the pass aborted, its destruction
 * now (kp_ui_close_dialog, then kp_ui_destroy_dialog). */
void kp_ui_end_dialog(KpUi *ui, int32_t dialog);
/* A child the dialog goes without: unlinked and freed before the dialog's initialization (a record of ours with nothing
 * to do, which as a hidden control would still take a type's timer the original's dialog never had). */
void kp_ui_drop_control(KpUi *ui, int32_t dialog, int32_t control);
/* SendUserEvent 0x4c2540. */
int kp_ui_send_user(KpUi *ui, int32_t control, uint32_t code, uint32_t param);
/* FindControlById 0x4c2200: a dialog's child with the ID, or -1. */
int32_t kp_ui_find_control(KpUi *ui, int32_t dialog, int16_t id);
/* Repaints a dialog into its bitmap, the dialog first and then its visible children (PaintDialogLayer 0x4c4d90 with
 * the whole dialog as the dirty region). */
void kp_ui_paint_dialog(KpUi *ui, int32_t dialog);
/* A control's text (c NULL: a tooltip's) drawn with ui->text at x, y in its clip: kp_ui_draw_text's stop, told to
 * ui->text_cut when the text did not fit. */
size_t kp_ui_draw_text_told(KpUi *ui, const KpUiControl *c, int32_t x, int32_t y, const uint8_t *text);
/* AddDirtyRect 0x4c5490: an inclusive screen rectangle into the invalid region (outward to multiples of 16). */
void kp_ui_add_dirty_rect(KpUi *ui, int32_t l, int32_t t, int32_t r, int32_t b);
/* The sound effects (kp_ui_sound.c): the state with or without a device (the sfxdata flags from the game, once it
 * is set: kp_ui_sound_flags); PlaySoundInternal 0x49e4e0 (unit: a game unit or 0) with PlaySound 0x49e740 and
 * PlaySoundAtVolume 0x49e780 (percent of the effects volume, through VOLT); the preload list 0x49e3f0 (NULL frees
 * it); StopAllSounds 0x49eca0; the plays and stops for the mixer and the calls made, since the last take. */
void kp_ui_sound_init(KpUi *ui, int device);
void kp_ui_sound_flags(KpUi *ui);
int kp_ui_play_sound_internal(KpUi *ui, uint32_t id, int32_t attenuation, int32_t pan, int64_t unit);
int kp_ui_play_sound(KpUi *ui, uint32_t id);
/* PlayUiClickSound 0x49e460: sound 15 from its own buffer (0x6a61cc, no channel's), which the host does not start
 * again while it sounds (GetStatus playing: nothing). */
void kp_ui_play_click(KpUi *ui);
int kp_ui_play_sound_at_volume(KpUi *ui, uint32_t id, int32_t percent, int32_t pan, int64_t unit);
int32_t kp_ui_attenuation(const KpUi *ui, int32_t percent);
void kp_ui_preload(KpUi *ui, const uint16_t *list, int count);
void kp_ui_stop_sounds(KpUi *ui);
/* A trigger's WAV (its map string) streamed, and the streams stopped. */
void kp_ui_stream(KpUi *ui, uint16_t string);
/* PlayStreamedSfx 0x49e7c0: sfxdata's file of id streamed as PlayStreamedSoundFile does. */
void kp_ui_stream_sfx(KpUi *ui, uint16_t id);
void kp_ui_stop_streams(KpUi *ui);
size_t kp_ui_take_sound_commands(KpUi *ui, KpUiSoundCommand *out, size_t capacity);
size_t kp_ui_take_sound_calls(KpUi *ui, KpUiSoundCall *out, size_t capacity);
/* The game's sounds and the units' answers (kp_ui_voice.c): PlaySoundAtUnit 0x446940 (enable: the option bits or 1;
 * returns whether it played), PlaySoundAtPosition 0x446a20, a talking request after a voice (its length from the
 * sound), PlayUnitYesSound 0x446120, SelectUnitsLocally 0x49cf80's voice (PlayUnitSelectSound 0x446c30 of the unit
 * SelectionSoundPrefers 0x49c140 picks) and TickSoundCooldowns 0x446ff0. */
int kp_ui_sound_at_unit(KpUi *ui, uint32_t sfx, int64_t unit, uint32_t enable, int32_t min_volume);
int kp_ui_sound_at_position(KpUi *ui, uint32_t sfx, int32_t x, int32_t y, uint32_t enable, int32_t min_volume);
void kp_ui_voice_talk(KpUi *ui, int64_t unit, uint32_t sfx, int ping, uint8_t colour);
void kp_ui_yes_sound(KpUi *ui, int64_t unit);
void kp_ui_selection_sound(KpUi *ui, const int64_t *units, int n);
void kp_ui_tick_sounds(KpUi *ui);
/* The advisor's voices and the errors with sounds: the advisor's playback (no option, no position), ShowErrorWithSound
 * 0x4461f0, ShowErrorWithRaceBuzz 0x446760, ShowWorkerPlacementError 0x446450 (string -1: PlayPlacementErrorVoice
 * 0x446570; base 0x9f and 0x8d) and PlayBuildingPlacedSound 0x446e90. */
int kp_ui_advisor_sound(KpUi *ui, uint32_t id);
void kp_ui_error_sound(KpUi *ui, int64_t player, uint32_t sound, uint32_t string);
void kp_ui_error_buzz(KpUi *ui, int64_t unit, uint32_t string, int64_t player);
void kp_ui_worker_voice(KpUi *ui, int64_t unit, uint32_t base, int32_t string);
void kp_ui_placed_sound(KpUi *ui, int64_t type);
/* InitSoundState 0x446800 at the game's start (the game set): the answers' state and the local race's preload list. */
void kp_ui_sound_start_game(KpUi *ui);
/* The game's sound events (KP_EVENT_SOUND, _SCREEN, _UNIT, _UNIT_ATTACKED, the quiet mode, the messages' sounds). */
void kp_ui_sound_event(KpUi *ui, int64_t kind, int64_t a, int64_t b, int64_t c);
/* 1 (and forgotten) when the interface played this game event already inside its own call to the game. */
int kp_ui_sound_played(KpUi *ui, int64_t kind, int64_t a, int64_t b, int64_t c);
/* The music (kp_ui_music.c): MUSI and MUSL (kp_ui_new_data loads them),
 * PlayMusicTrack 0x46ef10, StopMusicFadeOut 0x46f040, the quiet mode, SetMusicVolume 0x46f170 (hundredths of a
 * decibel), the fade-in timer and PollMusicEnd (kp_ui_music_tick at ui->now, every frame) and a game's first track. */
void kp_ui_music_tables(KpUi *ui, const uint8_t *musi, size_t size);
void kp_ui_music_lengths(KpUi *ui, const uint8_t *musl, size_t size);
void kp_ui_music_play(KpUi *ui, uint16_t track);
void kp_ui_music_stop(KpUi *ui);
/* Not the original's (its CD has the tracks from the start or never): the tracks' files came after the interface began
 * (the web's music group; their lengths given again by kp_ui_music_lengths), so the track asked for meanwhile starts. */
void kp_ui_music_again(KpUi *ui);
/* The music option's attenuation (hundredths of a decibel, -10000 silent): the volume of a host's own soundtrack (the
 * cinematics'). */
int32_t kp_ui_music_level(const KpUi *ui);
void kp_ui_music_close(KpUi *ui);
/* ToggleLeaderboardExpanded 0x4a6260 (command 40053): the leaderboard's other rows (kp_ui_hud.c). */
void kp_ui_toggle_leaderboard(KpUi *ui);
void kp_ui_music_quiet(KpUi *ui, int quiet);
void kp_ui_music_volume(KpUi *ui, int32_t volume);
void kp_ui_music_tick(KpUi *ui);
void kp_ui_music_start_game(KpUi *ui);
/* VOLT's entry k (clamped), the attenuation of k percent of full volume. */
int32_t kp_ui_attenuation_at(const KpUi *ui, int32_t k);
/* The tooltip (kp_ui_tooltip.c): InitTooltip 0x419220, HideTooltip 0x4191d0, ShowTooltipText 0x418f60 (the box at
 * (x, y), kept on the screen), RenderCommandTooltip 0x4a0a30's frame (the text, the caller's extra lines growing its
 * extent {l, t, r, b}, the box's bottom left at (x, bottom_y), kept left of the screen's edge), PresentFrame
 * 0x4c5360's invalidation of the layer, and the box shown (NULL hidden). */
void kp_ui_tooltip_init(KpUi *ui);
void kp_ui_tooltip_hide(KpUi *ui);
void kp_ui_tooltip_text(KpUi *ui, int32_t x, int32_t y, const uint8_t *text);
void kp_ui_tooltip_over(KpUi *ui, int32_t x, int32_t bottom_y, const uint8_t *text,
	void (*extra)(KpUi *ui, int16_t rect[4]));
void kp_ui_tooltip_invalidate(KpUi *ui);
const KpUiSurface *kp_ui_tooltip(KpUi *ui, int32_t *x, int32_t *y, int32_t *w, int32_t *h);
/* The invalid region's rectangles as PaintDialogLayer 0x4c4d90 gets them from Storm (SRgnGetRectsf 529: the ORed
 * rectangles cut, merged once and sorted by bottom, then left), inclusive, at most KP_UI_REGION - 1. */
int kp_ui_region(const KpUi *ui, int16_t out[KP_UI_REGION][4]);
/* PresentFrame 0x4c5360's dialog layer (PaintDialogLayer 0x4c4d90): the invalid region (InvalidateControl 0x4c4ae0,
 * AddDirtyRect 0x4c5490) as banded rectangles; per rectangle, the visible dialogs from the bottom draw themselves and
 * their visible children that overlap it, clipped to it (CollectPaintTargets 0x4c4910, DrawControlClipped
 * 0x4c51c0), a dialog's open combo boxes (KP_UI_DROPPED) after its others with their rectangles; the region is then
 * emptied. Returns the number of draw calls. */
int kp_ui_present(KpUi *ui);
/* The dialogs that reach the screen, in BlitDialogToScreen 0x4c5630's order: the visible ones from the open list's
 * head to its tail, each blitted over the ones before it at its own place (the chat room's map preview over the room);
 * the nested ones (popups) are composited into another's bitmap by kp_ui_present. The layer after d (-1: the first);
 * -1 after the last. */
int32_t kp_ui_screen_layer(const KpUi *ui, int32_t d);
/* The glue's screen among those layers: the last that covers the whole 640 x 480 screen (its margins widen it, its
 * place is the screen's), else the last; -1 none. */
int32_t kp_ui_glue_screen(const KpUi *ui);
/* The default procedures of a control type (the tables 0x4f10f8, 0x4f1148). */
KpUiInteract kp_ui_type_interact(int type);
KpUiDraw kp_ui_type_draw(int type);
/* The stock drawing helpers the panels' own draw procedures use (kp_ui_draw.c). */
void kp_ui_draw_theme_frame(KpUi *ui, int frame, int32_t x, int32_t y, const int16_t clip[4], uint32_t flags);
void kp_ui_draw_control_text(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t *clip, uint8_t format);
void kp_ui_update_focus(KpUi *ui, KpUiControl *c);
/* FocusControl 0x4c2730. */
void kp_ui_focus_control(KpUi *ui, int32_t c);
void kp_ui_blit_opaque(KpUi *ui, int32_t x, int32_t y, const uint8_t *pixels, int32_t w, int32_t h,
	const int16_t src[4]);

/* ResolveUiColours 0x4cccb0: the 26 UI colours (0x6d2368) as the nearest entries of a palette (768 bytes RGB) that are
 * not colour-cycled (cycled: 256 flags, 0x66fd20; NULL none). */
void kp_ui_resolve_colours(KpUi *ui, const uint8_t *rgb, const uint8_t *cycled);
/* FindNearestStaticColor 0x4666c0: the entry of a palette (768 bytes RGB) nearest (r, g, b), from 1 up (the first of
 * equals), leaving out the cycled entries (256 flags; NULL none). */
uint8_t kp_ui_nearest_colour(const uint8_t *rgb, const uint8_t *cycled, int32_t r, int32_t g, int32_t b);
/* GetTblString 0x4c13b0: id 0 -> NULL, an id past the count -> "", else the entry (NUL-terminated). */
const uint8_t *kp_ui_tbl(const KpUi *ui, int table, uint32_t id);

/* ShowControl 0x4c2890, HideControl 0x4c22f0, SetControlVisible 0x4c2900, MarkControlDirty 0x4c2840. */
void kp_ui_show_control(KpUi *ui, int32_t control);
void kp_ui_hide_control(KpUi *ui, int32_t control);
void kp_ui_set_visible(KpUi *ui, int32_t control, int show);
void kp_ui_mark_dirty(KpUi *ui, int32_t control);
/* MarkDirtyAndInvalidate 0x4c2270: dirty, and its rectangle invalidated even when it was dirty already. */
void kp_ui_mark_invalid(KpUi *ui, int32_t control);
/* SetControlText 0x4c2820: the control's text, then MarkControlDirty (its rectangle repainted under the new text). */
void kp_ui_set_control_text(KpUi *ui, int32_t control, const uint8_t *text);
/* BindInteractProcedures 0x4c25b0: child ID k gets table[k - 1] (the original does not check the bound). */
void kp_ui_bind_interacts(KpUi *ui, int32_t dialog, const KpUiInteract *table, int count);
/* The timer callbacks: kp_ui_callback gives fn's number for kp_ui_set_timer (0 when the table is full); kp_ui_tick
 * runs the due timers at tick now (RunUiTimers 0x4c5a20): a callback with its owner, else the owner's user event 8
 * with the timer's ID. Returns the number fired. */
int kp_ui_callback(KpUi *ui, KpUiCallback fn);
int kp_ui_tick(KpUi *ui, uint32_t now);
/* Draws a frame of a raw-bitmap GRP (the dialog GRPs, icons.grp) at (x, y) of the target: BlitBitmapTransparent
 * 0x4cf530 (index 0 transparent) or BlitOpaque 0x4ce720 of the source rectangle src (NULL: the whole frame). Returns
 * the frame's size in w, h (GetGrpFrameBitmap 0x4cfda0), or -1 for a missing GRP. */
int kp_ui_grp_bitmap(const uint8_t *grp, size_t size, int frame, int32_t *w, int32_t *h, const uint8_t **pixels);
void kp_ui_blit_transparent(KpUi *ui, int32_t x, int32_t y, const uint8_t *pixels, int32_t w, int32_t h,
	const int16_t src[4]);
/* DrawGrpFrameRemapped 0x405e1e: an RLE frame of a unit-style GRP (cmdicons.grp, wirefram.grp, ...) at (x, y) of the
 * target, crop {left, top, width, height}, every opaque pixel through ui->remap (0x501021); a frame at or past the
 * count is frame 0 (GetGrpFrame 0x463bd0). Pixels outside the target are not written (the original does not clip). */
void kp_ui_draw_grp_rle(KpUi *ui, int32_t x, int32_t y, const uint8_t *grp, size_t size, int frame, const int32_t crop[4]);
/* GetGrpFrame 0x463bd0: the frame's width and height (frame 0 past the count); -1 for a missing GRP. */
int kp_ui_grp_frame_size(const uint8_t *grp, size_t size, int frame, int32_t *w, int32_t *h);
/* DrawThreePartBar 0x4c43e0 with the theme's GRP: the left cap, the middle pieces and the right cap of frames f, f + 1,
 * f + 2 at (x, y), the clip's right edge at its left + total. BlitBitmapClipped 0x4c3c70 of a bitmap from (sx, sy)
 * into the inclusive rectangle, the mode from the flags (0x2000 index 0 transparent, 0x40000 translucent). */
void kp_ui_three_part_bar(KpUi *ui, int32_t x, int32_t y, int32_t total, int32_t piece, int frame,
	const int16_t clip[4], uint32_t flags);
/* GetGrpFrameInfo 0x4cf570 of a dialog GRP (frames stored whole): the frame's pixels and size; -1 for a bad GRP. */
int kp_ui_dialog_grp_frame(const uint8_t *grp, size_t size, int frame, const uint8_t **pixels, int32_t *w, int32_t *h);
void kp_ui_blit_clipped(KpUi *ui, const uint8_t *pixels, int32_t w, int32_t h, int32_t sx, int32_t sy,
	const int16_t rect[4], uint32_t flags);
/* FillRect 0x4ce9c0 with colour 0x6d0c50 = colour (clipped to the target). */
void kp_ui_fill_rect(KpUi *ui, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t colour);

/* --- the console (status.cpp, statmisc.cpp; atlas P36, P37) --- */

/* LoadConsoleBitmap 0x4a7e20: the console art of race 0 Zerg, 1 Terran, 2 Protoss, 3 a replay's. */
int kp_ui_load_console(KpUi *ui, int race);
/* The interface's race 0x5264c2 (kp_local_race: the seat's own, or Terran in a replay); the art whose letter a replay
 * turns to 'n' (console, statbtn, conover) asks w->replay itself. */
int kp_ui_local_race(const KpUi *ui);
/* console.kpd (kept by the caller): the pieces the console is composed from on other screens; -1 when it is not one
 * (the console stays the original's). */
int kp_ui_set_console_art(KpUi *ui, const uint8_t *data, size_t size);
/* CaptureConsoleBackground 0x4a7c40: the control's image = the console art under it, its size from +0x36/+0x38. */
void kp_ui_capture_console(KpUi *ui, int32_t control);
/* CreateMenuButtonDialog 0x4a6590 (stat_f10.bin with MenuDialogInteract 0x4a63e0): the dialog's index or -1. */
int32_t kp_ui_create_menu_button(KpUi *ui);
/* SetUserWordAndFlags 0x46c820: wUser from the tiled buttons' art table 0x508ba0[index], the flags ORed in. */
void kp_ui_set_user_word(KpUiControl *c, int index, uint32_t flags);
/* MenuButtonProc 0x46c7d0: an in-game menu's button (tiled art; its activation goes to the parent with its ID). */
int kp_ui_menu_button_proc(KpUi *ui, KpUiControl *c, KpUiEvent *e);
/* The in-game menus (kp_ui_gamemenu.c): the menu to open (OpenGameMenu 0x47b300, OpenHelpMenu 0x47b320,
 * OpenOptionsMenu 0x47b340, OpenQuitMissionMenu 0x47b380, OpenQuitMenu 0x47b360). */
enum { KP_UI_GAME_MENU, KP_UI_GAME_MENU_HELP, KP_UI_GAME_MENU_OPTIONS, KP_UI_GAME_MENU_QUIT_MISSION, KP_UI_GAME_MENU_QUIT,
	KP_UI_GAME_MENU_SAVE, KP_UI_GAME_MENU_LOAD };
void kp_ui_game_menu(KpUi *ui, int which);
/* The options dialogs (kp_ui_options.c): OpenSoundOptions 0x49ed20, OpenSpeedOptions 0x49f060, OpenVideoOptions
 * 0x4be5c0; ApplyVolumeOptions 0x49ea60. */
enum { KP_UI_OPTIONS_SPEED = 1, KP_UI_OPTIONS_SOUND, KP_UI_OPTIONS_VIDEO, KP_UI_OPTIONS_TIPS, KP_UI_OPTIONS_TIPS_AUTOMATIC,
	KP_UI_OPTIONS_NETWORK, KP_UI_OPTIONS_HOTKEYS };
void kp_ui_options_dialog(KpUi *ui, int which);
/* What the options dialogs share: the frame, the buttons' art and the snapshot at a dialog's creation, its destruction,
 * and its answer (OK keeps section, any other puts the snapshot back) with the way back to the options menu. */
void kp_ui_options_created(KpUi *ui, int32_t dialog);
int kp_ui_options_destroyed(KpUi *ui, KpUiControl *d, KpUiEvent *e);
void kp_ui_options_closed(KpUi *ui, int32_t dialog, uint32_t section);
/* The hotkeys dialog's procedure (kp_ui_hotkey_dialog.c) and whether the options menu offers it (a host with a
 * keyboard). */
int kp_ui_hotkey_proc(KpUi *ui, KpUiControl *d, KpUiEvent *e);
int kp_ui_hotkeys_offered(const KpUi *ui);
/* The hotkeys dialog's IDs (koprulu\hotkeys.bin): the layouts' and the races' option buttons, the units' list, the
 * card's nine buttons, the card's other pages, the first command without a key, the defaults, the two lines, the hidden
 * texts of the second. */
#define KP_HOTKEY_ID_LAYOUTS 10      /* + KP_UI_LAYOUT_* */
#define KP_HOTKEY_ID_RACES 20        /* + the race */
#define KP_HOTKEY_ID_UNITS 30
#define KP_HOTKEY_ID_CELLS 40        /* + the cell 0..8 */
#define KP_HOTKEY_ID_MORE 50
#define KP_HOTKEY_ID_FIND 51
#define KP_HOTKEY_ID_DEFAULTS 52
#define KP_HOTKEY_ID_COMMAND 60
#define KP_HOTKEY_ID_MESSAGE 61
#define KP_HOTKEY_ID_TEXTS 70
enum {
	KP_HOTKEY_TEXT_STANDARD,          /* + KP_UI_LAYOUT_*: what the layout is */
	KP_HOTKEY_TEXT_GRID, KP_HOTKEY_TEXT_WASD, KP_HOTKEY_TEXT_CUSTOM,
	KP_HOTKEY_TEXT_PRESS,             /* a command waits for its letter */
	KP_HOTKEY_TEXT_TAKEN,             /* "%s has no key now" */
	KP_HOTKEY_TEXT_CHOOSE,            /* a command pressed in another layout than the custom one */
	KP_HOTKEY_TEXT_GRID_US,           /* GRID's and WASD's where the letters are a US keyboard's (key_labels_us) */
	KP_HOTKEY_TEXT_WASD_US,
	KP_HOTKEY_TEXTS
};
/* The window went full screen or left it, whatever asked for it: the video options' value, which an open options dialog's
 * Cancel keeps and an open video dialog's check box shows. */
void kp_ui_video_fullscreen(KpUi *ui, int on);
/* The save and load dialogs (kp_ui_saveload.c): OpenSaveGameDialog 0x49b0b0 / OpenLoadGameDialog 0x49af50 (load =
 * 1); the wait box of SaveGameFile 0x498d20 around the host's save. */
void kp_ui_save_dialog(KpUi *ui, int load);
/* IsLowestActivePlayer 0x477800 (a single player: 1) and IsSaveCooldownOver 0x49add0 (a network game's 120 s after the
 * last save command; a single player: 1): the save's gates the game menu and the save dialog share. */
int kp_ui_lowest_active(const KpUi *ui);
int kp_ui_save_cooled(const KpUi *ui);
/* DeleteSaveFile 0x498b30: the host deletes the save's file (ui->delete_save) and the list loses the name; 0 when the
 * file stays (the list keeps it). */
int kp_ui_delete_save(KpUi *ui, const char *name);
void kp_ui_saving(KpUi *ui, const char *name);
/* A load the host could not make after check_save let it through (the save's state does not fit the mission's game):
 * the in-game message box with KP_UI_GLUALL_SAVE_DAMAGED (Koprulu's). */
void kp_ui_load_failed(KpUi *ui);
/* IsInvalidFileName 0x408300: 1 when name (limit bytes at most) is not a file name the game takes: unterminated, a
 * control byte, a character of network.tbl string 17 (without / and \ when allow_path) after a drive prefix, an
 * empty name, or a DOS device name (0x5025b8) before its first dot. */
int kp_ui_invalid_file_name(KpUi *ui, const char *name, size_t limit, int allow_path);
/* MenuButtonActivateProc 0x46c7a0: the activation goes to the parent with the control's ID as the result. */
int kp_ui_menu_button_activate_proc(KpUi *ui, KpUiControl *c, KpUiEvent *e);
void kp_ui_apply_volumes(KpUi *ui);
/* SetPortraitMode 0x4a6e90: 0 none, 1 still, 2 animated (the shown portrait again). */
void kp_ui_portrait_set_mode(KpUi *ui, uint32_t mode);
/* PauseGame 0x47cbb0 / UnpauseGame 0x47cc10 of a single player's game (kp_core's KP_PAUSED, the trigger pause's). */
void kp_ui_pause_game(KpUi *ui);
void kp_ui_unpause_game(KpUi *ui, int discount);
/* The game paused by kp_core (a trigger's Pause Game, the result): PauseGame's tick (0x675180) taken at its event. */
void kp_ui_game_paused(KpUi *ui);

/* --- the in-game console over a game (kp_ui_hud.c; plan phase 9B) --- */

/* CreateStatusUi 0x4a7d80 for the game's local player: the console art, the resource dialog, the menu button ...;
 * the game must outlive the interface (or kp_ui_hud_create(ui, NULL, NULL) detaches it). create_ticks (NULL, or
 * KP_UI_HUD_DIALOGS ticks, 0 for ui->now) give each dialog's creation tick, as the oracle's log has them. Returns 0
 * or -1. */
int kp_ui_hud_create(KpUi *ui, struct KpGame *game, const uint32_t *create_ticks);
/* FreeConsoleUi 0x4a7bc0: the console's dialogs destroyed, the game detached (EndGame's part). */
void kp_ui_hud_free(KpUi *ui);
/* Whether dialog d is one of the console's dialogs (FreeConsoleUi 0x4a7bc0's list). */
int kp_ui_is_console_dialog(KpUi *ui, int32_t d);
/* The console's work after a game frame (UpdateStatusUi 0x4a7ee0 and the selection's refreshes 0x4a7b60). */
void kp_ui_hud_frame(KpUi *ui);
/* The portrait (kp_ui_portrait.c): LoadPortraitData 0x4a6a40, UpdatePortraitForSelection 0x4a7420, and RequestUnitTalking 0x4a7200 (duration in ms, 0 with a sound id
 * below 1144: the sound's own length in whole seconds, TalkingDurationPending 0x4a7190; ping: the last event's screen
 * position, the unit's minimap blink in colour (a tblink row) and a ping at its sprite). */
int kp_ui_portrait_create(KpUi *ui);
void kp_ui_portrait_frame(KpUi *ui);
void kp_ui_portrait_talk(KpUi *ui, int64_t unit, uint32_t duration, int ping, uint8_t colour, uint32_t sound);
/* ShowTriggerPortrait 0x4a7320 (a unit type's portrait talking for duration ms; x -1 or the speaker's position for the
 * last event's screen), HideTriggerPortrait 0x4a73e0 (the Escape skip), and whether a trigger portrait's time ran out
 * since the last call, or the camera pan arrived (the wait is the caller's to release: kp_trigger_release_wait). */
void kp_ui_portrait_trigger(KpUi *ui, int64_t type, int32_t x, int32_t y, uint32_t duration);
void kp_ui_portrait_trigger_stop(KpUi *ui);
int kp_ui_take_release(KpUi *ui);
/* A sound's cached duration in ms (0x49da70:
 * u32(data length * 1000) / nAvgBytesPerSec; 0 for a sound the native parser rejected). */
uint32_t kp_ui_sound_duration(const KpUi *ui, uint32_t sound);
/* SVid over a movie of portraits.kpd (kp_ui_portrait.c): Begin (0, -1 for a missing file or a target, target_w x
 * target_h, that is not the movie's size; NULL: the decoder's own pixels), ContinueSingle at now (ms; returns 0 when
 * the movie ended, *updated when a frame was decoded), End. */
int kp_ui_video_begin(KpUi *ui, KpUiVideo *v, const KpUiFile *file, uint8_t *target, int32_t target_w, int32_t target_h);
int kp_ui_video_continue(KpUiVideo *v, int force, int *updated, uint32_t now);
/* SVidPlayBegin with the 2x zoom of flag 0x200 in scanline mode into target (target_w x target_h: -1 unless it is the
 * movie's 2w x 2h). */
int kp_ui_video_begin_zoomed(KpUi *ui, KpUiVideo *v, const KpUiFile *file, uint8_t *target, int32_t target_w,
	int32_t target_h);
/* The clock of a glue movie's continuation: the oracle's next scripted tick, else ui->now. */
uint32_t kp_ui_video_clock(KpUi *ui);
void kp_ui_video_end(KpUiVideo *v);
/* The HD interface (ADR 0013 R4e): surface s, the movie's bitmap, as a whole an image of the movie's frame shown
 * (its HD portrait's frame); nothing while the log is off or no frame was shown. */
void kp_ui_video_image(KpUi *ui, const KpUiVideo *v, KpUiSurface *s);
/* The HD interface: a movie's frame (v's file and frame shown) drawn over rect of t (a flic button's overlay; with src
 * keyed: not where src's pixel from sx, sy is 0), its whole frame at item (x, y, w, h), as an image of the movie: an
 * HD picture drawn over it later draws its art over the movie's pixels (the glue's movies stay SD, no HD art); the
 * images under it lose those pixels. Without a file, the pixels are no image's (kp_ui_image_erase). */
void kp_ui_image_movie(KpUi *ui, const KpUiVideo *v, const KpUiSurface *t, const int32_t item[4], const int32_t rect[4],
	const KpUiSurface *src, int32_t sx, int32_t sy);
/* The loaded colour row (game\tunit.pcx's, game\tminimap.pcx's) each player row 0..11 draws: the map's colour slots
 * (COLR, 8 bytes, or NULL; ApplyColorSlotPermutation 0x41d5d0 while the map loads), then the game's colours (0x5264fc,
 * 8, or NULL: 0..7; ApplyColorAssignmentToRows 0x41d690 after the map's load). A slot or colour past the rows keeps
 * the row (the original reads past its tables). */
void kp_ui_colour_rows(const uint8_t *colour_slots, const int64_t *colours, uint8_t rows[12]);
/* MapPlayerColor 0x41d560: the colour of player p, 0x5264fc[p] for p 0..7 (the interface's game's), else p. */
int kp_ui_map_colour(const KpUi *ui, int64_t p);
/* The minimap (kp_ui_minimap.c): its data (the bytes must outlive the interface: the tileset's MMNI, its palette
 * (768 RGB bytes) and cycled flags (256), dark.pcx (32 x 256), the map's colour slots and the game's colours as
 * kp_ui_colour_rows takes them, over game\tminimap.pcx), then InitMinimap 0x46e260 (0 or -1) and a ping (0x46e8f0: map
 * pixels, a tblink row). */
int kp_ui_set_minimap(KpUi *ui, const uint8_t *mmni, size_t mmni_size, const uint8_t *rgb, const uint8_t *cycled,
	const uint8_t *dark, const uint8_t *colour_slots, const int64_t *colours);
/* The minimap's colour mode 2 (Shift+Tab, 0x671a88) draws the game view's sprites in the viewer's, the allies' and the
 * others' colours (SetDrawColor 0x41d740): the player row a draw colour of player p is (p in the other modes), and the
 * rows of the players 0..KP_UI_PLAYER_ROWS - 1 for the host's world (0: not in mode 2, rows untouched). */
#define KP_UI_PLAYER_ROWS 12
int kp_ui_player_row(KpUi *ui, int64_t p);
int kp_ui_team_rows(KpUi *ui, uint8_t rows[KP_UI_PLAYER_ROWS]);
int kp_ui_minimap_create(KpUi *ui);
/* The minimap of the game that replaced the one it showed (a load): the view's tile and no pings (InitMinimap 0x46e260),
 * the terrain built and the image drawn again (MinimapImageInit 0x46d7e0). */
void kp_ui_minimap_reset(KpUi *ui);
/* The chat room's map preview (OpenMinimapPreview 0x46eb60: rez\minimappreview.bin, its image hidden until the cursor is
 * over Map Preview) and its close (FreeMinimap 0x46e1a0). */
int32_t kp_ui_minimap_preview_open(KpUi *ui);
void kp_ui_minimap_preview_close(KpUi *ui, int32_t dialog);
/* InitMinimap 0x46e260 of a preview world under the preview dialog: the image laid out by the map's size
 * (LayoutMinimap 0x46d850), the tileset's colours as the glue palette's nearest (FindNearestStaticColor 0x4666c0), the
 * terrain whole (the preview world has no fog) and the neutral players' boxes; the image shows once ShowLobbyControls
 * shows it. 0, or -1 (no image control, out of memory). */
int kp_ui_minimap_preview_world(KpUi *ui, int32_t dialog, const KpUiPreview *p);
/* The resource panel's animated values from 0 (CreateResourceDialog 0x4a78f0), as a console made anew starts them. */
void kp_ui_resources_reset(KpUi *ui);
void kp_ui_minimap_ping(KpUi *ui, uint32_t x, uint32_t y, uint8_t colour_row);
/* The active ping nearest the minimap dialog's point (x, y) (the dialog's coordinates, as its events have them) within
 * radius pixels of its centre: its event's point on the map; 0 none (phase 10's tap on a ping; reads only). */
int kp_ui_minimap_ping_near(const KpUi *ui, int32_t x, int32_t y, int32_t radius, int32_t *map_x, int32_t *map_y);
/* The text lines (kp_ui_lines.c): ResetTextLines 0x46ae30 (0 or -1: the layer), AddTextLines 0x46ab40 (expiry: a
 * tick; flag 1 a trigger's text), SetErrorLine 0x46ae70, ClearTriggerTextLines 0x46aef0, ExpireTextLines 0x46afb0 (at
 * ui->now), and the layer as DrawTextLines 0x46acd0 draws it (index 0 transparent; NULL before the reset). */
int kp_ui_lines_reset(KpUi *ui);
void kp_ui_lines_add(KpUi *ui, const uint8_t *text, uint8_t colour, uint32_t expiry, uint8_t flag);
void kp_ui_error_line(KpUi *ui, const uint8_t *text);
/* DisplayTimedMessage 0x46ac90: the text (NULL: none) in colour 3 for ms (0: 7000), then sound 23. */
void kp_ui_timed_message(KpUi *ui, const uint8_t *text, uint32_t ms);
/* The name in player p's record (0x6726c8 + 0x0b): the setup's, else for a computer, rescuable or neutral slot
 * AssignDefaultComputerPlayerNames 0x4074a0's ("" none). */
const uint8_t *kp_ui_record_name(KpUi *ui, int64_t p);
/* A network game's chat choices past the slots (0x529040, msgfltr.bin's): everyone, the allies */
#define KP_UI_CHAT_EVERYONE 8
#define KP_UI_CHAT_ALLIES 9
/* GetForceName 0x4b2bf0: network.tbl's "Team 1".."Team 4" of a force (its low byte), "" when the table has none. */
const uint8_t *kp_ui_force_name(KpUi *ui, int64_t force);
/* A table string formatted as the original's SStrVPrintf with a text and two numbers: %s the text, %d and %u the numbers
 * (x, then y), %c the next number as a byte, %%; anything else is copied. A table string is never a printf format: a
 * translation's or a mod's may hold any conversion. out holds at most size - 1 bytes and a 0. */
void kp_ui_format(char *out, size_t size, const uint8_t *format, const uint8_t *text, int64_t x, int64_t y);
void kp_ui_lines_clear_trigger(KpUi *ui);
void kp_ui_lines_expire(KpUi *ui);
const KpUiSurface *kp_ui_lines_layer(KpUi *ui);
/* A game event (KP_EVENT_*, kp_game.h) for the interface at ui->now: the error line (ERROR: a stat_txt id;
 * NETWORK_TEXT: a network.tbl id, DisplayChatMessage 0x46a860 from sender -1), the system and trigger texts
 * (DisplaySystemMessage 0x46b070 of a unit that could not be placed, DisplayTriggerText 0x46aec0), the trigger
 * portraits (ShowTriggerPortrait 0x4a7320), the skip's ending of both and the trigger pings (AddMinimapPing 0x46e8f0);
 * other kinds are not the interface's (yet). */
void kp_ui_game_event(KpUi *ui, int64_t kind, int64_t a, int64_t b, int64_t c, const char *text);
/* GetUnitTypeName 0x428ce0: the map's name of a unit type, else its stat_txt name ("" past the types). */
const uint8_t *kp_ui_unit_type_name(KpUi *ui, int64_t t);
/* The cursor (cur.cpp; atlas P13 0x43e410..0x43e7b0; kp_ui_cursor.c): SetCursorGrp 0x43e5e0 by id (the animation
 * goes on from its counter), AnimateCursor 0x43e410 at ui->now (a frame every 100 ms), and the frame as DrawCursor
 * 0x43e490 draws it: w * h indices (0 transparent) into out (capacity bytes) and its place relative to the mouse
 * (dx, dy: the frame's offsets less 63). Returns 0, or -1 hidden or without a cursor GRP or room. */
void kp_ui_cursor_set(KpUi *ui, uint16_t id);
/* SetCursorGrp 0x43e5e0 with the glue theme's arrow.grp (LoadGlueCursors 0x4584e0): its indices are the theme's
 * palette's, so the cursor keeps its colours on every glue screen. A new cursor id, or the game's console, drops it. */
void kp_ui_cursor_set_theme(KpUi *ui, int theme);
/* The theme's directory name under glue\ (PalMm .. PalNl), NULL for a theme out of range. */
const char *kp_ui_glue_theme_dir(int theme);
/* UpdateCursor 0x43ea40 (the game loop's): the edge scroll's cursor (GetEdgeScrollCursorId 0x43e7b0 at the system
 * cursor's position cursor_x, cursor_y) or the pointer's (GetPointerCursorId 0x43e6d0 with GetUnitHoverCursorId
 * 0x43ea90 at the last event's), then AnimateCursor. */
void kp_ui_cursor_update(KpUi *ui, int32_t cursor_x, int32_t cursor_y);
/* The pointer's cursor alone (no edge scroll: a finger aiming at the screen's edge), then AnimateCursor. */
void kp_ui_pointer_update(KpUi *ui);
void kp_ui_cursor_animate(KpUi *ui);
/* What a touch of the game view at its point (x, y) does (phase 10, not the original's: ADR 0014; 0 is a panel's, the
 * host's answer): select (a unit of the local player's under it, or none of the player's selected), order (the
 * player's units selected), aim (a target is being chosen), place (a building's placement is), ghost (the point is on
 * the placement's footprint as the preview shows it now). Reads only. */
enum { KP_UI_TOUCH_PANEL, KP_UI_TOUCH_SELECT, KP_UI_TOUCH_ORDER, KP_UI_TOUCH_AIM, KP_UI_TOUCH_PLACE, KP_UI_TOUCH_GHOST };
int kp_ui_touch_target(KpUi *ui, int32_t x, int32_t y);
/* The touch pad (phase 10, ADR 0014 point 4; ours, not the original's): a column of buttons drawn into s (index 0
 * where no button is) in the game's font, with the outline of the tooltip's box and a fill of the translucent dialogs'
 * blend colour (kp_ui_canvas_translucent); buttons[0..count) top first (KP_UI_PAD_*: a group 0..9, Shift, the groups'
 * toggle), each bw x bh, gap pixels apart; pressed (or -1), shift (KP_UI_PAD_SHIFT_*; locked: a third outline) and the
 * toggle while open lit, a group in held (kp_ui_groups_held) brighter than an empty one. */
#define KP_UI_PAD_GROUPS 10 /* the control groups 1-9 and 0 (the keys' digits) */
#define KP_UI_PAD_BUTTONS 12
#define KP_UI_PAD_SHIFT KP_UI_PAD_GROUPS
#define KP_UI_PAD_TOGGLE (KP_UI_PAD_GROUPS + 1)
/* The digit of pad button b (0..9), its group. */
#define KP_UI_PAD_GROUP(b) (((b) + 1) % KP_UI_PAD_GROUPS)
/* The pad's Shift: off, the next click's (a tap) or locked until a tap (a long press). */
enum { KP_UI_PAD_SHIFT_OFF, KP_UI_PAD_SHIFT_ONCE, KP_UI_PAD_SHIFT_LOCKED };
void kp_ui_touch_pad(KpUi *ui, KpUiSurface *s, int32_t bw, int32_t bh, int32_t gap, const int *buttons, int count,
	int pressed, int shift, int open, uint32_t held);
/* The seat's groups with units in them (bit n: group n), each a group whose recall selects a unit
 * (kp_ui_group_held: a live, shown unit of the player's; a group keeps its units' refs after they die). */
uint32_t kp_ui_groups_held(const KpUi *ui);
int kp_ui_group_held(const KpUi *ui, int group);
/* The dialog framework's pieces the glue uses: UpdateHover 0x4c1c20, SchedulePressRelease 0x4c3570, the controls'
 * sound hook (event 0 over, 1 click), EndDialog 0x4c2b50 (the result already in ui->result). */
void kp_ui_update_hover(KpUi *ui, int32_t dialog, const KpUiEvent *e);
void kp_ui_schedule_press(KpUi *ui, int32_t c);
void kp_ui_ui_sound(KpUi *ui, int event);
void kp_ui_close_dialog(KpUi *ui, int32_t dialog);
/* The modeless dialogs over the game and the result dialogs (kp_ui_result.c): OpenModelessDialog 0x46ecc0 (the
 * dialog, -1 when its BIN is missing), CloseModelessDialog 0x46ec70, ModelessDialogDefaultProc 0x46eda0, the
 * in-game dialogs' DrawDialogTileFrame 0x47bb70 and SetDialogBorderColor 0x47bd40, and ShowDefeatDialog 0x4bcf80 /
 * ShowVictoryDialog 0x4bcff0 of a KP_EVENT_GAME_RESULT (2 defeat, 3 victory, 5 draw); the answer leaves
 * ui->game_exit. */
int32_t kp_ui_open_modeless(KpUi *ui, const char *bin, KpUiInteract proc);
void kp_ui_close_modeless(KpUi *ui, int destroy);
int kp_ui_modeless_default(KpUi *ui, KpUiControl *d, KpUiEvent *e);
void kp_ui_tile_frame(KpUi *ui, int32_t dialog);
void kp_ui_border_colour(KpUi *ui, int32_t dialog);
/* DrawDialogTileFrame 0x47bb70 with the GRP its caller names (EDX; nothing drawn without one), and the glue's
 * translucent frame (SaveReplayDialogInit 0x480db0, InitMessageBox 0x47aec0 over the glue): flags 0x2040000, frame 4's
 * pixel (0, 0) of dlgs\tile.grp (0x47bd70's, whichever GRP drew the frame) blending at 80 % in set B
 * (SetSingleColourEffect 0x4ca820(0x50, pixel, 1)). */
void kp_ui_tile_frame_grp(KpUi *ui, int32_t dialog, const KpUiFile *grp);
void kp_ui_glue_border_colour(KpUi *ui, int32_t dialog);
/* RunOkBox 0x47acd0 / RunOkCancelBox 0x47ad70 over the glue (EDX 1, the frame's GRP named): bin's dialog modal over
 * the screen with text, its frame grp's; done(result) once it ends. The dialog, -1 when its BIN is missing. */
int32_t kp_ui_glue_box(KpUi *ui, const char *text, const char *bin, const KpUiFile *grp, KpUiModalDone done);
/* UpdateDeleteButton 0x49b360: a dialog's Delete (ID 3) enabled with a selected row of list; and the save names' key
 * filter (SaveNameEditKeyFilter 0x49b260, SaveReplayNameKeyFilter 0x480ac0): network.tbl 17's characters dropped, at
 * most 27 characters, no leading space, OK (-2) enabled with a text, a typed name clears the list's (ID 1) selection. */
void kp_ui_update_delete_button(KpUi *ui, int32_t dialog, int32_t list);
int kp_ui_save_name_key(KpUi *ui, KpUiControl *c, KpUiEvent *e);
int32_t kp_ui_show_result(KpUi *ui, int result);
/* EndGame 0x443db0's interface part, after the host saw ui->game_exit. */
void kp_ui_end_game(KpUi *ui);
/* The score screen (kp_ui_score.c): RunScoreScreen 0x461940 over the data (its dialog, -1 when its files are missing;
 * the glue state 14..19 and the music are the score directory's), the data of a finished game (the local player's
 * name; elapsed: the seconds from its start to its end, less the paused seconds the interface took off), whether the
 * dialog was answered (OK: ui->result 7) and the release. */
int32_t kp_ui_score_open(KpUi *ui, const KpUiScoreData *data);
/* GetReplayElapsedSeconds 0x480d70: the header speed's frame time by the frame, a 32-bit product. */
uint32_t kp_ui_replay_seconds(const struct KpGame *g);
void kp_ui_score_data(KpUi *ui, struct KpGame *g, int result, const char *player_name, uint32_t elapsed,
	KpUiScoreData *out);
int kp_ui_score_glue_state(const KpUi *ui);
/* SaveReplayButtonProc 0x4620c0's success: the score screen's Save Replay relabelled (gluAll 0xb1) and disabled. */
void kp_ui_score_replay_saved(KpUi *ui);
/* The save-replay dialog (kp_ui_replay_save.c, replay.cpp 0x480900..0x481450): RunSaveReplayDialog 0x4809d0 over the
 * score screen, its frame the local race's (0 Zerg, 1 Terran, 2 Protoss) and the result's (the dialog, -1 when it
 * cannot open); a list_replays host's answer, one file's name (AddReplayNameToList 0x481300 behind
 * EnumerateReplayFiles 0x4803d0's rules); and the frame's GRP, glue\pal<r><d|v>\tile.grp of background 0..5 (0x508e3c:
 * the defeats' Zerg, Terran, Protoss, then the victories'), made from dlgs\tile.grp (grp, size bytes) into out
 * (its size, 0 when grp is no GRP or out too small). */
int32_t kp_ui_replay_save_open(KpUi *ui, int race, int victory);
void kp_ui_replay_listed(KpUi *ui, const char *file);
size_t kp_ui_glue_tile_grp(const uint8_t *grp, size_t size, int background, uint8_t *out, size_t out_size);
/* AssignDefaultComputerPlayerNames 0x4074a0's name of slot p (0..7) of the given colour (0x5264fc[p]), type and race:
 * the network.tbl string of the race and colour for the types 1, 3, 4 and 7, NULL for the others and for player 2 in
 * the campaign missions 15 and 17 (its first byte cleared). */
const char *kp_ui_default_player_name(KpUi *ui, int expansion, int64_t mission, int p, int colour, int type, int race);
/* The glue's loop (kp_ui_menus.c): the screen of a glue state (0 main menu, 5 login, 6 and 22 the campaign menus, 13
 * load; its dialog, or -1 for a state the host runs: the ready rooms, the score); once its modal run ended
 * kp_ui_menus_poll returns 1 with menus.state the next state and menus.action the host's work. */
int32_t kp_ui_menus_enter(KpUi *ui, int state);
int kp_ui_menus_poll(KpUi *ui);
/* The glue's Win32 timer of the main window (kp_ui_tick, after the UI timers): Create Game's deferred information
 * (DeferredPreviewTimer 0x45d1e0, 100 ms after PreviewMapEntry 0x45b970). */
void kp_ui_menus_tick(KpUi *ui);
/* ParseMissionWarpNumber 0x4bbb60: a "5" or "5b" after a campaign's warp prefix as the row's mission (*mission), 1 or 0;
 * SetPendingGlueMission 0x457e10 records it for the glue's next entry (kp_ui_menus_enter). */
int kp_ui_warp_mission(KpUi *ui, const char *text, int race, int base, int expansion, uint16_t *mission);
void kp_ui_set_pending_mission(KpUi *ui, uint16_t mission, int race, int expansion);
void kp_ui_menus_free(KpUi *ui);
/* Whether the main menu offers its Language: more than one language installed for the text or for the speech. */
int kp_ui_languages_offered(const KpUi *ui);
/* The host's answer to import_file: refusal 0 lists the folder again with file (the copy's name in it) selected;
 * else the gluAll text that refuses the picked file, in an Ok popup. Nothing when neither Load Replay nor Play Custom
 * is open. */
void kp_ui_file_imported(KpUi *ui, const char *file, uint16_t refusal);
/* Why the game the load or Load Replay screen's Ok chose did not start (gluAll's string): the screen entered next shows
 * it in an OK popup once its slides end (Koprulu's: the original checks what it can before it starts). */
void kp_ui_menus_refused(KpUi *ui, uint16_t gluall);
/* ReportNetError 0x474a00 offline between screens (ShowNetErrorMessage 0x474a70 with no dialog active defers it,
 * StoreDeferredNetError 0x4748d0): network.tbl's string index (1-based) shown in an OK popup by the next glue screen,
 * 100 ms after it is activated (ActivateGlueScreen 0x4579b0's timer, FlushDeferredNetError 0x474980). */
void kp_ui_menus_net_error(KpUi *ui, uint16_t network);
/* ReportNetError 0x474a00's screens for a report of the network game (the game's own report, which left Storm's game
 * and set its latch when fatal):
 *   - ShowNetErrorMessage 0x474a70: in a game (in_game) with a dialog open (the console) the report shows at once
 *     with ShowFatalErrorDialog 0x43ec00 (kp_ui_fatal_open), whose end asks for a fatal report's exits below; with no
 *     dialog open, or in a game whose fatal dialog cannot open, it is deferred with its detail (StoreDeferredNetError
 *     0x4748d0); otherwise it shows at once over the screen: network.tbl's string index and the detail in
 *     rez\gluPOkSplit.bin (ShowGlueMessageBox2 0x456fb0 -> 0x460100), or the string alone in rez\gluPOk.bin. The
 *     original's black-screen byte 0x50f0f0, which defers a report too, belongs to its DirectDraw fade (none here);
 *   - fatal: in a game RequestGameExit 0x444e00(4) (ui->game_exit), then RequestGlueExit 0x457cf0 (glue state 25):
 *     once no popup is open (the original's popup is modal and returns before the exit), GlueExitHook 0x458440 closes
 *     the glue's screen with result -1 and the main menu follows (kp_ui_menus_glue_exit); a race ready room waiting for
 *     its players answers 100 (PollBriefingReady 0x461120). */
void kp_ui_menus_net_report(KpUi *ui, uint16_t network, const char *detail, int fatal, int in_game);
/* Whether a fatal network report asked for the glue's exit (glue state 25) that no screen has taken yet; take: it is
 * taken (the host's main menu follows a game or a ready room the report ended). */
int kp_ui_menus_glue_exit(KpUi *ui, int take);
/* The answer of the lookup KpUiNet.set_address began (its -1): found, the address popup ends as its Ok; not found, its
 * label says so and Ok and the edit work again. 1 when the popup waited for it, 0 when it no longer did (its Cancel):
 * the host then drops the address. */
int kp_ui_menus_address_found(KpUi *ui, int found);
/* The answer of the join KpUiNet.join began (its -1): joined, the screen ends as its Ok (the chat room follows); not
 * joined (the host reported why), the screen takes input again with Ok disabled. 1 when the screen waited for it, 0
 * when it no longer did (it closed): the host then leaves the game it joined. */
int kp_ui_menus_join_done(KpUi *ui, int joined);
/* SetGlueStateFromProvider 0x457e50: the glue state a network game's ready room or score screen goes back to, by the
 * provider (Battle.net 4, a modem 20, the cable 21, the LAN's IPX, AppleTalk and UDP 10, any other the main menu 0). */
int kp_ui_menus_provider_state(const KpUi *ui);
/* FlushDeferredNetError 0x474980: the deferred report shown as ShowNetErrorMessage 0x474a70 shows one (with its detail
 * in rez\gluPOkSplit.bin), then none (the glue's timer). */
void kp_ui_menus_flush_net_error(KpUi *ui);
/* CreateCampaignMissionGame 0x4bb6c0's draws of the glue's generator (FillProgramInfo 0x46f330's key and name): the
 * host's, once a mission history's cinematic row leads to a mission. */
void kp_ui_menus_mission_draws(KpUi *ui);
/* The glue screens' shared steps for the screens of other files (kp_ui_menus.c): a state's screen run modally (prepare:
 * the step between LoadDialog and the run, NULL none), EndGlueScreen 0x457b50 with the next state and the host's work,
 * the popups (ShowOkPopup 0x460230, ShowOkCancelPopup 0x460330, CloseGluePopup 0x45fd20) and DecodeSpawnResources
 * 0x4635d0's draws of the font key (decodes of them). */
int32_t kp_ui_menus_open(KpUi *ui, const char *bin, KpUiInteract proc, KpUiModalDone done,
	void (*prepare)(KpUi *ui, int32_t dialog));
void kp_ui_menus_end(KpUi *ui, int next, int action);
void kp_ui_menus_ok_popup(KpUi *ui, const uint8_t *text, KpUiModalDone done);
void kp_ui_menus_ok_cancel_popup(KpUi *ui, const uint8_t *text, KpUiModalDone done);
void kp_ui_menus_close_popup(KpUi *ui);
void kp_ui_menus_key_draws(KpUi *ui, int decodes);
/* FormatLobbyGameDescription 0x450ef0's and ShowGameDetails 0x459310's texts of a game's template (UTF-8, each of
 * KP_UI_GAME_DETAIL bytes): its name (FindTemplateName 0x447a40), its label with ':' (FindTemplateLabel 0x447ac0) and its
 * subtype (FormatTemplateSubtype 0x447bb0; total: the players Top vs Bottom divides); a replay's label empty and its
 * subtype gluAll "Replay". 1, or 0 when no template has the type (the texts empty). */
int kp_ui_game_texts(KpUi *ui, uint8_t type, uint8_t sub, uint16_t subtype, uint32_t total, int replay, uint8_t *name,
	uint8_t *label, uint8_t *subtext);
/* The chat room (glue state 3, kp_ui_lobby.c): its screen (RunLobbyScreen 0x451470; it ends with KP_UI_MENU_NETWORK
 * when the game starts, in a race ready room's state 7..9 when a Use Map Settings game briefs first: the host opens the
 * room over the game, kp_ui_ready_room_open) and its idle pass (LobbyUpdate 0x450d80, while it polls, a popup over it or not: the host
 * calls it each frame, the oracle at the run's idle events and turns). The network glue's calls into it (the
 * KpNetGame hooks): AppendLobbyChatLine 0x451140 of a formatted line (KP_UI_CHAT_*), RequestLobbyRefresh 0x451790,
 * RequestLobbyPasswordRefresh 0x451780, SetLobbyLeaveReason 0x4506b0 (the reasons 0 booted .. 9 the map's
 * authentication: the room closes with its text at the next pass), SetSlotDownloadPercent 0x4523a0 of a Storm ID,
 * StartLobbyCountdown 0x47a160's display (seconds 5) and StopLobbyCountdown 0x47a210 (-1), OnLobbySwapSlots
 * 0x471150's closing of the two slots' open drop-downs, LockLobbySlotsThunk 0x451770 (the countdown's lock). kp_ui_lobby_tick is the countdown's Win32 timer
 * (LobbyCountdownTimerProc 0x47a1a0, kp_ui_menus_tick). */
int32_t kp_ui_lobby_open(KpUi *ui);
void kp_ui_lobby_idle(KpUi *ui);
void kp_ui_lobby_line(KpUi *ui, int kind, const char *text);
void kp_ui_lobby_refresh(KpUi *ui);
void kp_ui_lobby_password_refresh(KpUi *ui);
void kp_ui_lobby_leave(KpUi *ui, int reason);
void kp_ui_lobby_download(KpUi *ui, int storm, int pct);
void kp_ui_lobby_countdown(KpUi *ui, int seconds);
void kp_ui_lobby_tick(KpUi *ui);
void kp_ui_lobby_swap(KpUi *ui, int a, int b);
void kp_ui_lobby_lock(KpUi *ui);
/* RunModal 0x4c35c0 of a loaded dialog with its procedure (every capture released first); done(result) runs once the
 * dialog is destroyed. */
int32_t kp_ui_modal(KpUi *ui, const char *bin, KpUiInteract proc, KpUiModalDone done);
void kp_ui_modal_destroyed(KpUi *ui, int32_t dialog);
/* The open modal runs (a handler that may open one compares the count around the call). */
int kp_ui_modal_count(const KpUi *ui);
/* The rest of the handler that opened the topmost modal run (the original's code after its RunModal returns):
 * then(ui, control) runs at the run's end, after its continuation. */
void kp_ui_modal_then(KpUi *ui, KpUiCallback then, int32_t control);
/* CenterGlueDialog 0x46c8a0 at a dialog's RECENTRE (its right and bottom still its size): on the 640x480 screen. */
void kp_ui_centre_glue_dialog(KpUiControl *d);
/* RunUiTimers 0x4c5a20's callbacks (kp_ui_tick) and the resumption of a pass a modal loop interrupted. */
void kp_ui_resume_pass(KpUi *ui);
void kp_ui_score_free(KpUi *ui);
/* The list boxes (kp_ui_list.c): ListBoxProc 0x4c6480 and DrawListBox 0x4c6740 (the stock type 12), AddListItem
 * 0x4c61d0 (the index or 0xff), InsertListItem 0x4c6a70, DeleteListItem 0x4c6f60, ClearList 0x4c6ef0, SelectListItem
 * 0x4c7250, SetListRedraw 0x4c7230, GetListSelection 0x4c6890. An item keeps a pointer to its text, or with the flag
 * KP_UI_LIST_OWNED a copy of its own: a text that moves or changes while its row stays needs it. */
#define KP_UI_LIST_OWNED 0x10
int kp_ui_list_proc(KpUi *ui, KpUiControl *c, KpUiEvent *e);
void kp_ui_list_draw(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4]);
/* The combo boxes over the same items (type 13): ComboBoxProc 0x4c63b0 (the left button's press drops the list open,
 * its release closes it with the hovered row selected) and DrawComboBox 0x4c6700 (the field, then the open list, which
 * the paint pass draws after its siblings: flag KP_UI_DROPPED). */
int kp_ui_combo_proc(KpUi *ui, KpUiControl *c, KpUiEvent *e);
void kp_ui_combo_draw(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4]);
int kp_ui_list_add(KpUi *ui, int32_t list, const uint8_t *text, uint8_t flags);
void kp_ui_list_insert(KpUi *ui, int32_t list, int index, const uint8_t *text, uint8_t flags);
void kp_ui_list_delete(KpUi *ui, int32_t list, int index);
void kp_ui_list_clear(KpUi *ui, int32_t list);
void kp_ui_list_select(KpUi *ui, int32_t list, int index);
void kp_ui_list_redraw(KpUi *ui, int32_t list, int on);
int kp_ui_list_selection(const KpUi *ui, int32_t list);
int kp_ui_list_count(const KpUi *ui, int32_t list);
/* GetListItemText 0x4c6850 ("" outside the items). */
const uint8_t *kp_ui_list_text(const KpUi *ui, int32_t list, int index);
void kp_ui_list_set_data(KpUi *ui, int32_t list, int index, uint32_t data);
uint32_t kp_ui_list_data(const KpUi *ui, int32_t list, int index);
void kp_ui_list_free(KpUiControl *c);
/* A list's first row shown (+0x4d) and its rows' height (0: no list). */
int kp_ui_list_top(const KpUi *ui, int32_t list);
int32_t kp_ui_list_row_height(const KpUi *ui, int32_t list);
/* Not the original's (ADR 0011 point 5): the list box a wheel or a finger scrolls at the point (the dialogs'
 * coordinates). The topmost shown dialog that holds the point, or takes every mouse event (KP_UI_CONSUMED), decides: its
 * list that takes events and whose rows do not fit (its scroll bar shown), under the point; with anywhere, else its only
 * such list. -1: none. */
int32_t kp_ui_scroll_list_at(const KpUi *ui, int32_t x, int32_t y, int anywhere);
/* The mouse wheel at the point (the dialogs' coordinates): rows > 0 away from the user, < 0 toward. Each row is the
 * original's wheel event (WM_MOUSEWHEEL in MainWindowProc 0x43f600, DispatchMouseWheel 0x43f5b0: type 17 away, 18
 * toward, the point in the parameter as its lParam, no cursor), which the login's and the Load Replay's dialogs give
 * their list's scroll bar (codes 15, 16: a row up or down). Not the original's (ADR 0011 point 5): an event no dialog
 * takes scrolls the list kp_ui_scroll_list_at(anywhere) finds, as its bar's codes 15 and 16 (the missions' history, the
 * saves, the help list ignore the wheel in the original). */
void kp_ui_wheel(KpUi *ui, int rows, int32_t x, int32_t y);
/* The scroll bars and sliders (kp_ui_scrollbar.c): ScrollBarProc 0x4c9630, the draw procedures 0x4c8d10 / 0x4c9060,
 * GetScrollPos 0x4c9920, SetScrollPos 0x4c9ae0, SetScrollRange 0x4c9b20, SetScrollSteps 0x4c9ad0, the callback. */
int kp_ui_scrollbar_proc(KpUi *ui, KpUiControl *c, KpUiEvent *e);
void kp_ui_scrollbar_draw(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4]);
int16_t kp_ui_scrollbar_pos(KpUiControl *c);
void kp_ui_scrollbar_set_pos(KpUi *ui, int32_t bar, int32_t value);
void kp_ui_scrollbar_set_range(KpUi *ui, int32_t bar, int32_t min, int32_t max);
void kp_ui_scrollbar_set_steps(KpUi *ui, int32_t bar, uint8_t page, uint8_t tick);
void kp_ui_scrollbar_set_callback(KpUi *ui, int32_t bar, KpUiScrollChanged changed);
void kp_ui_scrollbar_free(KpUiControl *c);
/* CreateScrollBar 0x4c9580 of a tall list, linked after it (its index, -1 when the pool is full). */
int32_t kp_ui_create_scroll_bar(KpUi *ui, int32_t list);
/* CancelDragBox 0x4bccc0: an active drag box ends and the game's input handlers are installed again. */
void kp_ui_cancel_drag_box(KpUi *ui);
/* OnCaptureChanged 0x43f450: the window lost the mouse (the focus went) with a button down: the buttons are up and the
 * game's input procedures are installed again (InstallGameInputHandlers 0x448dd0: a drag box ends), outside a game
 * none (ResetInputHandlers 0x43f330). */
void kp_ui_capture_changed(KpUi *ui);
/* MainWindowProc 0x43f600's WM_ACTIVATEAPP: the application's activity (0x66fd24; UpdateMapScroll 0x49bf10 stands
 * while inactive) and the key bytes cleared, the held keys' releases never coming. The game's frames go on: plan D8
 * keeps a desktop game running without the focus (kp_session.h's clock). */
void kp_ui_set_active(KpUi *ui, int active);
/* The blends (kp_ui_effects.c): InitEffects' level of a percentage, SetEffectPalette 0x4ca660 (0 or -1), a pixel's
 * blend at a level, BlitWithEffect 0x4ca110's modes (KP_UI_BLIT_*) and DrawTextWithOpacity 0x4ca290's colour row. */
int kp_ui_effect_level(uint32_t percent);
int kp_ui_effects_palette(KpUi *ui, const uint8_t *palette);
/* InitEffects 0x4ca420 with a descriptor: every slot of the levels given is rebuilt (weight = its level) without the
 * excluded entries (256 flags, NULL none). 0 or -1. */
int kp_ui_effects_descriptor(KpUi *ui, const uint8_t *palette, const uint8_t *excluded, const uint8_t *levels,
	int level_count);
/* StartDialogPaletteEffect 0x47bca0 over the game's palette (768 bytes RGB) and its colour-cycled entries (256 flags):
 * 60 % without the cycled entries, and the dialogs' effect percentages (0x4c4d50) 60, 60, 60; effects.steady of the
 * palette. */
int kp_ui_game_effects(KpUi *ui, const uint8_t *rgb, const uint8_t *cycled);
/* A single-colour set's blend row (256 bytes): the result over each destination index. */
void kp_ui_effect_row(const KpUi *ui, int set, uint8_t out[256]);
void kp_ui_effects_free(KpUi *ui);
uint8_t kp_ui_blend(const KpUi *ui, int level, uint8_t src, uint8_t dst);
/* BlitSingleColourBlend 0x4ca9b0 of a pixel with set 0 (A) or 1 (B): 0 keeps dst, the set's colour blends into dst at
 * the set's level, any other colour is copied. */
uint8_t kp_ui_single_colour(const KpUi *ui, int set, uint8_t src, uint8_t dst);
void kp_ui_blit_effect(const KpUi *ui, uint8_t *dst, int32_t dst_pitch, const uint8_t *src, int32_t src_pitch,
	int32_t w, int32_t h, int mode, uint32_t percent);
void kp_ui_text_opacity_row(const KpUi *ui, uint8_t out[8], const uint8_t row[8], const uint8_t base[8],
	uint32_t percent);
/* The flic buttons (kp_ui_flc.c): FlcButtonProc 0x4c82f0, the text button's 0x4c83b0, FlcAnimationProc 0x4c82b0,
 * StartDialogFlcTimers 0x4c84f0, StopDialogFlcTimers 0x4c84c0. */
int kp_ui_flc_button_proc(KpUi *ui, KpUiControl *c, KpUiEvent *e);
void kp_ui_flc_draw_button(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4]); /* 0x4c8150 */
int kp_ui_text_button_proc(KpUi *ui, KpUiControl *c, KpUiEvent *e);
int kp_ui_flc_animation_proc(KpUi *ui, KpUiControl *c, KpUiEvent *e);
void kp_ui_flc_start_timers(KpUi *ui, int32_t dialog);
/* AdvanceFlicButton 0x4c89b0: a flic button's clips continued, its glow faded (timer 0x48's callback). */
void kp_ui_flc_advance(KpUi *ui, int32_t owner);
void kp_ui_flc_stop_timers(KpUi *ui, int32_t dialog);
/* The glue (kp_ui_glue.c): its state at kp_ui_new_data, InitGlueDialog 0x457f00 (procedures by control ID, the theme index
 * of the twelve), ReleaseGlueDialog 0x458380, ActivateGlueScreen 0x4579b0, EndGlueScreen 0x457b50, the slides
 * StartGlueSlideIn 0x458100 ({ID, direction} pairs, the delay in ms) and SlideOutGlueDialog 0x457a40, LoadGlueSounds
 * 0x458740, the 50 ms timer 0x4574f0, the palette on screen (R, G, B, 0 x 256) and the serial of its changes. */
void kp_ui_glue_init(KpUi *ui);
void kp_ui_glue_free(KpUi *ui);
void kp_ui_glue_init_dialog(KpUi *ui, int32_t dialog, const KpUiInteract *procs, int count, int theme);
void kp_ui_glue_release_dialog(KpUi *ui, int32_t dialog);
void kp_ui_glue_activate(KpUi *ui, int32_t dialog, int theme);
void kp_ui_glue_end(KpUi *ui, int next_theme);
void kp_ui_glue_slide_in(KpUi *ui, int32_t dialog, const uint16_t *table, int count, uint16_t delay);
void kp_ui_glue_slide_out(KpUi *ui, int32_t dialog);
/* SlideGlueControl 0x4583c0: entry `index` of the last slide-in's table slides in (1) or out (0) again. */
void kp_ui_glue_slide_control(KpUi *ui, int32_t dialog, int index, int in);
/* The menus' CRT rand 0x4d14d4 (logged for the oracle). */
uint32_t kp_ui_glue_rand(KpUi *ui);
void kp_ui_glue_sounds(KpUi *ui);
void kp_ui_glue_cursor_tick(KpUi *ui, int32_t owner);
const uint8_t *kp_ui_glue_palette(KpUi *ui, uint32_t *serial);
/* The ready rooms (kp_ui_briefing.c): RunTerranReadyRoom 0x461420 and its twins up to the dialog over the game the
 * room briefs (ui->game: its briefing list, strings and objectives; race 0 zerg, 1 terran, 2 protoss), the idle
 * event's PollBriefingReady 0x461120, the VM's record of an action for the oracle, and the release. The result is
 * ui->result once the dialog closed (101 start, 14 cancel, 19 skip). */
int kp_ui_ready_room_open(KpUi *ui, int race);
/* The room after its establishing text closed: its dialog, -1 while the text runs (also the room's dialog once open). */
int32_t kp_ui_ready_room_continue(KpUi *ui);
/* The room's run once its dialog closed, by ui->result: but for Start (101) and Skip Tutorial (19), the room's music
 * stopped and the title's again (0x460ee0), so the menus after it have their music. */
void kp_ui_ready_room_end(KpUi *ui);
void kp_ui_ready_room_idle(KpUi *ui);
/* One network turn step of the room (0x476c00 from PollBriefingReady; the idle event's every 250 ms). */
void kp_ui_ready_room_turn(KpUi *ui);
void kp_ui_brief_log(KpUi *ui, int64_t record, int index, int type, int result);
void kp_ui_ready_room_free(KpUi *ui);
/* The credits screens (kp_ui_credits.c): RunCreditsScreen 0x415010 of rez\<name>.txt up to its dialog (the dialog
 * closes itself at the script's end or Escape: ui->credits.done), the establishing (finale = 0) or finale text's name
 * of a mission key (ShowMissionEstablishingText 0x414f70, ShowMissionFinaleText 0x414fc0; NULL none), the release. */
int32_t kp_ui_credits_open(KpUi *ui, const char *name);
/* Show Credits (RunGameCredits 0x414e70): the credits music, the remake's pages (n0madic, Anthropic Claude), then the
 * game's crdt_exp and crdt_lst scripts, in one screen; the dialog's number or -1. */
int32_t kp_ui_credits_game_open(KpUi *ui);
/* The end of Show Credits once ui->credits.done: the dialog destroyed, the music stopped, 1; 0 while it runs. */
int kp_ui_credits_game_close(KpUi *ui);
/* The campaign's epilog (RunCampaignEpilog 0x414ef0): its music (track 9) and the expansion's text (epilogX) or the
 * original's (epilog), then in a screen of their own its credits: the remake's pages, then the expansion's crdt_exp or
 * the original's crdt_lst. An Escape in the text goes on to the credits (the original does not ask the aborted flag),
 * one in the credits ends them; a missing text, its credits at once. The dialog's number or -1. */
int32_t kp_ui_credits_epilog_open(KpUi *ui, int expansion);
/* Each frame of the epilog: the credits once the text ended; 1 once they ended (the dialog destroyed, the music
 * stopped), 0 while it runs. */
int kp_ui_credits_epilog_close(KpUi *ui);
#define KP_UI_ESTABLISHING_NAME 64
/* The establishing (or the finale's) text file of a mission key, written to name; NULL when the table has none. */
const char *kp_ui_establishing_text(KpUi *ui, uint16_t mission, int finale, char name[KP_UI_ESTABLISHING_NAME]);
/* The text a game's mission key shows (ShowMissionEstablishingText 0x414f70, finale: ShowMissionFinaleText 0x414fc0):
 * its table's name, only offline, without the noglues cheat in the game's cheats and for a nonzero key; NULL none. */
const char *kp_ui_mission_text(KpUi *ui, const struct KpGame *game, int64_t mission, int finale,
	char name[KP_UI_ESTABLISHING_NAME]);
/* A credits screen's end that leaves the music to its caller (the establishing and finale texts): its dialog and
 * script released. */
void kp_ui_credits_end(KpUi *ui);
void kp_ui_credits_free(KpUi *ui);
/* The title screen (kp_ui_title.c). CreateTitleScreen 0x4b5570: rez\titledlg.bin over glue\title\title.pcx with its
 * palette, tFont.pcx's colour rows, the title's music, the cursor hidden, the loading text shown and its 500 ms
 * blink (TitleBlinkTimer 0x4b55d0, while the application is active); the dialog's number or -1 (a part missing).
 * The original keeps it while the start loads and through RunGlueLoop 0x457510's Sleep (KP_UI_GLUE_SLEEP_MS, no
 * timer runs there); DestroyTitleDialog 0x4b55b0 then destroys it (its timer and bitmaps) before the main menu. */
#define KP_UI_TITLE_MUSIC 22
#define KP_UI_TITLE_BLINK_TIMER 1 /* the loading text's timer (InitTitleLoadingText 0x4b5300) */
#define KP_UI_GLUE_SLEEP_MS 1500
int32_t kp_ui_title_open(KpUi *ui);
void kp_ui_title_close(KpUi *ui);
/* IsTitleScreenOpen 0x4b5540. */
int kp_ui_title_is_open(const KpUi *ui);
/* The title's own memory at kp_ui_free, after the controls (an open title's dialog is not destroyed). */
void kp_ui_title_free(KpUi *ui);
/* The portrait's pieces the briefing shares (kp_ui_portrait.c): ResolveUnitPortrait 0x4a65d0 and the movie of a
 * portdata row's variant (NULL when absent). */
uint16_t kp_ui_resolve_portrait(KpUi *ui, int64_t type);
const KpUiFile *kp_ui_portrait_movie(KpUi *ui, uint32_t row, int talking, int variant);
/* The video trace's entry of a path (SVidPlayBegin's name, for the oracle). */
void kp_ui_video_trace(KpUi *ui, const char *path, size_t len);
/* A portrait variant's movie name from an existing variant of its row and kind (its digit replaced), for the trace of
 * a missing file: 0, or -1 when the kind has no movie at all. */
int kp_ui_portrait_movie_name(KpUi *ui, uint32_t row, int talking, int variant, char *out, size_t size);
int kp_ui_cursor_frame(KpUi *ui, uint8_t *out, size_t capacity, int32_t *w, int32_t *h, int32_t *dx, int32_t *dy);
/* The frame kp_ui_cursor_frame would draw as a key (the cursor's glue theme << 32 | its id << 16 | the frame's index;
 * another key, another frame), or -1 hidden or without a cursor GRP. */
int64_t kp_ui_cursor_key(KpUi *ui);
/* The command card's button conditions (kp_ui_conditions.c; atlas P35 0x49f410..0x4a0490, the replay's 0x480ea0..
 * 0x480f90): the condition at the original's address with its value (the record's condition value, low byte as CL)
 * for the player (EDX, 0x508d50) and the status unit (the stack argument); it reads the console's selection
 * (ui->hud.selection, selection_count, status_unit). Returns 0 hidden, < 0 disabled (the requirement evaluators leave
 * their error in the game's KP_REQUIREMENT_ERROR, 0x6be654), > 0 enabled. */
int kp_ui_button_condition(KpUi *ui, uint32_t address, uint8_t value, int64_t player, int64_t status_unit);
/* Whether a button of the condition is a lifted building's only, whose other buttons are hidden then. */
int kp_ui_condition_lifted(uint32_t address);
/* --- the command card's keys (kp_ui_hotkeys.c) --- */
/* A set of buttons: its count and first record of KP_UI_BUTTON_RECORD bytes (u16 the cell 1..9, u16 the icon, u32 the
 * condition, u32 the action, u16 its values, u16 the string, u16 the disabled one's); NULL past the sets. */
#define KP_UI_BUTTON_RECORD 20
const uint8_t *kp_ui_button_set(const KpUi *ui, uint16_t set, uint16_t *linked, int *count);
uint16_t kp_ui_button_command(const uint8_t *record);
/* The key of a command in the string's language: a letter 'a'..'z', KP_UI_KEY_ESCAPE, 0 none. */
int kp_ui_command_default(const KpUi *ui, uint16_t command);
/* The key of the button at cell 1..9 that has the command, in the layout: the character the card matches, 0 none. */
int kp_ui_command_key(const KpUi *ui, const KpUiKeyLayout *l, uint16_t command, int cell);
/* Whether the player gave the command its key in the layout (another command's default key does not reach it). */
int kp_ui_command_own(const KpUiKeyLayout *l, uint16_t command);
/* The letter a character stands for on the card: its own, or in a layout by the place the US letter of its key. */
int kp_ui_layout_letter(const KpUi *ui, const KpUiKeyLayout *l, uint16_t code);
/* The capital letter the player sees on the layout's key. */
char kp_ui_layout_label(const KpUi *ui, const KpUiKeyLayout *l, int key);
/* The command's text for the button at the cell: its string's, or, when the layout has another key than the string
 * shows, the string without its marked letter and the key after its first line, written into buf. */
const uint8_t *kp_ui_command_text(const KpUi *ui, const KpUiKeyLayout *l, uint16_t command, int cell, char *buf,
	size_t size);
/* The custom layout's command gets the letter. The commands on a card with it that had the letter have no key then
 * (KP_UI_KEY_NONE), unless both have it by default; returns how many, the first in *lost. */
int kp_ui_layout_bind(const KpUi *ui, KpUiKeyLayout *l, uint16_t command, int letter, uint16_t *lost);
/* The first line of the command's text without its colours and a key named after it, into buf: what follows the line. */
const uint8_t *kp_ui_command_name(const KpUi *ui, uint16_t command, char *buf, size_t size);
/* The first command without a key, 0 none. */
uint16_t kp_ui_layout_unbound(const KpUiKeyLayout *l);
/* The command card (kp_ui_card.c): InitCommandCard 0x4a0f20 (0 or -1), RefreshCommandCard 0x4a1760 (UpdateStatusUi's,
 * each frame) and SetCommandCardOverride 0x4a11e0 (a forced set: 229 targeting, 230 placement, the build menus,
 * 228 none). The button actions (kp_ui_actions.c; atlas P27 0x47c310..0x47ca50): the action at the original's address
 * with the button's value and the Shift flag; BeginTargeting 0x4b28b0, FinishTargeting 0x4b2850 (the order for a
 * click: the unit's, the ground's or the fogged unit's), CancelTargeting 0x4b2900 and StartPlacement 0x47d3a0. */
int kp_ui_card_create(KpUi *ui);
/* The progress bars of the status panel and the command card (0x4a1c70, 0x4a0920): a draw procedure. */
void kp_ui_draw_progress(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4]);
void kp_ui_card_refresh(KpUi *ui);
void kp_ui_card_modes(KpUi *ui); /* ComputeCommandCardModes 0x4a18d0 */
void kp_ui_card_override(KpUi *ui, uint16_t set);
/* A command's button drawn w x h at x, y of the target (DrawCommandButton 0x4a0c00): the race's background and the icon
 * of cmdicons.grp (state KP_UI_FACE_*). */
enum { KP_UI_FACE_NORMAL, KP_UI_FACE_DISABLED, KP_UI_FACE_LIT };
void kp_ui_draw_command(KpUi *ui, int32_t x, int32_t y, int32_t w, int32_t h, uint16_t icon, int state, int pressed);
/* UpdateCommandTooltip 0x4a1240 for the card's control c (-1 none) and HideCommandTooltip 0x4a0ef0. */
void kp_ui_card_tooltip(KpUi *ui, int32_t c);
void kp_ui_card_hide_tooltip(KpUi *ui);
void kp_ui_button_action(KpUi *ui, uint32_t address, uint16_t value, uint8_t shift);
void kp_ui_begin_targeting(KpUi *ui, uint8_t unit_order, uint8_t ground_order, uint8_t fog_order);
uint8_t kp_ui_finish_targeting(KpUi *ui, int64_t unit, uint16_t fog_type);
void kp_ui_cancel_targeting(KpUi *ui);
void kp_ui_start_placement(KpUi *ui, uint8_t order, uint16_t type);
/* EndPlacement 0x47d300(0, 0, 1) when the placement is active. */
void kp_ui_end_placement(KpUi *ui);
/* The game ended the cursor modes (KP_EVENT_CURSOR_MODES): the placement's handlers, command card and minimap cursor
 * when they are on, and with targeting the targeting (CancelTargetingUi 0x423120). */
void kp_ui_cursor_modes_ended(KpUi *ui, int targeting);
/* The input (kp_ui_input.c): an event of the window procedure (its mouse routines 0x43f480/0x43f520, the mouse move
 * 0x4400d0, the idle event 0x4401c0, keys and characters 0x43f600): the dialogs first (DispatchUiEvent 0x4c2bb0),
 * then the input procedure of its type; the key bytes and the mouse state as the event found them; the game view's
 * origin; InstallGameInputHandlers 0x448dd0 (a mode change); and the commands queued since the last take, one per
 * call (its size, 0 none; the bytes into out). */
int kp_ui_dispatch(KpUi *ui, KpUiEvent *e);
/* SetEditText 0x4c8110: an edit control's text (up to KP_UI_EDIT_SIZE bytes). EnableControl 0x4c2910 /
 * DisableControl 0x4c2280. */
void kp_ui_edit_set_text(KpUi *ui, int32_t control, const uint8_t *text);
/* EditBoxProc 0x4c7880 and DrawEditControl 0x4c3b40 (kp_ui_edit.c): the stock type 8. */
int kp_ui_edit_proc(KpUi *ui, KpUiControl *c, KpUiEvent *e);
void kp_ui_edit_draw(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4]);
void kp_ui_set_enabled(KpUi *ui, int32_t control, int enable);
/* Whether the text is typed into an edit control: one is shown in a shown dialog (the phones show their soft keyboard
 * then). */
int kp_ui_edit_focused(const KpUi *ui);
/* An edit control's text buffer (KP_UI_EDIT_SIZE bytes, its text), taken on first use; NULL with none free. */
uint8_t *kp_ui_edit_buffer(KpUi *ui, int32_t control);
/* An edit box's text inset +0x38 (SaveNameEditProc 0x49b4d0 sets 3). */
void kp_ui_edit_set_margin(KpUi *ui, int32_t control, uint8_t x);
/* An edit box's cursor +0x3e (a byte of its text) and its scroll +0x37 back to the text's start (CopyReplaySelectionToEdit
 * 0x481450 after SetEditText 0x4c8110). */
size_t kp_ui_edit_cursor(KpUi *ui, int32_t control);
void kp_ui_edit_scroll_home(KpUi *ui, int32_t control);
/* SetEditColor 0x4c8100: an edit box's colour style (the mode's high nibble; style 1 is the insert mode). The chat
 * line's clear after its Send (LobbyCommand 0x4509d0): no text, the cursor at its start. */
void kp_ui_edit_set_colour(KpUi *ui, int32_t control, uint8_t style);
void kp_ui_edit_clear(KpUi *ui, int32_t control);
/* HitTestDialog 0x4c2090: the control under the event's cursor, the dialog itself, or -1. */
int32_t kp_ui_hit_test(KpUi *ui, int32_t dialog, const KpUiEvent *e);
/* SetEventCapture 0x4c3370 (control or -1 for an event type), ReleaseControlReferences 0x4c3770 and
 * ReleaseAllCaptures 0x4c2c40 (each held capture's control gets user code 6). */
void kp_ui_set_capture(KpUi *ui, int32_t control, int type);
void kp_ui_release_refs(KpUi *ui, int32_t control);
void kp_ui_release_captures(KpUi *ui);
/* The minimap's orders (kp_ui_input.c): MinimapTargetClick 0x46d3a0 and RightClickOnMinimap 0x47f8d0 at a map point. */
void kp_ui_minimap_target(KpUi *ui, int32_t x, int32_t y);
/* PickUnitAtPoint 0x4bcd00: the unit a click at map (x, y) takes, or 0. */
int64_t kp_ui_pick_unit(KpUi *ui, int32_t x, int32_t y);
void kp_ui_minimap_right_click(KpUi *ui, int32_t x, int32_t y);
/* SelectControlFont 0x4c3660: the font of the control's flags into ui->text. */
void kp_ui_select_control_font(KpUi *ui, const KpUiControl *c);
/* The cheats (the profile's CHEA: the bits a new game keeps, then per cheat its bit of the cheat word 0x5432fc and its
 * lowercase text; the bytes must outlive the interface): 0 or -1. A typed line that is a cheat toggles its bit
 * (ProcessCheatText 0x40dee0 over MatchCheatHash 0x40dc80 and MatchExtraCheatHash 0x40dfa0: the hashed texts are the
 * texts). */
int kp_ui_set_cheats(KpUi *ui, const uint8_t *chea, size_t size);
/* DispatchUiEvent 0x4c2bb0's step 4: the press slots due at ui->now get user code 3; returns their number. */
int kp_ui_press_slots(KpUi *ui);
void kp_ui_input_event(KpUi *ui, KpUiEvent *e);
/* The window's keyboard (kp_ui_keys.c): ACCL's tables (kp_ui_new_data loads them), the active one (KP_UI_ACCEL_*), and a
 * WM_KEYDOWN/WM_KEYUP or WM_CHAR as the message pump and MainWindowProc 0x43f600 take it: an accelerator's command
 * event, else the key bytes and the key or character event (none while a mouse button is held). The modifiers are
 * the key bytes of Shift, Ctrl and Alt, which the keys' own messages keep. kp_ui_window_key returns whether the pump's
 * TranslateMessage follows (the key's WM_CHAR): not for an accelerator's key, nor when a dialog closed while the key
 * was dispatched (0x6ce660, which also ends the pump's pass). */
void kp_ui_load_accelerators(KpUi *ui, const uint8_t *accl, size_t size);
void kp_ui_set_accelerators(KpUi *ui, int table);
int kp_ui_window_key(KpUi *ui, int down, uint16_t vk, int repeat);
void kp_ui_window_char(KpUi *ui, uint16_t code, int repeat);
void kp_ui_set_keys(KpUi *ui, uint8_t shift, uint8_t ctrl, uint8_t alt, uint16_t mouse_state);
void kp_ui_set_screen(KpUi *ui, int32_t x, int32_t y);
/* The game view's size in pixels (default 640 x 400): the view rectangle of the cursor's choice, the placement, the units on
 * screen, the scroll's limits, the minimap's rectangle and the sounds' distance. */
void kp_ui_set_view(KpUi *ui, int32_t w, int32_t h);
/* SetScreenPosition 0x40b450: the view's top-left clamped to the map and aligned to 8 pixels, unless the camera pan
 * holds it; camera_moved when it changed. */
void kp_ui_set_screen_position(KpUi *ui, int32_t x, int32_t y);
/* SetTextboxPrompt 0x4b38c0: the text box's prompt (control 5; NULL none), shown while the text box is closed: the
 * targeting's (network.tbl 0x3f) and the placement's (0x40). */
/* BuildAllyRecipientMask 0x442070: the Storm IDs of the local player's allies (a team game's: of the allied slots'
 * forces' humans), the chat's "to allies". */
uint16_t kp_ui_ally_recipients(const KpUi *ui);
/* DrawPlayerColorListItem 0x441c00: a row's player (the control's user) in its minimap colour, a 12 x 12 square, then
 * the name (the alliance dialog's rows, the lagging players of timeout.bin). */
void kp_ui_player_item_draw(KpUi *ui, KpUiControl *c, int32_t x, int32_t y, const int16_t clip[4]);
/* WaitForLaggingPlayers 0x47a810's dialog, each frame of a network game: timeout.bin opens while a turn is overdue
 * (ui->net's game_lagging), its lagging players and countdown refreshed, and closes when the turn came. */
void kp_ui_net_wait(KpUi *ui);
/* ShowFatalErrorDialog 0x43ec00 (kp_ui_fatal.c): rez\dlgFatal.bin modal over the game with text (control -10) and
 * detail (control -20; NULL leaves a control empty); exit: its end asks for the game's exit (RequestGameExit 0x444e00(4))
 * and the glue's (RequestGlueExit 0x457cf0). The dialog, -1 when it cannot open. The game stays stopped while it shows
 * (the original's modal run): kp_ui_fatal_shown. */
int32_t kp_ui_fatal_open(KpUi *ui, const uint8_t *text, const char *detail, int exit);
int kp_ui_fatal_shown(const KpUi *ui);
void kp_ui_set_textbox_prompt(KpUi *ui, const uint8_t *text);
/* CenterScreenOnUnit 0x422b10: the unit's tile at the view's centre (nothing for a unit without a sprite). */
void kp_ui_centre_on_unit(KpUi *ui, int64_t unit);
/* The game's first view: on the local player's start location (0x46a280, InitScreenPosition 0x445810); the camera
 * moves (kp_ui take_camera). */
void kp_ui_start_screen(KpUi *ui);
/* The multiplayer byte 0x672664: the menus' multiplayer, or the game's own when no menu chose it (--seats' hub); 0 in a
 * replay, which plays without it. */
int kp_ui_multiplayer(const KpUi *ui);
/* IsSinglePlayerPaused 0x47cb70: the paused flag, and no network game. A player's pause of a network game stops the
 * others' orders and their presses on the minimap's picture (IsPaused 0x47cb60, the flag alone), not their chat, their
 * scroll and the minimap's buttons. */
int kp_ui_single_paused(const KpUi *ui);
/* The options' mouse or key scroll speed the view takes: UpdateMapScroll and InitSpeedSlider 0x49f240 take the
 * multiplayer pair 0x6d314c, 0x6d3150 under the multiplayer byte, the single player's 0x6d3134, 0x6d3138 otherwise. */
uint32_t *kp_ui_scroll_speed(KpUi *ui, int key);
/* UpdateMapScroll 0x49bf10, which the game loop runs every 10 ms or more of its clock (not every frame): the scroll
 * keys, else the cursor at the screen's edge (the system cursor's position cursor_x, cursor_y: GetCursorPos), move the
 * view with the step's acceleration; the camera pan moves it to its target. Returns 1 when the view moved. */
int kp_ui_update_scroll(KpUi *ui, int32_t cursor_x, int32_t cursor_y);
/* The middle button's scroll: BeginMiddleButtonScroll 0x448cb0 and the middle-up procedure 0x448dc0. */
void kp_ui_middle_down(KpUi *ui, KpUiEvent *e);
void kp_ui_middle_up(KpUi *ui, KpUiEvent *e);
/* The interface's pending ends of the game's trigger waits, which a save keeps (kp_session.h's PRES): the trigger
 * portrait's milliseconds left (1 and *portrait_ms, 0 without one: 0x4a7300) and whether a camera pan's arrival will
 * release one (*camera). The original's save keeps none (InitTriggerState 0x4be240 clears the waits before a load),
 * Koprulu's keeps the waits so a continuation equals the uninterrupted game. kp_ui_game_loaded: a load replaced the
 * game, whose pending ends the interface forgets (the pan and the trigger portrait end without releasing), and the
 * cursor modes end as ResetPerGameState 0x444230 ends them before a load (InitPlacementLayers 0x47d000: the placement
 * closes with its ghosts; the targeting); the text lines go (InitGameWorld 0x443790 resets them for a load too), and the
 * console's per-game state starts again on the loaded game (kp_ui_resources_reset, kp_ui_minimap_reset), as the
 * original's console, made after the load, starts on it (else the game before the load shows until the redraw timer). */
int kp_ui_pending_releases(const KpUi *ui, uint32_t *portrait_ms, int *camera);
void kp_ui_game_loaded(KpUi *ui);
/* A loaded save's pending ends of its trigger waits (after kp_ui_game_loaded): the trigger portrait's end in
 * portrait_ms (its timer, without the portrait, whose unit the save does not keep), a camera pan's arrival at once (the
 * saved view is its target's); each releases the wait through kp_ui_take_release as the uninterrupted game's would. */
void kp_ui_restore_releases(KpUi *ui, int portrait, uint32_t portrait_ms, int camera);
/* StartCameraPan 0x49be10 (the Center View trigger's, its arrival releasing the wait) and EndCameraPan 0x49be50. */
void kp_ui_start_pan(KpUi *ui, int32_t x, int32_t y);
void kp_ui_end_pan(KpUi *ui);
/* A screen position the original computes for its 640 x 400 view (a point at that view's centre) for the layout's
 * view: moved by half the view's extra size, so the point stays at the centre (unchanged for the original's view). */
void kp_ui_view_target(const KpUi *ui, int32_t *x, int32_t *y);
/* The cursor set to the view's centre (0x4ce8c0(320, 200)). */
void kp_ui_warp_cursor(KpUi *ui);
/* GetEdgeScrollCursorId 0x43e7b0 at the system cursor's position: the edge's direction (dx, dy, unwritten while the
 * keys' suppression lasts and the cursor has not moved) and the edge cursor's id or 0. */
uint16_t kp_ui_edge_scroll(KpUi *ui, int32_t cursor_x, int32_t cursor_y, int *dx, int *dy);
/* The layout's answer to "is the event over the console" for the next events: 0 or 1 for a point on none of the
 * layout's panels, -1 for a point mapped onto one (the original's console art decides). A host that never calls it
 * keeps the original's test. */
void kp_ui_set_over_console(KpUi *ui, int over);
/* Whether the original's console art is opaque at a point of the original's coordinates (IsPointOverConsole 0x43e890's
 * test; 0 outside the art or without it). */
int kp_ui_console_art_at(const KpUi *ui, int32_t x, int32_t y);
/* Whether the layout put the last event's point on one of its panels (in that dialog's coordinates, not the game
 * view's): the placement's preview keeps its place there. 0 for a host without a layout. */
int kp_ui_on_panel(const KpUi *ui);
/* ResetInputHandlers 0x43f330 (no input procedures, the default keys) and the game's procedures over it, only while a
 * game's console stands (ui->hud.live: a ready room has ui->game but no console, and the procedures would outlive its
 * game); else the reset alone. */
void kp_ui_reset_input(KpUi *ui);
void kp_ui_install_game_input(KpUi *ui);
size_t kp_ui_take_command(KpUi *ui, uint8_t *out, size_t capacity);
/* QueueGameCommand 0x485bd0 (a command of the interface for the game's next turns) and SelectUnitsWithGroupRecall
 * 0x4bce70 (the local selection, its voice when sound and the network's). */
void kp_ui_queue_command(KpUi *ui, const uint8_t *bytes, size_t size);
void kp_ui_select_units(KpUi *ui, const int64_t *units, int n, int sound);
/* A selection command the game made inside a step (KP_EVENT_SELECTION_COMMAND: SendSelectionCommands 0x474130 of the
 * game's removal 0x4a7b80), queued as is. */
void kp_ui_selection_command(KpUi *ui, const uint8_t *bytes, size_t size);
/* UnitToPackedRef 0x47bd60: the unit's index and its uniqueness << 11, the commands' unit reference. */
uint16_t kp_ui_unit_ref(struct KpGame *g, int64_t n);
/* The status panel (kp_ui_status.c): InitStatusPanel 0x4a1f10 with LoadWireframeData 0x4a8260 (0 or -1), and the
 * per-frame UpdateStatusDataPanel 0x4a2aa0. */
int kp_ui_status_create(KpUi *ui);
void kp_ui_status_frame(KpUi *ui);

/* --- the canvas: the panels composed for the screen (ADR 0011) --- */

/* The logical screen's canvas: two bytes per pixel, the palette index and the opacity (0, 255,
 * KP_UI_CANVAS_OVERLAY_A or KP_UI_CANVAS_BLEND_A), rows top first.
 * A frame is composed into `next` (kp_ui_canvas_begin, the draws, kp_ui_canvas_end); the end compares it with
 * `pixels`, copies the changed rows and leaves their rectangle in dirty (x0, y0, x1, y1 exclusive). */
/* A glyph of the vector text placed on the canvas (not the original's: the text of large scales, ADR 0011): the
 * composition put what lay under its bitmap in its place; the render draws the vector font's glyph there. */
typedef struct {
	int32_t x, y;                 /* the pen on the canvas */
	const uint8_t *font;          /* the FNT font it was plotted with */
	int32_t code;                 /* its code point (ADR 0016) */
	uint8_t advance, fill, shadow, has_shadow;
	uint8_t box[4];               /* its bitmap as its FNT header: width, height, x and y from the pen */
	int whole;                    /* all its glyph's pixels, none covered by a later draw */
	int32_t clip[4];              /* else where it is drawn: a rectangle of its bitmap's box no later draw covers, within
	                               * its part's rectangle (x0, y0, x1, y1 exclusive); a glyph cut by a cover across it
	                               * is listed once per rectangle */
	uint16_t seq;                 /* the draw that placed it */
	size_t glyph;                 /* its entry in the glyph log while the frame is composed (0 after) */
} KpUiCanvasGlyph;

/* An item of the HD interface on the canvas (not the original's: ADR 0013 R4d): a frame of an SD interface file drawn
 * there, which the render draws from StarCraft: Remastered's art where the item plane names it. */
#define KP_UI_CANVAS_ITEMS 2048
typedef struct {
	const char *path;             /* the SD file: a GRP's or a PCX's path in ui.kpd, the console's PCX */
	size_t path_len;
	int32_t frame;                /* the GRP's frame; a console's group; 0 a PCX */
	int32_t x, y, w, h;           /* the SD frame's rectangle on the canvas; a console: its PCX's top-left and size */
	int tinted;                   /* drawn through a colour map: the HD image in the brightest of these indices */
	uint8_t tint_index[KP_UI_TINTS];
	uint32_t tint_count[KP_UI_TINTS];
	uint16_t under;               /* the item its rectangle lies over (an icon's button), drawn under it; 0 none */
	int tiled;                    /* a tiled image's (KpUiImage): its HD image repeats every w x h from its rectangle */
	int32_t canvas[4];            /* a GRP frame's whole GRP rectangle on the canvas */
	uint8_t parts[KP_UI_WIRE_COLOURS]; /* a wireframe's parts' colours (palette indices) */
} KpUiCanvasItem;

typedef struct {
	int32_t w, h;
	uint8_t *pixels, *next;
	uint32_t *owner;              /* the draw of the frame that last wrote each pixel (low 16 bits) and the last
	                               * translucent draw that blended over it since (high 16 bits, 0 none): the vector
	                               * text's cover, kept while `text` */
	uint16_t seq;                 /* the frame's draws so far */
	int text;                     /* the frame composes the vector text */
	KpUiCanvasGlyph *glyphs;      /* the frame's vector glyphs (kp_ui_canvas_text_end leaves the visible ones) */
	int32_t glyph_count, glyph_capacity;
	KpUiCanvasGlyph *spare;       /* the glyphs kp_ui_canvas_text_end makes of them */
	int32_t spare_capacity;
	uint8_t tint_row[256];        /* the frame's translucent blend of the vector glyphs' colours */
	int tint_valid;
	uint8_t *source;              /* a surface with its live glyphs taken out */
	uint8_t *source_vector;       /* 1 where source holds what lay under a vector glyph */
	size_t source_size;
	int32_t dirty[4];
	int32_t blends;               /* the frame's KP_UI_CANVAS_BLEND_A texels */
	int32_t hd_lost;              /* the frame's pixels of logged images left without an item (the items full): SD */
	int hd_audit;                 /* count the draws outside the image log (the development checks) */
	int32_t hd_unlogged;          /* the frame's surface pixels whose last image wrote another value, none of the draws
	                               * the log saw changing them (a draw outside it: where it wrote the image's value, the
	                               * image's HD art stays); hd_audit */
	char hd_unlogged_paths[256];  /* those images' files and frames */
	uint8_t *hd_plain;            /* hd_audit: per pixel, 1 where its item took it from a plain draw (no image wrote
	                               * it: SD by design under the item's HD art); made by begin while the item planes are
	                               * on, at the canvas's size (a resize or the planes' change frees it) */
	size_t hd_plain_size;
	uint8_t plain;                /* the draws' from here on (from KpUiImageLog.plain) */
	uint8_t *scratch;             /* a GRP frame decoded for the game view (kp_ui_canvas_game_view) */
	size_t scratch_size;
	/* the HD interface's items (not the original's: StarCraft: Remastered's art, ADR 0013 R4d; kp_ui_canvas_hd): per
	 * pixel the item of the draw that wrote it (0 none), composed into ids_next as the pixels are */
	uint16_t *ids, *ids_next;
	uint16_t item;                /* the item of the draws from here on (kp_ui_canvas_item) */
	/* and per pixel what lay under the image whose SD pixel it is (KpUiImage.below; 0 unknown; KP_UI_BELOW_UNDER: the
	 * item's under item's): the composite draws a translucent HD texel over it, as Remastered draws its art over what
	 * lies beneath */
	uint16_t *below, *below_next;
	uint16_t below_value;         /* the draws' from here on (from KpUiImageLog.below) */
	KpUiCanvasItem items[KP_UI_CANVAS_ITEMS + 1]; /* the frame's items, from 1 */
	int32_t item_count;
} KpUiCanvas;

/* The vector text (ADR 0011, 2026-10-26): `record` keeps the glyph log of what the text engine plots (the surfaces
 * keep the original's pixels); `on` has the canvas take the live glyphs whose byte slot is in codes[256] out of the
 * surfaces it composes and list them for the render. Recording off frees the log; a change of `record` paints the open
 * dialogs again (their text into the log, or out of it). */
void kp_ui_set_vector_text(KpUi *ui, int record, int on, const uint8_t *codes);
/* ui.kpd VFNT's TrueType files (the text's, then font16x's wide one) and their count (0: none). */
int kp_ui_vector_fonts(const KpUi *ui, const uint8_t *const **files, const size_t **sizes);
/* The code points without a byte slot the vector font draws, ascending (kept, not copied; the others stay bitmaps). */
void kp_ui_set_vector_extra(KpUi *ui, const int32_t *codes, int32_t count);
/* The frame's vector glyphs: those a later draw covers whole are dropped, the others get their clip, and the pixels a
 * translucent dialog blended over are a glyph of their own in the blended colours; then the log forgets the glyphs no
 * compose found live for a while. Called before kp_ui_canvas_end. */
void kp_ui_canvas_text_end(KpUi *ui, KpUiCanvas *c);

/* Resizes the canvas (all transparent); the whole canvas is dirty. Returns -1 out of memory. */
int kp_ui_canvas_resize(KpUiCanvas *c, int32_t w, int32_t h);
/* The HD interface's item plane on (allocated at the canvas's size, kept through resizes) or off. */
int kp_ui_canvas_hd(KpUiCanvas *c, int on);
/* The HD interface's image log on or off (off frees it): the canvas's dialogs give their images' pixels to items. */
void kp_ui_set_hd(KpUi *ui, int on);
/* An image about to be drawn on the target surface (its file's data, frame and rectangle; NULL: not logged), the
 * pixels it writes, its end (tinted: drawn through a colour map). */
KpUiImage *kp_ui_image_begin(KpUi *ui, const uint8_t *file_data, int32_t frame, int32_t x, int32_t y, int32_t w,
	int32_t h);
void kp_ui_image_put(KpUiImage *im, int32_t x, int32_t y, uint8_t value);
void kp_ui_image_end(KpUi *ui, KpUiImage *im, int tinted);
/* Surface s (the target is set to it) as a whole an image of a file's frame (its pixels as they are, index 0 not
 * written when keyed) whose item lies at item (x, y, w, h) on s: a picture, a part of the console. */
void kp_ui_image_whole(KpUi *ui, KpUiSurface *s, const KpUiFile *f, int32_t frame, const int32_t item[4], int keyed);
/* A picture decoded from file f into pixels (w x h): a blit from it draws an image of f (kept while the HD interface
 * is off too: decoded once, drawn later). */
void kp_ui_picture(KpUi *ui, const uint8_t *pixels, int32_t w, int32_t h, const KpUiFile *f);
/* A PCX of the interface's files decoded into s as a picture (kp_ui_picture), its old pixels freed first, and with
 * palette its palette (the 256 RGB triples after the image data's 0x0c) as 256 R, G, B, 0 entries: 0, or -1 with s
 * empty (no file, a file the reader refuses, no palette when one is asked for, out of memory). */
int kp_ui_load_picture(KpUi *ui, const KpUiFile *f, KpUiSurface *s, uint8_t palette[1024]);
/* The last image drawn on a surface (its pixels), or NULL: the cursor's frame. */
const KpUiImage *kp_ui_image_last(const KpUi *ui, const uint8_t *surface);
/* A surface's pixels are freed: its images and its picture go (the log keys them by the pointer, which the next surface
 * made may get again: a closed dialog's buttons came back as frames on the next dialog). While an image is drawn its
 * images are emptied in place and leave the log when that image ends. */
void kp_ui_image_forget(KpUi *ui, const uint8_t *surface);
/* Frees an interface surface's pixels (a bitmap, a picture, a control's image) and forgets them first: every such free
 * goes through it. */
void kp_ui_surface_free(KpUi *ui, uint8_t *pixels);
/* A control's own image (owns_image) freed, the control left without one. */
void kp_ui_drop_image(KpUi *ui, KpUiControl *c);
/* A draw outside the images wrote rect (l, t, r, b exclusive) of surface t: every pixel, or with src only where src's
 * pixel (from sx, sy) is not 0 (a keyed blit). Those pixels are no longer any earlier image's, even where the
 * draw wrote the value the image had (a pixel holding what an image wrote is that image's, kp_ui_image_owners), nor
 * is anything known to lie under them (KpUiImage.below); an image left with no pixel goes. The image being drawn
 * (kp_ui_image_begin) keeps its pixels. */
void kp_ui_image_erase(KpUi *ui, const KpUiSurface *t, const int32_t rect[4], const KpUiSurface *src, int32_t sx,
	int32_t sy);
/* The pixels a glyph plotted on surface s (linear offsets; the text engine's hook, set by kp_ui_set_hd) lie over the
 * images: a glyph shows its own colours, as StarCraft: Remastered draws its text over the art, not the HD art of an
 * image whose pixel held the glyph's value. Each such pixel of an image becomes KP_UI_IMAGE_UNDER_TEXT, so the vector
 * text, which puts back what lay under its glyphs, still finds the image there. */
void kp_ui_image_text(KpUi *ui, const KpUiSurface *s, const int32_t *offsets, size_t count);
/* The images of surface s drawn after serial `after` (frames tiled over it, kp_ui_tile_frame) made one tiled image per
 * frame: the frames w x h with no offset, on the grid of the first of them. A dialog's background is some 2,700 such
 * 8 x 8 frames, which filled the log and the canvas's items before the console's. */
void kp_ui_image_tiles(KpUi *ui, const KpUiSurface *s, uint32_t after, int32_t w, int32_t h);
/* A blit's carrying of its source's images into the target (src's rectangle at sx, sy to rect on t, keyed: index 0
 * not written), read back from t after it, with what lay under their pixels on the source (a picture's: the target's
 * images there); the target's images lose the pixels it wrote, but not what lay under them. */
void kp_ui_image_blit(KpUi *ui, const KpUiSurface *src, const KpUiSurface *t, int32_t sx, int32_t sy,
	const int32_t rect[4], int keyed);
/* Per pixel of surface s (composed with the pixels `src`, at canvas x, y; `vector`: 1 where src holds what lay under a
 * vector glyph, NULL none) the canvas item of the image that owns it (0 none; a glyph's pixel is no image's unless the
 * vector text put the image's pixel back there): the last image whose pixel it still is, or the smallest image whose
 * rectangle holds it and lies over
 * that one (the larger image that wrote most of its rectangle, its pieces of the same picture counted as one; its item
 * then lies over the owner's, `under`) when that one was drawn first or the pixel is still the smaller one's, or a
 * tinted image over the plain background of its rectangle; a tinted GRP frame's rectangle is its whole GRP's (its HD
 * art reaches past the SD frame). The items are added to the canvas; NULL when s has no images. Images that own
 * no pixel are dropped. */
const uint16_t *kp_ui_image_owners(KpUi *ui, KpUiCanvas *c, const KpUiSurface *s, const uint8_t *src,
	const uint8_t *vector, int32_t x, int32_t y);
void kp_ui_image_log_free(KpUiImageLog *log);
/* An image's file and frame ("path:frame") added once to a space-separated list of size bytes, as long as it has room
 * (the development checks' lists of images). */
void kp_ui_name_list_add(char *list, size_t size, const char *path, size_t path_len, int32_t frame);
/* The HD item of the draws from here on (0: none). */
void kp_ui_canvas_item(KpUiCanvas *c, uint16_t item);
/* A new item of the frame (its number, 0 when the plane is off or the frame has KP_UI_CANVAS_ITEMS). */
uint16_t kp_ui_canvas_add_item(KpUiCanvas *c, const KpUiCanvasItem *item);
void kp_ui_canvas_free(KpUiCanvas *c);
/* A new frame of interface ui (NULL: none): `next` all transparent, the vector text composed while ui's is on. */
void kp_ui_canvas_begin(const KpUi *ui, KpUiCanvas *c);
/* The frame's changes: returns 1 when something changed (dirty holds their rectangle), else 0. */
int kp_ui_canvas_end(KpUiCanvas *c);
/* The console art's columns [x0, x1) at canvas (x + x0, y): its index 0 is transparent. */
void kp_ui_canvas_console(KpUi *ui, KpUiCanvas *c, int32_t x, int32_t y, int32_t x0, int32_t x1);
/* A console piece (or a tile's repeats) with its x, y on the canvas, in the canvas's columns from..to (exclusive): under
 * an item its whole silhouette, else its pixels of at least half the art. */
void kp_ui_canvas_piece(KpUi *ui, KpUiCanvas *c, const KpUiConsolePiece *p, int32_t x, int32_t y, int32_t from, int32_t to);
/* The original console's pixels of a group (kp_ui_load_console's owners) with its top-left at (x, y), in its columns
 * up to x1 (exclusive). */
void kp_ui_canvas_console_owned(KpUi *ui, KpUiCanvas *c, int group, int32_t x, int32_t y, int32_t x1);
/* The fluff dialogs (CreateFluffDialogs 0x4a5a40): the console art in the game's fluff rectangles, its index 0
 * transparent, drawn over the console's dialogs. group -1: the art's columns [x0, x1) at (x + x0, y) as
 * kp_ui_canvas_console; else that group's pixels (kp_ui_canvas_console_owned) with its top-left at (x, y). */
void kp_ui_canvas_fluff(KpUi *ui, KpUiCanvas *c, int group, int32_t x, int32_t y, int32_t x0, int32_t x1);
/* An opaque rectangle of one index (a fixed screen's margins over the world). */
void kp_ui_canvas_fill(KpUiCanvas *c, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t index);
/* A fixed screen's dialog at canvas (x, y) (kp_ui_canvas_dialog) with its margins (a glue screen on a logical screen
 * larger than its 640 x 480): the canvas past the dialog's rectangle black (index 0), with no HD item (ADR 0011). */
void kp_ui_canvas_screen(KpUi *ui, KpUiCanvas *c, int32_t dialog, int32_t x, int32_t y);
/* A dialog's bitmap at canvas (x, y): opaque, or with index 0 transparent when the dialog has flag 0x2000
 * (BlitDialogToScreen 0x4c5630 blits with the dialog's flags); a translucent dialog composited onto the backdrop (flags
 * 0x10040000, the in-game dialogs) keeps index 0 transparent and blends single-colour set A's colour into what lies
 * under it: into opaque canvas pixels here, over the world as opacity KP_UI_CANVAS_BLEND_A, which the render pass
 * maps through kp_ui_canvas_blend_row (256 bytes: the result over each world index); such a texel's index is the
 * blend colour's effects.steady entry (the HD picture mixes its colour). */
#define KP_UI_CANVAS_BLEND_A 128
void kp_ui_canvas_dialog(KpUi *ui, KpUiCanvas *c, int32_t dialog, int32_t x, int32_t y);
void kp_ui_canvas_blend_row(const KpUi *ui, uint8_t out[256]);
/* The layers over the game view (the text lines, the tooltip, the drag box, the command marker) are drawn opaque with
 * this opacity, which the render
 * pass treats as 255: the host tells them from the console art and the panels (IsPointOverConsole 0x43e890 tests the
 * console's art only, so a click on a text line reaches the game). */
#define KP_UI_CANVAS_OVERLAY_A 254
/* A surface at canvas (x, y) with its index 0 transparent (the text lines' layer), KP_UI_CANVAS_OVERLAY_A. */
void kp_ui_canvas_layer(KpUi *ui, KpUiCanvas *c, const KpUiSurface *s, int32_t x, int32_t y);
/* The same with its pixels of the translucent dialogs' blend colour (ui->effects.colour[0]) blended over what lies
 * under them as a translucent dialog's (the touch pad's fill; not the original's). */
void kp_ui_canvas_translucent(KpUi *ui, KpUiCanvas *c, const KpUiSurface *s, int32_t x, int32_t y);
/* The tooltip box shown (kp_ui_tooltip) at canvas (x, y), opaque over what is there (KP_UI_CANVAS_OVERLAY_A). */
void kp_ui_canvas_tooltip(KpUi *ui, KpUiCanvas *c, int32_t x, int32_t y);
/* What the game-screen layer's draw callback 0x445ea0 draws after the sprites and the fog, for the game view whose
 * top-left lies at canvas (x, y), clipped to the view (KP_UI_CANVAS_OVERLAY_A): the drag box while a mouse button is
 * down (DrawDragBox 0x4bcc40) and the command marker while it shows (DrawCommandMarker 0x418be0; the world's draw list
 * leaves out its hidden sprite), then the placement's preview of screen layers 4 and 3. The canvas composes them under
 * the console. */
void kp_ui_canvas_game_view(KpUi *ui, KpUiCanvas *c, int32_t x, int32_t y);
/* Whether kp_ui_canvas_game_view draws anything now (the drag box, the marker or the placement's preview changes from
 * frame to frame). */
int kp_ui_game_view_active(const KpUi *ui);
/* The game screen's work each frame: UpdateGameUi 0x445020's placement preview (kp_ui_placement_update), then its
 * draw's DrawDragBox 0x4bcc40, which ends a drag box with no button down (CancelDragBox 0x4bccc0). */
void kp_ui_game_view_update(KpUi *ui);
/* The placement's preview (kp_ui_placebox.c): PreparePlacementBitmap 0x47cec0 (bitmap k of the type with its ghost,
 * DrawPlacementGhostImage 0x47cd80), UpdatePlacementCursor 0x47d7e0 (UpdateGameUi 0x445020's, each pass of the game
 * loop, and the placement's start and click: CheckPlacementAt at the tile under the last event's mouse position and
 * DrawPlacementGrid 0x47d920; outside the game view the layers hide and the tile and the error stay) and
 * FreePlacementBitmaps 0x47ce20 with the layers hidden. */
void kp_ui_placement_prepare(KpUi *ui, int k, uint16_t type);
void kp_ui_placement_update(KpUi *ui);
/* ScreenToPlacementTile 0x47d490: the tile under the game view's point (x, y) and the point snapped to the tile's
 * top-left on the view (a negative coordinate, the view's partial first column or row, moves on by a tile). Returns 0
 * outside the view. */
int kp_ui_placement_tile(const KpUi *ui, int32_t *x, int32_t *y, int64_t *tx, int64_t *ty);
/* Whether the game view's point (x, y) lies on the placed type's footprint as the preview shows it (phase 10's touch
 * confirmation; not the original's). */
int kp_ui_placement_at(const KpUi *ui, int32_t x, int32_t y);
/* An add-on's preview at its parent's own place (phase 10; the original's waits for the cursor to come into the view):
 * the interface's pointer goes to the tile the add-on takes beside the unit parent as it stands, so the first preview
 * is the one a tap or a click there builds without moving the parent. Does nothing when ScreenToPlacementTile cannot
 * reach that tile (off the view, or the view's partial first column or row, which snaps to the next tile). A layout
 * host's only (ui->addon_anchor): the original's keeps the pointer where it is. */
void kp_ui_placement_anchor(KpUi *ui, int64_t parent);
/* The point of the preview kp_ui_placement_anchor put, once: 1 with the view point in *x and *y, 0 when none is waiting
 * (a touch host parks its preview there). */
int kp_ui_placement_take_anchor(KpUi *ui, int32_t *x, int32_t *y);
void kp_ui_placement_free(KpUi *ui);

/* Decodes an 8-bit PCX (a run-length image with a trailing palette) into pixels (w * h bytes); returns 0 or -1. */
int kp_ui_pcx(const uint8_t *data, size_t size, int32_t *w, int32_t *h, uint8_t *pixels, size_t capacity);

#ifdef __cplusplus
}
#endif

#endif
