/* The product's session (src/kp_app/kp_session.h; plan phase S, stage S2): the clock, the saves and loads on a
 * scenario map (the save container with the queued commands, the campaign and the presentation's state), the atomic
 * save file and the profile. */
#include "kp_test_app.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "kp_data.h"
#include "kp_gametype.h"
#include "kp_ids.h"
#include "kp_kpf.h"
#include "kp_oracle.h"
#include "kp_seats.h"
#include "kp_session.h"
#include "kp_ui.h"
#include "zlib.h"

#define MAP "scenarios/marine_group"
#define SEED 0x12345678u

/* --- the clock --- */

static KpClock clock_new(int speed, int max_catchup)
{
	KpClock c;
	kp_clock_init(&c, speed, max_catchup);
	return c;
}

static void clock_fastest_steps_at_42ms(KpT *T)
{
	KpClock c = clock_new(0, 0);
	int total = 0, k;
	for (k = 0; k < 600; k++) total += kp_clock_advance(&c, 1.0 / 60); /* 10 s at 60 Hz */
	kp_t_eq(T, total, 10000 / 42, NULL);
	kp_t_ok(T, c.dropped_ms == 0, "nothing dropped");
}

static void clock_speed_table(KpT *T)
{
	KpClock c = clock_new(1, 0);
	kp_t_eq(T, KP_CLOCK_SPEEDS, 7, NULL);
	kp_t_eq(T, KP_CLOCK_SPEED_MS[0], 167, NULL);
	kp_t_eq(T, KP_CLOCK_SPEED_MS[6], 42, NULL);
	kp_t_eq(T, kp_clock_step_ms(&c), 167, NULL);
	kp_t_eq(T, kp_clock_set_speed(&c, 8), -1, "unknown game speed");
	/* a file's 0x56 may give any multiplier: the clock paces at most 16 and never steps under 1 ms */
	kp_clock_set_multiplier(&c, 0xffffffffll);
	kp_t_eq(T, kp_clock_step_ms(&c), 167 * KP_CLOCK_MAX_MULTIPLIER, "Slowest at the most");
	kp_t_eq(T, kp_clock_set_speed(&c, 7), 0, NULL);
	kp_t_eq(T, kp_clock_step_ms(&c), 42 / KP_CLOCK_MAX_MULTIPLIER, "Fastest at the most");
	c.multiplier = 1000; /* past the bound, as no setter leaves it: the step still divides */
	kp_t_eq(T, kp_clock_step_ms(&c), 1, "never under 1 ms");
	kp_clock_set_multiplier(&c, -5);
	kp_t_eq(T, kp_clock_step_ms(&c), 42, "below 1 is 1");
}

/* A frame's time short of a step is kept for the next frame (the world stays drawn as the last step left it). */
static void clock_keeps_the_rest_of_a_step(KpT *T)
{
	KpClock c = clock_new(0, 0);
	kp_t_eq(T, kp_clock_advance(&c, 0.021), 0, NULL);
	kp_t_ok(T, fabs(c.accumulator_ms - 21) < 1e-9, "half a step kept (%.3f)", c.accumulator_ms);
	kp_t_eq(T, kp_clock_advance(&c, 0.042), 1, NULL);
	kp_t_ok(T, fabs(c.accumulator_ms - 21) < 1e-9, "half a step again (%.3f)", c.accumulator_ms);
}

static void clock_catch_up_is_bounded(KpT *T)
{
	KpClock c = clock_new(0, 4);
	kp_t_eq(T, kp_clock_advance(&c, 2.0), 4, "a 2 s stall");
	kp_t_ok(T, c.accumulator_ms < 42, "backlog beyond the limit is dropped");
	kp_t_ok(T, c.dropped_ms > 0, "dropped");
	kp_t_eq(T, kp_clock_advance(&c, 0), 0, NULL);
}

static void clock_suspend_discards_background_time(KpT *T)
{
	KpClock c = clock_new(0, 0);
	kp_clock_advance(&c, 0.030);
	kp_clock_pause(&c);
	kp_t_eq(T, kp_clock_advance(&c, 30), 0, "frames while suspended do nothing");
	kp_clock_resume(&c);
	kp_t_ok(T, c.accumulator_ms == 0, "the accumulator is reset");
	kp_t_eq(T, kp_clock_advance(&c, 0.041), 0, NULL);
	kp_t_eq(T, kp_clock_advance(&c, 0.001), 1, NULL);
	kp_t_eq(T, c.resets, 1, NULL);
}

static void clock_wall_reference_resets_on_resume(KpT *T)
{
	KpClock c = clock_new(0, 0);
	kp_t_eq(T, kp_clock_advance_wall(&c, 100.0), 0, "the first call only sets the reference");
	kp_t_eq(T, kp_clock_advance_wall(&c, 100.042), 1, NULL);
	kp_clock_pause(&c);
	kp_t_eq(T, kp_clock_advance_wall(&c, 103.0), 0, NULL);
	kp_clock_resume(&c);
	kp_t_eq(T, kp_clock_advance_wall(&c, 103.5), 0, "the 3 s in the background are not replayed");
	kp_t_eq(T, kp_clock_advance_wall(&c, 103.542), 1, NULL);
	kp_t_ok(T, c.dropped_ms == 0, "nothing dropped");
}

static void clock_window_events(KpT *T)
{
	KpClock c = clock_new(0, 0);
	kp_clock_on_window(&c, KP_WINDOW_FOCUS_LOST, 0);
	kp_t_ok(T, !kp_clock_stopped(&c), "a desktop keeps running without the focus");
	kp_clock_on_window(&c, KP_WINDOW_ICONIFIED, 0);
	kp_t_ok(T, kp_clock_stopped(&c), "iconified");
	kp_t_eq(T, kp_clock_advance(&c, 1), 0, "no steps while iconified");
	kp_clock_on_window(&c, KP_WINDOW_DEICONIFIED, 0);
	kp_t_ok(T, !kp_clock_stopped(&c) && c.resets == 1, "back, the time away discarded");
	kp_clock_on_window(&c, KP_WINDOW_FOCUS_GAINED, 0);
	kp_t_eq(T, c.resets, 1, "a running clock is not reset");
	/* the game's pause outlives the window's events */
	kp_clock_pause(&c);
	kp_clock_on_window(&c, KP_WINDOW_ICONIFIED, 0);
	kp_clock_on_window(&c, KP_WINDOW_DEICONIFIED, 0);
	kp_clock_on_window(&c, KP_WINDOW_FOCUS_GAINED, 0);
	kp_t_ok(T, kp_clock_stopped(&c), "a pause stays paused when the window returns");
	kp_clock_resume(&c);
	kp_t_ok(T, !kp_clock_stopped(&c), "resumed");
	kp_clock_on_window(&c, KP_WINDOW_FOCUS_LOST, 1);
	kp_t_ok(T, c.paused, "autopause");
	kp_clock_on_window(&c, KP_WINDOW_FOCUS_GAINED, 1);
	kp_t_ok(T, c.paused, "the autopause lasts until the owner resumes");
}

static void clock_negative_dt_ignored(KpT *T)
{
	KpClock c = clock_new(0, 0);
	kp_t_eq(T, kp_clock_advance(&c, -1), 0, NULL);
	kp_t_ok(T, c.accumulator_ms == 0, "no time");
}

/* PollTurn 0x444cc0's pacing once a network game's turn came after a wait (kp_clock_after_wait): a wait under
 * KP_CLOCK_SHORT_WAIT_MS puts the next step half a step later, a longer one half a turn from the turn's arrival. */
static void clock_after_a_turns_wait(KpT *T)
{
	enum { LONG_TURN = 5 }; /* frames per turn past 2: half a turn is longer than a step */
	KpClock c = clock_new(0, 0);
	const int32_t step = kp_clock_step_ms(&c);
	kp_t_eq(T, kp_clock_advance(&c, 0.010), 0, NULL);
	kp_clock_after_wait(&c, KP_CLOCK_SHORT_WAIT_MS - 1, 2);
	kp_t_ok(T, fabs(c.accumulator_ms - (10.0 - step / 2)) < 1e-9, "a short wait: half a step later (%.3f)",
		c.accumulator_ms);
	kp_t_eq(T, kp_clock_advance(&c, 0.010), 0, NULL);
	kp_t_eq(T, kp_clock_advance(&c, (double)step / 1000), 0, "a step's time is not enough");
	kp_t_eq(T, kp_clock_advance(&c, 0.002), 1, "the step half a step later");
	kp_clock_after_wait(&c, KP_CLOCK_SHORT_WAIT_MS, 1);
	kp_t_ok(T, fabs(c.accumulator_ms - (step - step / 2)) < 1e-9, "a long wait of a one-frame turn: half a step from now");
	kp_clock_after_wait(&c, 2 * KP_CLOCK_SHORT_WAIT_MS, LONG_TURN);
	kp_t_ok(T, fabs(c.accumulator_ms - (step - LONG_TURN * step / 2)) < 1e-9, "a long wait: half a turn from now (%.3f)",
		c.accumulator_ms);
	kp_t_eq(T, kp_clock_advance_wall(&c, 100.0), 0, "the wall's reference");
	kp_t_eq(T, kp_clock_advance(&c, (double)(LONG_TURN * step / 2 - step - 1) / 1000), 0, NULL);
	kp_t_eq(T, kp_clock_advance(&c, (double)step / 1000), 0, "not before half a turn");
	kp_t_eq(T, kp_clock_advance(&c, 0.002), 1, "the step half a turn after the turn");
}

/* --- the session over a real game --- */

static void free_session(void *p);

/* A loaded session of the map (not started) over the original data; name: the mission's name (NULL: the host's
 * default); files: the files its tileset is read from (NULL: none). */
static KpSession *loaded(KpT *T, const char *name, const KpFiles *files)
{
	const KpData *d = kp_t_data(T);
	KpSession *s = (KpSession *)calloc(1, sizeof *s);
	KpMission m;
	KpError err;
	if (!s) kp_t_fail(T, "out of memory");
	kp_t_defer(T, free_session, s);
	if (!kp_oracle_mission(".", MAP, &m, &err)) kp_t_fail(T, "%s", err.msg);
	if (kp_session_load_from(s, &d->shared, &d->dat, &m, name, files) != 0) {
		kp_t_fail(T, "the game does not load: %s", s->error);
	}
	return s;
}

static int ready(KpT *T)
{
	static const char *const NEED[] = { MAP, NULL };
	return kp_t_ready(T, "test_session", NEED);
}

static void free_session(void *p)
{
	kp_session_free((KpSession *)p);
	free(p);
}

/* A session of the map with the original tileset its mission names; name: the mission's name (NULL: the map's key). */
static KpSession *session(KpT *T, const char *name)
{
	KpSession *s = loaded(T, name ? name : MAP, &kp_t_data(T)->files);
	KpSessionStart start;
	kp_session_start_defaults(&start);
	start.seed = SEED;
	start.mission_index = kp_oracle_mission_index(".", MAP);
	if (kp_session_start(s, &start) != 0) kp_t_fail(T, "the game does not start: %s", s->error);
	kp_t_guard(T, s->g);
	return s;
}

/* files that hold nothing */
static uint8_t *no_file(void *ctx, const char *name, size_t *size, char *err, size_t err_size)
{
	(void)ctx;
	(void)name;
	(void)err;
	(void)err_size;
	*size = 0;
	return NULL;
}

/* A mission whose tileset the files lack fails the load with the reader's reason: nothing of the game stands. */
static void session_a_mission_without_its_files_does_not_load(KpT *T)
{
	KpSession s;
	KpFiles none;
	KpMission m;
	KpError err;
	const KpData *d;
	if (!ready(T)) return;
	d = kp_t_data(T);
	none = d->files;
	none.read = no_file;
	none.head = NULL;
	if (!kp_oracle_mission(".", MAP, &m, &err)) kp_t_fail(T, "%s", err.msg);
	kp_t_eq(T, kp_session_load_from(&s, &d->shared, &d->dat, &m, MAP, &none), -1, NULL);
	kp_t_ok(T, s.failed && strstr(s.error, ".cv5: not in the data") != NULL, "the reason: %s", s.error);
	kp_t_ok(T, !s.g && !kp_session_mission(&s), "no game");
	kp_session_free(&s);
}

/* A start without its tileset fails and releases the loaded data; the mission's name defaults when none is given. */
static void session_a_start_without_its_tileset_fails(KpT *T)
{
	KpSession *s;
	KpSessionStart start;
	if (!ready(T)) return;
	s = loaded(T, NULL, NULL);
	kp_t_eq_str(T, s->host.name, "mission", NULL);
	kp_session_start_defaults(&start);
	kp_t_eq(T, kp_session_start(s, &start), -1, NULL);
	kp_t_ok(T, s->failed && strstr(s->error, "no tileset") != NULL, "the reason: %s", s->error);
	kp_t_ok(T, !s->g && !kp_session_mission(s) && !kp_session_grp(s),
		"the data released");
}

static void step(KpT *T, KpSession *s, int n)
{
	int k;
	for (k = 0; k < n; k++) kp_t_ok(T, kp_session_step(s, NULL), "step: %s", s->error);
}

/* The Marines of the scenario walk away: a select command of the first unit and a right click. */
static void order(KpT *T, KpSession *s)
{
	static const uint8_t RIGHT_CLICK[10] = { 0x14, 0x14, 0x05, 0x56, 0x04, 0, 0, 0xe4, 0, 0 }; /* to (1300, 1110) */
	int64_t units[1];
	uint16_t ref;
	uint8_t select[4];
	kp_t_ok(T, kp_t_list_units(s->g, KP_LIST_ACTIVE, units, 1) == 1, "a unit");
	ref = kp_ui_unit_ref(s->g, units[0]);
	select[0] = 0x09;
	select[1] = 1;
	select[2] = (uint8_t)(ref & 0xff);
	select[3] = (uint8_t)(ref >> 8);
	kp_session_command(s, select, sizeof select, -1);
	step(T, s, 1);
	kp_session_command(s, RIGHT_CLICK, sizeof RIGHT_CLICK, -1);
}

static void crcs(KpT *T, KpSession *s, KpStateCrcs *out)
{
	kp_t_ok(T, kp_state_crcs(s->g, 0, out) == 0, "state CRCs");
}

static void same_crcs(KpT *T, const KpStateCrcs *a, const KpStateCrcs *b, const char *what)
{
	int k, found;
	kp_t_eq(T, a->count, b->count, "%s: categories", what);
	for (k = 0; k < a->count; k++) {
		kp_t_eq(T, kp_state_crc(b, a->names[k], &found), a->crcs[k], "%s: %s", what, a->names[k]);
	}
}

static KpSaveIdentity identity(KpT *T)
{
	KpSaveIdentity id;
	const KpData *d = kp_t_data(T);
	kp_save_identity(&id, &d->files, &d->dat);
	return id;
}

static void session_speed_and_commands(KpT *T)
{
	KpSession *s;
	uint8_t bytes[2] = { 0x09, 0 };
	if (!ready(T)) return;
	s = session(T, NULL);
	kp_t_eq(T, s->tick, 0, NULL);
	kp_t_eq(T, kp_scalar(s->g, KP_SPEED), 6, "the game's speed byte counts from 0 (Fastest)");
	kp_session_set_speed(s, 3);
	kp_t_eq(T, s->clock.speed, 3, NULL);
	kp_t_eq(T, kp_scalar(s->g, KP_SPEED), 2, NULL);
	kp_t_eq(T, kp_session_command(s, bytes, sizeof bytes, -1), 0, NULL);
	kp_t_eq(T, s->turns.pending[0].player, s->g->local_player, "the local player's");
	step(T, s, 1);
	kp_t_eq(T, s->turns.pending_count, 0, "sent once");
	kp_t_eq(T, s->tick, 1, NULL);
}

static void free_turns(void *p)
{
	kp_turns_free((KpTurns *)p);
	free(p);
}

static KpTurns *turns_new(KpT *T)
{
	KpTurns *t = (KpTurns *)calloc(1, sizeof *t);
	if (!t) kp_t_fail(T, "out of memory");
	kp_t_defer(T, free_turns, t);
	return t;
}

static void free_recorder(void *p)
{
	kp_record_free((KpRecorder *)p);
	free(p);
}

static KpRecorder *recorder_new(KpT *T)
{
	KpRecorder *r = (KpRecorder *)calloc(1, sizeof *r);
	if (!r || kp_record_init(r) != 0) {
		free(r);
		kp_t_fail(T, "out of memory");
	}
	kp_t_defer(T, free_recorder, r);
	return r;
}

static const uint8_t TURN_STOP[2] = { 0x1a, 0 }, TURN_HOLD[2] = { 0x2b, 0 };
static const uint8_t TURN_SPEED[10] = { 0x56, 0, 4, 0, 0, 0, 8, 0, 0, 0 }, TURN_SELECT[2] = { 0x09, 0 };

/* The local source (ADR 0022): the queue's buffers whole, in order, of their players, once; the recording watches the
 * executed list: the local player's commands under Storm ID 0, each command of a buffer, the others' none. */
static void turns_local_queue_and_recording(KpT *T)
{
	static const uint8_t TWO[4] = { 0x1a, 0, 0x2b, 0 };
	static uint8_t long_command[KP_TURNS_COMMAND_BYTES + 1];
	KpTurns *t = turns_new(T);
	KpRecorder *got = recorder_new(T), *want = recorder_new(T);
	const KpCommand *list;
	const uint8_t *a, *b;
	size_t na, nb;
	int count, k;
	kp_turns_begin(t, 2);
	kp_t_ok(T, !kp_turns_playing(t) && kp_turns_frames(t) == 0, "a local source");
	kp_t_eq(T, kp_turns_submit(t, TURN_STOP, sizeof TURN_STOP, 2), 0, NULL);
	kp_t_eq(T, kp_turns_submit(t, TURN_HOLD, sizeof TURN_HOLD, 5), 0, NULL);
	kp_t_eq(T, kp_turns_submit(t, TWO, sizeof TWO, 2), 0, NULL);
	kp_t_eq(T, kp_turns_submit(t, TURN_SELECT, sizeof TURN_SELECT, 2), 0, "any command");
	kp_t_eq(T, kp_turns_submit(t, long_command, sizeof long_command, 2), -1, "too long");
	kp_t_eq(T, kp_turns_submit(t, TURN_STOP, 0, 2), -1, "empty");
	kp_t_eq(T, kp_turns_submit(t, TURN_STOP, sizeof TURN_STOP, KP_TURNS_SLOTS), -1, "a player past the seats");
	kp_t_eq(T, kp_turns_submit(t, TURN_STOP, sizeof TURN_STOP, -1), -1, "no player");
	kp_t_eq(T, kp_turns_frame(t, 7, &list, &count), KP_TURNS_READY, NULL);
	kp_t_eq(T, count, 4, "the queued buffers, whole");
	kp_t_ok(T, list[0].player == 2 && list[0].size == 2 && list[0].bytes[0] == 0x1a, "the first");
	kp_t_ok(T, list[1].player == 5 && list[1].bytes[0] == 0x2b, "the other player's");
	kp_t_ok(T, list[2].player == 2 && list[2].size == 4, "a buffer of two commands, one entry");
	kp_turns_record(t, got, 7, list, count);
	kp_record_command(want, 7, 0, TURN_STOP, sizeof TURN_STOP);
	kp_record_command(want, 7, 0, TURN_STOP, sizeof TURN_STOP);
	kp_record_command(want, 7, 0, TURN_HOLD, sizeof TURN_HOLD);
	kp_record_command(want, 7, 0, TURN_SELECT, sizeof TURN_SELECT);
	a = kp_record_bytes(got, &na);
	b = kp_record_bytes(want, &nb);
	kp_t_ok(T, na == nb && memcmp(a, b, na) == 0, "recorded: the local player's commands, each of a buffer (%d bytes, %d)",
		(int)na, (int)nb);
	kp_turns_done(t);
	kp_t_eq(T, kp_turns_frame(t, 8, &list, &count), KP_TURNS_READY, NULL);
	kp_t_eq(T, count, 0, "run once");
	for (k = 0; k < KP_TURNS_PENDING; k++) kp_t_eq(T, kp_turns_submit(t, TURN_STOP, sizeof TURN_STOP, 2), 0, "%d", k);
	kp_t_eq(T, kp_turns_submit(t, TURN_STOP, sizeof TURN_STOP, 2), -1, "the queue full");
}

/* A replay's source (FeedReplayCommands 0x4769b0): each buffer as the player whose record has its Storm ID, the player
 * before kept for a Storm ID without one; the live commands the playback lets through after the record's; the end
 * once at the header's frame count, ended after; no seat recorded. */
static void turns_replay_feed_and_live_commands(KpT *T)
{
	KpTurns *t = turns_new(T);
	KpRecorder *r = recorder_new(T), *none = recorder_new(T);
	KpRepGame game;
	KpRep rep;
	const KpCommand *list;
	const uint8_t *bytes;
	size_t size;
	int count, f, k;
	int64_t players[4];
	int got = 0;
	memset(&game, 0, sizeof game);
	for (k = 0; k < 8; k++) {
		game.players[k].slot = (uint32_t)k;
		game.players[k].storm = -1;
	}
	game.players[3].storm = 0;
	game.players[5].storm = 1;
	game.frames = 10;
	memset(&rep, 0, sizeof rep);
	kp_rep_header(&rep, &game);
	kp_record_command(r, 2, 0, TURN_STOP, sizeof TURN_STOP);
	kp_record_command(r, 4, 7, TURN_HOLD, sizeof TURN_HOLD); /* a Storm ID no record has */
	kp_record_command(r, 4, 1, TURN_STOP, sizeof TURN_STOP);
	kp_record_command(r, 8, 0, TURN_STOP, sizeof TURN_STOP); /* the last block: never fed */
	bytes = kp_record_bytes(r, &size);
	rep.record = (uint8_t *)bytes;
	rep.record_size = size;
	kp_t_eq(T, kp_turns_replay(t, &rep), 0, NULL);
	kp_turns_begin(t, 0);
	kp_t_ok(T, kp_turns_playing(t) && kp_turns_frames(t) == 10 && !kp_turns_ended(t), "a playback of 10 frames");
	kp_t_eq(T, kp_turns_submit(t, TURN_SELECT, sizeof TURN_SELECT, 0), -1, "a select is not let through");
	kp_t_eq(T, kp_turns_submit(t, TURN_SELECT, 0, 0), -1, "nor an empty command");
	kp_t_eq(T, kp_turns_submit(t, TURN_SPEED, sizeof TURN_SPEED, 0), 0, "the replay speed is");
	for (f = 0; f < 10; f++) {
		kp_t_eq(T, kp_turns_frame(t, f, &list, &count), KP_TURNS_READY, "frame %d", f);
		if (f == 0) kp_t_ok(T, count == 1 && list[0].bytes[0] == 0x56 && list[0].player == 0, "frame 0: the live command");
		for (k = 0; k < count; k++) {
			if (list[k].bytes[0] != 0x56 && got < 4) players[got++] = f * 10 + list[k].player;
		}
		kp_turns_record(t, none, f, list, count);
		kp_turns_done(t);
	}
	kp_t_eq(T, got, 3, "three recorded commands fed");
	kp_t_ok(T, got == 3 && players[0] == 23 && players[1] == 43 && players[2] == 45,
		"frame 2 as player 3, frame 4 as 3 (kept) and 5");
	kp_t_eq(T, kp_turns_submit(t, TURN_SPEED, sizeof TURN_SPEED, 0), 0, NULL);
	kp_t_eq(T, kp_turns_frame(t, 10, &list, &count), KP_TURNS_ENDED, "the end at the header's frames");
	kp_t_ok(T, count == 1 && list[0].bytes[0] == 0x56, "the live commands still come");
	kp_turns_done(t);
	kp_t_eq(T, kp_turns_frame(t, 11, &list, &count), KP_TURNS_READY, "the end given once");
	kp_t_ok(T, kp_turns_ended(t), "ended after");
	(void)kp_record_bytes(none, &size);
	kp_t_eq(T, (int64_t)size, 0, "a playback records no seat");
}

static void free_net_game(void *p) { free(p); }

/* A network game's recording keeps each player's commands under the Storm ID the record's header has for that player,
 * whatever the network's now (a resumed game's lobby has others): a playback finds the players by the header. A player
 * the header has no Storm ID for is not recorded, and a damaged save's header names no record past the eight. */
static void turns_net_record_under_the_headers_storm_ids(KpT *T)
{
	KpTurns *t = turns_new(T);
	KpRecorder *got = recorder_new(T), *want = recorder_new(T);
	KpNetGame *net = (KpNetGame *)calloc(1, sizeof *net);
	KpRepGame game;
	KpRep rep;
	KpCommand list[3];
	const uint8_t *a, *b;
	size_t na, nb;
	int k;
	kp_t_ok(T, net != NULL, "out of memory");
	kp_t_defer(T, free_net_game, net);
	memset(&game, 0, sizeof game);
	for (k = 0; k < 8; k++) {
		game.players[k].slot = (uint32_t)k;
		game.players[k].storm = -1;
	}
	game.players[2].storm = 1; /* the first lobby's */
	game.players[4].storm = 0;
	game.players[6].storm = 3;
	game.players[7].storm = KP_NETGAME_PLAYERS;
	memset(&rep, 0, sizeof rep);
	kp_rep_header(&rep, &game);
	rep.header[KP_REP_PLAYER_RECORDS + 6 * KP_REP_PLAYER_SIZE + 3] = 0x80; /* record 6's slot: 0x80000006 */
	net->turns_per_second = 8;
	memset(net->storm_index, 0xff, sizeof net->storm_index);
	net->storm_index[0] = 2; /* the resumed one's */
	net->storm_index[1] = 4;
	net->storm_index[2] = 5;
	kp_turns_net(t, net);
	kp_turns_begin(t, 2);
	kp_turns_net_begin(t, rep.header, 6);
	for (k = 0; k < KP_TURNS_SLOTS; k++)
		kp_t_eq(T, t->storm[k], k == 2 ? 1 : k == 4 ? 0 : -1, "player %d's Storm ID in the record", k);
	memset(list, 0, sizeof list);
	for (k = 0; k < 3; k++) {
		list[k].player = net->storm_index[k];
		list[k].bytes = k == 1 ? TURN_HOLD : TURN_STOP;
		list[k].size = sizeof TURN_STOP;
	}
	kp_turns_record(t, got, 7, list, 3);
	kp_record_command(want, 7, 1, TURN_STOP, sizeof TURN_STOP);
	kp_record_command(want, 7, 0, TURN_HOLD, sizeof TURN_HOLD);
	a = kp_record_bytes(got, &na);
	b = kp_record_bytes(want, &nb);
	kp_t_ok(T, na == nb && memcmp(a, b, na) == 0, "recorded under them (%d bytes, %d)", (int)na, (int)nb);
}

static void fail_in_the_game(void *ud) { kp_game_fail((KpGame *)ud, "test: a failure in the console's input"); }

static void reach_the_game(void *ud) { (*(int *)ud)++; }

/* A failure under kp_session_guard (the console's input, kp_app_input.c) stops the game as a step's does: the input
 * of a stopped game still runs (its menus end it), and no more steps do. */
static void session_guard_stops_the_game(KpT *T)
{
	KpSession *s;
	int reached = 0;
	if (!ready(T)) return;
	s = session(T, NULL);
	kp_t_eq(T, kp_session_guard(s, reach_the_game, &reached), 0, NULL);
	kp_t_eq(T, reached, 1, "run");
	kp_t_eq(T, kp_session_guard(s, fail_in_the_game, s->g), -1, "the failure returns");
	kp_t_ok(T, s->failed && strstr(s->error, "console's input") != NULL, "the session stopped: %s", s->error);
	kp_t_eq(T, kp_session_step(s, NULL), 0, "no more steps");
	kp_t_eq(T, kp_session_guard(s, reach_the_game, &reached), 0, "the input of a stopped game still runs");
	kp_t_eq(T, reached, 2, NULL);
}

static void session_wall_clock_runs_the_steps(KpT *T)
{
	KpSession *s;
	if (!ready(T)) return;
	s = session(T, NULL);
	kp_t_eq(T, kp_session_advance(s, 100, NULL), 0, "the first call sets the reference");
	kp_t_eq(T, kp_session_advance(s, 100 + 3.5 * 0.042, NULL), 3, NULL);
	kp_t_ok(T, fabs(s->clock.accumulator_ms - 21) < 1e-6, "half a step kept (%.3f)", s->clock.accumulator_ms);
	kp_t_eq(T, s->tick, 3, NULL);
	kp_t_eq(T, kp_session_advance(s, 200, NULL), s->clock.max_catchup, "the catch-up limit");
	kp_session_pause(s);
	kp_t_eq(T, kp_session_advance(s, 300, NULL), 0, "paused");
	kp_session_resume(s);
	kp_t_eq(T, kp_session_advance(s, 400, NULL), 0, "the time away is dropped");
	kp_t_eq(T, kp_session_advance(s, 400 + 1.5 * 0.042, NULL), 1, NULL);
}

static void session_a_loaded_save_continues_as_the_saved_game(KpT *T)
{
	KpSession *m, *other, *foreign;
	KpSaveIdentity id;
	KpStateCrcs expected, got, before;
	KpError err;
	uint8_t *bytes, *again, *mine;
	size_t size, again_size, mine_size;
	int64_t tick;
	KpImages *world;
	uint8_t empty[2] = { 0x09, 0 };
	if (!ready(T)) return;
	id = identity(T);
	m = session(T, NULL);
	order(T, m);
	step(T, m, 20);
	kp_t_ok(T, kp_save_encode(m, &id, NULL, NULL, &bytes, &size, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, bytes);
	tick = m->tick;
	step(T, m, 40);
	crcs(T, m, &expected);
	/* the save goes into a game that has run on: the same game and world objects take it */
	other = session(T, NULL);
	step(T, other, 70);
	kp_session_set_speed(other, 3);
	world = other->g->w;
	kp_session_command(other, empty, sizeof empty, -1);
	kp_t_ok(T, kp_save_load(other, bytes, size, &id, NULL, NULL, &err) == 0, "%s", err.msg);
	kp_t_ok(T, other->g->w == world, "the world stays, for the presentation");
	kp_t_eq(T, other->tick, tick, "the saved tick");
	kp_t_eq(T, kp_scalar(other->g, KP_SPEED), 2, "the player's speed, not the saved game's");
	kp_t_eq(T, other->loads, 1, NULL);
	kp_session_set_speed(other, m->clock.speed);
	kp_t_eq(T, other->turns.pending_count, 0, "the queued commands are the save's (none)");
	step(T, other, 40);
	crcs(T, other, &got);
	same_crcs(T, &expected, &got, "continued");
	kp_t_ok(T, kp_save_encode(other, &id, NULL, NULL, &again, &again_size, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, again);
	kp_t_ok(T, kp_save_encode(m, &id, NULL, NULL, &mine, &mine_size, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, mine);
	kp_t_ok(T, again_size == mine_size && memcmp(again, mine, mine_size) == 0, "the same save");
	/* refusals leave the game */
	crcs(T, other, &before);
	foreign = session(T, "another mission");
	kp_t_ok(T, kp_save_load(foreign, bytes, size, &id, NULL, NULL, &err) != 0, "another mission's save is refused");
	kp_t_ok(T, kp_save_load(other, bytes, 100, &id, NULL, NULL, &err) != 0, "a truncated save is refused");
	crcs(T, other, &got);
	same_crcs(T, &before, &got, "unchanged");
}

/* A copy of a save with one byte of its section fourcc changed (at from its start, or from its end below 0), the
 * section's CRC-32 made right (a container that parses: what follows checks the section itself). */
static uint8_t *section_byte_changed(KpT *T, const uint8_t *save, size_t size, const char *fourcc, long at, uint8_t value)
{
	KpKpf c;
	KpError err;
	uint8_t *copy = (uint8_t *)malloc(size);
	int k, changed = 0;
	kp_t_ok(T, copy != NULL, "out of memory");
	kp_t_defer(T, free, copy);
	memcpy(copy, save, size);
	kp_t_ok(T, kp_kpf_parse(&c, copy, size, "save", 1, &err) == 0, "%s", err.msg);
	for (k = 0; k < c.section_count; k++) {
		const KpKpfSection *sec = &c.sections[k];
		uint8_t *data = copy + (sec->data - copy);
		long byte = at < 0 ? (long)sec->size + at : at;
		if (strcmp(sec->fourcc, fourcc) != 0 || byte < 0 || byte >= (long)sec->size) continue;
		data[byte] = value;
		kp_le_put32(copy + KP_KPF_HEADER_SIZE + (size_t)KP_KPF_ENTRY_SIZE * (size_t)k + 20, kp_crc32(data, sec->size));
		changed = 1;
	}
	kp_kpf_free(&c);
	kp_t_ok(T, changed, "the save's %s has a byte %ld", fourcc, at);
	return copy;
}

/* A game save keeps the commands queued for the next step, the campaign and the presentation's state; its load runs
 * on with them as the saved game would have, and refuses a save of another data set, or whose queue holds a command
 * the queue does not take (a player past the seats, an empty one), before the game changes. */
static void session_a_game_save_keeps_the_queued_commands_and_the_campaign(KpT *T)
{
	KpSession *m, *other;
	KpSaveIdentity id, wrong;
	KpSaveCampaign camp, got;
	KpSavePresentation pres, got_pres;
	KpStateCrcs expected, after, before;
	KpError err;
	uint8_t *bytes, *a, *b;
	size_t size, as, bs;
	char mission[256];
	if (!ready(T)) return;
	id = identity(T);
	m = session(T, NULL);
	order(T, m); /* the right click is queued, not run */
	memset(&camp, 0, sizeof camp);
	camp.present = 1;
	camp.run.expansion = 1;
	camp.run.row.table = 4; /* table 5 counted from 1 */
	camp.run.row.index = 2; /* index 3 counted from 1 */
	camp.run.mission = 42;
	snprintf(camp.run.pending, sizeof camp.run.pending, "Terran05a.scx");
	camp.progress[1] = 12;
	camp.progress[4] = 43;
	memset(&pres, 0, sizeof pres);
	kp_save_pres_set(&pres, "portrait_ms", 1500);
	kp_t_ok(T, kp_save_encode(m, &id, &camp, &pres, &bytes, &size, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, bytes);
	kp_t_ok(T, kp_save_mission(bytes, size, &id, mission, sizeof mission, &got, &err) == 0, "%s", err.msg);
	kp_t_eq_str(T, mission, MAP, "the save names its mission");
	kp_t_eq(T, got.run.mission, 42, NULL);
	step(T, m, 30);
	crcs(T, m, &expected);
	other = session(T, NULL);
	step(T, other, 9);
	kp_t_ok(T, kp_save_load(other, bytes, size, &id, &got, &got_pres, &err) == 0, "%s", err.msg);
	kp_t_eq(T, kp_save_pres_get(&got_pres, "portrait_ms", -1), 1500, "the presentation's state");
	kp_t_eq(T, other->turns.pending_count, 1, "the queued command");
	kp_t_eq(T, got.run.mission, 42, NULL);
	kp_t_eq(T, got.run.row.table, 4, NULL);
	kp_t_eq(T, got.run.row.index, 2, NULL);
	kp_t_eq_str(T, got.run.pending, "Terran05a.scx", NULL);
	kp_t_eq(T, got.progress[4], 43, NULL);
	kp_t_eq(T, got.progress[1], 12, NULL);
	step(T, other, 30);
	crcs(T, other, &after);
	same_crcs(T, &expected, &after, "continued");
	kp_t_ok(T, kp_save_encode(other, &id, &got, NULL, &a, &as, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, a);
	kp_t_ok(T, kp_save_encode(m, &id, &got, NULL, &b, &bs, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, b);
	kp_t_ok(T, as == bs && memcmp(a, b, as) == 0, "the same save again");
	/* CMDS: u32 the count (1), then the command's u8 player and u16 size */
	kp_t_ok(T, kp_save_load(other, section_byte_changed(T, bytes, size, "CMDS", 4, 0), size, &id, NULL, NULL, &err) == 0,
		"a queued command of player 0 loads: %s", err.msg);
	crcs(T, other, &before);
	wrong = id;
	memset(wrong.source_hash, 'x', sizeof wrong.source_hash);
	kp_t_ok(T, kp_save_load(other, bytes, size, &wrong, NULL, NULL, &err) != 0, "a save of another data set is refused");
	kp_t_ok(T, kp_save_load(other, section_byte_changed(T, bytes, size, "CMDS", 4, KP_TURNS_SLOTS), size, &id, NULL, NULL, &err) != 0
		&& strstr(err.msg, "bad commands") != NULL, "a queued command of player %d is refused: %s", KP_TURNS_SLOTS, err.msg);
	{
		uint8_t *empty = section_byte_changed(T, bytes, size, "CMDS", 5, 0);
		empty = section_byte_changed(T, empty, size, "CMDS", 6, 0);
		kp_t_ok(T, kp_save_load(other, empty, size, &id, NULL, NULL, &err) != 0 && strstr(err.msg, "bad commands") != NULL,
			"an empty queued command is refused: %s", err.msg);
	}
	memcpy(bytes + size - 8, "damaged!", 8);
	kp_t_ok(T, kp_save_load(other, bytes, size, &id, NULL, NULL, &err) != 0, "a damaged save is refused");
	crcs(T, other, &after);
	same_crcs(T, &before, &after, "unchanged");
}

/* A save's CORE section (in its container's bytes). */
static const uint8_t *core_of(KpT *T, const uint8_t *save, size_t size, size_t *core_size, uint32_t *schema)
{
	KpKpf c;
	KpError err;
	const KpKpfSection *core;
	const uint8_t *data = NULL;
	*core_size = 0; /* set on every way out: GCC 13 at -O1 cannot tell a failed kp_t_ok does not return */
	kp_t_ok(T, kp_kpf_parse(&c, save, size, "save", 1, &err) == 0, "%s", err.msg);
	if ((core = kp_kpf_find(&c, "CORE")) != NULL) {
		data = core->data;
		*core_size = core->size;
		*schema = core->schema_version;
	}
	kp_kpf_free(&c);
	kp_t_ok(T, data != NULL, "the save has CORE");
	return data;
}

/* A save's CORE is the native save compressed (u32 its size, a zlib stream: ADR 0021); a save of another build, of
 * other data, a native save of another version and a damaged one are refused as the player is told (kp_save_check:
 * gluAll 67 or 66) and by the load, before the game changes. */
static void session_saves_are_compressed_and_refuse_other_builds(KpT *T)
{
	KpSession *m, *other;
	KpSaveIdentity id, wrong;
	KpStateCrcs before, after;
	KpError err;
	uint8_t *bytes, *native, *v1, *bad;
	const uint8_t *core;
	size_t size, core_size, bad_size, v1_size;
	uLongf native_size, v1_z;
	uint32_t schema = 0;
	if (!ready(T)) return;
	id = identity(T);
	m = session(T, NULL);
	step(T, m, 20);
	kp_t_ok(T, kp_save_encode(m, &id, NULL, NULL, &bytes, &size, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, bytes);
	core = core_of(T, bytes, size, &core_size, &schema);
	native_size = kp_le_u32(core);
	kp_t_eq(T, schema, 2, "CORE's section schema");
	kp_t_ok(T, core_size * 10 < (size_t)native_size, "CORE is compressed: %lu bytes of %lu", (unsigned long)core_size,
		(unsigned long)native_size);
	kp_t_eq(T, kp_save_check(bytes, size, &id, &err), KP_SAVE_LOADABLE, "a save of this build: %s", err.msg);
	/* the native save inflated, and one of version 1 compressed again */
	native = (uint8_t *)malloc((size_t)native_size);
	kp_t_ok(T, native != NULL, "out of memory");
	kp_t_defer(T, free, native);
	kp_t_ok(T, uncompress(native, &native_size, core + 4, (uLong)(core_size - 4)) == Z_OK && native_size == kp_le_u32(core),
		"CORE inflates to its size");
	kp_t_ok(T, memcmp(native, "KPSV", 4) == 0 && kp_le_u32(native + 4) == KP_SAVE_VERSION, "the native save of this version");
	native[4] = 1;
	v1_z = compressBound(native_size);
	v1 = (uint8_t *)malloc(4 + (size_t)v1_z);
	kp_t_ok(T, v1 != NULL, "out of memory");
	kp_t_defer(T, free, v1);
	kp_t_ok(T, compress2(v1 + 4, &v1_z, native, native_size, 1) == Z_OK, "deflate");
	kp_le_put32(v1, (uint32_t)native_size);
	v1_size = 4 + (size_t)v1_z;
	other = session(T, NULL);
	step(T, other, 9);
	crcs(T, other, &before);
	bad = kp_t_save_rebuilt(T, bytes, size, 1, NULL, 0, &bad_size);
	kp_t_eq(T, kp_save_check(bad, bad_size, &id, &err), KP_SAVE_OTHER_BUILD, "a save of schema 1: %s", err.msg);
	kp_t_ok(T, strstr(err.msg, "another build") != NULL, "%s", err.msg);
	kp_t_ok(T, kp_save_load(other, bad, bad_size, &id, NULL, NULL, &err) != 0, "a save of schema 1 does not load");
	wrong = id;
	memset(wrong.source_hash, 'x', sizeof wrong.source_hash);
	kp_t_eq(T, kp_save_check(bytes, size, &wrong, &err), KP_SAVE_OTHER_BUILD, "a save of other data: %s", err.msg);
	bad = kp_t_save_rebuilt(T, bytes, size, KP_SAVE_SCHEMA, v1, v1_size, &bad_size);
	kp_t_eq(T, kp_save_check(bad, bad_size, &id, &err), KP_SAVE_OTHER_BUILD, "a native save of version 1: %s", err.msg);
	kp_t_ok(T, kp_save_load(other, bad, bad_size, &id, NULL, NULL, &err) != 0, "a native save of version 1 does not load");
	kp_t_eq(T, kp_save_check(bytes, 100, &id, &err), KP_SAVE_DAMAGED, "a cut file: %s", err.msg);
	kp_le_put32(v1, (uint32_t)native_size + 1); /* the size prefix wrong */
	bad = kp_t_save_rebuilt(T, bytes, size, KP_SAVE_SCHEMA, v1, v1_size, &bad_size);
	kp_t_ok(T, kp_save_load(other, bad, bad_size, &id, NULL, NULL, &err) != 0 && strstr(err.msg, "damaged") != NULL,
		"a wrong size is refused: %s", err.msg);
	kp_le_put32(v1, KP_SAVE_CORE_MAX + 1);
	bad = kp_t_save_rebuilt(T, bytes, size, KP_SAVE_SCHEMA, v1, v1_size, &bad_size);
	kp_t_eq(T, kp_save_check(bad, bad_size, &id, &err), KP_SAVE_DAMAGED, "a size past the limit: %s", err.msg);
	bad = kp_t_save_rebuilt(T, bytes, size, KP_SAVE_SCHEMA, core, core_size / 2, &bad_size); /* the stream cut */
	kp_t_ok(T, kp_save_load(other, bad, bad_size, &id, NULL, NULL, &err) != 0 && strstr(err.msg, "damaged") != NULL,
		"a cut stream is refused: %s", err.msg);
	crcs(T, other, &after);
	same_crcs(T, &before, &after, "unchanged");
}

/* --- the save file and the profile --- */

static void session_a_save_file_is_written_whole(KpT *T)
{
	char path[256];
	KpError err;
	uint8_t *data;
	size_t size;
	snprintf(path, sizeof path, "build/session_save_%s.kpsave", T->test);
	kp_t_eq(T, kp_write_file_atomic(path, (const uint8_t *)"first", 5, &err), 0, "%s", err.msg);
	kp_t_eq(T, kp_write_file_atomic(path, (const uint8_t *)"second", 6, &err), 0, "%s", err.msg);
	data = kp_read_file(path, &size);
	kp_t_ok(T, data && size == 6 && memcmp(data, "second", 6) == 0, "replaced");
	free(data);
	kp_t_ok(T, kp_write_file_atomic("build/no/such/dir/file", (const uint8_t *)"x", 1, &err) != 0, "refused");
	kp_t_ok(T, err.msg[0] != 0, "the reason");
	data = kp_read_file(path, &size);
	kp_t_ok(T, data != NULL, "the old file stays");
	free(data);
	remove(path);
}

static void session_profile_round_trip(KpT *T)
{
	KpProfile p, q;
	KpError err;
	uint8_t *bytes;
	size_t size;
	char file[128];
	kp_profile_init(&p);
	p.character_count = 2;
	snprintf(p.characters[0].name, sizeof p.characters[0].name, "Kerrigan");
	p.characters[0].time = 3;
	p.characters[0].progress.original[0] = 2;
	snprintf(p.characters[1].name, sizeof p.characters[1].name, "Raynor");
	p.characters[1].time = 5;
	snprintf(p.name, sizeof p.name, "raynor"); /* the name compared without case */
	kp_profile_progress(&p)->original[1] = 7;
	kp_profile_progress(&p)->expansion[2] = 44;
	kp_t_eq(T, p.characters[1].progress.original[1], 7, "the logged-in ID's progress");
	kp_profile_add_save(&p, "First");
	kp_profile_add_save(&p, "Second");
	kp_profile_add_save(&p, "first"); /* names compare without case */
	kp_t_eq(T, p.save_count, 2, NULL);
	kp_t_eq_str(T, p.saves[0].name, "Second", "newest first");
	kp_t_eq_str(T, p.saves[0].owner, "raynor", "the logged-in ID's");
	snprintf(p.name, sizeof p.name, "Kerrigan");
	kp_profile_add_save(&p, "First"); /* another ID's of the same name */
	kp_t_eq(T, p.save_count, 3, NULL);
	snprintf(p.name, sizeof p.name, "raynor");
	kp_t_ok(T, kp_profile_encode(&p, &bytes, &size) == 0, "encoded");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, q.name, "raynor", NULL);
	kp_t_eq(T, q.character_count, 2, "both IDs");
	kp_t_eq_str(T, q.characters[0].name, "Kerrigan", "in their order");
	kp_t_eq(T, q.characters[0].time, 3, NULL);
	kp_t_eq(T, q.characters[0].progress.original[0], 2, "each its own progress");
	kp_t_eq(T, q.characters[0].progress.original[1], 0, NULL);
	kp_t_eq(T, q.characters[1].time, 5, NULL);
	kp_t_eq(T, kp_profile_progress(&q)->original[1], 7, NULL);
	kp_t_eq(T, kp_profile_progress(&q)->expansion[2], 44, NULL);
	kp_t_eq(T, q.save_count, 3, NULL);
	kp_t_eq_str(T, q.saves[0].owner, "Kerrigan", "each save its ID");
	kp_t_eq_str(T, q.saves[2].name, "First", NULL);
	kp_t_eq(T, q.old_save_files, 0, "schema 3's files have their names");
	kp_profile_remove_save(&q, "FIRST"); /* the logged-in ID's only */
	kp_t_eq(T, q.save_count, 2, NULL);
	kp_t_eq_str(T, q.saves[0].owner, "Kerrigan", "the other ID's stays");
	kp_t_ok(T, kp_profile_decode(&q, (const uint8_t *)"junk", 4, &err) != 0, "a damaged profile");
	kp_t_eq(T, q.save_count, 0, "a new profile");
	kp_save_file_name("Kerrigan", "My Save!", file, sizeof file);
	kp_t_eq_str(T, file, "save_kerrigan-my_20save_21.kpsave", "each byte but a letter or digit as _XX");
	kp_save_file_name("", "a", file, sizeof file);
	kp_t_eq_str(T, file, "save_-a.kpsave", "without a login");
	kp_save_old_file_name("My Save!", file, sizeof file);
	kp_t_eq_str(T, file, "save_my_20save_21.kpsave", "before schema 3");
	kp_save_file_name("\320\232", "\320\234 1", file, sizeof file);
	kp_t_eq_str(T, file, "save__d0_9a-_d0_9c_201.kpsave", "UTF-8's bytes");
	{
		static const char *const LONG = "\320\234\320\276\320\271\320\234\320\276\320\271\320\234\320\276\320\271\320\234\320\276\320\271\320\234\320\276\320\271";
		char other[KP_SAVE_FILE_NAME];
		kp_save_file_name(LONG, LONG, file, sizeof file);
		kp_t_eq(T, (int64_t)strlen(file), 5 + 18 + 1 + 18 + 7, "%s: past the part's limit, a hash", file);
		kp_t_ok(T, strncmp(file, "save__h", 7) == 0, "%s", file);
		kp_save_file_name(LONG, "\320\234\320\276\320\271\320\234\320\276\320\271\320\234\320\276\320\271\320\234\320\276\320\271\320\234\320\276\320\272", other, sizeof other);
		kp_t_ok(T, strcmp(file, other) != 0, "another name, another hash");
		kp_save_file_name("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "b", file, sizeof file);
		kp_save_file_name("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "b", other, sizeof other);
		kp_t_eq_str(T, file, other, "the hash ignores the letters' case, as the names do");
	}
}

/* The video options (VOPT) come back; a profile from before the section has the defaults, one from before the lighting
 * its Auto; a value out of its range reads as its default. */
static void session_profile_video_options(KpT *T)
{
	static const uint8_t PROG[8 * KP_CAMPAIGN_RACES] = { 0, 0, 0, 0, 9 }; /* the original's Terran at 9 */
	static const uint8_t SAVES[2] = { 0, 0 };
	static const uint8_t VOPT6[12] = { 125, 0, 1, 0, 1, 0, 0, 0, 0, 0, 1, 0 }; /* the six values before the lighting */
	static const uint8_t VOPT7[14] = { 125, 0, 1, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0 }; /* before the renderer: unlit */
	static const uint8_t VOPT8[16] = { 125, 0, 1, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0 }; /* before the full screen */
	KpProfile p, q;
	KpKpfOut old[4];
	KpError err;
	uint8_t *bytes;
	size_t size;
	int k;
	kp_profile_init(&p);
	kp_t_eq(T, p.video.gamma, KP_UI_GAMMA_DEFAULT, "a new profile's gamma");
	kp_t_eq(T, p.video.portraits, KP_UI_PORTRAITS_ANIMATED, NULL);
	kp_t_eq(T, p.video.graphics, KP_VIDEO_AUTO, NULL);
	kp_t_eq(T, p.video.renderer, KP_VIDEO_AUTO, "a new profile's renderer the platform's");
	p.video.gamma = 125;
	p.video.portraits = KP_UI_PORTRAITS_STILL;
	p.video.graphics = KP_GRAPHICS_HD2;
	p.video.fog = KP_FOG_ORIGINAL;
	p.video.water = KP_WATER_STILL;
	p.video.font = KP_VTEXT_VECTOR;
	p.video.lighting = KP_LIGHTING_OFF;
	p.video.renderer = KP_RENDERER_GPU;
	kp_t_eq(T, p.video.fullscreen, 0, "a new profile's window");
	p.video.fullscreen = 1;
	kp_t_ok(T, kp_profile_encode(&p, &bytes, &size) == 0, "encoded");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_ok(T, memcmp(&q.video, &p.video, sizeof p.video) == 0, "the video options come back");
	/* the profile of the build before VOPT: NAME, PROG and SAVE only */
	memset(old, 0, sizeof old);
	old[0].fourcc = "NAME";
	old[0].payload = (const uint8_t *)"Kerrigan";
	old[0].size = 8;
	old[1].fourcc = "PROG";
	old[1].payload = PROG;
	old[1].size = sizeof PROG;
	old[2].fourcc = "SAVE";
	old[2].payload = SAVES;
	old[2].size = sizeof SAVES;
	for (k = 0; k < 3; k++) old[k].schema_version = 1;
	kp_t_ok(T, kp_kpf_build("PROF", 1, 0, "koprulu", NULL, old, 3, &bytes, &size) == 0, "an older profile");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, q.name, "Kerrigan", NULL);
	kp_t_eq(T, q.character_count, 1, "schema 1's one ID");
	kp_t_eq_str(T, q.characters[0].name, "Kerrigan", NULL);
	kp_t_eq(T, kp_profile_progress(&q)->original[1], 9, "its progress kept");
	kp_t_eq(T, q.video.gamma, KP_UI_GAMMA_DEFAULT, "its gamma the default");
	kp_t_eq(T, q.video.font, KP_VIDEO_AUTO, "its text auto");
	/* the profile of the build before the lighting: VOPT of six values */
	old[3].fourcc = "VOPT";
	old[3].payload = VOPT6;
	old[3].size = sizeof VOPT6;
	old[3].schema_version = 1;
	kp_t_ok(T, kp_kpf_build("PROF", 1, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a profile before the lighting");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.video.gamma, 125, "its gamma");
	kp_t_eq(T, q.video.font, KP_VTEXT_VECTOR, "its text");
	kp_t_eq(T, q.video.lighting, KP_VIDEO_AUTO, "its lighting auto");
	kp_t_eq(T, q.video.renderer, KP_VIDEO_AUTO, "its renderer auto");
	/* the profile of the build before the renderer: VOPT of seven values */
	old[3].payload = VOPT7;
	old[3].size = sizeof VOPT7;
	kp_t_ok(T, kp_kpf_build("PROF", 1, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a profile before the renderer");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.video.lighting, KP_LIGHTING_OFF, "its lighting");
	kp_t_eq(T, q.video.renderer, KP_VIDEO_AUTO, "its renderer auto");
	/* the profile of the build before the full screen: VOPT of eight values */
	old[3].payload = VOPT8;
	old[3].size = sizeof VOPT8;
	kp_t_ok(T, kp_kpf_build("PROF", 1, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a profile before the full screen");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.video.renderer, KP_RENDERER_GPU, "its renderer");
	kp_t_eq(T, q.video.fullscreen, 0, "a window");
	/* values out of range: their defaults */
	p.video.gamma = 20;
	p.video.graphics = 9;
	p.video.portraits = 7;
	p.video.renderer = 5;
	p.video.fullscreen = 7;
	kp_t_ok(T, kp_profile_encode(&p, &bytes, &size) == 0, "encoded");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.video.gamma, KP_UI_GAMMA_DEFAULT, "a gamma out of range");
	kp_t_eq(T, q.video.graphics, KP_VIDEO_AUTO, "an art out of range");
	kp_t_eq(T, q.video.portraits, KP_UI_PORTRAITS_ANIMATED, "portraits out of range");
	kp_t_eq(T, q.video.renderer, KP_VIDEO_AUTO, "a renderer out of range");
	kp_t_eq(T, q.video.fullscreen, 0, "a full screen out of range");
	kp_t_eq(T, q.video.water, KP_WATER_STILL, "the others kept");
}

/* The hotkeys (KEYS, ADR 0032) come back; a profile without the section, or with a damaged one, has the original's keys
 * and the rest of it stays; an entry that names no command or no letter is left out. */
static void session_profile_keys(KpT *T)
{
	static const uint8_t SHORT[] = { KP_UI_LAYOUT_CUSTOM, 2, 0, 5, 0, 'x' };           /* two entries, one there */
	static const uint8_t NO_COUNT[] = { KP_UI_LAYOUT_CUSTOM, 0 };
	static const uint8_t LAYOUT[] = { KP_UI_LAYOUTS, 1, 0, 5, 0, 'x' };                /* no such layout */
	static const uint8_t ENTRIES[] = { KP_UI_LAYOUT_CUSTOM, 6, 0, 0, 0, 'x', 0xff, 0xff, 'x', 5, 0, 'X', 6, 0, 0xff, 7, 0, 0,
		0xff, 7, 'z' };                                                                /* the last one alone is good */
	static const struct { const uint8_t *data; size_t size; const char *what; } DAMAGED[] = {
		{ SHORT, sizeof SHORT, "cut short" }, { NO_COUNT, sizeof NO_COUNT, "without its count" },
		{ LAYOUT, sizeof LAYOUT, "an unknown layout" }, { ENTRIES, 0, "empty" } };
	static const uint8_t PROG[8 * KP_CAMPAIGN_RACES] = { 0 };
	static const uint8_t SAVES[2] = { 0, 0 };
	enum { KEYS = 3, SECTIONS };
	KpUiKeyLayout standard;
	KpProfile p, q;
	KpKpfOut old[SECTIONS];
	KpError err;
	uint8_t *bytes;
	size_t size, k;
	memset(&standard, 0, sizeof standard);
	kp_profile_init(&p);
	kp_t_ok(T, memcmp(&p.keys, &standard, sizeof standard) == 0, "a new profile has the original's keys");
	p.keys.layout = KP_UI_LAYOUT_WASD;
	p.keys.own[1] = 'q';
	p.keys.own[665] = 'x';
	p.keys.own[666] = KP_UI_KEY_NONE; /* its key went to 665, and WASD was chosen */
	p.keys.own[KP_UI_LAYOUT_COMMANDS - 1] = 'a';
	kp_t_ok(T, kp_profile_encode(&p, &bytes, &size) == 0, "encoded");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_ok(T, memcmp(&q.keys, &p.keys, sizeof p.keys) == 0, "the layout and the player's keys come back");
	memset(old, 0, sizeof old);
	old[0].fourcc = "NAME";
	old[0].payload = (const uint8_t *)"Kerrigan";
	old[0].size = 8;
	old[1].fourcc = "PROG";
	old[1].payload = PROG;
	old[1].size = sizeof PROG;
	old[2].fourcc = "SAVE";
	old[2].payload = SAVES;
	old[2].size = sizeof SAVES;
	for (k = 0; k < SECTIONS; k++) old[k].schema_version = 1;
	kp_t_ok(T, kp_kpf_build("PROF", 1, 0, "koprulu", NULL, old, KEYS, &bytes, &size) == 0, "a profile before the section");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_ok(T, memcmp(&q.keys, &standard, sizeof standard) == 0, "the original's keys");
	old[KEYS].fourcc = "KEYS";
	for (k = 0; k < sizeof DAMAGED / sizeof DAMAGED[0]; k++) {
		old[KEYS].payload = DAMAGED[k].data;
		old[KEYS].size = DAMAGED[k].size;
		kp_t_ok(T, kp_kpf_build("PROF", 1, 0, "koprulu", NULL, old, SECTIONS, &bytes, &size) == 0, "%s", DAMAGED[k].what);
		kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s: %s", DAMAGED[k].what, err.msg);
		free(bytes);
		kp_t_ok(T, memcmp(&q.keys, &standard, sizeof standard) == 0, "%s: the original's keys", DAMAGED[k].what);
		kp_t_eq_str(T, q.name, "Kerrigan", "%s: the rest stays", DAMAGED[k].what);
	}
	old[KEYS].payload = ENTRIES;
	old[KEYS].size = sizeof ENTRIES;
	kp_t_ok(T, kp_kpf_build("PROF", 1, 0, "koprulu", NULL, old, SECTIONS, &bytes, &size) == 0, "entries of nothing");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	standard.layout = KP_UI_LAYOUT_CUSTOM;
	standard.own[0x7ff] = 'z';
	kp_t_ok(T, memcmp(&q.keys, &standard, sizeof standard) == 0, "the good entry alone");
	/* what a build before KEYS does with it: a section it does not know is no error */
	old[KEYS].fourcc = "ZZZZ";
	kp_t_ok(T, kp_kpf_build("PROF", 1, 0, "koprulu", NULL, old, SECTIONS, &bytes, &size) == 0, "a section of a later build");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, q.name, "Kerrigan", "the profile without it");
}

/* The options (OPTS, the original's word 0x6d3148): a new profile plays the first start's intro, the word comes back as
 * it was kept, and a profile before schema 4 (without the section) plays the intro once after the update. */
static void session_profile_options(KpT *T)
{
	static const uint8_t CHARS[2] = { 0, 0 };
	static const uint8_t SAVES[2] = { 0, 0 };
	KpProfile p, q;
	KpKpfOut old[4];
	uint8_t opts[4];
	KpError err;
	uint8_t *bytes;
	size_t size;
	int k;
	kp_profile_init(&p);
	kp_t_eq(T, p.options, KP_UI_OPTION_EXPANSION_INTRO | KP_UI_OPTIONS_DEFAULT,
		"a new profile plays the first start's intro, the three sound options on");
	p.options = KP_UI_OPTION_SUBTITLES | 0x40000000u; /* the intro played, the sounds off; a later build's bit kept */
	kp_t_ok(T, kp_profile_encode(&p, &bytes, &size) == 0, "encoded");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.options, KP_UI_OPTION_SUBTITLES | 0x40000000u, "the word comes back");
	memset(old, 0, sizeof old);
	old[0].fourcc = "NAME";
	old[0].payload = (const uint8_t *)"";
	old[1].fourcc = "CHAR";
	old[1].payload = CHARS;
	old[1].size = sizeof CHARS;
	old[2].fourcc = "SAVE";
	old[2].payload = SAVES;
	old[2].size = sizeof SAVES;
	for (k = 0; k < 3; k++) old[k].schema_version = 1;
	kp_t_ok(T, kp_kpf_build("PROF", 3, 0, "koprulu", NULL, old, 3, &bytes, &size) == 0, "a schema 3 profile");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.options, KP_UI_OPTION_EXPANSION_INTRO | KP_UI_OPTIONS_DEFAULT, "it plays the intro once");
	/* schema 4: OPTS with the intro's bit only (and the bit a build before this one hid the cinematics' subtitles by) */
	opts[0] = opts[1] = opts[2] = 0;
	opts[3] = 0x80;
	old[3].fourcc = "OPTS";
	old[3].payload = opts;
	old[3].size = sizeof opts;
	old[3].schema_version = 1;
	kp_t_ok(T, kp_kpf_build("PROF", 4, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a schema 4 profile");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.options, KP_UI_OPTIONS_DEFAULT, "its intro played, a new profile's check boxes");
	opts[1] = (uint8_t)(KP_UI_OPTION_EXPANSION_INTRO >> 8);
	kp_t_ok(T, kp_kpf_build("PROF", 4, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, NULL);
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.options, KP_UI_OPTION_EXPANSION_INTRO | KP_UI_OPTIONS_DEFAULT, "its intro to play kept");
	kp_t_ok(T, kp_kpf_build("PROF", 12, 0, "koprulu", NULL, old, 3, &bytes, &size) == 0, "a later schema's profile");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) != 0, "is not read");
	free(bytes);
}

/* SOPT's bytes of its seven values. */
#define SOPT_VALUES 9

static void sopt_bytes(uint8_t *out, const uint32_t values[SOPT_VALUES])
{
	int k;
	for (k = 0; k < SOPT_VALUES; k++) {
		out[4 * k] = (uint8_t)values[k];
		out[4 * k + 1] = (uint8_t)(values[k] >> 8);
		out[4 * k + 2] = (uint8_t)(values[k] >> 16);
		out[4 * k + 3] = (uint8_t)(values[k] >> 24);
	}
}

/* The options of the sound and speed dialogs and the tips (SOPT, schema 6; the multiplayer scroll speeds appended): the
 * original's defaults in a new profile and in one before the section, the round trip, a value out of the original's range
 * alone a new profile's, a short section's missing values too. */
static void session_profile_settings(KpT *T)
{
	static const uint8_t CHARS[2] = { 0, 0 };
	static const uint8_t SAVES[2] = { 0, 0 };
	static const uint32_t IN_RANGE[SOPT_VALUES] = { 100, 100, 6, 0, 6, 0xfffffffeu, 2, 0, 6 }; /* each range's ends */
	static const uint32_t OUT_OF_RANGE[SOPT_VALUES] = { 101, 101, 7, 7, 7, 1, 0, 7, 7 };
	KpProfile p, q;
	KpKpfOut old[4];
	uint8_t values[4 * SOPT_VALUES];
	KpError err;
	uint8_t *bytes;
	size_t size;
	int k;
	kp_profile_init(&p);
	kp_t_eq(T, p.settings.music, 25, "0x49dfa0's music");
	kp_t_eq(T, p.settings.effects, 50, "0x49dfa0's effects");
	kp_t_eq(T, p.settings.mouse_scroll, 3, "the table's default");
	kp_t_eq(T, p.settings.key_scroll, 3, NULL);
	kp_t_eq(T, p.settings.game_speed, 4, NULL);
	kp_t_eq(T, p.settings.tip, 0, NULL);
	kp_t_eq(T, p.settings.cpu_throttle, 0, NULL);
	kp_t_eq(T, p.settings.multi_mouse_scroll, 3, "m_mscroll's default");
	kp_t_eq(T, p.settings.multi_key_scroll, 3, "m_kscroll's default");
	p.settings.music = 0;
	p.settings.effects = 100;
	p.settings.mouse_scroll = 6;
	p.settings.key_scroll = 1;
	p.settings.game_speed = 2;
	p.settings.tip = 77;
	p.settings.cpu_throttle = 1;
	p.settings.multi_mouse_scroll = 0;
	p.settings.multi_key_scroll = 5;
	kp_t_ok(T, kp_profile_encode(&p, &bytes, &size) == 0, "encoded");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.settings.music, 0, "the round trip");
	kp_t_eq(T, q.settings.effects, 100, NULL);
	kp_t_eq(T, q.settings.mouse_scroll, 6, NULL);
	kp_t_eq(T, q.settings.key_scroll, 1, NULL);
	kp_t_eq(T, q.settings.game_speed, 2, NULL);
	kp_t_eq(T, q.settings.tip, 77, NULL);
	kp_t_eq(T, q.settings.cpu_throttle, 1, NULL);
	kp_t_eq(T, q.settings.multi_mouse_scroll, 0, NULL);
	kp_t_eq(T, q.settings.multi_key_scroll, 5, NULL);
	memset(old, 0, sizeof old);
	old[0].fourcc = "NAME";
	old[0].payload = (const uint8_t *)"";
	old[1].fourcc = "CHAR";
	old[1].payload = CHARS;
	old[1].size = sizeof CHARS;
	old[2].fourcc = "SAVE";
	old[2].payload = SAVES;
	old[2].size = sizeof SAVES;
	old[3].fourcc = "SOPT";
	old[3].payload = values;
	old[3].size = sizeof values;
	for (k = 0; k < 4; k++) old[k].schema_version = 1;
	kp_t_ok(T, kp_kpf_build("PROF", 5, 0, "koprulu", NULL, old, 3, &bytes, &size) == 0, "a schema 5 profile");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_profile_init(&p);
	kp_t_ok(T, memcmp(&q.settings, &p.settings, sizeof p.settings) == 0, "before the section: a new profile's");
	sopt_bytes(values, IN_RANGE);
	kp_t_ok(T, kp_kpf_build("PROF", 6, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "each range's ends");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.settings.music, 100, "read");
	kp_t_eq(T, q.settings.effects, 100, NULL);
	kp_t_eq(T, q.settings.mouse_scroll, 6, NULL);
	kp_t_eq(T, q.settings.key_scroll, 0, NULL);
	kp_t_eq(T, q.settings.game_speed, 6, NULL);
	kp_t_eq(T, q.settings.tip, 0xfffffffeu, "any tip");
	kp_t_eq(T, q.settings.cpu_throttle, 1, "non-zero is on");
	kp_t_eq(T, q.settings.multi_mouse_scroll, 0, NULL);
	kp_t_eq(T, q.settings.multi_key_scroll, 6, NULL);
	sopt_bytes(values, OUT_OF_RANGE);
	kp_t_ok(T, kp_kpf_build("PROF", 6, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "values out of range");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.settings.music, 25, "101: the default");
	kp_t_eq(T, q.settings.effects, 50, "101: the default");
	kp_t_eq(T, q.settings.mouse_scroll, 3, "7: the default");
	kp_t_eq(T, q.settings.key_scroll, 3, "7: the default");
	kp_t_eq(T, q.settings.game_speed, 4, "7: the default");
	kp_t_eq(T, q.settings.tip, 1, "the others read");
	kp_t_eq(T, q.settings.cpu_throttle, 0, NULL);
	kp_t_eq(T, q.settings.multi_mouse_scroll, 3, "7: the default");
	kp_t_eq(T, q.settings.multi_key_scroll, 3, "7: the default");
	sopt_bytes(values, IN_RANGE);
	old[3].size = 4 * 2;
	kp_t_ok(T, kp_kpf_build("PROF", 6, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a short section");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.settings.effects, 100, "what it has");
	kp_t_eq(T, q.settings.game_speed, 4, "the rest a new profile's");
	kp_t_eq(T, q.settings.cpu_throttle, 0, NULL);
	old[3].size = 4 * 7;
	kp_t_ok(T, kp_kpf_build("PROF", 6, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "before the multiplayer pair");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, q.settings.cpu_throttle, 1, "its seven read");
	kp_t_eq(T, q.settings.multi_mouse_scroll, 3, "the appended pair a new profile's");
	kp_t_eq(T, q.settings.multi_key_scroll, 3, NULL);
}

/* LANG keeps the languages the player chose (ADR 0016): a profile before it, a damaged section or an ID that is not
 * letters has none, the rest of the profile read. */
static void session_profile_language(KpT *T)
{
	static const uint8_t CHARS[2] = { 0, 0 };
	static const uint8_t SAVES[2] = { 0, 0 };
	static const uint8_t NOT_AN_ID[] = { 4, 'r', 'u', '/', 'U', 4, 'd', 'e', 'D', 'E' };
	static const uint8_t PAST_ITS_END[] = { 4, 'r', 'u', 'R', 'U', 9, 'd' };
	KpProfile p, q;
	KpKpfOut old[4];
	KpError err;
	uint8_t *bytes;
	size_t size;
	int k;
	kp_profile_init(&p);
	kp_t_eq_str(T, p.text_locale, "", "a new profile: none");
	kp_t_eq_str(T, p.speech_locale, "", NULL);
	snprintf(p.text_locale, sizeof p.text_locale, "ruRU");
	snprintf(p.speech_locale, sizeof p.speech_locale, "enUS");
	p.settings.tip = 9;
	kp_t_ok(T, kp_profile_encode(&p, &bytes, &size) == 0, "encoded");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, q.text_locale, "ruRU", "the round trip");
	kp_t_eq_str(T, q.speech_locale, "enUS", NULL);
	memset(old, 0, sizeof old);
	old[0].fourcc = "NAME";
	old[0].payload = (const uint8_t *)"";
	old[1].fourcc = "CHAR";
	old[1].payload = CHARS;
	old[1].size = sizeof CHARS;
	old[2].fourcc = "SAVE";
	old[2].payload = SAVES;
	old[2].size = sizeof SAVES;
	old[3].fourcc = "LANG";
	for (k = 0; k < 4; k++) old[k].schema_version = 1;
	kp_t_ok(T, kp_kpf_build("PROF", 7, 0, "koprulu", NULL, old, 3, &bytes, &size) == 0, "a schema 7 profile");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_ok(T, q.text_locale[0] == 0 && q.speech_locale[0] == 0, "before the section: none");
	old[3].payload = NOT_AN_ID;
	old[3].size = sizeof NOT_AN_ID;
	kp_t_ok(T, kp_kpf_build("PROF", 8, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "an ID that is not letters");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, q.text_locale, "", "not letters: none");
	kp_t_eq_str(T, q.speech_locale, "deDE", "the other read");
	old[3].payload = PAST_ITS_END;
	old[3].size = sizeof PAST_ITS_END;
	kp_t_ok(T, kp_kpf_build("PROF", 8, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a damaged section");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_ok(T, q.text_locale[0] == 0 && q.speech_locale[0] == 0, "damaged: none");
}

/* Create Game's registry values (CUST: Play Custom's since schema 9, multiplayer's since 10): the round trip; none
 * before the section or the schema, for a value that is not UTF-8 or past the original's 32 bytes, and for a damaged
 * section. */
static void session_profile_custom_choices(KpT *T)
{
	static const uint8_t CHARS[2] = { 0, 0 };
	static const uint8_t SAVES[2] = { 0, 0 };
	static const uint8_t NOT_UTF8[] = { 2, 0xc3, 0x28, 5, 'T', 'e', 'a', 'm', 's' };
	static const uint8_t PAST_ITS_END[] = { 5, 'M', 'e', 'l', 'e', 'e', 9, '1' };
	static const uint8_t SCHEMA_10[] = { 1, 'X', 0, 5, 'M', 'e', 'l', 'e', 'e', 4, 'F', 'a', 's', 't' };
	static const uint8_t SPEED_PAST_ITS_END[] = { 1, 'X', 0, 5, 'M', 'e', 'l', 'e', 'e', 7, 'F' };
	uint8_t too_long[1 + KP_PROFILE_CUSTOM + 1];
	KpProfile p, q;
	KpKpfOut old[4];
	KpError err;
	uint8_t *bytes;
	size_t size;
	int k;
	kp_profile_init(&p);
	kp_t_ok(T, p.custom_type[0] == 0 && p.game_subtype[0] == 0, "a new profile: none");
	snprintf(p.custom_type, sizeof p.custom_type, "Top vs Bottom");
	snprintf(p.game_subtype, sizeof p.game_subtype, "3 vs 1");
	snprintf(p.net_type, sizeof p.net_type, "Melee");
	snprintf(p.game_speed, sizeof p.game_speed, "Fastest");
	snprintf(p.lan_host, sizeof p.lan_host, "game.example.net:7000");
	kp_t_ok(T, kp_profile_encode(&p, &bytes, &size) == 0, "encoded");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, q.custom_type, "Top vs Bottom", "the round trip");
	kp_t_eq_str(T, q.game_subtype, "3 vs 1", NULL);
	kp_t_eq_str(T, q.net_type, "Melee", NULL);
	kp_t_eq_str(T, q.game_speed, "Fastest", NULL);
	kp_t_eq_str(T, q.lan_host, "game.example.net:7000", "the host address");
	memset(old, 0, sizeof old);
	old[0].fourcc = "NAME";
	old[0].payload = (const uint8_t *)"";
	old[1].fourcc = "CHAR";
	old[1].payload = CHARS;
	old[1].size = sizeof CHARS;
	old[2].fourcc = "SAVE";
	old[2].payload = SAVES;
	old[2].size = sizeof SAVES;
	old[3].fourcc = "CUST";
	for (k = 0; k < 4; k++) old[k].schema_version = 1;
	kp_t_ok(T, kp_kpf_build("PROF", 8, 0, "koprulu", NULL, old, 3, &bytes, &size) == 0, "a schema 8 profile");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_ok(T, q.custom_type[0] == 0 && q.game_subtype[0] == 0, "before the section: none");
	old[3].payload = NOT_UTF8;
	old[3].size = sizeof NOT_UTF8;
	kp_t_ok(T, kp_kpf_build("PROF", 9, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a value that is not UTF-8");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, q.custom_type, "", "not UTF-8: none");
	kp_t_eq_str(T, q.game_subtype, "Teams", "the other read");
	kp_t_ok(T, q.net_type[0] == 0 && q.game_speed[0] == 0, "schema 9: no multiplayer values");
	old[3].payload = SCHEMA_10;
	old[3].size = sizeof SCHEMA_10;
	kp_t_ok(T, kp_kpf_build("PROF", 10, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a schema 10 profile");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, q.net_type, "Melee", "schema 10: the game type");
	kp_t_eq_str(T, q.game_speed, "Fast", "and the speed");
	kp_t_eq_str(T, q.lan_host, "", "schema 10: no host address");
	kp_t_ok(T, kp_kpf_build("PROF", 11, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a schema 11 profile");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_ok(T, strcmp(q.net_type, "Melee") == 0 && q.lan_host[0] == 0, "schema 11 without the address: the rest kept");
	old[3].payload = SPEED_PAST_ITS_END;
	old[3].size = sizeof SPEED_PAST_ITS_END;
	kp_t_ok(T, kp_kpf_build("PROF", 10, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a damaged speed");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, q.custom_type, "X", "Play Custom's kept");
	kp_t_ok(T, q.net_type[0] == 0 && q.game_speed[0] == 0, "the multiplayer values damaged: none");
	memset(too_long, 'x', sizeof too_long);
	too_long[0] = KP_PROFILE_CUSTOM;
	too_long[1 + KP_PROFILE_CUSTOM] = 0; /* the subtype's length: "" */
	old[3].payload = too_long;
	old[3].size = sizeof too_long;
	kp_t_ok(T, kp_kpf_build("PROF", 9, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a value of 32 bytes");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, q.custom_type, "", "past 31 bytes: none");
	old[3].payload = PAST_ITS_END;
	old[3].size = sizeof PAST_ITS_END;
	kp_t_ok(T, kp_kpf_build("PROF", 9, 0, "koprulu", NULL, old, 4, &bytes, &size) == 0, "a damaged section");
	kp_t_ok(T, kp_profile_decode(&q, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_ok(T, q.custom_type[0] == 0 && q.game_subtype[0] == 0, "damaged: none");
}

/* The login list carries the IDs both ways: one deleted and a new one created start the new one with no progress, a
 * new ID of a deleted one's name too; the deleted logged-in ID leaves none; the menus' raise reaches its ID only. */
static void session_profile_login_list_deletes_and_creates(KpT *T)
{
	KpProfile *p = (KpProfile *)calloc(1, sizeof *p);
	KpUiProfile list[KP_UI_PROFILES];
	KpCampaignProfile none;
	char names[2][KP_PROFILE_SAVE_NAME];
	int n;
	kp_t_ok(T, p != NULL, "out of memory");
	kp_t_defer(T, free, p);
	kp_profile_init(p);
	kp_campaign_new_profile(&none);
	p->character_count = 2;
	snprintf(p->characters[0].name, sizeof p->characters[0].name, "Old");
	p->characters[0].time = 1;
	p->characters[0].progress.expansion[2] = 32;
	snprintf(p->characters[1].name, sizeof p->characters[1].name, "Other");
	p->characters[1].time = 2;
	p->characters[1].progress.original[1] = 4;
	snprintf(p->name, sizeof p->name, "Other");
	kp_profile_add_save(p, "kept");
	snprintf(p->name, sizeof p->name, "Old");
	kp_profile_add_save(p, "gone");
	n = kp_profile_login_list(p, list, KP_UI_PROFILES);
	kp_t_eq(T, n, 2, NULL);
	kp_t_eq_str(T, list[0].name, "Old", NULL);
	kp_t_eq(T, list[0].progress[5], 32, "the expansion's Protoss");
	kp_t_eq(T, list[1].time, 2, NULL);
	/* Old deleted: the list's one ID, the logged-in one gone */
	list[0] = list[1];
	kp_profile_from_login_list(p, list, 1, NULL);
	kp_t_eq(T, p->character_count, 1, NULL);
	kp_t_eq_str(T, p->name, "", "no logged-in ID");
	kp_t_ok(T, kp_profile_progress(p) == &p->unnamed, "the progress of none");
	kp_t_eq(T, p->save_count, 1, "the deleted ID's saves leave");
	kp_t_eq_str(T, p->saves[0].name, "kept", NULL);
	/* a new ID logged in (the same name as the deleted one's): no progress; Other keeps its own */
	memset(&list[1], 0, sizeof list[1]);
	snprintf(list[1].name, sizeof list[1].name, "old");
	list[1].time = 3;
	list[1].progress[2] = 1; /* the menus' raise: the episode it started */
	kp_profile_from_login_list(p, list, 2, "old");
	kp_t_eq(T, p->character_count, 2, NULL);
	kp_t_eq_str(T, p->name, "old", NULL);
	kp_t_eq(T, kp_profile_progress(p)->expansion[2], 0, "no progress of the deleted ID");
	kp_t_eq(T, kp_profile_progress(p)->original[2], 1, "the menus' raise");
	kp_t_eq(T, p->characters[0].progress.original[1], 4, "the other ID's own");
	kp_t_eq(T, p->characters[0].progress.original[2], 0, NULL);
	none.original[2] = 1;
	kp_t_ok(T, memcmp(kp_profile_progress(p), &none, sizeof none) == 0, "nothing else");
	kp_t_eq(T, kp_profile_save_list(p, names, 2), 0, "no saves of the deleted ID");
	/* the menus left without a login keep the logged-in ID */
	kp_profile_from_login_list(p, list, 2, "");
	kp_t_eq_str(T, p->name, "old", NULL);
}

static int renamed_count;
static char renamed[2][2][200];

static int rename_but_b(void *ud, const char *from, const char *to)
{
	(void)ud;
	if (renamed_count < 2) {
		snprintf(renamed[renamed_count][0], sizeof renamed[0][0], "%s", from);
		snprintf(renamed[renamed_count][1], sizeof renamed[0][1], "%s", to);
		renamed_count++;
	}
	return strcmp(from, "save_b.kpsave") != 0;
}

static int dropped_count;

static void count_dropped(void *ud, const KpProfileSave *save)
{
	(void)ud;
	(void)save;
	dropped_count++;
}

/* The saves are each ID's (the original's save\<ID>\): its list, its oldest dropped at its limit, its saves dropped
 * with it; a profile before schema 3 gives its one list to the logged-in ID, whose files are renamed once (one that
 * fails leaves the list). */
/* A profile before schema 7 has its names in windows-1252: they read as UTF-8, and a save whose name was not ASCII
 * moves from its file of the old bytes. */
static void session_profile_names_become_utf8(KpT *T)
{
	static const uint8_t SAVES[] = { 2, 0, 3, 'K', 0xe9, 'r', 3, 'S', 0xe9, 'v', 3, 'K', 0xe9, 'r', 3, 'a', 'b', 'c' };
	static uint8_t chars[2 + 1 + 3 + 4 + 4 * 2 * KP_PROFILE_WORD_RACES];
	KpKpfOut old[3];
	KpProfile *p = (KpProfile *)calloc(1, sizeof *p);
	KpError err;
	uint8_t *bytes;
	size_t size;
	int k;
	kp_t_ok(T, p != NULL, "out of memory");
	kp_t_defer(T, free, p);
	memset(chars, 0, sizeof chars);
	chars[0] = 1;
	chars[2] = 3;
	chars[3] = 'K';
	chars[4] = 0xe9;
	chars[5] = 'r';
	memset(old, 0, sizeof old);
	old[0].fourcc = "NAME";
	old[0].payload = (const uint8_t *)"K\351r";
	old[0].size = 3;
	old[1].fourcc = "CHAR";
	old[1].payload = chars;
	old[1].size = sizeof chars;
	old[2].fourcc = "SAVE";
	old[2].payload = SAVES;
	old[2].size = sizeof SAVES;
	for (k = 0; k < 3; k++) old[k].schema_version = 1;
	kp_t_ok(T, kp_kpf_build("PROF", 6, 0, "koprulu", NULL, old, 3, &bytes, &size) == 0, "a schema 6 profile");
	kp_t_ok(T, kp_profile_decode(p, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, p->name, "K\303\251r", NULL);
	kp_t_eq_str(T, p->characters[0].name, "K\303\251r", NULL);
	kp_t_eq_str(T, p->saves[0].owner, "K\303\251r", NULL);
	kp_t_eq_str(T, p->saves[0].name, "S\303\251v", NULL);
	kp_t_eq(T, p->old_save_files, KP_SAVE_FILES_BYTES, "the files keep the old bytes");
	renamed_count = 0;
	kp_t_eq(T, kp_profile_rename_old_saves(p, rename_but_b, NULL), 1, NULL);
	kp_t_eq(T, renamed_count, 2, "both: each has its owner's bytes");
	kp_t_eq_str(T, renamed[1][0], "save_k_e9r-s_e9v.kpsave", "the last first");
	kp_t_eq_str(T, renamed[1][1], "save_k_c3_a9r-s_c3_a9v.kpsave", NULL);
	kp_t_eq_str(T, renamed[0][0], "save_k_e9r-abc.kpsave", NULL);
	kp_t_eq_str(T, renamed[0][1], "save_k_c3_a9r-abc.kpsave", NULL);
	kp_t_eq(T, p->old_save_files, 0, "once");
	/* schema 7's names are as they are */
	kp_t_ok(T, kp_kpf_build("PROF", 7, 0, "koprulu", NULL, old, 3, &bytes, &size) == 0, NULL);
	kp_t_ok(T, kp_profile_decode(p, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, p->old_save_files, 0, NULL);
	kp_t_eq_str(T, p->saves[0].name, "S\351v", "stray bytes kept");
}

static void session_profile_saves_per_id(KpT *T)
{
	static const uint8_t SAVES[6] = { 2, 0, 1, 'a', 1, 'b' };
	static const uint8_t CHARS[2] = { 0, 0 };
	static const uint8_t PROG[8 * KP_CAMPAIGN_RACES] = { 0 };
	static char limit[KP_PROFILE_SAVES + 1][KP_PROFILE_SAVE_NAME];
	KpProfile *p = (KpProfile *)calloc(1, sizeof *p);
	char names[4][KP_PROFILE_SAVE_NAME];
	KpKpfOut old[3];
	KpError err;
	uint8_t *bytes;
	size_t size;
	int k;
	kp_t_ok(T, p != NULL, "out of memory");
	kp_t_defer(T, free, p);
	kp_profile_init(p);
	p->character_count = 2;
	snprintf(p->characters[0].name, sizeof p->characters[0].name, "Fenix");
	snprintf(p->characters[1].name, sizeof p->characters[1].name, "Zeratul");
	kp_t_eq_str(T, kp_profile_save_owner(p), "", "no login: none's");
	kp_profile_add_save(p, "loose");
	snprintf(p->name, sizeof p->name, "zeratul");
	kp_t_eq_str(T, kp_profile_save_owner(p), "zeratul", NULL);
	kp_profile_add_save(p, "shared");
	snprintf(p->name, sizeof p->name, "Fenix");
	kp_profile_add_save(p, "shared");
	kp_profile_add_save(p, "mine");
	kp_t_eq(T, kp_profile_save_list(p, names, 4), 2, "Fenix's two");
	kp_t_eq_str(T, names[0], "mine", "newest first");
	kp_t_eq_str(T, names[1], "shared", NULL);
	snprintf(p->name, sizeof p->name, "Nobody");
	kp_t_eq(T, kp_profile_save_list(p, names, 4), 1, "an ID not listed: none's");
	kp_t_eq_str(T, names[0], "loose", NULL);
	/* an ID at its limit loses its oldest, the others' stay */
	snprintf(p->name, sizeof p->name, "Fenix");
	for (k = 0; k < KP_PROFILE_SAVES; k++) {
		char name[16];
		snprintf(name, sizeof name, "n%d", k);
		kp_profile_add_save(p, name);
	}
	kp_t_eq(T, kp_profile_save_list(p, limit, KP_PROFILE_SAVES + 1), KP_PROFILE_SAVES, "Fenix at its limit");
	kp_t_eq_str(T, limit[0], "n253", "the newest first");
	kp_t_eq_str(T, limit[KP_PROFILE_SAVES - 1], "n0", "shared and mine, the oldest, gone");
	kp_t_eq(T, p->save_count, KP_PROFILE_SAVES + 2, "Zeratul's and none's kept");
	kp_t_eq_str(T, p->saves[p->save_count - 1].name, "loose", NULL);
	kp_t_eq_str(T, p->saves[p->save_count - 2].owner, "zeratul", NULL);
	dropped_count = 0;
	kp_profile_drop_saves(p, "FENIX", count_dropped, NULL);
	kp_t_eq(T, dropped_count, KP_PROFILE_SAVES, "each given before it leaves");
	kp_t_eq(T, p->save_count, 2, NULL);
	/* schema 2: one list, every ID's */
	memset(old, 0, sizeof old);
	old[0].fourcc = "NAME";
	old[0].payload = (const uint8_t *)"Kerrigan";
	old[0].size = 8;
	old[1].fourcc = "CHAR";
	old[1].payload = CHARS;
	old[1].size = sizeof CHARS;
	old[2].fourcc = "SAVE";
	old[2].payload = SAVES;
	old[2].size = sizeof SAVES;
	for (k = 0; k < 3; k++) old[k].schema_version = 1;
	kp_t_ok(T, kp_kpf_build("PROF", 2, 0, "koprulu", NULL, old, 3, &bytes, &size) == 0, "a schema 2 profile");
	kp_t_ok(T, kp_profile_decode(p, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq(T, p->save_count, 2, NULL);
	kp_t_eq_str(T, p->saves[0].owner, "", "no IDs: none's");
	kp_t_eq(T, p->old_save_files, 1, "the files keep the old names");
	renamed_count = 0;
	kp_t_eq(T, kp_profile_rename_old_saves(p, rename_but_b, NULL), 1, "renamed");
	kp_t_eq(T, renamed_count, 2, NULL);
	kp_t_eq_str(T, renamed[1][0], "save_a.kpsave", NULL);
	kp_t_eq_str(T, renamed[1][1], "save_-a.kpsave", NULL);
	kp_t_eq(T, p->save_count, 1, "a file that cannot be renamed leaves the list");
	kp_t_eq_str(T, p->saves[0].name, "a", NULL);
	kp_t_eq(T, kp_profile_rename_old_saves(p, rename_but_b, NULL), 0, "once");
	/* schema 1: the one ID's */
	old[1].fourcc = "PROG";
	old[1].payload = PROG;
	old[1].size = sizeof PROG;
	kp_t_ok(T, kp_kpf_build("PROF", 1, 0, "koprulu", NULL, old, 3, &bytes, &size) == 0, "a schema 1 profile");
	kp_t_ok(T, kp_profile_decode(p, bytes, size, &err) == 0, "%s", err.msg);
	free(bytes);
	kp_t_eq_str(T, p->saves[1].owner, "Kerrigan", "the logged-in ID's");
	kp_t_eq(T, kp_profile_save_list(p, names, 4), 2, NULL);
}

/* At OK the profile keeps the run's video options, but not a command-line flag's value for its one run: an option a
 * flag gave keeps the profile's value unless the dialog changed it. */
static void session_profile_commit_keeps_the_flags_out(KpT *T)
{
	KpVideoSettings profile, run, flags;
	memset(&flags, 0, sizeof flags);
	profile.gamma = KP_UI_GAMMA_DEFAULT;
	profile.portraits = KP_UI_PORTRAITS_ANIMATED;
	profile.graphics = profile.fog = profile.water = profile.font = profile.lighting = KP_VIDEO_AUTO;
	profile.renderer = KP_VIDEO_AUTO;
	profile.fullscreen = 0;
	flags.fog = KP_FOG_ORIGINAL; /* --fog original */
	flags.renderer = KP_RENDERER_GL; /* --gfx gl */
	flags.graphics = KP_GRAPHICS_ORIGINAL; /* --graphics original */
	flags.lighting = KP_LIGHTING_OFF; /* --lighting off */
	run = profile;
	run.lighting = KP_LIGHTING_OFF;      /* the flag's, untouched in the dialog */
	run.renderer = KP_RENDERER_GL;       /* the flag's, untouched in the dialog */
	run.gamma = 120;
	run.fog = KP_FOG_ORIGINAL;           /* the flag's, untouched in the dialog */
	run.graphics = KP_GRAPHICS_HD2;      /* the dialog's over the flag's */
	run.water = KP_WATER_ANIMATED;       /* the dialog's, no flag */
	run.fullscreen = 1;                  /* the window's of now: --fullscreen's, or the player's, kept at its change */
	kp_profile_commit_video(&profile, &run, &flags, KP_VIDEO_GIVEN_FOG | KP_VIDEO_GIVEN_GRAPHICS
		| KP_VIDEO_GIVEN_LIGHTING | KP_VIDEO_GIVEN_RENDERER);
	kp_t_eq(T, profile.gamma, 120, "the gamma kept");
	kp_t_eq(T, profile.fog, KP_VIDEO_AUTO, "the fog's flag not kept");
	kp_t_eq(T, profile.graphics, KP_GRAPHICS_HD2, "the art the dialog changed kept");
	kp_t_eq(T, profile.water, KP_WATER_ANIMATED, "the water kept");
	kp_t_eq(T, profile.font, KP_VIDEO_AUTO, NULL);
	kp_t_eq(T, profile.lighting, KP_VIDEO_AUTO, "the lighting's flag not kept");
	kp_t_eq(T, profile.renderer, KP_VIDEO_AUTO, "--gfx not kept");
	kp_t_eq(T, profile.fullscreen, 0, "the full screen not the OK's to keep");
	run.renderer = KP_RENDERER_GPU; /* the dialog's, the next start's */
	kp_profile_commit_video(&profile, &run, &flags, KP_VIDEO_GIVEN_RENDERER);
	kp_t_eq(T, profile.renderer, KP_RENDERER_GPU, "the renderer the dialog changed kept over --gfx");
	kp_profile_commit_video(&profile, &run, &flags, 0);
	kp_t_eq(T, profile.fog, KP_FOG_ORIGINAL, "without the flag the run's fog kept");
}


/* --- replays (kp_record.h, kp_rep.h) --- */

#define REPLAY_STEPS 60

/* A recorded session of the map: the Marines ordered away, a reorder 30 steps later and a last select; the CRCs of
 * every step in crc[] (*steps of them); the replay's file. */
static void record_game(KpT *T, KpRep *rep, KpStateCrcs *crc, int *steps)
{
	KpSession *s = loaded(T, MAP, &kp_t_data(T)->files);
	KpSessionStart start;
	KpError err;
	int k;
	static const uint8_t BACK[10] = { 0x14, 0x40, 0x04, 0x40, 0x04, 0, 0, 0xe4, 0, 0 };
	static const uint8_t NONE[2] = { 0x09, 0 };
	kp_session_start_defaults(&start);
	start.seed = SEED;
	start.mission_index = kp_oracle_mission_index(".", MAP);
	start.record = 1;
	if (kp_session_start(s, &start) != 0) kp_t_fail(T, "the game does not start: %s", s->error);
	kp_t_guard(T, s->g);
	*steps = 0;
	for (k = 0; k < REPLAY_STEPS; k++) {
		if (k == 0) {
			order(T, s);
			crcs(T, s, &crc[(*steps)++]);
		}
		if (k == 30) kp_session_command(s, BACK, sizeof BACK, -1);
		if (k == REPLAY_STEPS - 1) kp_session_command(s, NONE, sizeof NONE, -1); /* the last block: never fed */
		step(T, s, 1);
		crcs(T, s, &crc[(*steps)++]);
	}
	kp_t_ok(T, kp_session_replay_file(s, NULL, rep, &err) == 0, "%s", err.msg);
}

static void free_rep(void *p)
{
	kp_rep_free((KpRep *)p);
	free(p);
}

static KpRep *rep_new(KpT *T)
{
	KpRep *r = (KpRep *)calloc(1, sizeof *r);
	if (!r) kp_t_fail(T, "out of memory");
	kp_t_defer(T, free_rep, r);
	return r;
}

/* The replay's playback, through its file, runs the recorded game: the same state at every step (the state CRCs,
 * full vision aside) until the last block, which the feed never dispatches, then the end. */
static void session_replay_plays_the_recorded_game(KpT *T)
{
	static KpStateCrcs recorded[REPLAY_STEPS + 2], got;
	KpEvent ev;
	KpRep *rep, *back;
	KpSession *p;
	KpSessionStart start;
	KpError err;
	uint8_t *file;
	size_t size;
	int steps, k, found, c;
	if (!ready(T)) return;
	rep = rep_new(T);
	back = rep_new(T);
	record_game(T, rep, recorded, &steps);
	kp_t_eq(T, kp_rep_campaign(rep), (int)kp_oracle_mission_index(".", MAP), "the campaign row");
	kp_t_eq(T, kp_rep_seed(rep), SEED, "the seed");
	kp_t_ok(T, rep->record_size > 0 && rep->chk_size > 0, "the record and the map");
	kp_t_ok(T, kp_rep_write(rep, &file, &size, &err) == 0, "%s", err.msg);
	kp_t_ok(T, kp_rep_read(back, file, size, NULL, &err) == 0, "%s", err.msg);
	free(file);
	p = loaded(T, MAP, &kp_t_data(T)->files);
	kp_session_start_defaults(&start);
	kp_t_eq(T, kp_session_replay_start(&start, back), 0, "a replay V1 plays");
	if (kp_session_start(p, &start) != 0) kp_t_fail(T, "the playback does not start: %s", p->error);
	kp_t_guard(T, p->g);
	kp_t_ok(T, kp_session_playing(p) && p->g->w->replay && p->g->local_vision == 0xff, "a playback with full vision");
	/* recorded[k] is the state after k + 1 steps (the first the select's) */
	for (k = 0; k < steps; k++) {
		step(T, p, 1);
		if (k == steps - 1) break; /* the step of the last block's command */
		crcs(T, p, &got);
		for (c = 0; c < recorded[k].count; c++) {
			uint32_t v = kp_state_crc(&got, recorded[k].names[c], &found);
			/* the result dialog's clock (step's clock_result) does not run in a replay (TickResultDialogTimer
			 * 0x4be340) */
			if (strcmp(recorded[k].names[c], "step") == 0) continue;
			kp_t_eq(T, v, recorded[k].crcs[c], "step %d: %s", k, recorded[k].names[c]);
		}
	}
	kp_t_ok(T, !kp_session_replay_ended(p), "not ended before the header's frames");
	while (kp_event_take(p->g, &ev)) {}
	step(T, p, 1);
	kp_t_ok(T, kp_session_replay_ended(p) && p->g->replay_paused, "the end pauses the playback");
	{
		int64_t frame = kp_scalar(p->g, KP_FRAME);
		int results = 0;
		step(T, p, 3);
		kp_t_eq(T, kp_scalar(p->g, KP_FRAME), frame, "no frame after the end");
		/* FeedReplayCommands 0x4769b0's ShowVictoryDialog 0x4bcff0, once */
		while (kp_event_take(p->g, &ev)) {
			if (ev.kind == KP_EVENT_GAME_RESULT) results++, kp_t_eq(T, ev.a, 3, "the victory dialog's result");
		}
		kp_t_eq(T, results, 1, "one result at the record's end");
	}
	/* the View Players dialog's OK (0x441980..0x4426d0): the vision's players, or all of them revealed */
	{
		int64_t human = (int64_t)1 << p->g->local_player;
		kp_replay_set_vision(p->g, human, 0);
		kp_t_ok(T, p->g->local_vision == human && p->g->w->local_vision == human && !p->g->w->replay_reveal,
			"the human's vision");
		kp_replay_set_vision(p->g, 0, 1);
		kp_t_ok(T, (p->g->local_vision & human) && p->g->w->replay_reveal, "the map revealed");
	}
}

/* The live commands of a playback: the ones outside the replay filter are dropped, the replay speed command sets the
 * multiplier (10 steps per clock step from 8 on), its paused byte stops the frames. */
static void session_replay_speed_and_live_commands(KpT *T)
{
	static KpStateCrcs recorded[REPLAY_STEPS + 2];
	static const uint8_t SPEED8[10] = { 0x56, 0, 4, 0, 0, 0, 8, 0, 0, 0 }, PAUSED[10] = { 0x56, 1, 4, 0, 0, 0, 8, 0, 0, 0 };
	static const uint8_t SELECT_NONE[2] = { 0x09, 0 };
	KpRep *rep;
	KpSession *p;
	KpSessionStart start;
	int steps;
	int64_t frame;
	if (!ready(T)) return;
	rep = rep_new(T);
	record_game(T, rep, recorded, &steps);
	p = loaded(T, MAP, &kp_t_data(T)->files);
	kp_session_start_defaults(&start);
	kp_t_eq(T, kp_session_replay_start(&start, rep), 0, NULL);
	if (kp_session_start(p, &start) != 0) kp_t_fail(T, "the playback does not start: %s", p->error);
	kp_t_guard(T, p->g);
	kp_t_eq(T, kp_session_steps_per_tick(p), 1, NULL);
	kp_session_command(p, SELECT_NONE, sizeof SELECT_NONE, -1);
	kp_session_command(p, SPEED8, sizeof SPEED8, -1);
	step(T, p, 1);
	kp_t_eq(T, p->g->replay_multiplier, 8, "the multiplier");
	kp_t_eq(T, kp_scalar(p->g, KP_SPEED), 4, "the speed");
	kp_t_eq(T, p->clock.speed, 5, "the clock's speed");
	kp_t_eq(T, kp_clock_step_ms(&p->clock), 56 / 8, "the clock's step");
	kp_t_eq(T, kp_session_steps_per_tick(p), 10, "ten frames a clock step");
	kp_session_command(p, PAUSED, sizeof PAUSED, -1);
	step(T, p, 1);
	frame = kp_scalar(p->g, KP_FRAME);
	step(T, p, 2);
	kp_t_eq(T, kp_scalar(p->g, KP_FRAME), frame, "paused: no frames");
	kp_t_eq(T, p->g->replay_paused, 1, NULL);
}

/* A save of recorded game s with its REPL's version changed (the section's CRC made right again) is refused, and
 * leaves the game and its record as they were. */
static void damaged_record_refused(KpT *T, KpSession *s, const KpSaveIdentity *id)
{
	KpKpf c;
	KpError err;
	const KpKpfSection *r;
	uint8_t *bytes, *e;
	size_t size, before, after;
	uint32_t table, crc;
	int k;
	int64_t frame;
	kp_t_ok(T, kp_save_encode(s, id, NULL, NULL, &bytes, &size, &err) == 0, "%s", err.msg);
	kp_t_ok(T, kp_kpf_parse(&c, bytes, size, "save", 1, &err) == 0, "%s", err.msg);
	r = kp_kpf_find(&c, "REPL");
	kp_t_ok(T, r != NULL && r->size >= 4, "the save's REPL");
	if (r == NULL || r->size < 4) {
		kp_kpf_free(&c);
		free(bytes);
		return;
	}
	bytes[r->offset] ^= 0xff; /* the version */
	crc = kp_crc32(bytes + r->offset, r->size);
	table = kp_le_u32(bytes + 104);
	for (k = 0; k < c.section_count; k++) {
		e = bytes + table + (size_t)k * KP_KPF_ENTRY_SIZE;
		if (memcmp(e, "REPL", 4) != 0) continue;
		e[20] = (uint8_t)crc;
		e[21] = (uint8_t)(crc >> 8);
		e[22] = (uint8_t)(crc >> 16);
		e[23] = (uint8_t)(crc >> 24);
	}
	kp_kpf_free(&c);
	(void)kp_record_bytes(s->rec, &before);
	frame = kp_scalar(s->g, KP_FRAME);
	kp_t_ok(T, kp_save_load(s, bytes, size, id, NULL, NULL, &err) != 0, "a damaged record refused");
	free(bytes);
	(void)kp_record_bytes(s->rec, &after);
	kp_t_eq(T, (int64_t)after, (int64_t)before, "the record as it was");
	kp_t_eq(T, kp_scalar(s->g, KP_FRAME), frame, "the game as it was");
	kp_t_ok(T, s->rec_loads == 1 && !s->rec_lost, "no load counted, the replay not lost");
}

/* A recorded game's save keeps its record (REPL, the open block closed); its load restores it, a damaged one is refused,
 * a save without one leaves the record empty and the replay lost. */
static void session_replay_record_in_a_save(KpT *T)
{
	KpSession *s, *plain;
	KpSessionStart start;
	KpSaveIdentity id;
	KpError err;
	uint8_t *bytes, *old;
	size_t size, old_size, n;
	const uint8_t *rec;
	size_t at_save;
	if (!ready(T)) return;
	id = identity(T);
	s = loaded(T, MAP, &kp_t_data(T)->files);
	kp_session_start_defaults(&start);
	start.seed = SEED;
	start.mission_index = kp_oracle_mission_index(".", MAP);
	start.record = 1;
	if (kp_session_start(s, &start) != 0) kp_t_fail(T, "the game does not start: %s", s->error);
	kp_t_guard(T, s->g);
	order(T, s);
	step(T, s, 5);
	kp_t_ok(T, kp_save_encode(s, &id, NULL, NULL, &bytes, &size, &err) == 0, "%s", err.msg);
	(void)kp_record_bytes(s->rec, &at_save);
	order(T, s);
	step(T, s, 5);
	(void)kp_record_bytes(s->rec, &n);
	kp_t_ok(T, n > at_save, "more recorded after the save");
	kp_t_ok(T, kp_save_load(s, bytes, size, &id, NULL, NULL, &err) == 0, "%s", err.msg);
	free(bytes);
	rec = kp_record_bytes(s->rec, &n);
	kp_t_eq(T, (int64_t)n, (int64_t)at_save, "the save's record back");
	kp_t_ok(T, rec != NULL && s->rec_loads == 1 && !s->rec_lost, "one load, the record kept");
	damaged_record_refused(T, s, &id);
	/* a save of a game not recorded: no REPL */
	plain = session(T, NULL);
	step(T, plain, 2);
	kp_t_ok(T, kp_save_encode(plain, &id, NULL, NULL, &old, &old_size, &err) == 0, "%s", err.msg);
	kp_t_ok(T, kp_save_load(s, old, old_size, &id, NULL, NULL, &err) == 0, "%s", err.msg);
	free(old);
	(void)kp_record_bytes(s->rec, &n);
	kp_t_eq(T, (int64_t)n, 0, "the record lost");
	kp_t_ok(T, s->rec_lost, "the replay unverified");
}


/* --- a custom map's game (ADR 0024) --- */

static void free_map(void *p)
{
	kp_data_map_close((KpDataMap *)p);
	free(p);
}

/* The test scenario's CHK as a custom map (a scenario alone, over the data's files), as its replay or save gives it. */
static KpDataMap *custom_map(KpT *T, const uint8_t *chk, size_t size)
{
	KpDataMap *map = (KpDataMap *)calloc(1, sizeof *map);
	uint8_t *copy = (uint8_t *)malloc(size ? size : 1);
	KpError err;
	if (!map || !copy) kp_t_fail(T, "out of memory");
	memcpy(copy, chk, size);
	kp_t_ok(T, kp_data_map_from_chk(map, &kp_t_data(T)->files, copy, size, "marine_group.scx", &err) == 0, "%s", err.msg);
	kp_t_defer(T, free_map, map);
	return map;
}

/* A session of the custom map's game read for load, loaded (not started) under its key "maps/<name>". */
static KpSession *map_loaded(KpT *T, KpDataMap *map, KpChkLoad load)
{
	const KpData *d = kp_t_data(T);
	KpSession *s = (KpSession *)calloc(1, sizeof *s);
	KpMission m;
	KpError err;
	if (!s) kp_t_fail(T, "out of memory");
	kp_t_defer(T, free_session, s);
	kp_t_ok(T, kp_data_map_mission(map, load, &m, &err) == 0, "%s", err.msg);
	kp_t_eq(T, m.load, load, "the mission's load");
	if (kp_session_load_from(s, &d->shared, &d->dat, &m, "maps/marine_group.scx", &map->files) != 0)
		kp_t_fail(T, "the game does not load: %s", s->error);
	return s;
}

/* Its Use Map Settings game */
static KpSession *custom_loaded(KpT *T, KpDataMap *map) { return map_loaded(T, map, KP_CHK_UMS); }

/* The lobby's setup of the map: its CHK's humans and computers as the lobby's (6 human, 5 computer), named; the
 * slots 8..11 none (Storm ID -1, as every network replay's header has them). */
static void custom_setup(const KpMission *m, KpGameSetup *setup)
{
	int p;
	memset(setup, 0, sizeof *setup);
	memcpy(setup->template_record, KP_TEMPLATE_UMS, KP_TEMPLATE_SIZE);
	for (p = 0; p < KP_SETUP_SLOTS; p++) setup->storm[p] = -1;
	for (p = 0; p < 8; p++) {
		setup->storm[p] = -1;
		if (m->owners[p] == 6 && setup->slots == 0) {
			setup->type[p] = KP_CTRL_HUMAN;
			setup->storm[p] = 0;
			snprintf(setup->name[p], sizeof setup->name[p], "%s", "Tester");
		} else if (m->owners[p] == 5) {
			setup->type[p] = KP_CTRL_LOBBY_COMPUTER;
		}
		setup->race[p] = m->races[p];
		setup->force[p] = setup->type[p] ? m->force_player[p] + 1 : 0;
		if (setup->type[p]) setup->slots++;
	}
}

static int setup_eq(const KpGameSetup *a, const KpGameSetup *b)
{
	int p;
	if (memcmp(a->template_record, b->template_record, KP_TEMPLATE_SIZE) != 0 || a->multiplayer != b->multiplayer
		|| a->slots != b->slots || a->started != b->started)
		return 0;
	for (p = 0; p < KP_SETUP_SLOTS; p++) {
		if (a->storm[p] != b->storm[p] || a->type[p] != b->type[p] || a->race[p] != b->race[p] || a->force[p] != b->force[p]
			|| strcmp(a->name[p], b->name[p]) != 0)
			return 0;
	}
	for (p = 0; p < 8; p++) {
		if (a->user_select[p] != b->user_select[p] || a->color[p] != b->color[p]) return 0;
	}
	return 1;
}

/* The started records of a lobby's Use Map Settings setup without random races or starts: StartGame's slot types
 * (SetupGameSlots 0x479340: a lobby computer plays as a computer, an open or closed slot is empty). */
static int started_as_the_lobby(const KpGameSetup *started, const KpGameSetup *lobby)
{
	int p;
	if (!started->started || memcmp(started->template_record, lobby->template_record, KP_TEMPLATE_SIZE) != 0
		|| started->slots != lobby->slots)
		return 0;
	for (p = 0; p < KP_SETUP_SLOTS; p++) {
		int64_t type = lobby->type[p] == KP_CTRL_LOBBY_COMPUTER ? (int64_t)KP_CTRL_COMPUTER
			: lobby->type[p] == KP_CTRL_OPEN || lobby->type[p] == KP_CTRL_CLOSED ? 0 : lobby->type[p];
		if (started->type[p] != type || started->storm[p] != lobby->storm[p] || strcmp(started->name[p], lobby->name[p]) != 0)
			return 0;
	}
	return 1;
}

/* A custom map's game: started from its setup (the game keeps it), its replay's header holds the template, the slots
 * and the names and plays the game back from its own CHK; its save holds the map (MAPC) and loads into the game its map
 * and setup start again. */
static void session_a_custom_maps_game(KpT *T)
{
	static KpStateCrcs recorded[REPLAY_STEPS + 2], got;
	KpSession *s, *p, *again;
	KpDataMap *map, *from_replay, *from_save;
	KpSessionStart start;
	KpSaveIdentity id;
	KpSaveMap saved;
	KpGameSetup setup, back;
	KpRepPlayer human;
	KpRep *rep;
	KpMission m;
	KpError err;
	uint8_t *bytes;
	size_t size;
	int k, c, found, steps = 0;
	if (!ready(T)) return;
	id = identity(T);
	if (!kp_oracle_mission(".", MAP, &m, &err)) kp_t_fail(T, "%s", err.msg);
	map = custom_map(T, m.blob, m.chk_size);
	custom_setup(&m, &setup);
	kp_mission_free(&m);
	s = custom_loaded(T, map);
	kp_session_start_defaults(&start);
	start.seed = SEED;
	start.record = 1;
	start.has_setup = 1;
	start.setup = setup;
	if (kp_session_start(s, &start) != 0) kp_t_fail(T, "the game does not start: %s", s->error);
	kp_t_guard(T, s->g);
	kp_t_ok(T, started_as_the_lobby(&s->g->setup, &setup), "the game keeps its setup, started");
	kp_t_eq(T, kp_scalar(s->g, KP_MISSION_INDEX), 0, "a custom map's game is row 0");
	for (k = 0; k < REPLAY_STEPS; k++) {
		if (k == 0) {
			order(T, s);
			crcs(T, s, &recorded[steps++]);
		}
		if (k == REPLAY_STEPS - 1) {
			static const uint8_t NONE[2] = { 0x09, 0 };
			kp_session_command(s, NONE, sizeof NONE, -1); /* the last block: never fed */
		}
		if (k == 20) kp_t_ok(T, kp_save_encode(s, &id, NULL, NULL, &bytes, &size, &err) == 0, "%s", err.msg);
		step(T, s, 1);
		crcs(T, s, &recorded[steps++]);
	}
	/* the replay's header: the setup's template, slots and names; its setup plays the game back */
	rep = rep_new(T);
	kp_t_ok(T, kp_session_replay_file(s, NULL, rep, &err) == 0, "%s", err.msg);
	kp_t_eq(T, kp_rep_campaign(rep), 0, "row 0");
	kp_t_ok(T, memcmp(rep->header + KP_REP_TEMPLATE, KP_TEMPLATE_UMS, KP_TEMPLATE_SIZE) == 0, "the template");
	kp_t_eq(T, rep->header[KP_REP_GAME_TYPE], KP_TEMPLATE_UMS[KP_TEMPLATE_TYPE], "the type again");
	kp_t_eq(T, rep->header[KP_REP_SLOTS], (int)setup.slots, "the slots");
	kp_rep_player(rep, (int)s->g->local_player, &human);
	kp_t_ok(T, strcmp(human.name, "Tester") == 0 && human.storm == 0, "the human's record: %s", human.name);
	kp_rep_setup(rep, &back);
	kp_t_ok(T, setup_eq(&back, &s->g->setup), "kp_rep_setup: the started setup, its colours and user-select flags");
	from_replay = custom_map(T, rep->chk, rep->chk_size);
	p = custom_loaded(T, from_replay);
	kp_session_start_defaults(&start);
	kp_t_eq(T, kp_session_replay_start(&start, rep), 0, "a custom replay plays");
	kp_t_ok(T, start.has_setup && start.mission_index == 0, "from its header's setup");
	start.replay_as_game = 1;
	start.objective_count = -1;
	if (kp_session_start(p, &start) != 0) kp_t_fail(T, "the playback does not start: %s", p->error);
	kp_t_guard(T, p->g);
	for (k = 0; k < steps - 2; k++) {
		step(T, p, 1);
		crcs(T, p, &got);
		for (c = 0; c < recorded[k].count; c++) {
			if (strcmp(recorded[k].names[c], "step") == 0) continue; /* the result dialog's clock */
			kp_t_eq(T, kp_state_crc(&got, recorded[k].names[c], &found), recorded[k].crcs[c], "playback step %d: %s", k,
				recorded[k].names[c]);
		}
	}
	/* the save: its MAPC, a game started again from it, the save loaded into that game */
	kp_t_eq(T, kp_save_map(bytes, size, &id, &saved, &err), 1, "a custom map's save has its map: %s", err.msg);
	from_save = custom_map(T, saved.chk, saved.chk_size);
	kp_t_ok(T, saved.chk_size == from_replay->chk_size && memcmp(saved.chk, rep->chk, saved.chk_size) == 0, "the map");
	kp_t_eq(T, saved.load, KP_CHK_UMS, "the load");
	kp_t_ok(T, setup_eq(&saved.setup, &s->g->setup), "the started setup");
	free(saved.chk);
	again = custom_loaded(T, from_save);
	kp_session_start_defaults(&start);
	start.seed = SEED;
	start.has_setup = 1;
	start.setup = saved.setup;
	if (kp_session_start(again, &start) != 0) kp_t_fail(T, "the game does not start again: %s", again->error);
	kp_t_guard(T, again->g);
	kp_t_ok(T, kp_save_load(again, bytes, size, &id, NULL, NULL, &err) == 0, "%s", err.msg);
	free(bytes);
	step(T, again, 1);
	crcs(T, again, &got);
	same_crcs(T, &recorded[21], &got, "the loaded save's next step"); /* saved after 21 steps */
	/* a campaign scenario's save has no map */
	again = session(T, NULL);
	kp_t_ok(T, kp_save_encode(again, &id, NULL, NULL, &bytes, &size, &err) == 0, "%s", err.msg);
	kp_t_eq(T, kp_save_map(bytes, size, &id, &saved, &err), 0, "no MAPC");
	free(bytes);
}

#define TERRAN01 "missions/terran/terran01"
#define LEADERS 5            /* KpGameSetup's leader[] and race_summary[], MAPC's last fields (i64 each) */
#define LOBBY_RACES 8

/* A team game's save holds its whole setup: the forces' leaders (0x5264ab) and the lobby's races (0x5264a0) with the
 * records, so the game started again from it has the saved one's trigger lists, one a leader, and the save loads. A
 * save whose MAPC is of another version is another build's to the lists (kp_save_check), one whose leader is no slot
 * is damaged. */
static void a_team_games_save_keeps_its_leaders(KpT *T)
{
	static const char *const NEED[] = { TERRAN01, NULL };
	KpSession *s, *again;
	KpDataMap *map, *from_save;
	KpSessionStart start;
	KpSaveIdentity id;
	KpSaveMap saved;
	KpStateCrcs expected, got;
	KpGameSetup setup;
	KpMission m;
	KpError err;
	uint8_t *bytes, *bad;
	size_t size;
	int k;
	if (!kp_t_ready(T, "test_session.a_team_games_save_keeps_its_leaders", NEED)) return;
	id = identity(T);
	if (!kp_oracle_mission(".", TERRAN01, &m, &err)) kp_t_fail(T, "%s", err.msg);
	map = custom_map(T, m.blob, m.chk_size);
	kp_mission_free(&m);
	kp_t_team_setup(&setup, KP_RACE_ZERG, KP_RACE_TERRAN);
	setup.template_record[KP_TEMPLATE_VICTORY] = KP_VICTORY_MELEE; /* the game's own triggers, every player's */
	s = map_loaded(T, map, KP_CHK_MELEE);
	kp_session_start_defaults(&start);
	start.seed = SEED;
	start.has_setup = 1;
	start.setup = setup;
	start.local_storm = 1;
	if (kp_session_start(s, &start) != 0) kp_t_fail(T, "the game does not start: %s", s->error);
	kp_t_guard(T, s->g);
	kp_t_ok(T, s->g->setup.leader[1] == 1 && s->g->setup.leader[2] == 2, "two teams, led by slots 1 and 2");
	step(T, s, 5);
	kp_t_ok(T, kp_save_encode(s, &id, NULL, NULL, &bytes, &size, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, bytes);
	step(T, s, 1);
	crcs(T, s, &expected);
	kp_t_eq(T, kp_save_check(bytes, size, &id, &err), KP_SAVE_LOADABLE, "the save: %s", err.msg);
	kp_t_eq(T, kp_save_map(bytes, size, &id, &saved, &err), 1, "its map: %s", err.msg);
	from_save = custom_map(T, saved.chk, saved.chk_size);
	free(saved.chk);
	again = map_loaded(T, from_save, saved.load);
	kp_session_start_defaults(&start);
	start.seed = SEED;
	start.has_setup = 1;
	start.setup = saved.setup;
	start.local_storm = 1;
	if (kp_session_start(again, &start) != 0) kp_t_fail(T, "the game does not start again: %s", again->error);
	kp_t_guard(T, again->g);
	kp_t_ok(T, kp_save_load(again, bytes, size, &id, NULL, NULL, &err) == 0, "%s", err.msg);
	step(T, again, 1);
	crcs(T, again, &got);
	same_crcs(T, &expected, &got, "the loaded save's next step");
	for (k = 0; k < LEADERS; k++) kp_t_eq(T, saved.setup.leader[k], s->g->setup.leader[k], "force %d's leader", k);
	for (k = 0; k < LOBBY_RACES; k++)
		kp_t_eq(T, saved.setup.race_summary[k], s->g->setup.race_summary[k], "slot %d's race in the lobby", k);
	/* refusals */
	bad = section_byte_changed(T, bytes, size, "MAPC", 0, 0xfe); /* the version */
	kp_t_eq(T, kp_save_check(bad, size, &id, &err), KP_SAVE_OTHER_BUILD, "another MAPC: %s", err.msg);
	kp_t_ok(T, kp_save_map(bad, size, &id, &saved, &err) < 0 && strstr(err.msg, "another build") != NULL, "%s", err.msg);
	bad = section_byte_changed(T, bytes, size, "MAPC", -8 * (LEADERS - 1), LOBBY_RACES); /* force 1's leader */
	kp_t_ok(T, kp_save_map(bad, size, &id, &saved, &err) < 0 && strstr(err.msg, "damaged") != NULL,
		"a leader that is no slot: %s", err.msg);
}

/* The original's own replays of the emulator's campaign chains (phase RP, stage RP0; private): each game is one cheat
 * command at the end, whose block the playback never dispatches. */
static const struct {
	const char *file, *mission;
	int expansion;
} ORIGINAL_REPLAYS[] = {
	{ "koprulu-private/emu/rp/rp-terran01/replays/01-m02.rep", TERRAN01, 0 },
	{ "koprulu-private/emu/rp/rp-zerg01/replays/01-m12.rep", "missions/zerg/zerg01", 0 },
	{ "koprulu-private/emu/rp/rp-xprotoss01/replays/01-m32.rep", "missions/expprotoss/protoss01", 1 },
};

/* The original's game recorded by a session: the same start, its recorded commands given at their frames as the
 * local player's, stepped to its frame count. The header (but the players' names, the flow's: the profile's and
 * AssignDefaultComputerPlayerNames 0x4074a0's), the command record and the map must equal the original's byte for byte (RP2's acceptance (c)). With KP_REP_OUT the
 * file is written there as <mission>.rep for the emulator (sc_emulator replay, acceptance (d)). */
static void original_recorded_again(KpT *T, const char *path, const char *mission, int expansion)
{
	KpSession *s;
	KpSessionStart start;
	KpRep *orig, *ours;
	KpError err;
	uint8_t *file;
	size_t size, at = 0;
	int k;
	orig = rep_new(T);
	ours = rep_new(T);
	file = kp_t_read(T, path, &size);
	kp_t_ok(T, kp_rep_read(orig, file, size, NULL, &err) == 0, "%s: %s", path, err.msg);
	s = (KpSession *)calloc(1, sizeof *s);
	if (!s) kp_t_fail(T, "out of memory");
	kp_t_defer(T, free_session, s);
	{
		KpMission m;
		const KpData *d = kp_t_data(T);
		if (!kp_oracle_mission(".", mission, &m, &err)) kp_t_fail(T, "%s", err.msg);
		if (kp_session_load_from(s, &d->shared, &d->dat, &m, mission, &d->files) != 0) kp_t_fail(T, "%s", s->error);
	}
	kp_session_start_defaults(&start);
	kp_t_eq(T, kp_session_replay_start(&start, orig), 0, "%s: a replay V1", path);
	kp_t_eq(T, start.expansion, expansion, "%s: the Brood War flag", path);
	start.replay = NULL;
	start.record = 1;
	if (kp_session_start(s, &start) != 0) kp_t_fail(T, "%s: the game does not start: %s", path, s->error);
	kp_t_guard(T, s->g);
	/* a session has no interface: a transmission's wait the original's sound ended (kp_trigger_release_wait) holds
	 * the triggers, so the result may come at another frame and pause the game; the steps stop there */
	while (kp_scalar(s->g, KP_FRAME) < (int64_t)kp_rep_frames(orig) && s->tick < 4 * (int64_t)kp_rep_frames(orig)) {
		int64_t frame = kp_scalar(s->g, KP_FRAME);
		KpEvent e;
		while (at + 5 <= orig->record_size) {
			const uint8_t *b = orig->record + at;
			size_t payload = b[4], o = 0;
			if ((int64_t)(b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24) != frame) break;
			while (o < payload) {
				int len = kp_record_command_length(b + 5 + o + 1, payload - o - 1);
				kp_t_ok(T, len > 0 && (size_t)len + 1 <= payload - o, "%s: a command the record walk knows", path);
				kp_t_ok(T, kp_session_command(s, b + 5 + o + 1, (size_t)len, -1) == 0, "%s: %s", path, s->error);
				o += 1 + (size_t)len;
			}
			at += 5 + payload;
		}
		if (!kp_session_step(s, NULL)) kp_t_fail(T, "%s: step at frame %lld: %s", path, (long long)frame, s->error);
		while (kp_event_take(s->g, &e)) {
		}
	}
	kp_t_eq(T, (int64_t)at, (int64_t)orig->record_size, "%s: every recorded command given", path);
	kp_t_ok(T, kp_session_replay_file(s, NULL, ours, &err) == 0, "%s", err.msg);
	kp_t_eq(T, (int64_t)ours->chk_size, (int64_t)orig->chk_size, "%s: the map's size", path);
	kp_t_ok(T, memcmp(ours->chk, orig->chk, orig->chk_size) == 0, "%s: the map's bytes", path);
	kp_t_eq(T, (int64_t)ours->record_size, (int64_t)orig->record_size, "%s: the record's size", path);
	kp_t_ok(T, memcmp(ours->record, orig->record, orig->record_size) == 0, "%s: the record's bytes", path);
	for (k = 0; k < KP_REP_HEADER_SIZE; k++) {
		int in_names = k >= KP_REP_PLAYER_RECORDS && k < KP_REP_COLORS && (k - KP_REP_PLAYER_RECORDS) % KP_REP_PLAYER_SIZE >= 11;
		if (k >= KP_REP_GAME_NAME && k < KP_REP_GAME_NAME + KP_REP_GAME_NAME_SIZE) continue; /* the profile's */
		if (k >= KP_REP_FRAMES && k < KP_REP_FRAMES + 4 && kp_rep_frames(ours) != kp_rep_frames(orig)) continue;
		if (in_names) continue;
		kp_t_eq(T, ours->header[k], orig->header[k], "%s: header +0x%x", path, k);
	}
	if (getenv("KP_REP_OUT")) {
		char out[KP_T_PATH];
		const char *stem = strrchr(mission, '/') ? strrchr(mission, '/') + 1 : mission;
		uint8_t *bytes;
		FILE *fp;
		kp_t_ok(T, kp_rep_write(ours, &bytes, &size, &err) == 0, "%s", err.msg);
		kp_t_defer(T, free, bytes);
		snprintf(out, sizeof out, "%s/%s.rep", getenv("KP_REP_OUT"), stem);
		fp = fopen(out, "wb");
		kp_t_ok(T, fp && fwrite(bytes, 1, size, fp) == size, "%s: not written", out);
		fclose(fp);
		kp_t_log(T, "replay: %s, %u frames", out, (unsigned)kp_rep_frames(ours));
	}
}

static void session_replay_records_as_the_original(KpT *T)
{
	static const char *const NEED[] = { KP_T_DATA, NULL };
	size_t k;
	int done = 0;
	if (!kp_t_ready(T, "test_session", NEED)) return;
	for (k = 0; k < sizeof ORIGINAL_REPLAYS / sizeof ORIGINAL_REPLAYS[0]; k++) {
		int mark = kp_t_mark(T);
		if (!kp_t_has(T, ORIGINAL_REPLAYS[k].file) || !kp_t_has(T, ORIGINAL_REPLAYS[k].mission)) continue;
		original_recorded_again(T, ORIGINAL_REPLAYS[k].file, ORIGINAL_REPLAYS[k].mission, ORIGINAL_REPLAYS[k].expansion);
		kp_t_release(T, mark);
		done++;
	}
	if (!done) kp_t_skip(T, "the original's replays are private files");
}

/* --- the replays of the golden games (phase RP, stage RP2's acceptance) --- */

#define GOLDEN "tests/golden/oracle/"
#define CHECK_EVERY_LONG 16 /* the plays' and runs' steps compared (a divergence stays) */
#define DIAG_STEPS 64      /* the first steps whose categories a mismatch names */
static KpStateCrcs diag[DIAG_STEPS];

/* One hash of a step's state lines (kp_dump_hash: the recording and its playback are both Koprulu's, in this process;
 * the category CRCs of diag name a mismatch's lines). */
static uint64_t state_hash(KpT *T, KpSession *s)
{
	uint64_t h;
	kp_t_ok(T, kp_dump_hash(s->g, 0, &h) == 0, "state hash");
	return h;
}

/* A step of a golden's session, its events taken (a session without the interface has nobody to read them). */
static int golden_step(KpSession *s)
{
	KpEvent e;
	int ok = kp_session_step(s, NULL);
	while (kp_event_take(s->g, &e)) {
	}
	return ok;
}

static KpSession *golden_session(KpT *T, const KpReplay *r)
{
	const KpData *d = kp_t_data(T);
	KpSession *s = (KpSession *)calloc(1, sizeof *s);
	KpMission m;
	KpError err;
	if (!s) kp_t_fail(T, "out of memory");
	kp_t_defer(T, free_session, s);
	if (!kp_oracle_mission(".", r->mission, &m, &err)) kp_t_fail(T, "%s", err.msg);
	if (kp_session_load_from(s, &d->shared, &d->dat, &m, r->mission, &d->files) != 0) kp_t_fail(T, "%s", s->error);
	return s;
}

/* The frame of a record's last block (never fed), -1 for an empty record. */
static int64_t last_block_frame(const KpRep *rep)
{
	size_t at = 0;
	int64_t frame = -1;
	while (at + 5 <= rep->record_size) {
		frame = (int64_t)(rep->record[at] | rep->record[at + 1] << 8 | rep->record[at + 2] << 16 | (uint32_t)rep->record[at + 3] << 24);
		at += 5 + rep->record[at + 4];
	}
	return frame;
}

/* Golden g's game recorded by a session (its local player's commands at their turns; the interface's events are the
 * presentation's, which a session has none of), its file played by another: the same state at the steps compared
 * until the last block's frame, then the end. The mismatches go to bad. */
static void golden_plays_back(KpT *T, const char *name, const KpJson *g, int every, KpBuf *bad)
{
	KpReplay *r = kp_t_replay(T);
	KpSession *a, *b;
	KpSessionStart start;
	KpRep *rep = rep_new(T), *back = rep_new(T);
	KpError err;
	uint8_t *file;
	size_t size;
	uint64_t *hash;
	int64_t steps, k, last_frame, unrecorded = -1;
	int next = 0, local_only = 1;
	if (kp_replay_from_golden(r, ".", g, &err) != 0) kp_t_fail(T, "%s: %s", name, err.msg);
	steps = r->last > 2 ? r->last - 2 : 0;
	hash = (uint64_t *)calloc((size_t)steps + 1, sizeof *hash);
	if (!hash) kp_t_fail(T, "out of memory");
	kp_t_defer(T, free, hash);
	a = golden_session(T, r);
	kp_session_start_defaults(&start);
	start.seed = r->seed;
	start.expansion = r->expansion;
	start.mission_index = r->mission_index;
	start.record = 1;
	if (kp_session_start(a, &start) != 0) kp_t_fail(T, "%s: the game does not start: %s", name, a->error);
	kp_t_guard(T, a->g);
	for (k = 0; k < steps; k++) {
		int64_t turn = kp_scalar(a->g, KP_TURN);
		while (next < r->command_count && r->commands[next].turn <= turn) {
			const KpReplayCommand *c = &r->commands[next++];
			if (c->turn < turn) continue; /* RunGame's first turn's: the session's start runs it without commands */
			if (c->command.player != a->g->local_player) {
				local_only = 0;
				continue;
			}
			/* a save's or a load's effects on the game (kp_save_game_effects) are not recorded (0x4ef2fc), in 1.17's
			 * replays neither: the playback is compared up to it */
			if (unrecorded < 0 && c->command.size && (c->command.bytes[0] == 0x06 || c->command.bytes[0] == 0x07)) unrecorded = k;
			kp_session_command(a, c->command.bytes, c->command.size, -1);
		}
		if (!golden_step(a)) kp_t_fail(T, "%s: step %lld: %s", name, (long long)k, a->error);
		if (k % every == 0 || k == steps - 1) hash[k] = state_hash(T, a);
		if (k < DIAG_STEPS) crcs(T, a, &diag[k]);
	}
	kp_t_ok(T, kp_session_replay_file(a, NULL, rep, &err) == 0, "%s: %s", name, err.msg);
	kp_t_ok(T, kp_rep_write(rep, &file, &size, &err) == 0, "%s", err.msg);
	kp_t_defer(T, free, file);
	kp_t_ok(T, kp_rep_read(back, file, size, NULL, &err) == 0, "%s: %s", name, err.msg);
	last_frame = last_block_frame(back);
	b = golden_session(T, r);
	kp_session_start_defaults(&start);
	kp_t_eq(T, kp_session_replay_start(&start, back), 0, "%s: a replay V1", name);
	start.replay_as_game = 1;
	start.objective_count = -1; /* the recorded game's briefing */
	if (kp_session_start(b, &start) != 0) kp_t_fail(T, "%s: the playback does not start: %s", name, b->error);
	kp_t_guard(T, b->g);
	for (k = 0; k < steps; k++) {
		int64_t frame = kp_scalar(b->g, KP_FRAME);
		if (!golden_step(b)) kp_t_fail(T, "%s: playback step %lld: %s", name, (long long)k, b->error);
		if (last_frame >= 0 && frame >= last_frame) break;
		if (unrecorded >= 0 && k >= unrecorded) break;
		/* a game paused by a trigger stands at its frame: the playback ends when it reaches the recorded game's last */
		if (kp_session_replay_ended(b) && frame >= (int64_t)kp_rep_frames(back)) break;
		if ((k % every == 0 || k == steps - 1) && state_hash(T, b) != hash[k]) {
			kp_buf_printf(bad, "%s%s at step %lld%s", bad->size ? ", " : "", name, (long long)k,
				local_only ? "" : " (other players' commands left out)");
			if (k < DIAG_STEPS) {
				KpStateCrcs got;
				int c, found;
				crcs(T, b, &got);
				for (c = 0; c < diag[k].count; c++) {
					if (kp_state_crc(&got, diag[k].names[c], &found) != diag[k].crcs[c]) kp_buf_printf(bad, " %s", diag[k].names[c]);
				}
			}
			return;
		}
		if (kp_session_replay_ended(b)) {
			kp_buf_printf(bad, "%s%s ended at step %lld", bad->size ? ", " : "", name, (long long)k);
			return;
		}
	}
	if (!kp_session_replay_ended(b) && unrecorded < 0 && (last_frame < 0 || last_frame >= kp_scalar(b->g, KP_FRAME))) {
		kp_t_ok(T, golden_step(b) && kp_session_replay_ended(b), "%s: the end after the header's frames", name);
	}
}

static void goldens_play_back(KpT *T, const char *index_path, const char *dir, int every)
{
	static const char *const NEED[] = { KP_T_DATA, NULL };
	const KpJson *index;
	const unsigned char *mine;
	KpBuf *bad;
	char path[256];
	int k;
	if (!kp_t_ready(T, "test_session", NEED)) return;
	snprintf(path, sizeof path, GOLDEN "%s", index_path);
	if (!kp_t_has(T, path)) kp_t_skip(T, "no %s", path);
	index = kp_t_golden(T, path);
	snprintf(path, sizeof path, GOLDEN "%s/%%s.json", dir);
	mine = kp_t_mine_goldens(T, index, path);
	bad = kp_t_buf(T);
	for (k = 0; k < kp_json_len(index); k++) {
		const char *name = kp_json_str(kp_json_at(index, k), "");
		int mark = kp_t_mark(T);
		if (!mine[k]) continue;
		snprintf(path, sizeof path, GOLDEN "%s/%s.json", dir, name);
		golden_plays_back(T, name, kp_t_golden(T, path), every, bad);
		kp_t_release(T, mark);
	}
	kp_t_ok(T, bad->size == 0, "playbacks differ: %s", kp_buf_text(bad));
}

static void replay_scenarios_play_back(KpT *T) { goldens_play_back(T, "scenarios/index.json", "scenarios", 1); }
/* KP_REPLAY_EVERY=1: the plays and runs compared at every step too (the acceptance's full run; slower) */
static int check_every_long(void)
{
	const char *v = getenv("KP_REPLAY_EVERY");
	int n = v ? atoi(v) : 0;
	return n > 0 ? n : CHECK_EVERY_LONG;
}

static void replay_plays_play_back(KpT *T) { goldens_play_back(T, "plays/index.json", "plays", check_every_long()); }
static void replay_runs_play_back(KpT *T) { goldens_play_back(T, "runs/index.json", "runs", check_every_long()); }

/* --- a network game's seats (phase M, stage M6; ADR 0025) --- */

static void free_hub(void *p) { kp_hub_free((KpTurnHub *)p); }

static KpTurnHub *hub_new(KpT *T, int seats, int frames_per_turn)
{
	KpTurnHub *h = kp_hub_new(seats, frames_per_turn);
	if (!h) kp_t_fail(T, "out of memory");
	kp_t_defer(T, free_hub, h);
	return h;
}

/* The turn hub alone: the first turns at the start, a turn every frames per turn, each turn's commands by the Storm IDs
 * from 7 down, a seat ahead of the others waits, a full turn is sent first and a command past the bound is dropped,
 * the latency command's extra turns (the lowest Storm ID's of a turn last). */
static void hub_runs_the_seats_turns(KpT *T)
{
	static const uint8_t A[3] = { 0x13, 1, 0 }, B[3] = { 0x13, 2, 0 }, C[3] = { 0x13, 3, 0 }; /* hotkeys 1..3 */
	static const uint8_t LAT1[2] = { 0x55, 1 }, LAT2[2] = { 0x55, 9 };
	uint8_t big[KP_HUB_MESSAGE];
	KpTurnHub *h;
	const KpCommand *list;
	int count, k, frames;
	kp_t_eq(T, kp_hub_frames_per_turn(6, KP_HUB_TURNS_PER_SECOND), 2, "Fastest at 8 turns a second: 2 frames a turn");
	kp_t_eq(T, kp_hub_frames_per_turn(0, KP_HUB_TURNS_PER_SECOND), 1, "Slowest: 1");
	kp_t_eq(T, kp_hub_frames_per_turn(6, 0), 1, "no turns per second: 20, 1 frame");
	kp_t_ok(T, kp_hub_new(0, 1) == NULL && kp_hub_new(KP_HUB_SEATS + 1, 1) == NULL, "a seat count outside: none");
	h = hub_new(T, 3, 3);
	kp_t_eq(T, kp_hub_begin(h), -1, "no Storm IDs yet: no start");
	kp_t_eq(T, kp_hub_seat(h, 0, 4, 2), 0, "seat 0: record 4, Storm ID 2");
	kp_t_eq(T, kp_hub_seat(h, 1, 0, 0), 0, "seat 1: record 0, Storm ID 0");
	kp_t_eq(T, kp_hub_seat(h, 2, 1, 2), -1, "a Storm ID twice");
	kp_t_eq(T, kp_hub_seat(h, 2, 1, 1), 0, "seat 2: record 1, Storm ID 1");
	kp_t_eq(T, kp_hub_frame(h, 0, &list, &count), KP_HUB_WAIT, "before the start: waits");
	kp_t_eq(T, kp_hub_begin(h), 0, "the start");
	for (k = 0; k < 3; k++) kp_t_eq(T, kp_hub_in_transit(h, k), KP_HUB_IN_TRANSIT, "seat %d: the first turns sent", k);
	/* the commands queued now are in each seat's third turn (two in transit before it, sent by its first turn) */
	kp_t_eq(T, kp_hub_submit(h, 0, A, sizeof A), 0, "seat 0's command");
	kp_t_eq(T, kp_hub_submit(h, 1, B, sizeof B), 0, "seat 1's command");
	kp_t_eq(T, kp_hub_submit(h, 2, C, sizeof C), 0, "seat 2's command");
	kp_t_eq(T, kp_hub_first_turn(h, 0, &list, &count), KP_HUB_TURN, "RunGame's turn");
	kp_t_eq(T, count, 0, "the first turns are empty");
	kp_t_eq(T, kp_hub_first_turn(h, 0, &list, &count), KP_HUB_WAIT, "one first turn");
	for (k = 1; k < 3; k++) kp_t_eq(T, kp_hub_first_turn(h, k, &list, &count), KP_HUB_TURN, "seat %d's first turn", k);
	/* seat 0: turn 1 at its first frame, two frames between, turn 2 with the commands */
	kp_t_eq(T, kp_hub_frame(h, 0, &list, &count), KP_HUB_TURN, "turn 1");
	kp_t_eq(T, count, 0, "turn 1 empty");
	kp_t_eq(T, kp_hub_frame(h, 0, &list, &count), KP_HUB_BETWEEN, "a frame between");
	kp_t_eq(T, kp_hub_frame(h, 0, &list, &count), KP_HUB_BETWEEN, "a frame between");
	kp_t_eq(T, kp_hub_frame(h, 0, &list, &count), KP_HUB_TURN, "turn 2");
	kp_t_eq(T, count, 3, "every seat's command");
	if (count == 3) {
		kp_t_ok(T, list[0].player == 4 && list[0].bytes[1] == 1, "Storm ID 2's first, as its record");
		kp_t_ok(T, list[1].player == 1 && list[1].bytes[1] == 3, "then Storm ID 1's");
		kp_t_ok(T, list[2].player == 0 && list[2].bytes[1] == 2, "Storm ID 0's last");
	}
	/* seat 0 is ahead: the seats' turn 3 is not sent yet */
	for (frames = 0; frames < 2; frames++) (void)kp_hub_frame(h, 0, &list, &count);
	kp_t_eq(T, kp_hub_frame(h, 0, &list, &count), KP_HUB_WAIT, "a seat ahead waits for the others' turn");
	kp_t_eq(T, kp_hub_frame(h, 0, &list, &count), KP_HUB_WAIT, "and polls again");
	/* the latency: two in one turn (each seat's third, queued after the first turns), the lowest Storm ID's last; the
	 * next sends keep 2 + 1 in transit */
	h = hub_new(T, 3, 1);
	for (k = 0; k < 3; k++) kp_t_eq(T, kp_hub_seat(h, k, k, 2 - k), 0, "seat %d", k);
	kp_t_eq(T, kp_hub_begin(h), 0, "the start");
	for (k = 0; k < 3; k++) kp_t_eq(T, kp_hub_first_turn(h, k, &list, &count), KP_HUB_TURN, "seat %d's first turn", k);
	kp_t_eq(T, kp_hub_submit(h, 2, LAT1, sizeof LAT1), 0, "Storm ID 0's latency 1");
	kp_t_eq(T, kp_hub_submit(h, 0, LAT2, sizeof LAT2), 0, "Storm ID 2's latency 9 (2 at most)");
	for (frames = 0; frames < 6; frames++) {
		for (k = 0; k < 3; k++) kp_t_eq(T, kp_hub_frame(h, k, &list, &count), KP_HUB_TURN, "seat %d's turn %d", k, frames + 1);
	}
	for (k = 0; k < 3; k++) {
		kp_t_eq(T, kp_hub_target(h, k), KP_HUB_IN_TRANSIT + 1, "seat %d's target: the lowest Storm ID's", k);
		kp_t_eq(T, kp_hub_in_transit(h, k), KP_HUB_IN_TRANSIT + 1, "seat %d's turns in transit", k);
	}
	/* a full turn is sent first; past the bound of turns in transit a command is dropped */
	memset(big, 0x0c, sizeof big);
	kp_t_eq(T, kp_hub_submit(h, 2, big, 0), -1, "an empty command");
	kp_t_eq(T, kp_hub_submit(h, 2, big, sizeof big + 0), 0, "a whole message");
	for (k = 0; k < KP_HUB_TRANSIT_LIMIT; k++) (void)kp_hub_submit(h, 2, big, sizeof big);
	kp_t_eq(T, kp_hub_in_transit(h, 2), KP_HUB_TRANSIT_LIMIT - KP_HUB_IN_TRANSIT, "full turns sent up to the bound");
	kp_t_eq(T, kp_hub_submit(h, 2, A, sizeof A), -1, "a short command past the full turn: dropped too");
	kp_t_ok(T, h->dropped > 0, "then dropped");
}

#define SEATS_MAP "scenarios/burrowed_computer" /* a human's Marines and a computer's burrowed Zerglings */

/* A seat's select of its first unit and a right click, into one turn. */
static void seat_order(KpT *T, KpSession *s)
{
	static const uint8_t RIGHT_CLICK[10] = { 0x14, 0x14, 0x05, 0x56, 0x04, 0, 0, 0xe4, 0, 0 }; /* to (1300, 1110) */
	int64_t units[1];
	uint16_t ref;
	uint8_t select[4];
	kp_t_ok(T, kp_t_list_units(s->g, KP_LIST_ACTIVE, units, 1) == 1, "a unit");
	ref = kp_ui_unit_ref(s->g, units[0]);
	select[0] = 0x09;
	select[1] = 1;
	select[2] = (uint8_t)(ref & 0xff);
	select[3] = (uint8_t)(ref >> 8);
	kp_t_eq(T, kp_session_command(s, select, sizeof select, -1), 0, "the select queued");
	kp_t_eq(T, kp_session_command(s, RIGHT_CLICK, sizeof RIGHT_CLICK, -1), 0, "the right click queued");
}

/* Two seats of a network game on a custom map, each its own session with its own local player and turns from the hub:
 * a seat's orders reach both games in the same turn, and the seats' shared hashes are equal at every frame. */
static void session_seats_share_the_state(KpT *T)
{
	enum { SEATS = 2, FRAMES = 240 };
	KpSession *s[SEATS];
	KpTurnHub *h;
	KpDataMap *map;
	KpGameSetup setup;
	KpMission m;
	KpError err;
	int k, p, humans = 0, frame;
	int64_t moved_at = -1;
	if (!ready(T)) return;
	if (!kp_oracle_mission(".", SEATS_MAP, &m, &err)) kp_t_fail(T, "%s", err.msg);
	map = custom_map(T, m.blob, m.chk_size);
	custom_setup(&m, &setup);
	for (p = 0; p < 8 && humans < SEATS; p++) { /* the map's human, then its computer as the second human */
		if (setup.type[p] == KP_CTRL_HUMAN || setup.type[p] == KP_CTRL_LOBBY_COMPUTER) {
			setup.type[p] = KP_CTRL_HUMAN;
			setup.storm[p] = humans;
			snprintf(setup.name[p], sizeof setup.name[p], "Seat %d", humans++);
		}
	}
	kp_mission_free(&m);
	kp_t_eq(T, humans, SEATS, "two humans");
	setup.multiplayer = 1;
	h = hub_new(T, SEATS, kp_hub_frames_per_turn(6, KP_HUB_TURNS_PER_SECOND));
	for (k = 0; k < SEATS; k++) {
		KpSessionStart start;
		s[k] = custom_loaded(T, map);
		kp_session_start_defaults(&start);
		start.seed = SEED;
		start.record = k == 0;
		start.has_setup = 1;
		start.setup = setup;
		start.hub = h;
		start.seat = k;
		start.local_storm = k;
		if (kp_session_start(s[k], &start) != 0) kp_t_fail(T, "seat %d does not start: %s", k, s[k]->error);
		kp_t_guard(T, s[k]->g);
	}
	kp_t_ok(T, s[0]->g->local_player != s[1]->g->local_player, "each seat its own local player");
	kp_t_eq(T, kp_hub_begin(h), 0, "the hub starts");
	for (k = 0; k < SEATS; k++) kp_t_eq(T, kp_session_seat_begin(s[k]), 0, "seat %d's first turn: %s", k, s[k]->error);
	for (frame = 0; frame < FRAMES; frame++) {
		uint64_t a = 0, b = 0;
		if (frame == 5) seat_order(T, s[0]); /* seat 0's Marine walks away */
		for (k = 0; k < SEATS; k++) kp_t_ok(T, kp_session_step(s[k], NULL), "seat %d's frame %d: %s", k, frame, s[k]->error);
		kp_t_ok(T, kp_shared_hash(s[0]->g, NULL, NULL, &a) == 0 && kp_shared_hash(s[1]->g, NULL, NULL, &b) == 0, "out of memory");
		kp_t_ok(T, a == b, "frame %d: the seats' shared hashes differ", frame);
		if (moved_at < 0) {
			int64_t units[1];
			if (kp_t_list_units(s[1]->g, KP_LIST_ACTIVE, units, 1) == 1 && s[1]->g->u.order[units[0]] == KP_ORD_MOVE)
				moved_at = frame;
		}
	}
	kp_t_ok(T, moved_at > 5, "the other seat runs seat 0's order (frame %lld)", (long long)moved_at);
	kp_t_eq(T, kp_scalar(s[0]->g, KP_FRAME), kp_scalar(s[1]->g, KP_FRAME), "the seats' frames");
	kp_t_eq(T, kp_scalar(s[0]->g, KP_TURN), kp_scalar(s[0]->g, KP_FRAME) / 2 + 1, "a turn every 2 frames, the first before");
	kp_t_eq(T, h->dropped, 0, "no command dropped");
}

/* The development mode's seats (kp_seats.h): the lobby's computer seated, the hidden seat stepped to the shown one's
 * frame and compared there, a seat's own state apart changes nothing, the shared state apart stops the seats with the
 * section and the field named. */
static void seats_stop_at_a_difference(KpT *T)
{
	KpSeats seats;
	KpDataMap *map;
	KpGameSetup setup, three;
	KpMission m;
	KpError err;
	char why[256] = "";
	int k, frame;
	int64_t units[1];
	if (!ready(T)) return;
	if (!kp_oracle_mission(".", SEATS_MAP, &m, &err)) kp_t_fail(T, "%s", err.msg);
	map = custom_map(T, m.blob, m.chk_size);
	custom_setup(&m, &setup);
	kp_mission_free(&m);
	three = setup;
	kp_t_ok(T, kp_seats_setup(&three, 3, why, sizeof why) != 0 && strstr(why, "room for 2 seats") != NULL,
		"a third seat refused: %s", why);
	kp_t_eq(T, kp_seats_setup(&setup, 2, why, sizeof why), 0, "two seats: %s", why);
	kp_t_eq(T, setup.multiplayer, 1, "a network game");
	memset(&seats, 0, sizeof seats); /* its hub and sessions the test's: no kp_seats_free */
	seats.count = 2;
	seats.hub = hub_new(T, 2, kp_hub_frames_per_turn(6, KP_HUB_TURNS_PER_SECOND));
	for (k = 0; k < 2; k++) {
		KpSessionStart start;
		seats.session[k] = custom_loaded(T, map);
		kp_session_start_defaults(&start);
		start.seed = SEED;
		start.has_setup = 1;
		start.setup = setup;
		start.hub = seats.hub;
		start.seat = k;
		start.local_storm = k;
		if (kp_session_start(seats.session[k], &start) != 0) kp_t_fail(T, "seat %d: %s", k, seats.session[k]->error);
		kp_t_guard(T, seats.session[k]->g);
	}
	kp_t_eq(T, kp_seats_begin(&seats), 0, "the first turns: %s", seats.report);
	for (frame = 0; frame < 60; frame++) {
		kp_t_ok(T, kp_session_step(seats.session[0], NULL), "frame %d: %s", frame, seats.session[0]->error);
		kp_t_eq(T, kp_seats_frame(&seats), 0, "frame %d: %s", frame, seats.report);
	}
	kp_t_eq(T, kp_scalar(seats.session[1]->g, KP_FRAME), kp_scalar(seats.session[0]->g, KP_FRAME), "the hidden seat follows");
	kp_t_eq(T, seats.checked, kp_scalar(seats.session[0]->g, KP_FRAME), "compared at the shown seat's frame");
	seats.session[1]->g->scalar[KP_SCREEN_X] += 32;
	kp_t_ok(T, kp_session_step(seats.session[0], NULL), "a frame more");
	kp_t_eq(T, kp_seats_frame(&seats), 0, "a seat's screen is its own: %s", seats.report);
	kp_t_eq(T, kp_t_list_units(seats.session[1]->g, KP_LIST_ACTIVE, units, 1), 1, "a unit");
	seats.session[1]->g->u.kills[units[0]] += 1;
	seats.shown = 1; /* the other seat shown: seat 0 follows it, and the report still names the pair that differs */
	kp_t_ok(T, kp_session_step(seats.session[1], NULL), "a frame more");
	kp_t_eq(T, kp_seats_frame(&seats), -1, "the seats stop");
	kp_t_ok(T, seats.stopped && strncmp(seats.report, "seats 0 and 1 differ", 20) == 0
			&& strstr(seats.report, "sections UNIT") != NULL && strstr(seats.report, "g->u.kills") != NULL,
		"the report: %s", seats.report);
	kp_t_eq(T, kp_seats_frame(&seats), -1, "and stay stopped");
}

static const KpTest TESTS[] = {
	{ "hub_runs_the_seats_turns", hub_runs_the_seats_turns, 0 },
	{ "session_seats_share_the_state", session_seats_share_the_state, 0 },
	{ "seats_stop_at_a_difference", seats_stop_at_a_difference, 0 },
	{ "clock_fastest_steps_at_42ms", clock_fastest_steps_at_42ms, 0 },
	{ "clock_speed_table", clock_speed_table, 0 },
	{ "clock_keeps_the_rest_of_a_step", clock_keeps_the_rest_of_a_step, 0 },
	{ "clock_catch_up_is_bounded", clock_catch_up_is_bounded, 0 },
	{ "clock_suspend_discards_background_time", clock_suspend_discards_background_time, 0 },
	{ "clock_wall_reference_resets_on_resume", clock_wall_reference_resets_on_resume, 0 },
	{ "clock_window_events", clock_window_events, 0 },
	{ "clock_negative_dt_ignored", clock_negative_dt_ignored, 0 },
	{ "clock_after_a_turns_wait", clock_after_a_turns_wait, 0 },
	{ "session_speed_and_commands", session_speed_and_commands, 0 },
	{ "turns_local_queue_and_recording", turns_local_queue_and_recording, 0 },
	{ "turns_replay_feed_and_live_commands", turns_replay_feed_and_live_commands, 0 },
	{ "turns_net_record_under_the_headers_storm_ids", turns_net_record_under_the_headers_storm_ids, 0 },
	{ "session_saves_are_compressed_and_refuse_other_builds", session_saves_are_compressed_and_refuse_other_builds, 0 },
	{ "session_guard_stops_the_game", session_guard_stops_the_game, 0 },
	{ "session_a_mission_without_its_files_does_not_load", session_a_mission_without_its_files_does_not_load, 0 },
	{ "session_a_start_without_its_tileset_fails", session_a_start_without_its_tileset_fails, 0 },
	{ "session_wall_clock_runs_the_steps", session_wall_clock_runs_the_steps, 0 },
	{ "session_a_loaded_save_continues_as_the_saved_game", session_a_loaded_save_continues_as_the_saved_game, 0 },
	{ "session_a_game_save_keeps_the_queued_commands_and_the_campaign",
		session_a_game_save_keeps_the_queued_commands_and_the_campaign, 0 },
	{ "session_a_save_file_is_written_whole", session_a_save_file_is_written_whole, 0 },
	{ "session_replay_plays_the_recorded_game", session_replay_plays_the_recorded_game, 0 },
	{ "session_replay_speed_and_live_commands", session_replay_speed_and_live_commands, 0 },
	{ "session_replay_record_in_a_save", session_replay_record_in_a_save, 0 },
	{ "session_replay_records_as_the_original", session_replay_records_as_the_original, 0 },
	{ "session_a_custom_maps_game", session_a_custom_maps_game, 0 },
	{ "a_team_games_save_keeps_its_leaders", a_team_games_save_keeps_its_leaders, 0 },
	{ "replay_scenarios_play_back", replay_scenarios_play_back, 6 },
	{ "replay_plays_play_back", replay_plays_play_back, 12 },
	{ "replay_runs_play_back", replay_runs_play_back, 8 },
	{ "session_profile_round_trip", session_profile_round_trip, 0 },
	{ "session_profile_language", session_profile_language, 0 },
	{ "session_profile_custom_choices", session_profile_custom_choices, 0 },
	{ "session_profile_names_become_utf8", session_profile_names_become_utf8, 0 },
	{ "session_profile_video_options", session_profile_video_options, 0 },
	{ "session_profile_keys", session_profile_keys, 0 },
	{ "session_profile_options", session_profile_options, 0 },
	{ "session_profile_settings", session_profile_settings, 0 },
	{ "session_profile_login_list_deletes_and_creates", session_profile_login_list_deletes_and_creates, 0 },
	{ "session_profile_saves_per_id", session_profile_saves_per_id, 0 },
	{ "session_profile_commit_keeps_the_flags_out", session_profile_commit_keeps_the_flags_out, 0 },
};

KP_SUITE(kp_suite_session, "test_session", TESTS);
