/*
 * kp_test: the C suites' runner (plan phase S, stage S1). A suite is a table of tests (KpSuite); a test gets its
 * context T and fails through the KP_T_* checks, a failed check ending the test at once, as does a failure of a game
 * the test started (kp_t_game: the game's failure handler is the test's). Whatever a test registers (kp_t_read,
 * kp_t_golden, kp_t_game, kp_t_defer) is released when it ends, passed or failed.
 *
 *   kp_test                         every suite
 *   kp_test SUITE[:TEST[@I/N[/S/SEED]]]  one suite, one test, or shard I of N of a test; S and SEED sample its long
 *                                   loops as in the failed job's line (kp_t_mine_sampled)
 *   kp_test -j N                    the suites in N parallel processes, the sharded tests split into their shards
 *                                   and a split suite's (KP_SUITE_SPLIT) tests one per process
 *   kp_test --list                  the jobs of a parallel run, one per line
 * Run from the repository root (the generated data and the goldens are read from there). A parallel run starts each
 * job with KP_TEST_EXEC (default: this program; "node build/cmake-wasm/kp_test.js" runs the jobs under node) and
 * writes their logs to KP_TEST_LOGS (default build/c-tests), and each job's time to the file "times" there, by which
 * the next run starts its longest jobs first (a job no run has timed before them). KP_TEST_SAMPLE=S with
 * KP_TEST_SEED=N has the sharded tests' long loops run about one item in S (the jobs carry them in their entries: wasm
 * under node sees no environment).
 */
#ifndef KP_TEST_H
#define KP_TEST_H

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kp_files.h"
#include "kp_oracle.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct KpT KpT;
typedef void (*KpTestFn)(KpT *T);

typedef struct {
	const char *name;
	KpTestFn fn;
	int shards; /* the shards of a parallel run (the test's long loops use kp_t_mine); 0 or 1: one job */
} KpTest;

typedef struct {
	const char *name;
	const KpTest *tests;
	int count;
	int split; /* 1: each test a job of its own in a parallel run (a long suite of many short tests, KP_SUITE_SPLIT) */
} KpSuite;

#define KP_T_CLEANUPS 256
#define KP_T_MESSAGE 8192
#define KP_T_PATH 1024 /* the paths of kp_t_temp_dir and the files in it */

struct KpT {
	const char *suite, *test;
	int shard, shards;
	int sample; /* kp_t_mine_sampled: about one item in this many; 0 or 1: all of them */
	uint32_t seed;
	KpTry catch_; /* where a failed check or a failed game ends the test */
	char message[KP_T_MESSAGE];
	int skipped; /* the test ended through kp_t_skip: it counts as passed */
	struct {
		void (*fn)(void *);
		void *p;
	} cleanups[KP_T_CLEANUPS];
	int cleanup_count;
	KpGame *guarded[KP_T_CLEANUPS]; /* the games whose failure handler is the test's (their error is its message) */
	int guarded_count;
};

/* Whether item k (1-based) of a sharded test's loop is this run's: shard `shard` of `shards` takes every shards-th
 * item (all of them unsharded). */
int kp_t_mine(const KpT *T, int k);

/* kp_t_mine for the loops that replay whole games, where a sanitizer build spends its hours: a sampled run also leaves
 * out the items whose hash of the test's name, the seed and k does not fall on 0 modulo `sample`. Which items a seed
 * takes does not depend on the shards. */
int kp_t_mine_sampled(const KpT *T, int k);

/* kp_t_mine_sampled for a loop over `count` items of known weights (the time each takes, about): the sampled items dealt
 * to the shards by weight instead of in turn, the heaviest first, each to the shard with the least weight so far (LPT),
 * so that the shards end together. weights[k - 1] is item k's; every shard's process deals the same. Sets mine[k - 1]
 * for item k; -1 out of memory. */
int kp_t_mine_weighted(const KpT *T, int count, const double *weights, unsigned char *mine);
/* kp_t_mine_weighted over the goldens of an index of names, each weighing its golden's last compared step (path:
 * printf's format of the golden's path with one %s for the name; an item out of the sample is not read): the flags,
 * released with the test. A play's time
 * follows its steps better than its golden's size, but by far not wholly: a step of the expansion's later missions
 * costs ten times one of the first missions'. */
const unsigned char *kp_t_mine_goldens(KpT *T, const KpJson *index, const char *path);

#if defined(__GNUC__) || defined(__clang__)
#define KP_T_NORETURN __attribute__((noreturn))
#define KP_T_PRINTF(a, b) __attribute__((format(printf, a, b)))
#else
#define KP_T_NORETURN
#define KP_T_PRINTF(a, b)
#endif

/* Ends the test as failed with the message. */
KP_T_NORETURN KP_T_PRINTF(2, 3) void kp_t_fail(KpT *T, const char *fmt, ...);
/* kp_t_fail of a text, as a module's failure callback takes it (ud: the KpT). */
KP_T_NORETURN void kp_t_fail_text(void *ud, const char *text);
/* Ends the test as skipped (a "SKIP suite.test: reason" line; it counts as passed). */
KP_T_NORETURN KP_T_PRINTF(2, 3) void kp_t_skip(KpT *T, const char *fmt, ...);
/* T.ok, T.eq: the check fails with "msg: expected E, got A". */
KP_T_PRINTF(3, 4) void kp_t_ok(KpT *T, int cond, const char *fmt, ...);
KP_T_PRINTF(4, 5) void kp_t_eq(KpT *T, int64_t actual, int64_t expected, const char *fmt, ...);
KP_T_PRINTF(4, 5) void kp_t_eq_str(KpT *T, const char *actual, const char *expected, const char *fmt, ...);
/* env.log: a line of the test's output (SKIP lines). */
KP_T_PRINTF(2, 3) void kp_t_log(KpT *T, const char *fmt, ...);

/* Registers fn(p) to run when the test ends. */
void kp_t_defer(KpT *T, void (*fn)(void *), void *p);
/* A file's bytes (relative to the repository root; NUL terminated past size), released at the end; fails without it
 * (a file of tests/golden/ skips the test instead when KP_TEST_PUBLIC is set: that folder is not published). */
uint8_t *kp_t_read(KpT *T, const char *path, size_t *size);
/* Whether a file is readable (optional inputs such as generated/ data); KP_T_DATA stands for the original data
 * (kp_t_data), a mission's key ("missions/...", "scenarios/...") for its mission in the data's catalog (a scenario's
 * with its CHK). */
int kp_t_has(const KpT *T, const char *path);
#define KP_T_DATA "the original data"
/* A golden's JSON (kp_golden_load), released at the end; fails without it (skips the test instead when KP_TEST_PUBLIC
 * is set: tests/golden/ is not published). */
const KpJson *kp_t_golden(KpT *T, const char *path);
/* The original data the suites play from (kp_oracle_data over the repository root: its repack, ADR 0018), built once
 * in the suite's process; skips the test without it. */
const KpData *kp_t_data(KpT *T);
/* kp_t_data when its files are the 1.17 install's (a 1.17 install or a repack written from one: kp_res_origin); fails
 * the test otherwise, naming the data and how to write them. The original's recordings of its interface (its
 * drawings and its text's layout, tests/golden/oracle/ui/) are of 1.17's files, and Remastered's copies of some differ
 * (the strings of rez\gluAll.tbl, the consoles' PCX, the glue's GRP and dialogs). */
const KpData *kp_t_data_117(KpT *T);
/* A native game of the mission of a key ("missions/<campaign>/<name>", "scenarios/<name>"), released at the end;
 * skips the test without the original data, fails when it does not start. Its failure handler is the test's, so a C
 * failure fails the test (KpTry locals inside the test catch theirs). */
KpOracleGame *kp_t_game(KpT *T, const char *key, uint32_t seed, int expansion, const KpOracleOpts *opts);
/* A game released now (before the test ends). */
void kp_t_game_free(KpT *T, KpOracleGame *og);
/* A probe's game of map (events on, no campaign row, the mission named "mission"), as kp_t_game. */
KpOracleGame *kp_t_probe_game(KpT *T, const char *map, uint32_t seed, int expansion, int no_units);
/* Golden g's run (kp_golden_run_start; trace: the traces collected), released at the end, its game's failure handler
 * the test's; fails when it does not start. */
KpGoldenRun *kp_t_golden_run(KpT *T, const KpJson *g, const KpOracleOpts *opts, int trace);
/* A malloc'd golden run released (kp_golden_run_free and its memory). */
void kp_t_golden_run_release(KpGoldenRun *gr);
/* An empty replay, released at the end. */
KpReplay *kp_t_replay(KpT *T);
/* Whether the files exist (kp_t_has); logs "SKIP label: no <file>" for the first missing one. files ends with NULL. */
int kp_t_ready(KpT *T, const char *label, const char *const *files);
/* Skips the test (kp_t_skip) without one of the files (kp_t_has), naming the first missing. files ends with NULL. */
void kp_t_need(KpT *T, const char *const *files);
/* The failure handler of a game the test starts itself (kp_t_game does it). */
void kp_t_guard(KpT *T, KpGame *g);
/* A string of the test's arena (released at the end). */
char *kp_t_strdup(KpT *T, const char *s);
/* A protected call: runs fn(T, ud); 0 when it returns, -1 when a check or a game of the test failed inside it (its
 * message in msg), the test going on. What fn registered stays registered. */
int kp_t_pcall(KpT *T, void (*fn)(KpT *T, void *ud), void *ud, char *msg, size_t size);
/* A buffer released at the end. */
KpBuf *kp_t_buf(KpT *T);
/* A folder of the test's own, <parent>/<test>_<8 hexadecimal digits> made anew (parent NULL: build; two kp_test
 * processes at once share none), removed with everything in it when the test ends. */
const char *kp_t_temp_dir(KpT *T, const char *parent);
/* A folder made (mode 0700 where there are modes): 0, or -1 with errno. */
int kp_t_mkdir(const char *path);
/* A file or folder hidden as the platform's listings leave it out: on Windows its hidden attribute set, elsewhere
 * nothing (a name starting with '.' is hidden there). 0, or -1. */
int kp_t_hide(const char *path);
/* The resources registered so far, and the release of those registered after a mark (a loop's games and goldens). */
int kp_t_mark(const KpT *T);
void kp_t_release(KpT *T, int mark);

/* --- the fixtures (tests/fixtures/kpf, committed: the Python converter's fixtures.py wrote them and their
 * expectations, the Python twins' values, before it was removed in ADR 0019's stage C7) --- */

#define KP_T_FIXTURES "tests/fixtures/kpf/"
#define KP_T_FIXTURE_FILES KP_T_FIXTURES "files/" /* the fixtures' original files, written as kp_t_fixture_files reads them */
#define KP_T_FIXTURE_MISSION "campaign\\fixture" /* the fixture scenario's directory */

/* The profile the fixtures' original files are of: the compiled profile's tables with the fixtures' CHKL (the loader
 * tables with the VCOD digest of b"vcod"), MPAK (campaign\fixture's packs: "effects", "terran") and SLOT (iscript
 * header types 0 and 12: 2 and 14 animation slots); it lives until the test ends. */
const KpDefsProfile *kp_t_fixture_profile(KpT *T);
/* The fixtures' original files (KP_T_FIXTURE_FILES and the MPQ path in lower case, '\\' as '/'; absent: NULL with no
 * error) of kp_t_fixture_profile. */
KpFiles kp_t_fixture_files(KpT *T);

/* --- the games' fields by name (kp_test_game.c: the unit arrays, the game's DAT, the scalar fields) --- */

/* Unit record n's g->u.<field> (n 1..KP_UNITS) read and written whatever the field's width (a value it cannot hold
 * fails), failing for an unknown field. */
int64_t kp_t_unit_get(KpT *T, KpGame *g, const char *field, int64_t n);
void kp_t_unit_set(KpT *T, KpGame *g, const char *field, int64_t n, int64_t v);
/* A value of the game's own DAT (table's column at flat index i), failing for an unknown column; KP_NIL
 * where the column has no value. */
int64_t kp_t_dat(KpT *T, KpOracleGame *og, const char *table, const char *column, int64_t i);
/* Writes it (the probes patch the loaded DAT), failing outside the column or its element's range. */
void kp_t_dat_set(KpT *T, KpOracleGame *og, const char *table, const char *column, int64_t i, int64_t v);
/* A scalar field of the game by name (KP_SCALARS), failing for an unknown name. */
KpScalar kp_t_scalar(KpT *T, const char *name);
/* The units of a list (g.lists.<name>), in order, into out (at most max); returns the count. */
int kp_t_list_units(KpGame *g, int list, int64_t *out, int max);
/* A Team Melee lobby on terran01 (whose map slots are 1 a human's, 2 a rescuable's and 4 a computer's): teams 4 (two
 * players a team), fixed positions, a town hall and four workers, no victory file; records 0 (Storm ID 1, race0) and 1
 * (Storm ID 0, race1) humans of force 1, record 2 the rescuable (Protoss) and record 4 a lobby computer (Terran) of
 * force 2, record 3 empty (Zerg). */
void kp_t_team_setup(KpGameSetup *s, int64_t race0, int64_t race1);
/* The team game of a setup started for the seat of Storm ID local_storm, as kp_t_game. Of kp_t_team_setup's, Storm ID 0's
 * seat is force 1's leader (record and player 1), Storm ID 1's its member: record 0 that plays as player 1. */
KpOracleGame *kp_t_team_game(KpT *T, const KpGameSetup *s, int64_t local_storm);

/* --- the suites (tests/c/test_*.c) --- */
extern const KpSuite kp_suite_rng, kp_suite_initial_state, kp_suite_scenarios, kp_suite_save, kp_suite_references,
	kp_suite_orders_native, kp_suite_requirements, kp_suite_aiscript, kp_suite_damage_table, kp_suite_kp_core,
	kp_suite_kp_ui, kp_suite_present, kp_suite_session, kp_suite_fuzz, kp_suite_hud, kp_suite_data, kp_suite_ui_data, kp_suite_images,
	kp_suite_fog, kp_suite_campaign, kp_suite_touch, kp_suite_player_reach, kp_suite_gfx, kp_suite_flow,
	kp_suite_locale, kp_suite_speech, kp_suite_script, kp_suite_res, kp_suite_formats, kp_suite_original,
	kp_suite_chk, kp_suite_cine, kp_suite_scr, kp_suite_movies, kp_suite_encoders, kp_suite_convert,
	kp_suite_hd, kp_suite_rep, kp_suite_gametype, kp_suite_multiplayer, kp_suite_seats, kp_suite_snet,
	kp_suite_net_trace, kp_suite_lobby_trace, kp_suite_netgame, kp_suite_net_live, kp_suite_netplay, kp_suite_watch,
	kp_suite_install, kp_suite_serve, kp_suite_package;

#define KP_SUITE(var, label, tests) const KpSuite var = { label, tests, (int)(sizeof tests / sizeof tests[0]), 0 }
/* A suite whose tests a parallel run gives a job each: one process for the whole would be the run's longest job. */
#define KP_SUITE_SPLIT(var, label, tests) const KpSuite var = { label, tests, (int)(sizeof tests / sizeof tests[0]), 1 }

#ifdef __cplusplus
}
#endif

#endif
