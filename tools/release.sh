#!/usr/bin/env bash
# The release builds (ADR 0029, ADR 0030, ADR 0031): the game and the converter of one desktop platform, the web player,
# or a phone's player, with no original data, packed to be published (a GitHub release). The game reads the player's
# StarCraft install as it runs; nothing is converted first. The web player plays from a repack the player makes
# (kp_convert repack) and serves (kp_convert serve); a phone's player is shown a folder of the repack (Android) or has
# the repack put into its package (kp_convert package).
#   tools/release.sh macos|windows|linux|web|android|ios [VERSION]
# VERSION is the release's, "0.2.0" (the tag without its v; default: git describe over the v* tags). The result is
# dist/release/koprulu-<VERSION>-<platform>.zip (.tar.gz on Linux), made of one folder of the same name:
#   macos    macos-arm64: KopruluSector.app (ad-hoc signed: not notarized), kp_convert; built on a Mac
#   windows  windows-x86_64: koprulu.exe, kp_convert.exe, static (no DLLs); cross-compiled with mingw-w64 (needs NASM)
#   linux    linux-<the host's machine>: koprulu, kp_convert, the desktop entry; built in a container of
#            tools/native/linux-release.Dockerfile (Ubuntu 24.04: glibc 2.39), so it needs Docker
#   web      web: index.html, koprulu.js, koprulu.wasm (a page that fetches the repack from beside itself, no data of its
#            own, no converter: the desktops' archives hold kp_convert); built with Emscripten (emcc on the PATH)
#   android  android: koprulu-<VERSION>-android.apk, signed with the project's key (below), no data and no converter in
#            it; built on Linux or a Mac with the Android SDK, the NDK, a JDK and Gradle's network (tools/native/android_app.sh)
#   ios      ios: koprulu-<VERSION>-ios.ipa (Payload/koprulu.app), not signed: a sideloading tool signs it with its user's
#            own Apple ID; built on a Mac with Xcode
# Each package holds the project's licence and those of the libraries built in (LICENSES/), and tools/release_check.sh's
# guard must pass: no file outside the list, none of the original data. Neither the icon (made from StarCraft.exe by
# kp_convert icon) nor any data goes in. The program is started once without data, as the check that it runs: Windows'
# only where wine is installed. Settings:
#   KOPRULU_MACOS_MIN     the oldest macOS the program is built for (default: the metallibs' floor, kp_gfx_gpu_gen's
#                         METAL_MACOS, ADR 0028: the systems below it compile every stage's MSL at the start; checked
#                         in the executables)
#   KOPRULU_GLIBC_MAX     the newest glibc symbol the Linux executables may need (default 2.39)
#   KOPRULU_RELEASE_SMOKE=0  no start of the program (a machine with no display)
#   KOPRULU_RELEASE_NO_NASM=1  without NASM the video decoders are plain C: slower cinematics; said, not a default
#   KOPRULU_WERROR=ON     the compiler's warnings are errors (off: a newer compiler's new warning stops no release)
#   KOPRULU_KEYSTORE, KOPRULU_KEYSTORE_PASSWORD, KOPRULU_KEY_ALIAS (KOPRULU_KEY_PASSWORD when it is not the store's):
#                         the key the Android APK is signed with, which the release must have; its certificate's SHA-256
#                         must be the one of tools/release/android-signing-cert.sha256 (the project's key, kept in the
#                         repository's secrets: .github/workflows/release.yml)
#   KOPRULU_ANDROID_DEBUG_KEY=1  signs the APK with Android's debug key instead: a try on one's own phone, not a release
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$(pwd)"

die() { echo "release: $*" >&2; exit 1; }

PLATFORM="${1:-}"
case "$PLATFORM" in macos | windows | linux | web | android | ios) ;; *) echo "usage: tools/release.sh macos|windows|linux|web|android|ios [VERSION]" >&2; exit 2 ;; esac
VERSION="${2:-}"
MACOS_MIN="${KOPRULU_MACOS_MIN:-$(sed -n 's/^#define METAL_MACOS "\(.*\)"$/\1/p' src/kp_gfx/tools/kp_gfx_gpu_gen.c)}"
[ -n "$MACOS_MIN" ] || die "no oldest macOS: KOPRULU_MACOS_MIN, or METAL_MACOS in src/kp_gfx/tools/kp_gfx_gpu_gen.c"
GLIBC_MAX="${KOPRULU_GLIBC_MAX:-2.39}"
WERROR="${KOPRULU_WERROR:-OFF}"
IN_CONTAINER="${KOPRULU_IN_RELEASE_CONTAINER:-}"

# The folder tools/release.sh builds under; one run at a time (the container's run is the host's)
if [ -z "$IN_CONTAINER" ]; then
  . tools/build_lock.sh
  kp_build_lock "tools/release.sh $*"
fi

if [ -z "$VERSION" ]; then
  VERSION="$(git describe --tags --match 'v[0-9]*' --dirty 2>/dev/null || true)"
  VERSION="${VERSION#v}"
  [ -n "$VERSION" ] || VERSION="0.0.0-g$(git rev-parse --short HEAD)"
fi
if ! [[ "$VERSION" =~ ^[0-9]+\.[0-9]+(\.[0-9]+)?([-+][0-9A-Za-z.+-]+)?$ ]]; then
  die "the version $VERSION is not 1.2, 1.2.3 or 1.2.3-text"
fi
VERSION_NUMBER="${VERSION%%[-+]*}" # the bundle's CFBundleShortVersionString takes digits and dots only

# Linux is built in its container: this script again inside it, with the folder mounted and the caller's user, so that
# build/ and dist/ stay the caller's
if [ "$PLATFORM" = linux ] && [ -z "$IN_CONTAINER" ]; then
  command -v docker >/dev/null || die "Linux's release is built in Docker (tools/native/linux-release.Dockerfile)"
  tools/toolchain/fetch.sh all >/dev/null
  IMAGE=koprulu-linux-release
  docker build -q -t "$IMAGE" -f tools/native/linux-release.Dockerfile tools/native >/dev/null
  exec docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -e KOPRULU_IN_RELEASE_CONTAINER=1 \
    -e KOPRULU_GLIBC_MAX="$GLIBC_MAX" -e KOPRULU_WERROR="$WERROR" -e KOPRULU_RELEASE_SMOKE="${KOPRULU_RELEASE_SMOKE:-1}" \
    -e KOPRULU_RELEASE_NO_NASM="${KOPRULU_RELEASE_NO_NASM:-}" -v "$ROOT:/src" -w /src "$IMAGE" \
    tools/release.sh linux "$VERSION"
fi

case "$PLATFORM" in
  macos) TAG=macos-arm64 ;;
  windows) TAG=windows-x86_64 ;;
  linux) TAG="linux-$(uname -m)" ;;
  web) TAG=web ;;
  android) TAG=android ;;
  ios) TAG=ios ;;
esac
NAME="koprulu-$VERSION-$TAG"
OUT="$ROOT/dist/release"
PKG="$OUT/$NAME"
BUILD="$ROOT/build/release/$TAG"

case "$(uname -s):$PLATFORM" in
  Darwin:macos | Darwin:windows | Linux:linux | Linux:windows | Darwin:web | Linux:web | Darwin:android | Linux:android | Darwin:ios) ;;
  *) die "$PLATFORM's release is not built on $(uname -s)" ;;
esac
# the video decoders' SIMD (libvpx's x86 assembly) needs NASM; the Macs' arm64 has NEON in C, the phones' arm64 too, and
# the web has none
if [ "$PLATFORM" != macos ] && [ "$PLATFORM" != web ] && [ "$PLATFORM" != android ] && [ "$PLATFORM" != ios ] \
  && ! command -v nasm >/dev/null; then
  [ "${KOPRULU_RELEASE_NO_NASM:-}" = 1 ] || die "no NASM: the x86-64 release would decode the cinematics in plain C (KOPRULU_RELEASE_NO_NASM=1 accepts that)"
  echo "release: no NASM: the video decoders are plain C" >&2
fi

tools/toolchain/fetch.sh all >/dev/null
rm -rf "$PKG" "$OUT/$NAME.zip" "$OUT/$NAME.tar.gz"
mkdir -p "$PKG"

# --- the builds: the game (the product's program, as tools/product.sh builds it) and the converter (with the encoders,
# and the Arm encoder of the phones' HD sets) in builds of their own, as the hosted CI's ---
PLATFORM_ARGS=()
case "$PLATFORM" in
  macos) PLATFORM_ARGS=(-DCMAKE_OSX_ARCHITECTURES=arm64 "-DCMAKE_OSX_DEPLOYMENT_TARGET=$MACOS_MIN") ;;
  windows) PLATFORM_ARGS=("-DCMAKE_TOOLCHAIN_FILE=$ROOT/tools/toolchain/cross-windows.cmake" -DKP_APP_ICON=) ;;
  # the C++ runtime inside: libstdc++ comes with the compiler (CascLib is C++), not with every distribution
  linux) PLATFORM_ARGS=("-DCMAKE_EXE_LINKER_FLAGS=-static-libstdc++ -static-libgcc") ;;
  # the page fetches its core from beside itself: nothing is preloaded (CMakeLists.txt KP_WEB_FETCH_CORE, ADR 0030)
  web) PLATFORM_ARGS=(-DKP_WEB_FETCH_CORE=ON) ;;
esac
build_game() {
  local configure=(cmake)
  [ "$PLATFORM" = web ] && { command -v emcmake >/dev/null || die "no Emscripten (emcmake) on the PATH"; configure=(emcmake cmake); }
  "${configure[@]}" -S . -B "$BUILD/app" -G Ninja -DCMAKE_BUILD_TYPE=Release -DKP_APP=ON -DKP_TOOLS=OFF "-DKP_WERROR=$WERROR" \
    "-DKP_APP_VERSION=$VERSION" "${PLATFORM_ARGS[@]}" >/dev/null
  cmake --build "$BUILD/app" --target koprulu
}
build_converter() {
  cmake -S . -B "$BUILD/convert" -G Ninja -DCMAKE_BUILD_TYPE=Release -DKP_APP=OFF -DKP_TOOLS=OFF -DKP_ENCODERS=ON \
    -DKP_ASTC=ON "-DKP_WERROR=$WERROR" "${PLATFORM_ARGS[@]}" >/dev/null
  cmake --build "$BUILD/convert" --target kp_convert
}
# a phone's player: tools/product.sh's own build with no repack in it and no icon (the icon is made from StarCraft.exe), as
# the packages of kp_convert package take it (ADR 0031)
build_phone() {
  KOPRULU_REPACK=none KOPRULU_NO_ICON=1 KOPRULU_VERSION="$VERSION" KOPRULU_WERROR="$WERROR" KOPRULU_GRADLE_ONLINE=1 \
    KOPRULU_DIST="$BUILD/product" tools/product.sh "$PLATFORM" release
}
case "$PLATFORM" in
  android | ios) rm -rf "$BUILD/product"; build_phone ;;
  web) build_game ;;
  *) build_game; build_converter ;;
esac

# --- what goes in besides the programs: the licence of the project and of every library built in ---
# the one file a pinned source's folder holds under a name (a version in it may change: fetch.sh)
source_file() { # <glob>
  local match=("$@")
  [ -f "${match[0]}" ] && [ "${#match[@]}" = 1 ] || die "no single file for $1: the licence of a pinned source"
  echo "${match[0]}"
}
assemble_licenses() { # <folder>
  local dir="$1" tc=tools/toolchain index="$1/INDEX.txt"
  mkdir -p "$dir"
  : >"$index"
  add() { # <name> <file> <what>
    cp "$(source_file $2)" "$dir/$1.txt"
    echo "$1.txt: $3" >>"$index"
  }
  add SDL3 "$tc/sdl/SDL3-*/LICENSE.txt" "SDL 3: windows, input, audio and files (zlib license)"
  add SDL3_mixer "$tc/sdl/SDL3_mixer-*/LICENSE.txt" "SDL_mixer 3: the sound mixer, with the decoders it holds (zlib license)"
  add StormLib "$tc/data/StormLib-*/LICENSE" "StormLib: the 1.17 install's MPQ archives (MIT)"
  add CascLib "$tc/data/CascLib-*/LICENSE" "CascLib: StarCraft: Remastered's CASC storage (MIT)"
  add zlib "$tc/data/zlib-*/LICENSE" "zlib, with its contrib minizip that kp_convert package writes APKs and IPAs with (zlib license)"
  add bzip2 "$tc/data/bzip2-*/LICENSE" "bzip2 (BSD style)"
  add libvpx "$tc/vpx/libvpx-*/LICENSE" "libvpx: the VP8 and VP9 decoders, and the encoder of kp_convert (BSD)"
  add libvpx-PATENTS "$tc/vpx/libvpx-*/PATENTS" "libvpx's patent grant"
  add nestegg "$tc/vpx/nestegg-*/LICENSE" "nestegg: the WebM demuxer (ISC)"
  if [ "$PLATFORM" = web ]; then # the runtime Emscripten links into the page and the module (its notices are to go with them)
    local em
    em="$(em-config EMSCRIPTEN_ROOT)"
    local em_license="$em/LICENSE"
    [ -f "$em_license" ] || em_license="$em/../LICENSE" # Homebrew's package keeps it beside libexec
    add Emscripten "$em_license" "Emscripten: the page's JavaScript runtime and system libraries (MIT or University of Illinois/NCSA)"
    add musl "$em/system/lib/libc/musl/COPYRIGHT" "musl libc: the C library of the module (MIT)"
    add libcxx "$em/system/lib/libcxx/LICENSE.TXT" "LLVM libc++: the C++ library of the module (Apache 2.0 with LLVM exceptions)"
    add libcxxabi "$em/system/lib/libcxxabi/LICENSE.TXT" "LLVM libc++abi: the C++ runtime of the module (Apache 2.0 with LLVM exceptions)"
    add compiler-rt "$em/system/lib/compiler-rt/LICENSE.TXT" "LLVM compiler-rt: the module's builtins (Apache 2.0 with LLVM exceptions)"
  elif [ "$PLATFORM" != android ] && [ "$PLATFORM" != ios ]; then # kp_convert's, which the web player and the phones' do not hold
    add libogg "$tc/vorbis/libogg-*/COPYING" "libogg: kp_convert's Ogg files (BSD)"
    add libvorbis "$tc/vorbis/libvorbis-*/COPYING" "libvorbis: kp_convert's Vorbis encoder (BSD)"
    add astcenc "$tc/astc/astc-encoder-*/LICENSE.txt" "Arm ASTC Encoder: kp_convert's phone HD sets (Apache 2.0)"
    add micro-ecc "$tc/data/micro-ecc-*/LICENSE.txt" "micro-ecc: the ECDSA P-256 signature of kp_convert's Android packages (BSD 2-clause)"
  fi
  add Exo2-OFL third_party/fonts/exo2/OFL.txt "Exo 2, the vector text's font, built into the program (SIL Open Font License 1.1)"
  add Michroma-OFL third_party/fonts/michroma/OFL.txt "Michroma, the wide menu font's vector font, built into the program (SIL Open Font License 1.1)"
  echo "stb_truetype: public domain or MIT, the end of third_party/stb/stb_truetype.h (built into the program)" >>"$index"
}
package_common() { # <folder> [README template]
  cp LICENSE "$1/LICENSE"
  assemble_licenses "$1/LICENSES"
  sed -e "s|@VERSION@|$VERSION|" -e "s|@CERT_SHA256@|${CERT_SHA256:-}|" "${2:-tools/release/README.txt}" >"$1/README.txt"
}

# --- the checks of the built programs ---
# the program started once without data: it opens SDL, the window and the drawing, then says what it lacks
smoke() { # <the program and what runs it...>
  [ "${KOPRULU_RELEASE_SMOKE:-1}" = 0 ] && return 0
  local out
  out="$("$@" --headless --data "$BUILD/no-such-install" 2>&1 || true)"
  case "$out" in
    *"no original data"*) echo "release: $PLATFORM's program starts" ;;
    *) echo "$out" >&2; die "the program did not start as it should: no \"no original data\" line (its output above)" ;;
  esac
}
smoke_converter() { # <the converter and what runs it...>
  [ "${KOPRULU_RELEASE_SMOKE:-1}" = 0 ] && return 0
  local out
  out="$("$@" 2>&1 || true)" # without arguments it prints its usage and fails
  case "$out" in
    *"usage: kp_convert COMMAND"*) ;;
    *) echo "$out" >&2; die "kp_convert did not print its usage (its output above)" ;;
  esac
}
version_at_most() { # <version> <limit>
  [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | tail -1)" = "$2" ]
}

# --- the packages ---
case "$PLATFORM" in
  macos)
    APP="$PKG/KopruluSector.app"
    mkdir -p "$APP/Contents/MacOS"
    cp "$BUILD/app/koprulu" "$APP/Contents/MacOS/koprulu"
    . tools/native/info_plist.sh
    kp_write_info_plist "$APP/Contents/Info.plist" "$VERSION_NUMBER" "" "$MACOS_MIN"
    cp "$BUILD/convert/kp_convert" "$PKG/kp_convert"
    package_common "$PKG"
    # an ad-hoc signature (Apple Silicon runs signed code only); notarizing needs a developer account
    codesign --force --sign - "$PKG/kp_convert"
    codesign --force --sign - "$APP"
    for bin in "$APP/Contents/MacOS/koprulu" "$PKG/kp_convert"; do
      minos="$(otool -l "$bin" | awk '/LC_BUILD_VERSION/ { f = 1 } f && /minos/ { print $2; exit }')"
      [ -n "$minos" ] && version_at_most "$minos" "$MACOS_MIN" || die "$bin needs macOS ${minos:-?}, over $MACOS_MIN"
      # only the system's own libraries: nothing from this machine's Homebrew goes with it
      if otool -L "$bin" | tail -n +2 | awk '{ print $1 }' | grep -v -e '^/usr/lib/' -e '^/System/Library/'; then
        die "$bin links libraries that are not the system's (above)"
      fi
    done
    smoke "$APP/Contents/MacOS/koprulu"
    smoke_converter "$PKG/kp_convert"
    tools/release_check.sh "$PKG"
    ARCHIVE="$OUT/$NAME.zip"
    ditto -c -k --keepParent "$PKG" "$ARCHIVE" ;;
  windows)
    cp "$BUILD/app/koprulu.exe" "$BUILD/convert/kp_convert.exe" "$PKG/"
    package_common "$PKG"
    for bin in "$PKG/koprulu.exe" "$PKG/kp_convert.exe"; do
      # system DLLs only: mingw's libgcc, libstdc++ and winpthread are linked in (cross-windows.cmake, -static)
      if x86_64-w64-mingw32-objdump -p "$bin" | awk '/DLL Name:/ { print $3 }' | grep -i '^lib'; then
        die "$bin needs a runtime DLL that does not ship with Windows (above)"
      fi
    done
    if command -v wine >/dev/null; then
      smoke wine "$PKG/koprulu.exe"
      smoke_converter wine "$PKG/kp_convert.exe"
    else
      echo "release: no wine: Windows' program was not started" >&2
    fi
    tools/release_check.sh "$PKG"
    ARCHIVE="$OUT/$NAME.zip"
    (cd "$OUT" && zip -qr "$NAME.zip" "$NAME") ;;
  linux)
    cp "$BUILD/app/koprulu" "$BUILD/convert/kp_convert" "$PKG/"
    # a generic theme icon: the game's own comes from StarCraft.exe, which a release does not carry
    sed 's|@ICON@|applications-games|' tools/native/com.koprulusector.game.desktop.in >"$PKG/com.koprulusector.game.desktop"
    package_common "$PKG"
    for bin in "$PKG/koprulu" "$PKG/kp_convert"; do
      needed="$(readelf -d "$bin" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')"
      for lib in $needed; do
        case "$lib" in
          libc.so.6 | libm.so.6 | libdl.so.2 | libpthread.so.0 | librt.so.1 | libGL.so.1 | ld-linux-*) ;;
          *) die "$bin needs $lib, which a release leaves to the system only for libc, libm and OpenGL" ;;
        esac
      done
      newest="$(objdump -T "$bin" | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -Vu | tail -1)"
      version_at_most "${newest:-0}" "$GLIBC_MAX" || die "$bin needs glibc $newest, over $GLIBC_MAX"
      echo "release: $(basename "$bin") needs glibc $newest at most"
    done
    # SDL's window drivers: one whose files the image lacks is left out of the build without a word
    for lib in libX11.so.6 libwayland-client.so.0 libdecor-0.so.0; do
      grep -aqF "$lib" "$PKG/koprulu" || die "the program does not load $lib: SDL was built without that driver (tools/native/linux-release.Dockerfile)"
    done
    if [ "${KOPRULU_RELEASE_SMOKE:-1}" != 0 ]; then
      # Xvfb by hand: xvfb-run waits for a ready signal that never comes in a container
      Xvfb :99 -screen 0 1280x1024x24 -nolisten tcp >/dev/null 2>&1 &
      XVFB=$!
      sleep 2
      export DISPLAY=:99 LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy
      smoke "$PKG/koprulu"
      smoke_converter "$PKG/kp_convert"
      kill "$XVFB" 2>/dev/null || true
    fi
    tools/release_check.sh "$PKG"
    ARCHIVE="$OUT/$NAME.tar.gz"
    tar -C "$OUT" --sort=name --owner=0 --group=0 --numeric-owner -czf "$ARCHIVE" "$NAME" ;;
  web)
    cp "$BUILD/app/koprulu.html" "$PKG/index.html"
    cp "$BUILD/app/koprulu.js" "$BUILD/app/koprulu.wasm" "$PKG/"
    package_common "$PKG" tools/release/README-web.txt
    # a page with data of its own would be a build with --preload-file: its data file, or the page's loader for one
    [ ! -e "$BUILD/app/koprulu.data" ] || die "the web build made a data file (koprulu.data): it preloads data"
    grep -q "generated/repack/koprulu-core.mpq" "$PKG/index.html" || die "the page does not fetch the core from beside itself"
    # no icon of the game's: it is made from StarCraft.exe (kp_convert icon), which a release does not carry; the page links
    # an empty one (CMakeLists.txt KP_WEB_ICONS), so that the browser does not ask the server for /favicon.ico
    grep -q "data:," "$PKG/index.html" || die "the page has no empty icon link"
    ! grep -q "koprulu.data" "$PKG/koprulu.js" "$PKG/index.html" || die "the page loads a koprulu.data"
    [ "$(head -c 4 "$PKG/koprulu.wasm" | od -An -c | tr -d ' ')" = '\0asm' ] || die "koprulu.wasm is no WebAssembly module"
    tools/release_check.sh "$PKG"
    ARCHIVE="$OUT/$NAME.zip"
    (cd "$OUT" && zip -qr "$NAME.zip" "$NAME") ;;
  android)
    APK="$BUILD/product/android/KopruluSector.apk"
    [ -f "$APK" ] || die "no $APK: the Gradle build made none"
    . tools/native/android_sdk.sh
    BUILD_TOOLS="$(ls -d "$ANDROID_HOME"/build-tools/* 2>/dev/null | sort -V | tail -1 || true)"
    [ -x "$BUILD_TOOLS/apksigner" ] || die "no apksigner under $ANDROID_HOME/build-tools"
    # the signature, as Android reads it, and whose it is: the project's key, whose certificate is pinned in the repository
    sign_info="$("$BUILD_TOOLS/apksigner" verify --verbose --print-certs "$APK")"
    case "$sign_info" in
      *"Verified using v2 scheme (APK Signature Scheme v2): true"*) ;;
      *) die "the APK has no v2 signature (apksigner's report: $sign_info)" ;;
    esac
    # the first signer's: build-tools before 36.1 print "V2 Signer: certificate SHA-256 digest: ...", later ones
    # "Signer #1 certificate SHA-256 digest: ..."
    CERT_SHA256="$(awk '/certificate SHA-256 digest: / { sub(/^.*certificate SHA-256 digest: /, ""); print; exit }' <<<"$sign_info")"
    [ -n "$CERT_SHA256" ] || die "apksigner gave no certificate digest (its report: $sign_info)"
    if [ -z "${KOPRULU_KEYSTORE:-}" ]; then
      [ "${KOPRULU_ANDROID_DEBUG_KEY:-}" = 1 ] || die "no key: KOPRULU_KEYSTORE (the project's, from the repository's secrets), or KOPRULU_ANDROID_DEBUG_KEY=1 for a try that is not published"
      echo "release: signed with Android's debug key: not a release" >&2
    else
      PINNED="$(tr -d ' \n' <tools/release/android-signing-cert.sha256)"
      [ "$CERT_SHA256" = "$PINNED" ] || die "the APK's certificate $CERT_SHA256 is not the project's (tools/release/android-signing-cert.sha256: $PINNED)"
    fi
    badging="$("$BUILD_TOOLS/aapt2" dump badging "$APK")"
    case "$badging" in
      *"package: name='com.koprulusector.game'"*"versionName='$VERSION'"*"minSdkVersion:'24'"*) ;;
      *) head -3 <<<"$badging" >&2; die "the APK's package, version or minimum SDK is not as built (above)" ;;
    esac
    cp "$APK" "$PKG/$NAME.apk"
    package_common "$PKG" tools/release/README-android.txt
    tools/release_check.sh "$PKG"
    ARCHIVE="$OUT/$NAME.zip"
    (cd "$OUT" && zip -qr "$NAME.zip" "$NAME") ;;
  ios)
    APP="$BUILD/product/ios/koprulu.app"
    [ -d "$APP" ] || die "no $APP: the Xcode build made none"
    bin="$APP/koprulu"
    # the program is an iOS one (platform 2) for arm64, and runs from iOS 15
    [ "$(lipo -archs "$bin")" = arm64 ] || die "$bin is not arm64 alone"
    [ "$(otool -l "$bin" | awk '/LC_BUILD_VERSION/ { f = 1 } f && /platform/ { print $2; exit }')" = 2 ] || die "$bin is not built for iOS"
    minos="$(otool -l "$bin" | awk '/LC_BUILD_VERSION/ { f = 1 } f && /minos/ { print $2; exit }')"
    version_at_most "${minos:-99}" 15.0 || die "$bin needs iOS ${minos:-?}, over 15.0"
    [ "$(plutil -extract CFBundleShortVersionString raw "$APP/Info.plist")" = "$VERSION_NUMBER" ] || die "the bundle's version is not $VERSION_NUMBER"
    [ "$(plutil -extract CFBundleIdentifier raw "$APP/Info.plist")" = com.koprulusector.game ] || die "the bundle's identifier is not the game's"
    # only the system's own libraries
    if otool -L "$bin" | tail -n +2 | awk '{ print $1 }' | grep -v -e '^/usr/lib/' -e '^/System/Library/'; then
      die "$bin links libraries that are not the system's (above)"
    fi
    # the IPA: Payload/koprulu.app, the layout every sideloading tool and kp_convert package take
    IPA_DIR="$BUILD/ipa"
    rm -rf "$IPA_DIR"
    mkdir -p "$IPA_DIR/Payload"
    cp -R "$APP" "$IPA_DIR/Payload/"
    (cd "$IPA_DIR" && zip -qry "$PKG/$NAME.ipa" Payload)
    package_common "$PKG" tools/release/README-ios.txt
    tools/release_check.sh "$PKG"
    ARCHIVE="$OUT/$NAME.zip"
    (cd "$OUT" && zip -qr "$NAME.zip" "$NAME") ;;
esac

echo "release: $ARCHIVE ($(du -h "$ARCHIVE" | cut -f1))"
if command -v sha256sum >/dev/null; then sha256sum "$ARCHIVE"; else shasum -a 256 "$ARCHIVE"; fi
