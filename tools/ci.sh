#!/usr/bin/env bash
# Local/CI check (plan phase S, ADR 0012): the Python tests, the goldens' currency, the native build
# (CMakeLists.txt: kp_sim, kp_ui, kp_present, kp_app_data/net/flow, the tools and the C suites, checked as C and C++), the C suites
# on the host, under ASan and UBSan (with an LLVM clang 17 or later: -fsanitize=function and leaks; else with the default
# compiler, whose build otherwise only checks the tools), and in wasm under node when emcmake is on the PATH (the HTML5
# proxy), the loaders over the converted data and the replays of every scenario; in the full mode also the network's
# pump thread under ThreadSanitizer (build/cmake-tsan).
# A compiler's warning stops every build of the run: each configuration has -DKP_WERROR=ON (CMakeLists.txt), and the
# products' builds (tools/product.sh) take it from KOPRULU_WERROR, which the run sets.
#
# What keeps it short:
#   - The Python tests (the research's readers' and the tools') run in the background, a process a module
#     (tools/python_tests.py), and so do the data's checks that need only the native build (the languages, the readers
#     of the installs, kp_replay; build/early-checks.log), beside the C suites; both join before the product's checks.
#   - The quick mode, the default: under the sanitizers and in wasm the loops that replay whole games take one item in
#     CI_SAMPLE (kp_t_mine_sampled, seeded from the binary, so another build checks others). The native build always
#     runs them all. KOPRULU_FULL=1 runs all of them everywhere: before a push, and at the end of a stage.
#   - A step that passed on the same binaries and data is not run again (build/ci-passed, tools/ci_cache.py), so a run
#     stopped late goes on where it stopped; a full pass also answers for the quick mode, not the other way round.
#     KOPRULU_NO_CACHE=1 runs everything. The product's checks always run: they depend on the machine's GPU and display.
#   - One run at a time over build/ (tools/build_lock.sh); each step's seconds go to build/ci-steps.tsv.
# Optional:
#   KOPRULU_PUBLIC=1 (the mode is on by itself without tests/golden/oracle, see below);
#   PYTHON=<interpreter> for the Python checks (default: koprulu-private/venv/bin/python when it runs, else python3);
#   KOPRULU_FULL=1 and KOPRULU_NO_CACHE=1 (above);
#   KOPRULU_CLANG=<clang 17 or later, not Apple's, with its clang++ beside it> for the LLVM sanitizer step (one that
#     does not qualify stops the run; default: Homebrew's llvm, or a clang on the PATH that qualifies; the step is
#     skipped without one) and, in the full mode, the fuzzing's (tools/fuzz.sh; skipped when it has no libFuzzer);
#   KOPRULU_FUZZ_TIME=<seconds> each fuzz target runs in the full mode (default 60), KOPRULU_FUZZ_JOBS of them at a time
#     (default half the processors);
#   KOPRULU_ORIGINAL=<dir with StarCraft.exe and the profile MPQs> enables the tests that read original data,
#     kp_convert manifest --check (the input manifest is what the runtime's loaders read from the install; ADR 0019),
#     kp_convert verify's read of every manifest file through StormLib (ADR 0018; KOPRULU_SCR: kp_convert digests'
#     through CascLib, each file's status and SHA-256 equal to tools/research/scr_digests.py's, the Remastered rebuilds
#     included) and kp_convert's test scenarios and terrain checks written from the install into generated/ (from
#     KOPRULU_SCR without it; ADR 0019), and with FFmpeg checks the golden of its cinematics' decodes
#     (tools/oracle/export_smk_ffmpeg.py --check);
#   KOPRULU_ORIGINAL_1161=<dir with a 1.16.1 StarCraft.exe, its StarDat.mpq, BrooDat.mpq and patch_rt.mpq, and the CDs'
#     StarCraft.mpq and BroodWar.mpq> (optional, with or without KOPRULU_ORIGINAL; docs/research/classic-1161.md) runs
#     kp_convert verify on that folder and the tests that read it (test_res: the executable is the profile's other
#     build, its map key is found at that build's address and is the 1.17.0.1 install's);
#   KOPRULU_ORIGINAL_1188=<a 1.18.8 install dir: StarCraft.exe, the five archives and the .build.info of the Battle.net app,
#     no Data folder> (optional; docs/research/classic-118.md) runs kp_convert verify on that folder (the audio's digests
#     are not compared for that build) and the tests that read it (test_res: the folder is a classic install, its build,
#     its map key, the manifest's files read);
#   KOPRULU_SCR=<StarCraft: Remastered install dir> classifies the manifest's files on that install
#     (scdata/tests/test_scr_source.py) and, with KOPRULU_ORIGINAL, compares Remastered's DAT tables and
#     scripts with the profile's (scdata/tests/test_casc.py); it also checks every string of each language the
#     install holds (kp_convert locale-check, its reports in generated/reports; ADR 0019, stage C3) and builds ruRU's
#     glyphs with the device bench (kp_bench --glyphs, tools/native/android_bench.sh --glyphs on a phone), test_locale and
#     test_speech build the languages from the install's files (stages C2 and C3), and KOPRULU_APP's product runs each
#     language with its speech, from the install and from its repack's language groups;
#   KOPRULU_APP=1 builds the product for macOS (tools/product.sh macos debug, needs generated/ and its repack,
#     generated/repack-single: kp_convert repack DIR --single; ADR 0018, stage D8b) and runs its
#     development checks, with no window on the screen and no sound (--headless, APP_WINDOW's size whatever the
#     display): the autotest (every mission's terrain against the converter's CRCs, and with
#     KOPRULU_ORIGINAL its composed views rebuilt on the CPU from the retail files, tools/viewer_compose_check.py),
#     the smoke scripts (--script's exit codes 0 to 3, tests/scripts/smoke_*.kps, ADR 0017; the video dialog's tree and
#     the game's state written by tests/scripts/video_menu.kps, a failure's tree and state, the fixed clock's two runs
#     of tests/scripts/determinism.kps the same and its negative control different, and its frames and states under
#     the SDL_GPU backend GL's, byte for byte: --gfx gpu, ADR 0028; the renderer chosen in the video options taken
#     at their OK, Metal to GL and GL to Metal, the frames after each switch an unswitched run's: tests/scripts/
#     renderer.kps and renderer_gpu.kps) and the checks' scripts: the play
#     checks (play_1..5.kps: box selection, right clicks, the terrain, the fog and the palette pass against their CPU
#     twins), the video options (video.kps: clicked through, the art following them), a save (save.kps: made during a
#     transmission, loaded in its game and from its file, the saved view and minimap in the load's frame and its
#     trigger wait ending), the touch layer (touch.kps: terran01 played by synthetic fingers), a list's scrolling (lists.kps:
#     the keystroke help scrolled by the wheel and a finger, a tap selecting its row), the hotkeys (hotkeys.kps: Attack
#     by the key each layout has for it, the dialog's OK and its letters, ADR 0032), the music (music.kps: the
#     title's after a ready room's Cancel and a quit mission, the room's again in the next room after the tutorial's
#     Skip Tutorial, the game's after the room's Start and a load), a replay
#     (replay.kps: a game's LastReplay.rep played back to the same simulation state, its console and its end), with an
#     install that has its maps folder a Play Custom game (custom_melee.kps: the glue's screen by clicks and drop-downs,
#     the game, its replay through Load Replay to the same state; custom_victory.kps: a game won, its score screen, the
#     title's music after it and its replay to its end) and a network game's two seats in one process
#     (seats_melee.kps with --map on its (2)Boxer.scm and --seats 2: each seat's orders, the seat switched, the seats'
#     shared hashes the same every frame) and a network game of two programs over UDP on 127.0.0.1 (net_host.kps and
#     net_join.kps: the host found only by its address, typed in the join screen's Address popup; the shared hash the
#     same at tick 400; net_watch.kps a third program watching it with --watch) and, with KOPRULU_SCR,
#     the HD art (hd_glue.kps, hd_game.kps on each race, hd_replay.kps: the glue's screens, the game's screens and menus and a replay's with no SD
#     pixel where HD art exists; gfx_hd.kps: the SDL_GPU backend's HD frame within one level of GL's), over Remastered's install, the world's packs laid out from its anims and the
#     interface's frames by the placement table, and over its repack's sets and interface groups; each language's walk
#     on terran01 too); with KOPRULU_ORIGINAL or KOPRULU_SCR the install's repack
#     (stage D8, kp_convert repack into build/repack: the 1.17 install's groups, Remastered's one koprulu.mpq and its
#     HD sets' groups, stage C5: their packs, tilesets and water the Python converter's), the scripts over it writing what they write over the
#     install and over the bundle's repack, and with a mission's group taken out the same over the install beside it,
#     the mission refused with none; and the cine check over the install's own movies and over its repack's (stage D7:
#     the 1.17 install's Smacker files; Remastered's SD WebM and their subtitles, its HD2 set too when
#     KOPRULU_CINEMATICS asks; ADR 0019, stage C4: the repack's koprulu-cinematics*.mpq, the 1.17 movies transcoded
#     into WebM, Remastered's as they are with a language's subtitles from its group);
#   APP_JOBS=<N> (default 4): KOPRULU_APP's checks that keep to the fixed clock run this many at a time (those on the
#     wall clock alone, before them);
#   KOPRULU_CINEMATICS=sd|hd2|both, with KOPRULU_APP, builds the product with the cinematics' groups of its repack
#     (generated/repack-single/koprulu-cinematics*.mpq) and runs the cine check (every cinematic decoded to its end,
#     the first pictures also drawn by the GPU); unset or none (the default here, whatever product.sh's auto would
#     take), the products are built without them (the player and its suite, over libvpx, are in every build);
#   KOPRULU_WEB=1 builds the product for the web (tools/product.sh web debug, needs emcmake); with KOPRULU_SCR also a
#     web bundle over Remastered's repack in groups (kp_convert repack --hd hd2 --locales ruRU into build/web_scr), run
#     in a headless Chrome (tools/web_run.py; KOPRULU_CHROME names another): ruRU's group fetched whole before the
#     glue starts in it, the first start's movie fetched by its range and decoded to its end, and hd_game.kps on
#     terran02 over the HD2 art's pages, frames and portraits fetched by their ranges;
#   KOPRULU_ANDROID=1 builds the APK and runs the play scripts, the autotest, the touch script and the frame benchmark
#     on the attached, unlocked phone: only for the changes that need a real phone (docs/phaseS.md, "Device runs");
#   KOPRULU_CAPTURES=<dir> with KOPRULU_ORIGINAL composes the full-game emulator's captured frames
#     (tools/research/sc_emulator/capture.py) and compares them with the original's screens, and its fog captures
#     under <dir>/fog (sc_emulator/fogcap.py) with Koprulu's fog (tools/fog_check.py), the wider views too against
#     the original's fog code over the captures' and generated maps (`--wide`, ADR 0009), and the whole plays'
#     redraws there (`play ... --fog-redraws`, redraws.cap: the cells the original's partial redraws leave);
#   KOPRULU_HUD=<dir> (the emulator's console runs with screen captures) checks kp_ui's console against them
#     (tools/ui_check.py) and replays their input through the interface (tools/input_check.py);
#   KOPRULU_INPUT=<dir> (the test scenarios' runs with the input log): the same input check over every scenario;
#     KOPRULU_SCENARIOS=<dir> (the scenarios' first state dumps, <dir>/<run>/states/s00001.state) gives each run's cheat
#     word: the emulator starts them with Ophelia's cheat on its command line, which the cheat_typed run's first word has;
#   KOPRULU_PLAYS=<dir> (the emulator's recorded campaign plays, `play ... --fog F`) checks the fog captures of every
#     play under it (in the full mode with KOPRULU_ORIGINAL the wider views over their maps too); with KOPRULU_PLAYS_UI=<dir> too (the plays re-recorded with the input log) every play's input
#     replays through the interface (tools/input_check.py --kind plays, the cheat word from KOPRULU_PLAYS's first
#     state dumps).
set -euo pipefail
# The folders named above, made absolute against the caller's folder before the cd below: the Python tests and the
# product's runs start in other folders, where a relative path names nothing (a run then failed only at its end).
for var in KOPRULU_ORIGINAL KOPRULU_ORIGINAL_1161 KOPRULU_ORIGINAL_1188 KOPRULU_SCR KOPRULU_CAPTURES KOPRULU_HUD KOPRULU_INPUT KOPRULU_SCENARIOS KOPRULU_PLAYS \
  KOPRULU_PLAYS_UI; do
  dir="${!var:-}"
  [ -n "$dir" ] || continue
  if [ ! -d "$dir" ]; then
    echo "ci: $var=$dir is no folder" >&2
    exit 2
  fi
  export "$var=$(CDPATH='' cd -- "$dir" && pwd)"
done
cd "$(dirname "$0")/.."
# One run at a time over build/ (tools/build_lock.sh: other sessions share this checkout); product.sh and fuzz.sh
# run by it take the lock only in name.
. tools/build_lock.sh
kp_build_lock tools/ci.sh

# The public mode: tests/golden/ is not in the repository (it is recorded from the original game and not published,
# docs/golden-oracle.md), so a fresh clone, hosted CI included, has none. The steps that read it are left out and
# kp_test skips its tests that need a golden (KP_TEST_PUBLIC); everything else runs. KOPRULU_PUBLIC=1 forces the mode.
PUBLIC=""
if [ -n "${KOPRULU_PUBLIC:-}" ] || [ ! -d tests/golden/oracle ]; then
  PUBLIC=1
  export KP_TEST_PUBLIC=1
  echo "ci: public mode (no tests/golden/oracle): the golden checks are skipped" >&2
fi

TOOLCHAIN=tools/toolchain
# The checks' Python: PYTHON, else the research's venv (koprulu-private/venv, tools/research/requirements.txt: the
# emulator-backed goldens' checks import unicorn) when its interpreter runs, else python3.
if [ -z "${PYTHON:-}" ] && [ -x koprulu-private/venv/bin/python ]; then PYTHON="$PWD/koprulu-private/venv/bin/python"; fi
PYTHON="${PYTHON:-python3}"
echo "ci: $("$PYTHON" --version 2>&1) ($PYTHON)" >&2
# The C suites and the replays run in this many processes (kp_test -j: the long tests in shards).
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}"

CI_SAMPLE=4 # the quick mode's one item in this many
CI_PASSES_KEPT=32 # the keys build/ci-passed remembers for a step
CI_MODE=quick
if [ -n "${KOPRULU_FULL:-}" ]; then CI_MODE=full; fi
PYTHON_TESTS="" # the background run's process, until it joins
# Waits for the Python tests and prints their summary, or their failures.
join_python_tests() {
  local pid="$PYTHON_TESTS" status=0
  [ -n "$pid" ] || return 0
  PYTHON_TESTS=""
  wait "$pid" || status=$?
  if [ "$status" -eq 0 ]; then
    tail -n 1 build/python-tests.log
  else
    cat build/python-tests.log >&2
  fi
  return "$status"
}
EARLY_CHECKS="" # the background run of the data's checks (early_checks), until it joins
# Waits for the data's checks and prints their log; their failure fails the run.
join_early_checks() {
  local pid="$EARLY_CHECKS" status=0
  [ -n "$pid" ] || return 0
  EARLY_CHECKS=""
  wait "$pid" || status=$?
  if [ "$status" -eq 0 ]; then
    cat build/early-checks.log
  else
    cat build/early-checks.log >&2
    echo "ci: the data's checks failed (build/early-checks.log)" >&2
  fi
  return "$status"
}
# Where a run's time goes: each step's seconds as a line of build/ci-steps.tsv (the run's start, the mode, the step, its
# seconds, ok or the exit status of the run's last step; a background run's failure that a step's start finds is the
# step before's), the last CI_STEPS_KEPT lines kept.
CI_STEPS_LOG=build/ci-steps.tsv
CI_STEPS_KEPT=4000
CI_RUN="$(date +%Y-%m-%dT%H:%M:%S)"
CI_STEP=""
CI_STEP_START=0
if [ -f "$CI_STEPS_LOG" ]; then
  tail -n "$CI_STEPS_KEPT" "$CI_STEPS_LOG" >"$CI_STEPS_LOG.tmp" && mv "$CI_STEPS_LOG.tmp" "$CI_STEPS_LOG"
fi
step_done() { # the step that ran up to now: ok, or the status the run ends with
  local status="${1:-0}"
  [ -n "$CI_STEP" ] || return 0
  [ "$status" != 0 ] || status=ok
  printf '%s\t%s\t%s\t%s\t%s\n' "$CI_RUN" "$CI_MODE" "$CI_STEP" "$((SECONDS - CI_STEP_START))" "$status" \
    >>"$CI_STEPS_LOG"
  CI_STEP=""
}
# A step's title; the background runs, if they have ended, report here, so that their failure stops the run early.
step() {
  if [ -n "$PYTHON_TESTS" ] && ! kill -0 "$PYTHON_TESTS" 2>/dev/null; then join_python_tests; fi
  if [ -n "$EARLY_CHECKS" ] && ! kill -0 "$EARLY_CHECKS" 2>/dev/null; then join_early_checks; fi
  step_done
  CI_STEP="$*"
  CI_STEP_START=$SECONDS
  printf '\n== %s (%ss so far)\n' "$*" "$SECONDS"
}
# The background runs ended with the run. The Python tests' cleanup is awaited: a run started right after a stopped one
# must not find it still removing their temporary files; the data's checks go with their whole tree (their shell, its
# units' shells and their commands).
kill_tree() {
  local child
  for child in $(pgrep -P "$1" 2>/dev/null); do kill_tree "$child"; done
  kill "$1" 2>/dev/null || true
}
trap 'step_done "$?"; if [ -n "$PYTHON_TESTS" ]; then kill "$PYTHON_TESTS" 2>/dev/null || true; wait "$PYTHON_TESTS" 2>/dev/null || true; fi
  if [ -n "$EARLY_CHECKS" ]; then kill_tree "$EARLY_CHECKS"; fi' EXIT
# The product's development checks under a time limit: a run that hangs (a driver, a stopped display link) fails the
# check instead of blocking CI (perl's alarm: macOS has no timeout(1)).
APP_TIMEOUT="${APP_TIMEOUT:-600}"
limited() { perl -e 'alarm shift; exec @ARGV or die "exec: $!"' "$APP_TIMEOUT" "$@"; }
# A step's command with its output in LOG: the log's last N lines are printed, or its last 40 when it fails.
logged() {
  local log="$1" n="$2"
  shift 2
  if "$@" >"$log" 2>&1; then
    tail -n "$n" "$log"
  else
    local status=$?
    tail -n 40 "$log" >&2
    return "$status"
  fi
}
# Units run LIMIT at a time: each (a function and its arguments, queued) in the background, its output in DIR/N.log,
# printed in the order queued once all have ended; a unit that fails fails the batch after the others end. LIMIT counts
# the calling shell's running jobs, so the main shell's background runs must have joined (a background shell's own
# batch sees only its children).
#   queue FUNCTION ARGS...; batch DIR LIMIT
BATCH_QUEUE=()
queue() { BATCH_QUEUE+=("$(printf '%q ' "$@")"); }
unit_title() { printf -- '-- %s\n' "$*"; }
batch() {
  local dir="$1" limit="$2" k status=0 pids=()
  rm -rf "$dir"
  mkdir -p "$dir"
  for k in "${!BATCH_QUEUE[@]}"; do
    while [ "$(jobs -rp | wc -l)" -ge "$limit" ]; do sleep 0.2; done
    (eval "${BATCH_QUEUE[$k]}") >"$dir/$k.log" 2>&1 &
    pids+=("$!")
  done
  for k in "${!pids[@]}"; do
    if wait "${pids[$k]}"; then
      cat "$dir/$k.log"
    else
      cat "$dir/$k.log" >&2
      echo "ci: ${BATCH_QUEUE[$k]}failed ($dir/$k.log)" >&2
      status=1
    fi
  done
  BATCH_QUEUE=()
  return "$status"
}
# An app's development check under the time limit, in a hidden window of a set size (a shown one is fitted to the
# display, so its view would depend on the machine): its output in build/NAME.log (grepped by the step), its errors in
# build/NAME.err, printed when the app fails.
APP_WINDOW="${APP_WINDOW:-1280x720}"
app_check() {
  local name="$1"
  shift
  if limited "$@" --headless --window "$APP_WINDOW" >"build/$name.log" 2>"build/$name.err"; then
    return 0
  else
    local status=$?
    tail -n 40 "build/$name.err" >&2
    return "$status"
  fi
}
# A script's run (--script, ADR 0017) as app_check runs a check, its exit code the one wanted (0 passed, 1 failed, 2
# refused, 3 the watchdog; a pass also wants its summary with 0 failures): its files in build/script/RUN, emptied
# first (a run removes nothing; SCRIPT_KEEP=1 keeps them: a run after another in its directory, with its profile), its
# output in build/script_RUN.log, its last script line printed. RUN is the script's NAME, or SCRIPT_RUN's for a second
# run of one script with other flags.
app_script() {
  local name="$1" want="$2" run="${SCRIPT_RUN:-$1}" status=0
  shift 2
  if [ -z "${SCRIPT_KEEP:-}" ]; then rm -rf "build/script/${run:?}"; fi
  limited "$@" --script "tests/scripts/$name.kps" --script-out "build/script/$run" --headless --window "$APP_WINDOW" \
    >"build/script_$run.log" 2>"build/script_$run.err" || status=$?
  grep -E "^SPIKE script" "build/script_$run.log" | tail -1 || true
  if [ "$status" != "$want" ]; then
    tail -n 40 "build/script_$run.err" >&2
    echo "ci: script $run: exit code $status, not $want" >&2
    return 1
  fi
  if [ "$want" = 0 ] && ! grep -qE "^SPIKE script $name: [0-9]+ steps, 0 failures\$" "build/script_$run.log"; then
    echo "ci: script $run: no summary with 0 failures" >&2
    return 1
  fi
}
# A live run's lines (--script-live, stage SC7) into its FIFO, open as fd 3; live_answer waits up to LIVE_WAIT seconds
# for a fixed string in its log (build/script_live.log), else ends the run (pid LIVE) and fails; a run that ended
# fails it at once.
LIVE_WAIT="${LIVE_WAIT:-60}"
live_send() { printf '%s\n' "$@" >&3; }
live_answer() {
  local i
  for i in $(seq 1 $((LIVE_WAIT * 10))); do
    if grep -qF "$1" build/script_live.log; then return 0; fi
    kill -0 "$LIVE" 2>/dev/null || break
    sleep 0.1
  done
  if grep -qF "$1" build/script_live.log; then return 0; fi # its last line before it ended
  kill "$LIVE" 2>/dev/null || true
  tail -n 20 build/script_live.log >&2
  echo "ci: live: no \"$1\" in the log" >&2
  return 1
}
mkdir -p build

# the products' cinematics (product.sh's KOPRULU_CINEMATICS): only what this run asks for, none by default
CINEMATICS="${KOPRULU_CINEMATICS:-none}"
case "$CINEMATICS" in
  none | sd | hd2 | both) ;;
  *) echo "ci: KOPRULU_CINEMATICS is none, sd, hd2 or both" >&2; exit 2 ;;
esac
unset KOPRULU_DIST # the products' checks run the bundles of dist/product
export KOPRULU_WERROR=ON # product.sh's builds: warnings are errors here, as in this script's own configurations

step "toolchain"
"$TOOLCHAIN/fetch.sh"
"$TOOLCHAIN/fetch.sh" astc >/dev/null

step "Python tests start in the background (tools/python_tests.py, build/python-tests/)"
"$PYTHON" tools/python_tests.py ${KOPRULU_NO_CACHE:+--no-cache} >build/python-tests.log 2>&1 &
PYTHON_TESTS=$!

if [ -z "$PUBLIC" ] && [ -d docs/research/evidence ]; then
  step "golden vectors are current"
  "$PYTHON" tools/oracle/export_leaf_vectors.py --check
  step "M0E golden manifest is current"
  "$PYTHON" tools/oracle/export_m0e_cases.py --check
  step "requirement golden cases are current"
  "$PYTHON" tools/oracle/export_requirement_cases.py --check
  step "AIScript VM golden cases are current"
  "$PYTHON" tools/oracle/export_aiscript_cases.py --check
  step "campaign chain golden data is current"
  "$PYTHON" tools/oracle/export_campaign_chains.py --check
  step "UI timer golden data is current (where the emulator's input logs are)"
  "$PYTHON" tools/oracle/export_ui_timers.py --check
  step "text engine golden cases are current"
  "$PYTHON" tools/oracle/export_text_cases.py --check
  step "UI panel golden data is current (where the emulator's screen captures are)"
  "$PYTHON" tools/oracle/export_ui_panels.py --check
  step "console panel golden data is current (where the emulator's screen captures are)"
  "$PYTHON" tools/oracle/export_ui_hud.py --check
fi
step "campaign compatibility matrix is current (docs/compatibility.md)"
"$PYTHON" tools/compatibility.py --check
if [ -z "$PUBLIC" ]; then
  step "emulator trace golden data is current"
  "$PYTHON" tools/oracle/export_emulator_traces.py --check
fi

step "the generated CRC tables are current (tools/native/crc32_table.py: kp_kpf.c's CRC-32, kp_webm.c's Ogg CRC)"
"$PYTHON" tools/native/crc32_table.py --check
step "the metallibs' oldest macOS is the product's deployment target (kp_gfx_gpu_gen's METAL_MACOS, ADR 0028)"
# an older floor in tools/product.sh would leave its systems compiling every stage's MSL at the start
macos_floor="$(sed -n 's/.*-DCMAKE_OSX_DEPLOYMENT_TARGET=\([0-9.]*\).*/\1/p' tools/product.sh | head -n 1)"
if [ -z "$macos_floor" ] || ! grep -qF "#define METAL_MACOS \"$macos_floor\"" src/kp_gfx/tools/kp_gfx_gpu_gen.c ||
  ! grep -qF "(macOS $macos_floor, " src/kp_gfx/kp_gfx_gpu_shaders.c; then
  echo "ci: tools/product.sh's macOS ${macos_floor:-(none)} is not METAL_MACOS of kp_gfx_gpu_gen.c and the header of" \
    "kp_gfx_gpu_shaders.c: set it there and regenerate the file" >&2
  exit 1
fi
step "the native core's boundaries (tools/boundaries.sh: no mutable static state, the application's layers, ADR 0023)"
tools/boundaries.sh
step "the release's guard refuses a package that holds the game's data (tools/release_check.sh --self-test, ADR 0029)"
tools/release_check.sh --self-test
step "the documents' links and their headings (tools/doc_links.py)"
"$PYTHON" tools/doc_links.py
step "kp_core's defs tables are current (tools/defs_c.py: the profile and its input manifest, ADR 0018)"
"$PYTHON" tools/defs_c.py --check
step "native build (CMake): kp_sim, kp_ui, their tools and the C suites, checked as C and C++"
cmake -S . -B build/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DKP_WERROR=ON -DKP_ASTC=ON >/dev/null
logged build/native_build.log 0 cmake --build build/cmake
if [ -n "${KOPRULU_SCR:-}" ]; then
  # the device bench's glyphs (kp_bench --glyphs, as tools/native/android_bench.sh --glyphs times them on a phone),
  # before the background checks below load the machine
  step "the glyphs' bench: ruRU's glyphs built from the install as each start builds them (kp_bench --glyphs)"
  logged build/glyphs_bench.log 1 build/cmake/kp_bench --glyphs "$KOPRULU_SCR" ruRU 3
  grep -qE '^kp_bench glyphs ruRU: 3 runs, [0-9]{3} characters; min ' build/glyphs_bench.log
fi
if [ -n "${KOPRULU_ORIGINAL:-}${KOPRULU_SCR:-}" ]; then
  # before the C suites, the autotest and kp_replay, which read them: a file that holds its bytes already is left as it is
  step "the test scenarios and the terrain checks from the install (kp_convert scenarios, terrain; ADR 0019)"
  build/cmake/kp_convert scenarios "${KOPRULU_ORIGINAL:-$KOPRULU_SCR}" --out generated 2>/dev/null | tail -1
  build/cmake/kp_convert terrain "${KOPRULU_ORIGINAL:-$KOPRULU_SCR}" --out generated 2>/dev/null | tail -1
fi
step "the phones' HD transcoding (kp_hd_transcode.c): small packs through etc2 and astc, opened and read back"
build/cmake/kp_hd_phone --selftest | tail -1
# The checks of the data and the installs that need only the native build: run in the background beside the C suites
# (they write nothing the suites read: generated/reports is no input of theirs), each unit at the same time as the
# others (batch: they read their own files, each about one core; one after another they took 76 s, together as long as
# the longest), printed under their titles in build/early-checks.log, which joins as the Python tests do. A step here
# never calls step() or the joins: their wait is the main shell's.
early_step() { printf '\n== %s\n' "$*"; }
early_languages() {
  # a string refused fails the step (its first ones printed); the product's runs below play the languages it lists
  early_step "the languages: every string of each language the install holds (kp_convert locale-check; ADR 0019, stage C3)"
  logged build/locale_check.log 8 build/cmake/kp_convert locale-check "$KOPRULU_SCR" --out generated
}
early_hd_ui_table() {
  # the HD interface's placement table made again from the install is the committed one (ADR 0019, stage C6: a
  # Remastered update that changes its interface art fails here; the new table is kp_convert hd-ui-table's)
  early_step "the HD interface's placement table is the install's (kp_convert hd-ui-table; ADR 0019, stage C6)"
  build/cmake/kp_convert hd-ui-table "$KOPRULU_SCR" --out build/hd-ui-table.json | tail -3
  cmp build/hd-ui-table.json "$(ls defs/scr/hd-ui-*.json)"
}
early_verify() {
  early_step "data readers (ADR 0018): every file of the input manifest read from the 1.17 install through kp_res, checked"
  build/cmake/kp_convert verify "$KOPRULU_ORIGINAL" 2>/dev/null | tail -4
}
early_verify_1161() {
  early_step "data readers on a 1.16.1 install: every file of the input manifest read through kp_res, checked (docs/research/classic-1161.md)"
  build/cmake/kp_convert verify "$KOPRULU_ORIGINAL_1161" 2>/dev/null | tail -4
}
early_verify_1188() {
  early_step "data readers on a 1.18.8 install: every file of the input manifest read through kp_res, checked (docs/research/classic-118.md)"
  build/cmake/kp_convert verify "$KOPRULU_ORIGINAL_1188" 2>/dev/null | tail -4
}
early_manifest() {
  # the input manifest is what the runtime's own loaders read from the install (kp_res recording them, ADR 0019): a
  # loader that starts or stops reading a file fails here until `kp_convert manifest DIR` writes it again
  early_step "the input manifest is the install's reads through the runtime's loaders (kp_convert manifest --check)"
  build/cmake/kp_convert manifest "$KOPRULU_ORIGINAL" --check 2>&1 | tail -2
}
early_smk_decodes() {
  # stage D7: test_movies decodes the install's Smacker movies (palette records, sound) as FFmpeg does
  early_step "the 1.17 cinematics' FFmpeg decodes are current (tools/oracle/export_smk_ffmpeg.py)"
  logged build/smk_ffmpeg_check.log 0 "$PYTHON" tools/oracle/export_smk_ffmpeg.py --data "$KOPRULU_ORIGINAL" --check
}
early_scr_digests() {
  early_step "data readers (ADR 0018): the input manifest's files read from Remastered's CASC through kp_res"
  build/cmake/kp_convert digests "$KOPRULU_SCR" --out build/scr-digests-c.tsv 2>/dev/null | tail -4
}
early_scr_digests_twin() {
  # the twin (stage D6): each file's status and bytes as scdata/casc/source.py makes them, the rebuilds included
  early_step "the same files read by the research's twin (tools/research/scr_digests.py)"
  "$PYTHON" tools/research/scr_digests.py --scr "$KOPRULU_SCR" --out build/scr-digests-py.tsv 2>&1 | tail -1
}
early_replays() {
  early_step "kp_replay: every scenario against the original's CRCs (the native tools)"
  mkdir -p build/replays
  for golden in tests/golden/oracle/scenarios/*.json; do
    name="$(basename "$golden" .json)"
    [ "$name" = index ] || echo "$name"
  done | logged build/replays.log 3 xargs -P "$JOBS" -n 1 sh -c \
    'build/cmake/kp_oracle export_replay "$0" "build/replays/$0.kprp" && build/cmake/kp_replay . "build/replays/$0.kprp"'
}
early_checks() {
  if [ -n "${KOPRULU_SCR:-}" ]; then
    queue early_languages
    queue early_hd_ui_table
  fi
  if [ -n "${KOPRULU_ORIGINAL:-}" ]; then
    queue early_verify
    queue early_manifest
    if [ -z "$PUBLIC" ] && command -v ffmpeg >/dev/null; then queue early_smk_decodes; fi
  fi
  if [ -n "${KOPRULU_ORIGINAL_1161:-}" ]; then queue early_verify_1161; fi
  if [ -n "${KOPRULU_ORIGINAL_1188:-}" ]; then queue early_verify_1188; fi
  if [ -n "${KOPRULU_SCR:-}" ]; then
    queue early_scr_digests
    queue early_scr_digests_twin
  fi
  [ -n "$PUBLIC" ] || queue early_replays
  batch build/early-checks "$JOBS"
  if [ -n "${KOPRULU_SCR:-}" ]; then
    early_step "the twin's digests: each file's status and SHA-256 equal to kp_res's"
    diff build/scr-digests-py.tsv build/scr-digests-c.tsv | head -20 # pipefail: a difference fails the checks
    echo "$(wc -l <build/scr-digests-c.tsv | tr -d ' ') files equal"
  fi
}
step "the data's checks start in the background (build/early-checks.log: the languages, the readers, kp_replay)"
early_checks >build/early-checks.log 2>&1 &
EARLY_CHECKS=$!
# test_gfx compiles kp_gfx's shaders with glslang's validator, the only check of them before a context runs them: the
# native suites fail without it (KP_TEST_GLSLANG), the wasm ones under node, which cannot run it, skip it; and a stage
# of kp_gfx_gpu_shaders.c without its metallib fails them too (KP_TEST_METALLIB: the file written where Xcode's Metal
# toolchain was not would leave Metal compiling every stage at the product's start)
if ! command -v glslangValidator >/dev/null; then
  echo "ci: glslangValidator (glslang) is needed for test_gfx's shader checks (brew install glslang)" >&2
  exit 2
fi
# The C suites of one build, unless they passed on the same binaries and data (their files' bytes: the suites read the
# goldens, the fixtures and the converted data, and the rest of what they test is in the binary).
#   c_suites LABEL RUNNER long|all "OTHER_BINARIES" "VERSIONS" [VAR=VALUE ...]
# LABEL names its memory under build/ci-passed; RUNNER is the kp_test that starts the jobs; `long` samples the long loops
# in the quick mode, `all` never; OTHER_BINARIES are those the jobs run instead of RUNNER; VERSIONS are what the binaries
# need that is no file of theirs; the rest is kp_test's environment.
# What the suites read besides their binaries: the goldens, fixtures, seeds, regressions, scripts and fonts by content;
# the converted data, the research's evidence (2.3 GB), the emulator's recorded replays and the installs (their paths are
# in ENVIRONMENT, their files here: an update of Remastered changes what test_res, test_locale, test_speech, test_hd
# and test_hud read) by their files' names, sizes and times.
C_SUITES_CONTENT=(tests/golden tests/fixtures tests/fuzz tests/scripts third_party/fonts koprulu-private/fuzz/regress)
C_SUITES_META=(generated docs/research/evidence koprulu-private/emu/rp)
for var in KOPRULU_ORIGINAL KOPRULU_ORIGINAL_1161 KOPRULU_ORIGINAL_1188 KOPRULU_SCR; do
  if [ -n "${!var:-}" ]; then C_SUITES_META+=("${!var}"); fi
done
c_suites_key() { # "BINARIES" "VERSIONS" "ENVIRONMENT"
  # shellcheck disable=SC2086 # the binaries' words
  "$PYTHON" tools/ci_cache.py key --content $1 "${C_SUITES_CONTENT[@]}" --meta "${C_SUITES_META[@]}" \
    --text "$2" "$3" "$(uname -sr)" "$(glslangValidator --version 2>/dev/null | head -n 1)"
}
c_suites() {
  local label="$1" runner="$2" sampling="$3" binaries="$2 $4" versions="$5" environment key mode=full memory
  shift 5
  environment="$*"
  memory="build/ci-passed/$label"
  key="$(c_suites_key "$binaries" "$versions" "$environment")"
  if [ "$sampling" = long ] && [ "$CI_MODE" = quick ]; then
    mode="quick-$CI_SAMPLE"
    set -- "$@" "KP_TEST_SAMPLE=$CI_SAMPLE" "KP_TEST_SEED=$((16#${key:0:7}))" # 7 hex digits: within kp_test's unsigned
  fi
  if [ -z "${KOPRULU_NO_CACHE:-}" ] && [ -f "$memory" ] &&
    { grep -qxF "$key full" "$memory" || grep -qxF "$key $mode" "$memory"; }; then
    echo "$label: passed earlier on these binaries and data"
    return 0
  fi
  env "$@" "$runner" -j "$JOBS" | tail -20
  if [ "$(c_suites_key "$binaries" "$versions" "$environment")" != "$key" ]; then
    echo "$label: its inputs changed during the run, this pass is not remembered"
    return 0
  fi
  mkdir -p build/ci-passed
  { tail -n "$((CI_PASSES_KEPT - 1))" "$memory" 2>/dev/null || true; echo "$key $mode"; } >"$memory.tmp"
  mv "$memory.tmp" "$memory"
}
# the installs test_res reads through kp_res (ADR 0018; empty: its tests of them skip)
RES_ORIGINAL="KP_TEST_ORIGINAL=${KOPRULU_ORIGINAL:-}"
RES_SCR="KP_TEST_SCR=${KOPRULU_SCR:-}"
RES_ORIGINAL_1161="KP_TEST_ORIGINAL_1161=${KOPRULU_ORIGINAL_1161:-}"
RES_ORIGINAL_1188="KP_TEST_ORIGINAL_1188=${KOPRULU_ORIGINAL_1188:-}"
step "C suites (kp_test)"
if [ -z "${KOPRULU_SCR:-}" ]; then
  # the HUD's tests lay out over the consoles' art, which only a Remastered install has (ADR 0011; kp_t_console_art)
  echo "ci: no KOPRULU_SCR: the HUD's tests of the console in test_hud SKIP" >&2
fi
c_suites native build/cmake/kp_test all "" "" KP_TEST_GLSLANG=1 KP_TEST_METALLIB=1 "$RES_ORIGINAL" "$RES_ORIGINAL_1161" "$RES_ORIGINAL_1188" "$RES_SCR"
# A current LLVM clang (17 or later, not Apple's) for what the default compiler's sanitizers lack: -fsanitize=function
# (in `undefined` since clang 17, a call through a pointer of another function type) and LeakSanitizer on macOS.
# KOPRULU_CLANG=<clang> names one; else Homebrew's llvm, else a clang on the PATH that qualifies.
llvm_clang_ok() {
  [ -x "$1" ] || return 1
  local macros
  macros="$("$1" -dM -E -x c /dev/null 2>/dev/null)" || return 1
  ! grep -q '__apple_build_version__' <<<"$macros" &&
    [ "$(sed -n 's/^#define __clang_major__ //p' <<<"$macros")" -ge 17 ] 2>/dev/null
}
# The C++ compiler beside it: clang -> clang++, clang-18 -> clang++-18.
llvm_clangxx() { local base="${1##*/}"; printf '%s\n' "${1%"$base"}clang++${base#clang}"; }
LLVM_CLANG=""
if [ -n "${KOPRULU_CLANG:-}" ]; then
  LLVM_CLANG="$(command -v "$KOPRULU_CLANG" || true)"
  if [ -z "$LLVM_CLANG" ] || ! llvm_clang_ok "$LLVM_CLANG" || [ ! -x "$(llvm_clangxx "$LLVM_CLANG")" ]; then
    echo "ci: KOPRULU_CLANG=$KOPRULU_CLANG is not an LLVM clang 17 or later with its clang++ beside it" >&2
    exit 2
  fi
else
  for candidate in /opt/homebrew/opt/llvm/bin/clang /usr/local/opt/llvm/bin/clang "$(command -v clang || true)"; do
    if [ -n "$candidate" ] && llvm_clang_ok "$candidate" && [ -x "$(llvm_clangxx "$candidate")" ]; then
      LLVM_CLANG="$candidate"
      break
    fi
  done
fi
# The default compiler's sanitizer build: the suites only without an LLVM clang, whose build below checks more; the
# phones' HD transcoding with the ASTC encoder (kp_hd_phone's selftest) and the loaders over the data always.
cmake -S . -B build/cmake-asan -G Ninja -DKP_WERROR=ON -DKP_SANITIZE=ON -DKP_CXX_CHECK=OFF -DKP_ASTC=ON >/dev/null
if [ -n "$LLVM_CLANG" ]; then
  step "the tools under ASan and UBSan (the C suites run in the LLVM build below)"
  logged build/native_asan_hd_phone_build.log 0 cmake --build build/cmake-asan --target kp_hd_phone
else
  step "C suites under ASan and UBSan (no clang 17 or later for -fsanitize=function and leaks; KOPRULU_CLANG=<clang>)"
  logged build/native_asan_build.log 0 cmake --build build/cmake-asan
  c_suites asan build/cmake-asan/kp_test long "" "$(cc --version | head -n 1)" \
    KP_TEST_GLSLANG=1 KP_TEST_METALLIB=1 KP_TEST_LOGS=build/c-tests-asan "$RES_ORIGINAL" "$RES_ORIGINAL_1161" "$RES_ORIGINAL_1188" "$RES_SCR"
fi
build/cmake-asan/kp_hd_phone --selftest | tail -1
if [ -n "$LLVM_CLANG" ]; then
  step "C suites under ASan, LSan and UBSan with $LLVM_CLANG (-fsanitize=function, leaks)"
  cmake -S . -B build/cmake-asan-llvm -G Ninja -DKP_WERROR=ON -DKP_SANITIZE=ON -DKP_CXX_CHECK=OFF \
    -DCMAKE_C_COMPILER="$LLVM_CLANG" -DCMAKE_CXX_COMPILER="$(llvm_clangxx "$LLVM_CLANG")" >/dev/null
  logged build/native_asan_llvm_build.log 0 cmake --build build/cmake-asan-llvm
  # kp_test -j counts a job whose process fails after its tests passed (a leak report at exit) as a failure
  c_suites asan-llvm build/cmake-asan-llvm/kp_test long "" "$("$LLVM_CLANG" --version | head -n 1)" \
    ASAN_OPTIONS=detect_leaks=1:strict_string_checks=1:detect_stack_use_after_return=1:check_initialization_order=1 \
    KP_TEST_GLSLANG=1 KP_TEST_METALLIB=1 KP_TEST_LOGS=build/c-tests-asan-llvm "$RES_ORIGINAL" "$RES_ORIGINAL_1161" "$RES_ORIGINAL_1188" "$RES_SCR"
  build/cmake-asan-llvm/kp_hd_phone --selftest | tail -1 # the codecs without the ASTC encoder
fi
# The fuzzing (ADR 0022, stage T2): the full mode's, every libFuzzer target of tools/fuzz.sh KOPRULU_FUZZ_TIME seconds
# each (default 60) under ASan and UBSan with the LLVM clang. Never remembered: each run searches on from the corpus it
# left in build/fuzz/corpus. A finding stops the run (build/fuzz/<target>/, tools/fuzz.sh tells what to do with it).
if [ "$CI_MODE" = full ] && [ -n "$LLVM_CLANG" ]; then
  step "libFuzzer's targets, ${KOPRULU_FUZZ_TIME:-60}s each, with $LLVM_CLANG (tools/fuzz.sh)"
  fuzz_status=0
  KOPRULU_CLANG="$LLVM_CLANG" tools/fuzz.sh >build/fuzz-ci.log 2>&1 || fuzz_status=$?
  if [ "$fuzz_status" = 3 ]; then
    tail -n 1 build/fuzz-ci.log # this clang has no libFuzzer
  elif [ "$fuzz_status" != 0 ]; then
    tail -n 40 build/fuzz-ci.log >&2
    exit "$fuzz_status"
  else
    grep -E '^(fuzz_|  refused)' build/fuzz-ci.log
  fi
fi
# The network's pump thread under ThreadSanitizer (kp_netplay.h): the full mode's, the tests where Storm's thread and the
# main thread's calls meet, two flows' threads among them (a join, then turns traded); a race fails the run at its first
# report.
if [ "$CI_MODE" = full ]; then
  step "the network's pump thread under ThreadSanitizer (KP_TSAN: test_flow's network tests, two flows' threads, test_snet)"
  cmake -S . -B build/cmake-tsan -G Ninja -DKP_WERROR=ON -DKP_TSAN=ON -DKP_CXX_CHECK=OFF -DKP_ASTC=ON >/dev/null
  logged build/native_tsan_build.log 0 cmake --build build/cmake-tsan --target kp_test
  logged build/c-tests-tsan.log 2 env TSAN_OPTIONS=halt_on_error=1 build/cmake-tsan/kp_test \
    test_flow:storm_answers_without_frames test_flow:a_failing_socket_stops_the_reads \
    test_flow:a_blocking_join_takes_the_hosts_answer test_flow:two_flows_trade_turns_on_their_pump_threads test_snet
fi
if command -v emcmake >/dev/null && command -v node >/dev/null; then
  # the jobs are wasm's under node, their dispatch the host's runner
  step "C suites in wasm under node (the HTML5 proxy: the deterministic core in WebAssembly)"
  emcmake cmake -S . -B build/cmake-wasm -G Ninja -DCMAKE_BUILD_TYPE=Release -DKP_WERROR=ON >/dev/null
  logged build/native_wasm_build.log 0 cmake --build build/cmake-wasm
  c_suites wasm build/cmake/kp_test long "build/cmake-wasm/kp_test.js build/cmake-wasm/kp_test.wasm" \
    "$(node --version)" "KP_TEST_EXEC=node build/cmake-wasm/kp_test.js" KP_TEST_LOGS=build/c-tests-wasm "$RES_ORIGINAL" "$RES_ORIGINAL_1161" "$RES_ORIGINAL_1188" "$RES_SCR"
else
  step "C suites in wasm: skipped (no emcmake or node on the PATH)"
fi
step "the data's checks and the Python tests join (the product's checks keep the machine to themselves)"
join_early_checks
join_python_tests
# The development checks' passing lines (the app's output; on the phone after logcat's prefix).
AUTOTEST_OK='SPIKE autotest: [0-9]+ missions, [1-9][0-9]* megatiles checked, 0 mismatches; composed views: [1-9][0-9]*; load failures: 0$'
FOG_OK='SPIKE fog check: [1-9][0-9]* pixels, [0-9]+ darkened, 0 mismatches$'
PALETTE_OK='SPIKE palette check: [1-9][0-9]* pixels, 0 mismatches$'
CINE_OK='SPIKE cine check: [0-9]+ movies, [1-9][0-9]* frames, 0 failures$'
TERRAIN_OK='SPIKE check [^ ]+ after the play: view [0-9]+x[0-9]+ at [0-9]+,[0-9]+, [1-9][0-9]* megatiles \([0-9]+ under creep.s edges\), 0 mismatches$'

if [ -n "${KOPRULU_APP:-}" ]; then
  unset SDL_AUDIO_DRIVER # --headless leaves the sound driver to the environment, and these checks run with no sound
  step "product (macOS, debug)"
  KOPRULU_CINEMATICS="$CINEMATICS" tools/product.sh macos debug >/dev/null
  APP=dist/product/macos/KopruluSector.app/Contents/MacOS/koprulu
  # The product's checks run APP_JOBS at a time (batch; a unit is a function and its arguments: its runs and the checks
  # of their files, its output in build/app-jobs/N.log). The scripts on the fixed clock (ADR 0017,
  # stage SC4: a frame a step whatever the machine), the autotest and the cine checks (every megatile, every frame)
  # write the same files whatever the load; the scripts on the real clock (`clock real`: the HD art's pages load on
  # threads, the menus' music and animations) answer their checks under it, their frames taken a little later or
  # earlier (measured 2026-11-14: 25 runs 4 at a time against one at a time, every file of the first kind the same,
  # every check of the second passed). Those run in the second batch, beside no repack's threads; the checks that
  # wait on the wall clock (a wait's timeout, the watchdog, the live run's half second) run alone before both.
  APP_JOBS="${APP_JOBS:-4}"

  step "product scripts on the wall clock, alone: a wait that times out, a hung frame's watchdog"
  app_script smoke_timeout 1 "$APP"
  grep -qE '^SPIKE script smoke_timeout\.kps:[0-9]+: wait dialog gamemenu: no change in [0-9]+ ms: open: .* FAILED$' \
    build/script_smoke_timeout.log
  [ -s build/script/smoke_timeout/failure.png ]
  [ -s build/script/smoke_timeout/failure.ui ]
  [ -s build/script/smoke_timeout/failure.state ]
  app_script smoke_hang 3 "$APP"
  grep -qE '^SPIKE script smoke_hang: no frame in [0-9]+ ms: the watchdog ends the program FAILED$' \
    build/script_smoke_hang.log
  # a live run (stage SC7): live.kps's start, then lines through the FIFO. Each is answered; the game stands while the
  # run waits for a line (the fixed clock), a misspelt key is refused, a failed expect is counted, the lines after it run
  step "product live script: lines from a FIFO, each answered, a failure counted and the run going on"
  rm -rf build/script/live
  mkdir -p build/script/live
  mkfifo build/script/live/in
  limited "$APP" --script tests/scripts/live.kps --script-live build/script/live/in --script-out build/script/live \
    --headless --window "$APP_WINDOW" >build/script_live.log 2>build/script_live.err &
  LIVE=$!
  exec 3<>build/script/live/in # read and write: the open waits for no reader
  live_send "log start tick"
  live_answer "SPIKE script live:1: log start tick: done"
  sleep 0.5
  live_send "log held tick" "key F10" "wait dialog gamemenu" "shot menu"
  live_answer "SPIKE script live:5: shot menu: done"
  live_send "key F1O" "expect tick < 0" "log skipped"
  live_answer "SPIKE script live: 1 steps after it skipped"
  live_send "click control gamemenu.return" "wait nodialog" "quit"
  exec 3>&-
  LIVE_STATUS=0
  wait "$LIVE" || LIVE_STATUS=$?
  grep -E "^SPIKE script live" build/script_live.log | tail -1
  if [ "$LIVE_STATUS" != 1 ]; then
    tail -n 40 build/script_live.err >&2
    echo "ci: script live: exit code $LIVE_STATUS, not 1 (its one failure)" >&2
    exit 1
  fi
  [ "$(sed -n 's/^SPIKE script live:1: start: //p' build/script_live.log)" = \
    "$(sed -n 's/^SPIKE script live:2: held: //p' build/script_live.log)" ] # the game stood half a second
  grep -qF 'SPIKE script live:6: unknown key "F1O": refused' build/script_live.log
  grep -qF 'SPIKE script live:7: expect tick < 0: ' build/script_live.log
  grep -qF 'SPIKE script live:10: wait nodialog: done' build/script_live.log
  grep -qxF 'SPIKE script live: 9 steps, 1 failures' build/script_live.log
  [ -s build/script/live/menu.png ]
  [ -s build/script/live/failure.png ]

  # --- the first batch: the bundle's checks and the installs' repacks ---
  unit_autotest() {
    unit_title "product autotest: every mission's terrain and composed views"
    app_check autotest "$APP" --autotest
    tail -1 build/autotest.log
    grep -qE "^$AUTOTEST_OK" build/autotest.log
    grep -q 'headless: window hidden, sound driver dummy' build/autotest.err
    if [ -n "${KOPRULU_ORIGINAL:-}" ]; then
      unit_title "product composition against the CPU kernels"
      "$PYTHON" tools/viewer_compose_check.py --data "$KOPRULU_ORIGINAL" --log build/autotest.log | tail -1
    fi
  }
  unit_smoke() {
    unit_title "product scripts (ADR 0017): a run that passes, a misspelt key refused, the video dialog's tree"
    # a check's flag beside a script, first: the passing run after it keeps its files in build/script/smoke_pass
    app_script smoke_pass 2 "$APP" --autotest
    grep -qF 'SPIKE script: --autotest cannot run with --script' build/script_smoke_pass.log
    app_script smoke_pass 0 "$APP"
    [ -s build/script/smoke_pass/menu.png ]
    [ -d build/script/smoke_pass/pref ] # the run's profile, not the player's
    # the start of the video check as a script: the video dialog's tree in video.ui, the game's state in start.state
    app_script video_menu 0 "$APP"
    grep -qE '^dialog video box .* \(modeless\) ' build/script/video_menu/video.ui
    grep -qE '^  video\.-2 default-button at .* = ok$' build/script/video_menu/video.ui
    [ -s build/script/video_menu/start.state ]
    [ -s build/script/video_menu/video.png ]
    app_script smoke_syntax 2 "$APP"
    grep -qF 'SPIKE script: smoke_syntax.kps:5: unknown key "F1O"' build/script_smoke_syntax.log
  }
  # the fixed clock (stage SC4): two runs of one script write the same files, byte for byte (each state and frame);
  # its negative control, the marines sent elsewhere, the same start and then other files
  unit_determinism() {
    unit_title "product scripts' fixed clock: two runs the same, a different order different"
    app_script determinism 0 "$APP"
    rm -rf build/script/determinism_first
    mv build/script/determinism build/script/determinism_first
    app_script determinism 0 "$APP"
    diff -r build/script/determinism_first build/script/determinism
    # diff -r compares the sets; the last state and frame make sure they are not both empty (one test a line: set -e
    # ignores a failure inside an && list but its last)
    [ -s build/script/determinism/fight.state ]
    [ -s build/script/determinism/fight.png ]
    app_script determinism_other 0 "$APP"
    cmp build/script/determinism/start.state build/script/determinism_other/start.state
    # (set -e ignores a command under !)
    if cmp -s build/script/determinism/fight.state build/script/determinism_other/fight.state ||
      cmp -s build/script/determinism/fight.png build/script/determinism_other/fight.png; then
      echo "ci: determinism_other's fight is determinism's: the order changed nothing" >&2
      return 1
    fi
  }
  # the SDL_GPU backend against GL (ADR 0028, stage S9.5): one script on the fixed clock, its frames and states byte for
  # byte (the index path: both map an index to its palette colour); the GPU's run under SDL_GPU's own checks
  unit_gfx_index() {
    unit_title "product SDL_GPU backend: determinism.kps's frames and states as GL's, byte for byte"
    SCRIPT_RUN=determinism_gl app_script determinism 0 "$APP" --gfx gl
    SCRIPT_RUN=determinism_gpu app_script determinism 0 "$APP" --gfx gpu --gfx-debug
    grep -qE '^.*SDL_GPU (metal|vulkan), ' build/script_determinism_gpu.err
    diff -r build/script/determinism_gl build/script/determinism_gpu
  }
  # the renderer chosen in the video options, taken at its OK in the running game (ADR 0028): renderer.kps from Auto
  # (Metal) to OpenGL, then renderer_gpu.kps started on the OpenGL its profile (renderer.kps's) kept and switched to
  # Metal; the frame each shot after its switch is the other's byte for byte (the index path), SDL_GPU's device under
  # --gfx-debug's checks
  unit_renderer() {
    local args=(--graphics original --font original --gfx-debug)
    unit_title "product renderer option: taken at the OK, GL and SDL_GPU drawing the same frame after their switches"
    SCRIPT_RUN=renderer_gl app_script renderer 0 "$APP" "${args[@]}"
    grep -qE 'start: video\.renderer -1, video\.commits [0-9]+, gfx\.gpu 1$' build/script_renderer_gl.log
    grep -q 'gfx: the renderer switched to OpenGL' build/script_renderer_gl.err
    rm -rf build/script/renderer_gpu
    mkdir -p build/script/renderer_gpu
    cp -R build/script/renderer_gl/pref build/script/renderer_gpu/
    SCRIPT_KEEP=1 SCRIPT_RUN=renderer_gpu app_script renderer_gpu 0 "$APP" "${args[@]}"
    grep -qE ' GL [0-9]' build/script_renderer_gpu.err
    grep -q 'gfx: the renderer switched to Metal' build/script_renderer_gpu.err
    "$PYTHON" tools/gfx_compare.py build/script/renderer_gl build/script/renderer_gpu | tail -1
    # and the frame of a run that never switched (GL given: the choice is the API drawing): an upload both switches
    # missed alike
    SCRIPT_RUN=renderer_none app_script renderer 0 "$APP" --gfx gl --graphics original --font original
    if grep -q 'gfx: the renderer switched' build/script_renderer_none.err; then
      echo "ci: renderer_none switched its renderer" >&2
      return 1
    fi
    "$PYTHON" tools/gfx_compare.py build/script/renderer_none build/script/renderer_gl | tail -1
  }
  # the checks' scripts (stages SC5, SC6): a check's line ("SPIKE check ...", "fog check", "palette check") and the
  # run's last line and exit code say how it went
  unit_check() {
    unit_title "product check script $1"
    app_script "$1" 0 "$APP"
    case "$1" in
      video) [ -s build/script/video/kept.png ] ;;
      touch) [ -s build/script/touch/key_option.png ] ;;
      lists) [ -s build/script/lists/tap.png ] ;;
      hotkeys) [ -s build/script/hotkeys/given.png ] ;;
      save)
        [ -s build/script/save/from-file.png ]
        [ ! -e "build/script/save/pref/save_-koprulu_20save_20check.kpsave" ] # check save-file took it
        # the load's world takes the game's packs (KpApp.kept_packs): none packed again
        grep -qE "world: ([0-9]+) packs packed from the GRPs \(\1 kept from the last world\)" build/script_save.err ||
          { echo "ci: script save: the load packed its world's packs again (KpApp.kept_packs)" >&2; return 1; }
        ;;
      replay) [ -s build/script/replay/pref/replays/LastReplay.rep ] ;; # the game's record, played back at the same state
    esac
  }
  unit_play() {
    unit_title "product play script $1: box selection, right clicks, the terrain, the fog and the palette pass"
    app_script "play_$1" 0 "$APP"
    grep -E "^SPIKE ((fog|palette) check|check)" "build/script_play_$1.log"
    grep -qE "^$TERRAIN_OK" "build/script_play_$1.log"
    grep -qE "^$FOG_OK" "build/script_play_$1.log"
    grep -qE "^$PALETTE_OK" "build/script_play_$1.log"
  }
  # the repack (stage D8): the 1.17 install's files in koprulu-*.mpq groups, the WAVs as Ogg Vorbis where that is smaller
  unit_repack_original() {
    unit_title "the 1.17 install's repack (its groups)"
    logged build/repack_original.log 1 build/cmake/kp_convert repack "$KOPRULU_ORIGINAL" --out build/repack/original
    [ -f build/repack/original/koprulu-core.mpq ]
    [ -f build/repack/original/koprulu-music.mpq ]
  }
  # Remastered's repack in one koprulu.mpq (the desktops'): its copies and rebuilds with their statuses
  unit_repack_scr() {
    unit_title "Remastered's repack (one koprulu.mpq)"
    logged build/repack_scr.log 1 build/cmake/kp_convert repack "$KOPRULU_SCR" --single --out build/repack/scr
  }
  [ -z "${KOPRULU_SCR:-}" ] || queue unit_repack_scr
  [ -z "${KOPRULU_ORIGINAL:-}" ] || queue unit_repack_original
  queue unit_autotest
  queue unit_determinism
  queue unit_gfx_index
  queue unit_renderer
  for name in touch lists hotkeys save replay; do queue unit_check "$name"; done
  for n in 1 2 3 4 5; do queue unit_play "$n"; done
  step "product checks on the fixed clock, $APP_JOBS at a time, and the repacks: the autotest, the fixed clock's runs, the checks' and play scripts"
  batch build/app-jobs "$APP_JOBS"

  # --- the second batch: the installs and their repacks against the bundle's runs, the languages, the movies, the HD art ---
  # the original data (ADR 0018, stages D5, D8b): the game's data, the tileset, the packs packed from the GRPs, the
  # interface, the sounds' WAVs, the triggers' WAVs and the music read from the 1.17 install itself; the same runs
  # write the same files (the states, the frames, the profile) and play the same sounds as over the bundle's repack
  # (its one koprulu.mpq, the WAVs as Ogg Vorbis where that is smaller)
  unit_original() {
    unit_title "product scripts over the 1.17 install: the fixed clock's run and a play's files and sounds the bundle's"
    SCRIPT_RUN=determinism_original app_script determinism 0 "$APP" --data "$KOPRULU_ORIGINAL"
    grep -qF 'data: the original data from the 1.17 install' build/script_determinism_original.err
    grep -qF 'data: the original data from a repack' build/script_determinism.err
    diff -r build/script/determinism build/script/determinism_original
    SCRIPT_RUN=play_4_original app_script play_4 0 "$APP" --data "$KOPRULU_ORIGINAL"
    diff -r build/script/play_4 build/script/play_4_original
    diff <(grep -E '^SPIKE script play_tail\.kps:[0-9]+: sound:' build/script_play_4.log) \
      <(grep -E '^SPIKE script play_tail\.kps:[0-9]+: sound:' build/script_play_4_original.log)
    grep -qE '^SPIKE script play_tail\.kps:[0-9]+: sound: .*sounds\.streamed [1-9]' build/script_play_4_original.log
    # Play Custom over the install's maps folder (phase M, stages M4 and M7): a game from the glue's screen, its replay
    # played back through Load Replay to the same state (an install without its maps folder has nothing to list)
    if [ -d "$KOPRULU_ORIGINAL/maps" ] || [ -d "$KOPRULU_ORIGINAL/Maps" ]; then
      app_script custom_melee 0 "$APP" --data "$KOPRULU_ORIGINAL"
      [ -s build/script/custom_melee/pref/replays/LastReplay.rep ]
      # the game won (stage M7): the cheat's victory, the score screen, its replay to the same state and to its end
      app_script custom_victory 0 "$APP" --data "$KOPRULU_ORIGINAL"
      # a network game's two seats in one process (stage M6): the hub's turns, the seat switched, no difference
      for maps in "$KOPRULU_ORIGINAL/maps" "$KOPRULU_ORIGINAL/Maps"; do
        if [ -f "$maps/(2)Boxer.scm" ]; then
          app_script seats_melee 0 "$APP" --data "$KOPRULU_ORIGINAL" --map "$maps/(2)Boxer.scm" --seats 2
          grep -qF 'seats: seat 1 shown' build/script_seats_melee.err
          break
        fi
      done
      # network play by the host's address (phase N, stage N5): two programs, each the one host of its own map of
      # 127.0.0.1's ports (the host's game list on 42000, net_join.kps types localhost:42000, a name the popup waits
      # for while it is looked up), so no broadcast crosses;
      # the game reaches tick 400 with the same shared hash in both; a joiner that fails stops the host, which would
      # otherwise wait for it (holding its ports) to its own time limit. A third program watches the game
      # (net_watch.kps, --watch: the host serves it two seconds behind on UDP port 6120) to tick 300.
      app_script net_host 0 "$APP" --data "$KOPRULU_ORIGINAL" --lan-map 42000:1:0 --watch-delay 2 &
      local host_pid=$! join_pid watch_pid net_status=0 shared
      app_script net_join 0 "$APP" --data "$KOPRULU_ORIGINAL" --lan-map 42010:1:0 &
      join_pid=$!
      app_script net_watch 0 "$APP" --data "$KOPRULU_ORIGINAL" --watch 127.0.0.1 &
      watch_pid=$!
      wait "$join_pid" || net_status=$?
      [ "$net_status" -eq 0 ] || pkill -P "$host_pid" 2>/dev/null || true # the app, the subshell's child
      [ "$net_status" -eq 0 ] || pkill -P "$watch_pid" 2>/dev/null || true
      wait "$host_pid" || net_status=$?
      wait "$watch_pid" || net_status=$?
      [ "$net_status" -eq 0 ]
      grep -qF 'watch: serving the game' build/script_net_host.err
      shared="$(grep -oE 'played: tick 400, sim\.shared [0-9]+' build/script_net_host.log)"
      [ -n "$shared" ] && grep -qF "$shared" build/script_net_join.log
    fi
  }
  # the same runs over the repack with no install beside it write the same files and play the same sounds
  unit_original_repack() {
    unit_title "product scripts over the 1.17 install's repack (its groups): the install's files, frames and sounds"
    SCRIPT_RUN=determinism_repack app_script determinism 0 "$APP" --data build/repack/original
    grep -qF 'data: the original data from a repack' build/script_determinism_repack.err
    diff -r build/script/determinism build/script/determinism_repack
    SCRIPT_RUN=play_4_repack app_script play_4 0 "$APP" --data build/repack/original
    diff -r build/script/play_4 build/script/play_4_repack
    diff <(grep -E '^SPIKE script play_tail\.kps:[0-9]+: sound:' build/script_play_4.log) \
      <(grep -E '^SPIKE script play_tail\.kps:[0-9]+: sound:' build/script_play_4_repack.log)
    grep -qF 'res: repack build/repack/original/koprulu-music.mpq' build/script_play_4_repack.err
  }
  # a mission's group missing from the repack (kp_app_group): its files are the install's when one is open beside it,
  # the same run; with none the mission is refused with the group's name
  unit_no_group() {
    unit_title "a repack without terran01's group: the install's files, else the mission refused"
    rm -rf build/repack/no_group
    mkdir -p build/repack/no_group
    ln build/repack/original/*.mpq build/repack/no_group/
    rm build/repack/no_group/koprulu-terran-terran01.mpq
    SCRIPT_RUN=determinism_no_group app_script determinism 0 "$APP" --data build/repack/no_group --data "$KOPRULU_ORIGINAL"
    grep -qF 'koprulu-terran-terran01.mpq is not there (the repack'"'"'s group beside koprulu-core.mpq) (its files fall back to the install)' \
      build/script_determinism_no_group.err
    diff -r build/script/determinism build/script/determinism_no_group
    SCRIPT_RUN=determinism_no_group_alone app_script determinism 2 "$APP" --data build/repack/no_group
    grep -qF 'SPIKE script: build/repack/no_group/koprulu-terran-terran01.mpq is not there' \
      build/script_determinism_no_group_alone.log
  }
  # a run over Remastered's repack writes what the same run over the install writes
  unit_scr_repack() {
    unit_title "product script over Remastered and its repack (one koprulu.mpq): the same files"
    SCRIPT_RUN=determinism_scr app_script determinism 0 "$APP" --data "$KOPRULU_SCR"
    SCRIPT_RUN=determinism_scr_repack app_script determinism 0 "$APP" --data build/repack/scr
    grep -qF 'data: the original data from a repack' build/script_determinism_scr_repack.err
    diff -r build/script/determinism_scr build/script/determinism_scr_repack
  }
  # the repack's HD sets (ADR 0019, stage C5: hd2 and hd, kp_convert repack's default over a CASC install): each
  # pack opened from its head in the root as the runtime opens it, its pages, the tilesets and the water read from
  # the set's group, the Python converter's (tests/golden/hd/converter.json, recorded before stage C5 deleted it);
  # the HD interface (stage C6): each variant's ui.kpd opened from its head and read from its group, the consoles'
  # art and the portraits' clips, the Python converter's (tests/golden/hdui/converter.json)
  unit_hd_repack_suites() {
    unit_title "Remastered's repack's HD sets and interface: their packs, tilesets, water, frames, consoles and portraits the Python converter's"
    env KP_TEST_HD_REPACK=build/repack/scr build/cmake/kp_test test_hd:repack_equals_the_converters \
      test_hd:repack_ui_equals_the_converters | tail -1
  }
  # the languages' groups (ADR 0019, stages C2 and C3): their texts, maps' strings and TIME and voices' records are
  # the install's
  unit_language_suites() {
    unit_title "the languages from Remastered's repack: its language groups give what the install gives"
    env KP_TEST_SCR=build/repack/scr "$RES_ORIGINAL" build/cmake/kp_test test_locale:the_languages_equal_the_converters \
      test_speech:the_speech_equals_the_converters test_speech:the_speech_sound_records_replace_the_bases | tail -1
  }
  # each language locale-check listed (ADR 0016; ADR 0019, stage C3: built from the install's files): the menu, from
  # the install and from the repack's language group, and terran01's screens (hd_game.kps's walk in the install's HD
  # art) with the language's speech, none of them reaching a character with no glyph
  unit_language() {
    local loc="$1" language logs
    unit_title "product in $loc: the menu, a mission's screens and speech, no character without a glyph (ADR 0016)"
    mkdir -p "build/locale_check/$loc"
    language=(--data . --data "$KOPRULU_SCR" --locale "$loc")
    app_check "locale_menu_$loc" "$APP" "${language[@]}" --after 2 --screenshot "build/locale_check/$loc/menu.png"
    app_check "locale_menu_repack_$loc" "$APP" --data build/repack/scr --locale "$loc" --after 2 \
      --screenshot "build/locale_check/$loc/menu_repack.png"
    logs=("build/locale_menu_$loc.err" "build/locale_menu_$loc.log" "build/locale_menu_repack_$loc.err"
      "build/locale_menu_repack_$loc.log")
    SCRIPT_RUN="locale_$loc" app_script hd_game 0 "$APP" "${language[@]}" --speech "$loc" --mission terran/terran01
    logs+=("build/script_locale_$loc.err" "build/script_locale_$loc.log")
    ls "build/script/locale_$loc"/*.png | wc -l
    if grep -hE "no glyph|language $loc:|speech $loc:|the base.s voices" "${logs[@]}"; then
      echo "ci: the product's language $loc: a character without a glyph, or the language's text or speech refused" >&2
      return 1
    fi
    if ! grep -qhF "speech of $loc: terran/terran01:" "${logs[@]}"; then
      echo "ci: the product's language $loc: terran01 did not take the speech's TIME" >&2
      return 1
    fi
    [ -s "build/locale_check/$loc/menu.png" ]
    [ -s "build/locale_check/$loc/menu_repack.png" ]
  }
  # the bundle's movies (the cinematics' groups of its repack, ADR 0019, stage C4)
  unit_bundle_cine() {
    unit_title "product cine check ($1): the bundle's movies decoded to their end, the first pictures drawn"
    mkdir -p "build/cine_check/$1"
    app_check "cine_check_$1" "$APP" --cinematics "$1" --cine-check "build/cine_check/$1"
    grep -E "^SPIKE cine check: " "build/cine_check_$1.log"
    grep -qE "^$CINE_OK" "build/cine_check_$1.log"
  }
  # cine_check NAME ARGS...: every movie of a source decoded to its end (28), its log build/cine_check_NAME.log
  cine_check() {
    local name="$1"
    shift
    mkdir -p "build/cine_check/$name"
    app_check "cine_check_$name" "$APP" "$@" --cine-check "build/cine_check/$name"
    grep -E "^SPIKE cine check: " "build/cine_check_$name.log"
    grep -qE "^SPIKE cine check: 28 movies, [1-9][0-9]* frames, 0 failures$" "build/cine_check_$name.log"
  }
  # an install's movies played as they are (ADR 0018, stage D7), and its repack's (ADR 0019, stage C4): the 1.17
  # install's Smacker files (each checked against the reference copy; kp_smk's palette records and sound) and the same
  # movies transcoded into WebM; Remastered's WebM with the subtitles of a language, from the install and from the
  # repack's cinematics' and language's groups (HD2's too when KOPRULU_CINEMATICS asks for it)
  unit_cine_original() {
    unit_title "product cine check over the 1.17 install: its 28 Smacker movies decoded to their end"
    cine_check original --data "$KOPRULU_ORIGINAL"
  }
  unit_cine_original_repack() {
    unit_title "product cine check over the 1.17 install's repack: its 28 movies as WebM decoded to their end"
    [ -f build/repack/original/koprulu-cinematics.mpq ]
    grep -E "^[0-9]+ movies as WebM " build/repack_original.log
    cine_check original_repack --data build/repack/original
    grep -qF 'cinematics: sd WebM, 28 movies' build/cine_check_original_repack.err
    # all 28 against the Python converter's pack (tests/golden/cinematics/converter.json, recorded before stage C4
    # deleted it): the same VP9 packets and frame tables, the Vorbis within a thousandth of oggenc's bytes
    unit_title "the 1.17 repack's movies: the VP9 packets the Python converter's, the Vorbis within a thousandth"
    env KP_TEST_MOVIES=build/repack/original "$RES_ORIGINAL" build/cmake/kp_test test_convert:movies_equal_the_converters \
      | tail -1
  }
  unit_cine_scr() {
    local variant="$1"
    unit_title "product cine check over Remastered ($variant): its WebM played as they are, subtitled"
    cine_check "scr_$variant" --data "$KOPRULU_SCR" --cinematics "$variant"
    grep -qE "^SPIKE cine check smk.starintr: subtitle 0 at " "build/cine_check_scr_$variant.log"
  }
  unit_cine_scr_repack() {
    local variant="$1"
    unit_title "product cine check over Remastered's repack ($variant): its WebM played as they are, subtitled"
    cine_check "scr_repack_$variant" --data build/repack/scr --cinematics "$variant" --locale ruRU
    grep -qE "^SPIKE cine check smk.starintr: subtitle 0 at " "build/cine_check_scr_repack_$variant.log"
  }
  # the HD art (ADR 0019, stages C5 and C6): the world's packs laid out from Remastered's anims at a mission's start
  # and the interface's frames by the placement table, and the repack's sets (koprulu-hd2.mpq, koprulu-hd.mpq) and
  # interface groups (koprulu-ui-<variant>.mpq, koprulu-portraits.mpq) read as they are; each run's log names the
  # source its art came from
  unit_hd() {
    local source="$1" mission="$2" data art ui_art run
    if [ "$source" = install ]; then
      data="$KOPRULU_SCR" art="the install's anims" ui_art="the install's files"
    else
      data=build/repack/scr art="the repack's hd2?" ui_art="the repack's ui.kpd"
    fi
    unit_title "product HD script on $mission from Remastered's $source: the screens and menus with no SD pixel where HD art exists"
    if [ "$mission" = glue ]; then # the glue's screens by clicks: the menus, a briefing, a victory, the score
      run="hd_glue_$source"
      SCRIPT_RUN="$run" app_script hd_glue 0 "$APP" --data "$data"
    elif [ "$mission" = replay ]; then # a replay's console: Remastered's one neutral picture, every pixel HD
      run="hd_replay_$source"
      SCRIPT_RUN="$run" app_script hd_replay 0 "$APP" --data "$data"
      grep -qE '^SPIKE hd check replay: [0-9]+ HD pixels; .*no HD art: 0 pixels$' "build/script_$run.log"
    else
      run="hd_game_${mission#*/}_$source"
      SCRIPT_RUN="$run" app_script hd_game 0 "$APP" --data "$data" --mission "$mission"
      grep -qE "Remastered's hd2? art \($art\)" "build/script_$run.err"
    fi
    grep -qE "Remastered's hd2? interface art \($ui_art\)" "build/script_$run.err"
    grep -E "^SPIKE hd check" "build/script_$run.log" | grep -vE ": [0-9]+ HD pixels; SD over HD art: 0 lost, 0 outside, 0 through, 0 waiting, 0 unreadable; 0 drawn outside the log; 0 log drops;" || true
  }
  # the SDL_GPU backend against GL on the HD path (ADR 0028, stage S9.5): terran01's HD frame under its menu from the
  # repack's hd2 set (the BC pages both take), within one level a channel (SDL_GPU's Metal compiles with fast math)
  unit_gfx_hd() {
    unit_title "product SDL_GPU backend: gfx_hd.kps's HD frame within one level of GL's"
    SCRIPT_RUN=gfx_hd_gl app_script gfx_hd 0 "$APP" --gfx gl --data build/repack/scr
    SCRIPT_RUN=gfx_hd_gpu app_script gfx_hd 0 "$APP" --gfx gpu --data build/repack/scr
    grep -qE '^.*SDL_GPU (metal|vulkan), ' build/script_gfx_hd_gpu.err
    grep -qF "Remastered's hd2 art (the repack's hd2)" build/script_gfx_hd_gl.err
    grep -qF "Remastered's hd2 art (the repack's hd2)" build/script_gfx_hd_gpu.err
    "$PYTHON" tools/gfx_compare.py build/script/gfx_hd_gl build/script/gfx_hd_gpu --max-diff 1 | tail -1
  }
  queue unit_smoke
  for name in video music; do queue unit_check "$name"; done
  if [ -n "${KOPRULU_SCR:-}" ]; then
    queue unit_gfx_hd
    for loc in $(sed -n 's/^\([a-z][a-z][A-Z][A-Z]\): [0-9]* tables, .*/\1/p' build/locale_check.log); do
      queue unit_language "$loc"
    done
    for source in install repack; do
      for mission in glue terran/terran02 zerg/zerg02 protoss/protoss02 replay; do queue unit_hd "$source" "$mission"; done
    done
    for variant in sd hd2; do
      [ "$variant" = sd ] || case "$CINEMATICS" in both | hd2) ;; *) continue ;; esac
      queue unit_cine_scr "$variant"
      queue unit_cine_scr_repack "$variant"
    done
    queue unit_scr_repack
    queue unit_hd_repack_suites
    queue unit_language_suites
  fi
  if [ -n "${KOPRULU_ORIGINAL:-}" ]; then
    queue unit_cine_original
    queue unit_cine_original_repack
    queue unit_original
    queue unit_original_repack
    queue unit_no_group
  fi
  if [ "$CINEMATICS" != none ]; then
    for variant in sd hd2; do
      case "$CINEMATICS" in both | "$variant") queue unit_bundle_cine "$variant" ;; esac
    done
  fi
  step "product checks, $APP_JOBS at a time: the real clock's scripts, the installs and their repacks against the bundle, the languages, the movies, the HD art"
  batch build/app-jobs "$APP_JOBS"
fi

if [ -n "${KOPRULU_WEB:-}" ]; then
  step "product (web, debug)"
  KOPRULU_CINEMATICS="$CINEMATICS" tools/product.sh web debug >/dev/null
  if [ -n "${KOPRULU_SCR:-}" ]; then
    # Remastered's repack in groups beside the page (ADR 0019), the page in a headless Chrome: a language's group
    # fetched whole (kp_app_flow_languages), a movie by its range (kp_app_cine.c), the HD2 art's pages, interface
    # frames and portraits by theirs (kp_app_hd.c, kp_app_hd_ui.c); a run's console in build/web_<name>.log
    step "the web over Remastered's repack in groups (headless Chrome): ruRU's group, a movie, the HD2 art"
    rm -rf build/web_scr
    mkdir -p build/web_scr/scenarios build/web_scr/viewer # a debug bundle's test scenarios: none here
    logged build/repack_web_scr.log 1 build/cmake/kp_convert repack "$KOPRULU_SCR" --hd hd2 --locales ruRU \
      --out build/web_scr/repack
    KOPRULU_GENERATED=build/web_scr KOPRULU_CINEMATICS=hd2 KOPRULU_LOCALES=ruRU KOPRULU_DIST=build/web_scr/dist \
      tools/product.sh web debug >/dev/null
    web_run() { # NAME UNTIL ARG...: the bundle's page until a console line matches UNTIL
      local name="$1" until="$2"
      shift 2
      "$PYTHON" tools/web_run.py build/web_scr/dist/web "build/web_$name.log" --until "$until" --seconds 300 -- "$@"
    }
    # a new profile (the browser's is the run's own): the glue starts with the first start's intro, Blizzard's logo first
    web_run language '^cinematics: [^ ]+ ended after ' --locale ruRU
    grep -qE '^data: fetching koprulu-locale-ruru\.mpq$' build/web_language.log
    grep -qE '^language ruRU, speech ruRU: waiting for their files$' build/web_language.log
    grep -qE '^speech of ruRU: [0-9]+ voices$' build/web_language.log
    grep -E '^cinematics: [^ ]+ ended after ' build/web_language.log
    sed -nE 's/^cinematics: [^ ]+ ended after .*; ([0-9]+) of ([0-9]+) frames decoded, ([0-9]+) pictures shown$/\1 \2 \3/p' \
      build/web_language.log | awk '$1 == $2 && $3 > 0 { ok = 1 } END { exit !ok }' # every frame, pictures shown
    web_run hd_game '^SPIKE script hd_game: [0-9]+ steps, [0-9]+ failures$' --script generated/scripts/hd_game.kps --script-out /tmp/hd_game \
      --mission terran/terran02
    grep -E '^SPIKE script hd_game: [0-9]+ steps, [0-9]+ failures$' build/web_hd_game.log
    grep -qE '^SPIKE script hd_game: [0-9]+ steps, 0 failures$' build/web_hd_game.log
    grep -qE "Remastered's hd2 art \(" build/web_hd_game.log
    grep -qE "Remastered's hd2 interface art \(" build/web_hd_game.log
    # a replay on the web (phase RP): the game's LastReplay.rep written in the profile's replays folder (the script's
    # own profile; the product's is the IndexedDB mount, synchronised after the write) and played back at the same state
    web_run replay '^SPIKE script replay: [0-9]+ steps, [0-9]+ failures$' --script generated/scripts/replay.kps \
      --script-out /tmp/replay
    grep -E '^SPIKE script replay: [0-9]+ steps, [0-9]+ failures$' build/web_replay.log
    grep -qE '^SPIKE script replay: [0-9]+ steps, 0 failures$' build/web_replay.log
    grep -qE '^replay: /tmp/replay/pref/replays/LastReplay\.rep, [0-9]+ frames$' build/web_replay.log
  fi
fi

if [ -n "${KOPRULU_ANDROID:-}" ]; then
  # Only for the changes that need a real phone (docs/phaseS.md, "Device runs"): the APK on the attached phone,
  # unlocked; its play scripts against their CPU twins, the autotest, the touch script and the frame benchmark. The
  # scripts are the debug APK's assets (generated/scripts/), their files stay on the phone, in the app's external
  # files (a run removes nothing: each is emptied first).
  step "product (Android, debug) on the attached phone: play scripts, autotest, touch script, frame benchmark"
  KOPRULU_CINEMATICS="$CINEMATICS" tools/product.sh android debug >/dev/null
  adb wait-for-device # a wireless connection may have dropped during the build
  adb install -r dist/product/android/KopruluSector.apk >/dev/null
  PHONE_SCRIPTS=/sdcard/Android/data/com.koprulusector.game/files/script
  # made by the shell, as the touch check's was: the product never asks for its external files (getExternalFilesDir),
  # so a fresh install may have no such directory, and Android may not let the app make it under Android/data
  adb shell mkdir -p "$PHONE_SCRIPTS"
  phone_script() {
    local name="$1"
    adb shell rm -rf "$PHONE_SCRIPTS/${name:?}"
    tools/native/android_app.sh launch --script "generated/scripts/$name.kps" --script-out "$PHONE_SCRIPTS/$name" \
      >build/android_check.log
    grep -E "SPIKE ((fog|palette) check|check|script)" build/android_check.log | sed -E 's/^.*SPIKE /SPIKE /'
    grep -qE "SPIKE script $name: [0-9]+ steps, 0 failures\$" build/android_check.log
  }
  for n in 1 2 3 4 5; do
    phone_script "play_$n"
    grep -qE "$TERRAIN_OK" build/android_check.log
    grep -qE "$FOG_OK" build/android_check.log
    grep -qE "$PALETTE_OK" build/android_check.log
  done
  tools/native/android_app.sh launch --autotest >build/android_check.log
  grep -E "SPIKE autotest" build/android_check.log | sed -E 's/^.*SPIKE /SPIKE /'
  grep -qE "$AUTOTEST_OK" build/android_check.log
  phone_script touch
  for m in scenarios/bench_combat terran/terran01; do
    tools/native/android_app.sh launch --mission "$m" --bench-frames 600 --no-vsync >build/android_check.log
    grep -E "SPIKE frame bench" build/android_check.log | sed -E 's/^.*SPIKE /SPIKE /'
    grep -qE "SPIKE frame bench $m: 600 frames " build/android_check.log
  done
fi

if [ -n "${KOPRULU_CAPTURES:-}" ] && [ -n "${KOPRULU_ORIGINAL:-}" ]; then
  step "draw list and kernels against the original renderer's captured frames"
  "$PYTHON" tools/compose_capture.py --data "$KOPRULU_ORIGINAL" --root "$KOPRULU_CAPTURES" | tail -1
  if [ -d "$KOPRULU_CAPTURES/fog" ]; then
    step "fog of war and the minimap's fog against the original's captured fog passes"
    "$PYTHON" tools/fog_check.py --root "$KOPRULU_CAPTURES/fog" --wide --exe "$KOPRULU_ORIGINAL/StarCraft.exe" | tail -3
  fi
fi

if [ -n "${KOPRULU_HUD:-}" ]; then
  step "the console's panels and text lines against the original's captured screens"
  "$PYTHON" tools/ui_check.py --root "$KOPRULU_HUD" | tail -1
  step "the interface's selections and commands from the console runs' input against the original's"
  "$PYTHON" tools/input_check.py --root "$KOPRULU_HUD" --jobs "$JOBS" | tail -1
fi

if [ -n "${KOPRULU_INPUT:-}" ]; then
  step "the interface's selections, commands and sounds from the test scenarios' input against the original's"
  "$PYTHON" tools/input_check.py --root "$KOPRULU_INPUT" ${KOPRULU_SCENARIOS:+--states "$KOPRULU_SCENARIOS"} --jobs "$JOBS" | tail -1
fi

if [ -n "${KOPRULU_PLAYS:-}" ]; then
  step "fog of war and the minimap's fog against the fog passes captured in the campaign plays"
  plays_wide=""  # the wider views over the plays' 119 maps: about 80 s
  if [ "$CI_MODE" = full ] && [ -n "${KOPRULU_ORIGINAL:-}" ]; then
    plays_wide="--wide --synthetic 0"  # fog_check takes $KOPRULU_ORIGINAL/StarCraft.exe
  fi
  "$PYTHON" tools/fog_check.py --root "$KOPRULU_PLAYS" $plays_wide | tail -2
fi

if [ -n "${KOPRULU_PLAYS_UI:-}" ] && [ -n "${KOPRULU_PLAYS:-}" ]; then
  step "the campaign plays' input through the interface: the same commands, releases and skips as the original's"
  "$PYTHON" tools/input_check.py --kind plays --root "$KOPRULU_PLAYS_UI" --states "$KOPRULU_PLAYS" --jobs "$JOBS" | tail -1
fi

if [ "$CI_MODE" = quick ]; then
  echo "ci: the quick mode: the long loops' 1 in $CI_SAMPLE under the sanitizers and in wasm; KOPRULU_FULL=1 runs them all"
fi
step "all checks passed"
