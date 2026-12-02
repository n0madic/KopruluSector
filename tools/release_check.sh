#!/usr/bin/env bash
# The guard of a release (ADR 0029): the folder a release archive is made of holds the program, the converter and their
# licences, and nothing else. A packaged build of this project (tools/product.sh) carries the repack of the player's
# StarCraft, which must never be published; this check stops a release that holds any file outside its list, whatever
# it is called, and one whose size says something large went in.
#   tools/release_check.sh DIR          DIR: the package's folder (the archive's top folder)
#   tools/release_check.sh --self-test  the guard on made-up folders: a good one passes, each bad one fails
# KOPRULU_RELEASE_MAX_MB: the most the folder may hold (default 80; the program and the converter are about 25, the web
# player about 10).
set -euo pipefail

MAX_MB="${KOPRULU_RELEASE_MAX_MB:-80}"

# What a package may hold, by path under its folder: the program and the converter of each platform, the notes and the
# licences' texts (release.sh's names), the macOS bundle's executable, its plist and its signature, the Linux desktop entry,
# the web player's page, script and module (no data file: koprulu.data is not on the list).
allowed() {
  case "$1" in
    koprulu | koprulu.exe | kp_convert | kp_convert.exe | LICENSE | README.txt | com.koprulusector.game.desktop) return 0 ;;
    index.html | koprulu.js | koprulu.wasm) return 0 ;; # the web player
    LICENSES/*.txt) case "${1#LICENSES/}" in */*) return 1 ;; esac; return 0 ;;
    KopruluSector.app/Contents/Info.plist | KopruluSector.app/Contents/MacOS/koprulu) return 0 ;;
    KopruluSector.app/Contents/_CodeSignature/*) return 0 ;;
  esac
  return 1
}

check_dir() {
  local dir="$1" f rel bad=0 kb
  [ -d "$dir" ] || { echo "release_check: $dir is not a folder" >&2; return 2; }
  # a link may point out of the folder, to a file the listing does not name
  while IFS= read -r f; do
    rel="${f#"$dir"/}"
    if [ -L "$f" ]; then
      echo "release_check: $rel is a link" >&2
      bad=1
    elif ! allowed "$rel"; then
      echo "release_check: $rel is not a file a release holds" >&2
      bad=1
    fi
  done < <(find "$dir" -mindepth 1 ! -type d | sort)
  kb="$(du -sk "$dir" | cut -f1)"
  if [ "$kb" -gt $((MAX_MB * 1024)) ]; then
    echo "release_check: $((kb / 1024)) MB, more than the $MAX_MB MB a release holds (KOPRULU_RELEASE_MAX_MB)" >&2
    bad=1
  fi
  return "$bad"
}

self_test() {
  local scratch g fail=0
  scratch="$(mktemp -d)"
  trap 'rm -rf "$scratch"' RETURN
  mk() { # <name>: a package with every kind of allowed file
    g="$scratch/$1"
    mkdir -p "$g/LICENSES" "$g/KopruluSector.app/Contents/MacOS" "$g/KopruluSector.app/Contents/_CodeSignature"
    : >"$g/koprulu"; : >"$g/kp_convert"; : >"$g/LICENSE"; : >"$g/README.txt"; : >"$g/LICENSES/SDL3.txt"
    : >"$g/KopruluSector.app/Contents/Info.plist"; : >"$g/KopruluSector.app/Contents/MacOS/koprulu"
    : >"$g/KopruluSector.app/Contents/_CodeSignature/CodeResources"
  }
  expect() { # <pass|fail> <what>: the guard's answer on $g
    local want="$1" what="$2" got=pass
    check_dir "$g" 2>/dev/null || got=fail
    if [ "$got" != "$want" ]; then
      echo "release_check: self-test: $what: expected $want, got $got" >&2
      fail=1
    fi
  }
  mk good; expect pass "a package of the allowed files"
  mk web; : >"$g/index.html"; : >"$g/koprulu.js"; : >"$g/koprulu.wasm"; expect pass "the web player's files"
  mk webdata; : >"$g/index.html"; : >"$g/koprulu.data"; expect fail "the web build's data file"
  mk webrepack; mkdir -p "$g/generated/repack"; : >"$g/generated/repack/koprulu-core.mpq"; expect fail "a repack beside the web player"
  mk repack; : >"$g/koprulu.mpq"; expect fail "a repack beside the program"
  mk data; mkdir -p "$g/data/generated"; : >"$g/data/generated/koprulu.mpq"; expect fail "a bundle's data folder"
  mk inlicenses; : >"$g/LICENSES/StarDat.mpq"; expect fail "an archive among the licences"
  mk deeper; mkdir -p "$g/LICENSES/more"; : >"$g/LICENSES/more/a.txt"; expect fail "a folder among the licences"
  mk renamed; : >"$g/icon.txt"; expect fail "an unlisted file under a harmless name"
  mk icon; : >"$g/KopruluSector.app/Contents/Resources.icns"; expect fail "an icon in the bundle"
  mk link; ln -s /etc/hosts "$g/README2.txt"; expect fail "a link"
  mk big
  dd if=/dev/zero of="$g/koprulu" bs=1048576 count=3 2>/dev/null
  KOPRULU_RELEASE_MAX_MB=1 MAX_MB=1 expect fail "a program over the size limit"
  [ "$fail" = 0 ] && echo "release_check: self-test passed"
  return "$fail"
}

case "${1:-}" in
  --self-test) self_test ;;
  "") echo "usage: tools/release_check.sh DIR | --self-test" >&2; exit 2 ;;
  *) check_dir "$1" && echo "release_check: $1 holds only what a release holds" ;;
esac
