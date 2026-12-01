#!/usr/bin/env bash
# libFuzzer's targets (phase T, stage T2; ADR 0022): build/cmake-fuzz with an LLVM clang that has libFuzzer
# (KOPRULU_CLANG=<clang>, else Homebrew's llvm; Apple's has none), the seeds, then each target KOPRULU_FUZZ_TIME seconds
# (default 60) under ASan and UBSan, KOPRULU_FUZZ_JOBS of them at a time (default half the processors: each fuzzer is
# one process of at most about 0.7 GB; one after another the eleven took eleven minutes of a full CI run).
#   tools/fuzz.sh [rep|chk|save|commands|turns|udp|snet|lobby|transfer|game|watch ...]   (no target: all eleven)
# The targets' entries are tests/c/kp_fuzz.c's (kp_fuzz.h tells what each feeds). Their corpora:
#   build/fuzz/corpus/<target>   what the fuzzer found, kept between runs (the first directory: new inputs go there;
#                                TODO: merge it (-merge=1) once it grows: each run replays it whole before searching,
#                                and the slow targets' (chk, save: tens of inputs a second) eats their time)
#   tests/fuzz/seeds/<target>    the synthetic seeds, committed (kp_fuzz_seeds --synthetic tests/fuzz/seeds)
#   build/fuzz/seeds/<target>    the seeds made from the game's data, made anew each run (Blizzard's bytes: never
#                                committed); save, commands and game need the data and are skipped without it
#   tests/fuzz/regress/<target>  the findings kept (test_fuzz runs them in every build)
# A finding (a crash, a sanitizer's report, a leak, an input running 30 s) is written to build/fuzz/<target>/ and the
# script exits 1 after the other targets. Minimize it:
#   build/cmake-fuzz/fuzz_<target> -minimize_crash=1 -runs=100000 -exact_artifact_path=<out> <the finding>
# and, its cause fixed, keep it in tests/fuzz/regress/<target>/ (koprulu-private/fuzz/regress/<target>/ when it holds
# the data's bytes: a save, a mission's CHK, a recorded replay). A game the game's own checks stop is no finding: the
# end of each target's log counts them ("games refused").
set -euo pipefail
cd "$(dirname "$0")/.."

TIME="${KOPRULU_FUZZ_TIME:-60}"
CPUS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
FUZZ_JOBS="${KOPRULU_FUZZ_JOBS:-$((CPUS / 2 > 0 ? CPUS / 2 : 1))}"
case "$FUZZ_JOBS" in
  '' | *[!0-9]* | 0) echo "fuzz: KOPRULU_FUZZ_JOBS=$FUZZ_JOBS is no count of jobs (1 or more)" >&2; exit 2 ;;
esac
HANG_SECONDS=30
ALL=(rep chk save commands turns udp snet lobby transfer game watch)
TARGETS=()
for t in "$@"; do
  case " ${ALL[*]} " in *" $t "*) ;; *) echo "fuzz: no target $t (${ALL[*]})" >&2; exit 2 ;; esac
  # a target named twice runs once: two at a time would share its corpus, log and findings
  case " ${TARGETS[*]-} " in *" $t "*) ;; *) TARGETS+=("$t") ;; esac
done
[ ${#TARGETS[@]} -gt 0 ] || TARGETS=("${ALL[@]}")
. tools/build_lock.sh
kp_build_lock tools/fuzz.sh

CLANG="${KOPRULU_CLANG:-}"
if [ -z "$CLANG" ]; then
  for candidate in /opt/homebrew/opt/llvm/bin/clang /usr/local/opt/llvm/bin/clang; do
    if [ -x "$candidate" ]; then CLANG="$candidate"; break; fi
  done
fi
if [ -z "$CLANG" ] || ! CLANG="$(command -v "$CLANG")"; then
  echo "fuzz: no LLVM clang with libFuzzer (KOPRULU_CLANG=<clang>)" >&2
  exit 2
fi
base="${CLANG##*/}"
CLANGXX="${CLANG%"$base"}clang++${base#clang}" # clang -> clang++, clang-18 -> clang++-18
# exit 3: this clang links no libFuzzer (tools/ci.sh then skips the step)
probe="$(mktemp -d)"
printf 'int LLVMFuzzerTestOneInput(const unsigned char *d, unsigned long n) { (void)d; (void)n; return 0; }\n' >"$probe/p.c"
if ! "$CLANG" -fsanitize=fuzzer "$probe/p.c" -o "$probe/p" >/dev/null 2>&1; then
  rm -rf "$probe"
  echo "fuzz: $CLANG links no libFuzzer (KOPRULU_CLANG=<an LLVM clang with compiler-rt's libFuzzer>)"
  exit 3
fi
rm -rf "$probe"

cmake -S . -B build/cmake-fuzz -G Ninja -DCMAKE_BUILD_TYPE=Release -DKP_WERROR=ON -DKP_SANITIZE=ON -DKP_FUZZ=ON \
  -DKP_CXX_CHECK=OFF -DCMAKE_C_COMPILER="$CLANG" -DCMAKE_CXX_COMPILER="$CLANGXX" >/dev/null
cmake --build build/cmake-fuzz --target kp_fuzz_seeds $(printf 'fuzz_%s ' "${TARGETS[@]}") >build/fuzz_build.log 2>&1 ||
  { tail -n 30 build/fuzz_build.log >&2; exit 1; }

rm -rf build/fuzz/seeds
mkdir -p build/fuzz
build/cmake-fuzz/kp_fuzz_seeds build/fuzz/seeds
# the data's seeds (a save's among them) exist only when the targets' games could start
HAVE_DATA=0
[ -d build/fuzz/seeds/save ] && HAVE_DATA=1

# One target's run: its log in build/fuzz/<target>.log, its summary (or its finding) in build/fuzz/<target>.result,
# whose first word is ok or finding.
fuzz_one() {
  local t="$1" before after status=0 corpora d
  mkdir -p "build/fuzz/corpus/$t" "build/fuzz/$t"
  corpora=("build/fuzz/corpus/$t")
  for d in "tests/fuzz/seeds/$t" "build/fuzz/seeds/$t" "tests/fuzz/regress/$t" "koprulu-private/fuzz/regress/$t"; do
    [ -d "$d" ] && corpora+=("$d")
  done
  before="$(ls "build/fuzz/$t" | wc -l)"
  # -report_slow_units: libFuzzer writes an input slower than it as an artifact too (slow-unit-*, default 10 s), and
  # a new artifact is a finding: only a hang is one
  "build/cmake-fuzz/fuzz_$t" -max_total_time="$TIME" -timeout="$HANG_SECONDS" -report_slow_units="$HANG_SECONDS" \
    -print_final_stats=1 -artifact_prefix="build/fuzz/$t/" "${corpora[@]}" >"build/fuzz/$t.log" 2>&1 || status=$?
  after="$(ls "build/fuzz/$t" | wc -l)"
  if [ "$status" != 0 ] || [ "$after" != "$before" ]; then
    {
      echo "finding fuzz_$t: FINDING (exit $status; build/fuzz/$t.log, build/fuzz/$t/)"
      grep -E 'ERROR|SUMMARY|fuzz_'"$t"':|runtime error|Test unit written' "build/fuzz/$t.log" | head -n 12 || true
    } >"build/fuzz/$t.result"
  else
    {
      echo "ok $(grep -E '^fuzz_'"$t"':' "build/fuzz/$t.log" | tail -n 1) in ${TIME}s; $(grep -E '[[:space:]]DONE[[:space:]]' "build/fuzz/$t.log" | sed 's/^#[0-9]*[[:space:]]*DONE[[:space:]]*//')"
      grep -E '^  refused ' "build/fuzz/$t.log" || true
    } >"build/fuzz/$t.result"
  fi
}

RUN=()
for t in "${TARGETS[@]}"; do
  if [ "$HAVE_DATA" = 0 ] && { [ "$t" = save ] || [ "$t" = commands ] || [ "$t" = game ]; }; then
    echo "fuzz_$t: skipped (no game data: make convert)"
    continue
  fi
  RUN+=("$t")
done
for t in ${RUN[@]+"${RUN[@]}"}; do
  rm -f "build/fuzz/$t.result"
  while [ "$(jobs -rp | wc -l)" -ge "$FUZZ_JOBS" ]; do sleep 1; done
  fuzz_one "$t" &
done
wait
found=0
for t in ${RUN[@]+"${RUN[@]}"}; do # in the targets' order, whichever ended first
  if [ ! -f "build/fuzz/$t.result" ]; then
    echo "fuzz_$t: FINDING (the run left no result; build/fuzz/$t.log)"
    found=1
  elif read -r first _ <"build/fuzz/$t.result" && [ "$first" = ok ]; then
    sed '1s/^ok //' "build/fuzz/$t.result"
  else
    sed '1s/^finding //' "build/fuzz/$t.result"
    found=1
  fi
done
exit "$found"
