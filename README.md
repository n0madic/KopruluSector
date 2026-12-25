# Koprulu Sector

A from-scratch reimplementation of **StarCraft + Brood War 1.17** in C over SDL3: the campaigns, games against
computers and local network play, running natively on today's systems.

StarCraft is one of the author's favourite games, and this is a way to play it, with the iconic campaign missions, the
music and the cinematics, on a phone, in a browser or on a computer of today. [OpenBW](https://github.com/OpenBW/openbw),
the other open reimplementation, centres on the simulation, for replays and bots. This one is made to be played: the
campaigns, the interface, the computer players, network games and the platforms below.

> **No game data is included.** This repository holds only code and its own definitions. You need a legal copy of
> StarCraft: Brood War 1.17.0.1 (or 1.16.1, or 1.18.8) or StarCraft: Remastered. The game reads it on your machine, from the install itself
> or from `kp_convert`'s repack of it. Packaged builds contain that data, so they are for your own use and must not be
> shared. The [releases](https://github.com/n0madic/KopruluSector/releases) hold none: the program and the converter
> alone.

## What you get

- **The six campaigns** (Terran, Zerg, Protoss and the three Brood War ones, 64 missions) from the first mission to
  the epilog, with their cinematics.
- **Play Custom** against computers on melee and Use Map Settings maps, with saves and replays.
- **The behaviour of 1.17.0.1.** The simulation, triggers, AI scripts, fog of war and interface follow the original
  executable ([what is verified](#what-is-verified)).
- **macOS, Windows, Linux, Android, iOS and the web** (WebAssembly), on wide screens too. Phones have touch controls
  and zoom.
- **Local network games,** also with StarCraft 1.17.0.1 itself, or [over the internet](#network-play-over-the-internet)
  by the host's address. Games among Koprulu's players can be saved and resumed. The web has no network play yet.
- **With StarCraft: Remastered, optionally:** HD and HD2 art, lighting, smooth fog, animated water, cinematics with
  subtitles, and the deDE, frFR, plPL and ruRU text and speech.

Not supported: Battle.net, and versions other than 1.17.0.1, 1.16.1, 1.18.8 and Remastered. The game reads a 1.16.1 or
1.18.8 install and its repack the same as 1.17.0.1's, but only 1.17.0.1's engine is what it was compared with ([what is
verified](#what-is-verified)). The Remastered lighting is an approximation, because Remastered's code is encrypted.

## Quick start

On a computer the game runs straight from your install, with nothing to convert.

**From a release.** Download the archive for macOS (Apple silicon, macOS 15 or later), Windows or Linux from the
[releases](https://github.com/n0madic/KopruluSector/releases), unpack it and start `KopruluSector.app`, `koprulu.exe` or
`koprulu`. The game looks for your install in the usual folders (`/Applications/StarCraft` on macOS,
`C:\Program Files (x86)\StarCraft` on Windows) and the folder you chose before; if it finds none it asks for the folder
once and remembers it. `--data` names one yourself. The programs are not signed by a certificate, so macOS asks you to
confirm the app (right-click, Open) and Windows SmartScreen may warn. Each archive holds `kp_convert` too
([the converter](#1-convert-the-data)), which you do not need to play. [How releases are built](#release-builds).

**In a browser, from a release.** `koprulu-<version>-web.zip` is the web player: three files and no data. Make a repack
of your own install with the converter of your computer, then serve the player and the repack together (a Range-capable
server is needed, so `kp_convert` has one):

```bash
kp_convert repack /path/to/StarCraft                  # once: writes generated/repack
kp_convert serve /path/to/unpacked/web-player         # then open http://127.0.0.1:8793/
```

The page fetches the repack's core (about 50 MB), then the HD art, the cinematics and a mission's files as the game
asks. The server listens on this machine only unless `--host` says otherwise, and the repack is read in place, never
copied ([ADR 0030](docs/adr/0030-players-without-data-web.md)).

If you would rather have one folder to move or to put on a web server of your own, `package` puts the repack into the
zip, as it does into a phone's package (`kp_convert repack /path/to/StarCraft --for web` makes the repack for it):

```bash
kp_convert package koprulu-<version>-web.zip --repack generated/repack   # writes koprulu-<version>-web-with-data.zip
```

Unpack it and run `kp_convert serve` on the folder (the repack inside it is used), or serve the folder with any server
that answers HTTP Range requests; the browser cannot play it from `file://`. The result holds your copy of the game's
data: do not share it or put it on a public server.

**On a phone, from a release.** `koprulu-<version>-android.zip` holds an APK (Android 7.0 or later, 64-bit Arm, signed by
the project's key) and `koprulu-<version>-ios.zip` an IPA (iOS 15 or later), both with no data. Make the repack of your own
install with the converter of your computer, then give it to the player in either way; no Android SDK, NDK or Xcode is
needed:

```bash
kp_convert repack /path/to/StarCraft --for android    # once: writes generated/repack (--for ios on an iPhone)
kp_convert package koprulu-<version>-android.apk --repack generated/repack   # the repack put into the APK
```

Or skip `package`: copy the repack to the phone, install the empty APK and choose the folder that holds `repack` when the
game asks (Android's folder picker; on an iPhone the Files app's "On My iPhone, Koprulu Sector" or a folder chosen in the
same way). `package` signs an APK again with a key it makes the first time (`koprulu-android.key`: keep it, an APK signed
by another key does not update this one). The IPA is not signed: a sideloading tool (AltStore, Sideloadly) signs it with
your own Apple ID. The archives' READMEs tell the steps
([ADR 0031](docs/adr/0031-phones-without-data.md)).

**From the source,** on macOS and Linux (for Windows, phones, the web and self-contained packages see
[Build and run](#2-build-and-run)). You need CMake 3.20+, Ninja, a C and a C++ compiler, curl and `patch`. On macOS you
also need Xcode, on Linux `pkg-config` and SDL's development packages (see [Requirements](#requirements)).

```bash
tools/toolchain/fetch.sh    # downloads the pinned library sources
cmake -S . -B build/app -G Ninja -DCMAKE_BUILD_TYPE=Release -DKP_APP=ON -DKP_TOOLS=OFF
cmake --build build/app --target koprulu
build/app/koprulu --data /path/to/StarCraft
```

`--data` names your install: a [1.17.0.1 folder](#from-starcraft-brood-war-11701) (a 1.16.1 or 1.18.8 one reads the same), or
Remastered's (on macOS usually `/Applications/StarCraft`).

## What is verified

The reference is the original `StarCraft.exe` 1.17.0.1 running in an emulator
([tools/research/sc_emulator](tools/research/sc_emulator)). Koprulu gets the same game and input, and its state is
compared with the original's.

- **Campaigns:** all 64 missions. A script wins each one in the original, and Koprulu equals it along the whole play
  and into the next mission ([matrix](docs/compatibility.md)). The scripts use cheats such as `power overwhelming` and
  `show me the money`, though none that ends a mission. This is not a playthrough by hand.
- **Games against computers:** 15 recorded Play Custom games, compared up to frames 2,001–9,901
  ([list](docs/compatibility.md#custom-games-phase-m)).
- **Public replays** recorded before 1.21: 39 equal the original up to frame 2,001, and six longer multiplayer games
  among them to their end (compared every 500th frame).
- **Interface and fog of war:** compared with the emulated original's screen captures and commands.
- **Network:** played against the emulated 1.17. Not yet tried with the game on a real Windows machine, over the
  internet through a forwarded port, or on a real iPhone.

These comparisons need the original game and data recorded from it, which is not published, so a clone of this
repository cannot run them as it is. The public CI builds the game on macOS and Linux, cross-compiles it for Windows,
and runs the tests that need no game data. More: [implementation status](docs/implementation-status.md),
[decisions](docs/adr/) and [reverse-engineering notes](docs/research/).

## How the game reads your files

Koprulu reads the original files itself, as the game runs, into its own structures in memory. Nothing is converted
first and nothing is cached on disk ([ADR 0018](docs/adr/0018-original-data-at-run-time.md)).

- **Which folder:** `--data`, else the working folder's `generated/` or a bundle's `data/`, else the folder you chose
  before and the platform's usual folders (macOS `/Applications/StarCraft`, Windows `%ProgramFiles(x86)%\StarCraft`), else
  the game asks you for the folder in a dialog and remembers it (`install.txt` in the profile's folder). Only a game you
  play asks: scripts and checks keep their error ([ADR 0029](docs/adr/0029-release-builds-without-data.md)).
- **Where from:** a 1.17.0.1 install's MPQ archives are read with [StormLib](https://github.com/ladislav-zezula/StormLib),
  and StarCraft: Remastered's CASC storage with [CascLib](https://github.com/ladislav-zezula/CascLib). The few files
  that only Remastered's formats hold are rebuilt in the 1.17 form when they are read.
- **What it takes:** the DAT tables (units, weapons, upgrades and so on), the iscript animations, the AI scripts, the
  string tables, palettes, fonts, tilesets, GRP sprites and interface dialogs, the sounds, the music, the Smacker
  cinematics (Remastered's WebM ones play as they are), and each mission's map (CHK) with its triggers. What the
  original builds when a map loads, such as the walkable regions, is computed in C the same way.
- **What is checked:** every file against a manifest of sizes and SHA-256 digests (`defs/scr/inputs-<profile>.json`).
  A 1.17 file the simulation is built from that differs stops the game and names the file, so a damaged or different
  install cannot silently play another game.
- **The repack:** the `koprulu*.mpq` that `kp_convert` writes holds the same files in their original formats, for
  packaged builds, and the game prefers it to the install. See [Packaged builds](#packaged-builds-with-make).

## Requirements

To build and play on a computer you need only the first table. The rest is for other platforms and for the
tools around the game.

### To build the game

| What | For |
|---|---|
| CMake 3.20+ (3.24+ for Android), Ninja, a C compiler (Clang or GCC) and a C++ compiler | every build (the sources are C99, checked as C++11; CascLib and the Arm ASTC encoder are C++) |
| curl, `patch` | `tools/toolchain/fetch.sh` downloads the pinned SDL 3.4 sources, the readers of the original data (StormLib, CascLib, zlib, bzip2), the video decoders (libvpx, nestegg) and the encoders of the tools (libvpx's VP9, libogg, libvorbis) and checks them by SHA-256 |
| `pkg-config` and SDL's development packages (Debian/Ubuntu: `pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev libwayland-dev libxkbcommon-dev libdecor-0-dev libgl-dev libegl-dev libgles-dev libpulse-dev libasound2-dev`) | the [desktop build for development](#desktop-build-for-development) on Linux |
| Xcode | macOS and iOS |

### For other platforms

| What | For |
|---|---|
| Emscripten (`emcmake` on the `PATH`) | the web |
| Android SDK, NDK 29, a JDK | Android (`ANDROID_HOME`, default `~/Library/Android/sdk` on macOS and `~/Android/Sdk` elsewhere; the build runs on a Mac or on Linux). Gradle 9.7.1 and the Android Gradle plugin 9.1.1 are the script's pinned versions (`GRADLE_VERSION`, `AGP_VERSION`) |
| mingw-w64 (`x86_64-w64-mingw32-gcc`) | Windows, cross-compiled from macOS or Linux |
| Docker | Linux (the build runs in the container of `tools/native/linux.Dockerfile`) |

### Optional

| What | For |
|---|---|
| NASM 2.14+ | faster cinematics decoding on x86-64 |
| Python 3.10+ | no part of the game or of its data ([ADR 0019](docs/adr/0019-install-or-repack-converter-in-c.md)): the web build's server (`tools/web_serve.py`) and its runs (`tools/web_run.py`), the compiled tables' generator (`tools/defs_c.py`), the research tools and their readers (`tools/research/scdata`), the checks of `tools/ci.sh`, and the Android build (`tools/native/android_app.sh` patches SDL's Java with it). The standard library is enough for these. Optional packages: [Pillow](https://pypi.org/project/Pillow/) for the research raster test (`python3 -m pip install Pillow`; the test is skipped without it), and `unicorn`, `capstone`, `pefile` for the reverse-engineering scripts in `tools/research` and `tools/oracle`, which also need the original executable (their versions in `tools/research/requirements.txt`; `tools/ci.sh` runs its Python checks with `koprulu-private/venv/bin/python` when that venv is there, `PYTHON` overriding) |
| [StormLib](https://github.com/ladislav-zezula/StormLib) (`brew install stormlib`, Debian/Ubuntu `libstorm-dev`) | the research tools and their tests, which read the 1.17 install's MPQ archives. `kp_convert` and the game build their own from the sources `tools/toolchain/fetch.sh` downloads. `KOPRULU_STORMLIB` names the library when the loader does not find it (on Windows `StormLib.dll` or `storm.dll`) |
| GNU make | the shortcuts of the [Makefile](#packaged-builds-with-make) |
| Google Chrome or Chromium | `tools/web_run.py`, the web build's headless runs that `tools/ci.sh` makes (`KOPRULU_CHROME` names the binary when it is not Google Chrome on macOS or `google-chrome`, `chromium`, `chromium-browser` on the `PATH`) |
| FFmpeg (`ffmpeg`, `ffprobe` on the `PATH`) | research only: the golden of the 1.17 movies' decodes (`tools/oracle/export_smk_ffmpeg.py`, which `tools/ci.sh` checks when FFmpeg is there) and the research readers' Remastered movies. The game decodes, and `kp_convert` encodes, the movies, sounds, music and speech with their own libraries |

## Packaged builds with make

The [Makefile](Makefile) chains the steps below. Run `make` alone to see every target.

```bash
make convert SC=/path/to/StarCraft          # from a 1.17.0.1 folder, with the repack and its cinematics
make convert SCR=/path/to/StarCraft         # from Remastered, with HD (its world, interface, cinematics and languages in its repack)
make macos                                   # or windows, linux, web, android, ios, ios-sim
make web serve                               # build the web version and serve it on http://localhost:8793/
make run ARGS="--graphics hd2"               # a development build, started from the repository root
```

Settings are passed as variables: `VARIANT=release|debug`, `OUT=<folder>` (default `generated`). The sections below show what each target runs.

## 1. Convert the data

Only packaged builds (phones, the web, self-contained apps) and the tests need this step. To play on a computer, see
the [Quick start](#quick-start).

Run every command from the repository root. The output goes to `generated/`. Use `--out DIR` to write somewhere
else, and then pass `KOPRULU_GENERATED=DIR` to the builds.

`kp_convert` is the converter in C ([ADR 0019](docs/adr/0019-install-or-repack-converter-in-c.md)): it checks an
install, writes the repack, the test scenarios, the terrain checks, the icon and the HD interface's placement table, on
macOS, Linux and Windows alike.
The bundles do not carry it: a bundle is its output, the repack. Build it once:

```bash
tools/toolchain/fetch.sh
cmake -S . -B build/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/cmake --target kp_convert
```

The phones' HD sets in ASTC (`hd2-astc`, below) need the Arm encoder in `kp_convert`. Without it `kp_convert repack` refuses that set. `make convert` and `make repack` build it this way:

```bash
tools/toolchain/fetch.sh astc
cmake -S . -B build/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DKP_ASTC=ON && cmake --build build/cmake --target kp_convert
```

`kp_convert.exe` for Windows is built with mingw-w64 on macOS or Linux:

```bash
cmake -S . -B build/convert-windows -G Ninja -DCMAKE_BUILD_TYPE=Release -DKP_TOOLS=OFF -DKP_ENCODERS=ON \
  -DCMAKE_TOOLCHAIN_FILE=tools/toolchain/cross-windows.cmake && cmake --build build/convert-windows --target kp_convert
```

### From StarCraft: Brood War 1.17.0.1

The install folder must hold `StarCraft.exe`, `StarDat.mpq`, `BrooDat.mpq`, `Patch_rt.mpq`, `StarCraft.mpq` and
`BroodWar.mpq`. These are the CD's archives copied to disk. The archives are checked by the files the conversion
reads, not as whole files: copies from other discs or installers are packed differently, so their sizes and
hashes may differ from the reference copies in [defs/profile/bw-1.17.0.1.json](defs/profile/bw-1.17.0.1.json).
Each file must match the SHA-256 in [defs/scr/inputs-bw-1.17.0.1.json](defs/scr/inputs-bw-1.17.0.1.json).

A 1.16.1 install (its `StarCraft.exe` is 1,220,608 bytes) works the same way: its `StarDat.mpq`, `BrooDat.mpq` and
`Patch_rt.mpq` hold every file the game reads to the byte, so the same manifest holds, `verify` passes and `repack`
writes the same files as from 1.17.0.1. The `StarCraft.mpq` and `BroodWar.mpq` of the CDs are the same for both. A copy
without them (a CD-less 1.16.1 folder: its `StarCraft.mpq` is a small one with no campaigns, fonts or speech) has no
fonts to show: put the CDs' archives beside it. The research is in [docs/research/classic-1161.md](docs/research/classic-1161.md).

A 1.18.8 install (the Battle.net app's, 2017: plain MPQs, a `.build.info` and no `Data` folder, an 8.1 MB `StarCraft.exe`)
works the same way. Its archives hold every file the game reads to the byte except 674 recordings (654 speech files and
the 20 music tracks), which are the same sounds compressed again: Koprulu reads those by their size and reports them
`equivalent`, and `verify` passes. A repack made from it plays the same; its speech and music packs are not the same bytes
as 1.17.0.1's. The research is in [docs/research/classic-118.md](docs/research/classic-118.md).

```bash
SC=/path/to/StarCraft
build/cmake/kp_convert verify    "$SC"        # checks StarCraft.exe and every file the game reads
build/cmake/kp_convert scenarios "$SC"        # the test scenarios' CHKs: the tests and a debug bundle
build/cmake/kp_convert terrain   "$SC"        # the terrain checks' CRCs: koprulu --autotest
build/cmake/kp_convert icon      "$SC"        # optional: the game's icon for the bundles
```

The game itself reads the original files, from the install or from the repack below.

### From StarCraft: Remastered

Point `--scr` to the Remastered install, the folder that holds `.build.info` and `Data/`. Each file is checked
against the 1.17 manifest in `defs/scr/`. The few files Remastered changed are rebuilt or approximated: the game
logs them when it reads the install, and the repack's listing records each file's status.

```bash
SCR="/Applications/StarCraft"   # or C:\Program Files (x86)\StarCraft
build/cmake/kp_convert scenarios "$SCR"
build/cmake/kp_convert terrain   "$SCR"
```

These steps are optional. Each needs a Remastered install:

```bash
# Every string of each language the install holds checked: generated/reports/locale-<LOC>.json
build/cmake/kp_convert locale-check "$SCR"    # --locale ruRU for one

# The HD interface's placement table (defs/scr/hd-ui-<profile>.json, committed) made again: only after a Remastered
# update that changes its interface art (the game logs "regenerate the table" and draws those files in SD)
build/cmake/kp_convert hd-ui-table "$SCR"
```

The languages need no conversion: the game builds their text, glyphs and speech from the install's own files, or from
the repack's language groups below ([ADR 0019](docs/adr/0019-install-or-repack-converter-in-c.md), stages C2 and C3).
Nor does the HD art: the game lays the world (the sprites, the terrain, the water) out from the install's own files
when a mission starts, the interface by the placement table at start, and composes the widescreen console from
Remastered's consoles; or it reads the repack's HD sets, interface groups and consoles' art below (stages C5 and C6).

### The repack

The game runs from the original files themselves ([ADR 0018](docs/adr/0018-original-data-at-run-time.md)):
`--data` can name the install. `kp_convert repack` copies the files the game reads, in their own formats, into
`koprulu*.mpq` archives, with a listing of each file's SHA-256 that the game checks. A WAV goes in as Ogg Vorbis when
that is smaller (libvorbis, on the processor's cores; each kept in `generated/cache/repack/`; `--wav` keeps the
WAVs). The Ogg files' bytes can differ between processors, never what they decode to within the encoder's rounding. The repack has priority over an install in `--data`. The bundles
carry the repack: a computer's the one file of `--single`, a phone's and the web's the groups (`make repack` writes
both). From Remastered each language the install holds gets a group of its own, `koprulu-locale-<loc>.mpq`, even with
`--single`: its texts (the XML strings, the glue's text files, the subtitles), maps, spoken lines and unit voices, a
sound in Ogg Vorbis at 22,050 Hz mono when that is smaller (`--locales ruRU,deDE` or `none` picks them); the core
holds Remastered's TrueType fonts the languages' glyphs are drawn from. The cinematics are groups of their own too,
`koprulu-cinematics.mpq` (the SD set) and, from Remastered, `koprulu-cinematics-hd2.mpq`: Remastered's WebM as they
are, the subtitles in the language groups; the 1.17 install's Smacker movies transcoded into WebM (VP9 4:4:4 and Ogg
Vorbis, at the size and quality of Remastered's SD set, without subtitles; a few minutes, each movie kept in
`generated/cache/repack/`, so a second run is quick). From Remastered the HD world goes in as sets, each a group,
`koprulu-<set>.mpq`, even with `--single`: `hd2` (x2, 649 MB) and `hd` (x4, 2.4 GB) as the install keeps their blocks
(BC), the default; for phones `hd2-astc` and `hd2-etc2`, transcoded (a couple of minutes, each kept in
`generated/cache/repack/`); `--hd hd2,hd2-astc` or `none` picks them, `make repack` writes all four. With them goes
their variants' HD interface, `koprulu-ui-hd2.mpq` (36 MB) and `koprulu-ui-hd.mpq` (144 MB), and the HD portraits,
`koprulu-portraits.mpq` (73 MB); the core holds the consoles' art. The movies', the HD sets', the interface's and the
portraits' files are stored uncompressed, so that the web reads each movie, HD page, interface frame and portrait by
its range.

```bash
build/cmake/kp_convert repack "$SC"             # generated/repack: koprulu-core.mpq, a group per mission, the music, the cinematics
build/cmake/kp_convert repack "$SC" --single    # generated/repack-single: one koprulu.mpq, the cinematics apart
build/cmake/kp_convert repack "$SCR" --single   # from Remastered (its rebuilt 1.17 files, its SD and HD2 cinematics, HD2 and HD)
build/cmake/kp_convert repack "$SCR" --hd hd2,hd2-astc,hd2-etc2   # the groups, with the phones' HD sets
```

You need to convert only once. Run the steps again after you update the repository, because the formats can change
between versions and the game refuses data of an older schema.

## 2. Build and run

`tools/product.sh <platform> [release|debug]` builds a complete bundle: the repack (`koprulu.mpq` on a computer, the
groups on a phone and the web, which fetches a mission's group before the mission starts), with the repack's
cinematics, language groups and HD sets (a computer's `hd2` and `hd`, a phone's `hd2-astc` or `hd2-etc2`, the web's
`hd2`) with their interface and portraits. The result goes to
`dist/product/<platform>/`.

```bash
tools/product.sh macos      # dist/product/macos/KopruluSector.app
tools/product.sh windows    # dist/product/windows/koprulu.exe + data/
tools/product.sh linux      # dist/product/linux/ (built in Docker)
tools/product.sh web        # dist/product/web/index.html
tools/product.sh android    # dist/product/android/KopruluSector.apk
tools/product.sh ios        # dist/product/ios/koprulu.app (unsigned)
tools/product.sh ios-sim    # dist/product/ios-sim/koprulu.app for the iOS Simulator
```

What goes into a bundle is chosen by environment variables. Each defaults to everything that was converted.

| Variable | Values | Meaning |
|---|---|---|
| `KOPRULU_CINEMATICS` | `auto`, `none`, `sd`, `hd2`, `both` | the repack's cinematics groups (`auto`: HD2 if the repack has it, else SD) |
| `KOPRULU_LOCALES` | `auto`, `none`, `"ruRU deDE"` | the languages: the repack's language groups (`auto`: each it has; the web fetches one when its language is the start's or chosen) |
| `KOPRULU_PHONE_BLOCKS` | `astc`, `etc2` | the texture format of a phone's HD art: the repack's set `hd2-astc` or `hd2-etc2`. ASTC is the default. Use ETC2 for devices without ASTC, which otherwise draw the original art |
| `KOPRULU_GENERATED` | a folder | the converter's output, if it is not `generated/` |
| `KOPRULU_DIST` | a folder | where the bundles go instead of `dist/product/`, such as a second bundle of another conversion |

### Platform notes

- **macOS:** open `KopruluSector.app`.
- **Windows:** copy `koprulu.exe` together with its `data` folder and run the exe. It is a static build, so no DLLs
  are needed.
- **Linux:** run `koprulu` from `dist/product/linux/`. The folder also holds a `.desktop` entry and an icon if you want
  to install it.
- **Web:** the page needs a server that answers HTTP Range requests, because the HD art and the cinematics are read
  in pieces. `python3 -m http.server` does not do this. Use:

  ```bash
  python3 tools/web_serve.py --dir dist/product/web --port 8793
  ```

  Then open `http://localhost:8793/`. A language's group is fetched whole when the language is the start's or is
  chosen in the main menu. `tools/web_run.py BUNDLE LOG --until REGEX -- ARGS` runs the page in a headless Chrome and
  keeps its console lines (`tools/ci.sh` checks the web that way).
- **Android:** install the APK with `adb install -r dist/product/android/KopruluSector.apk`. The data is packed inside the APK.
- **iOS:** the build is unsigned. Sign it in Xcode (`build/app-ios`) to install it on a device, or run the `ios-sim`
  build in the Simulator.

### Release builds

`tools/release.sh macos|windows|linux|web|android|ios [VERSION]` builds what the [releases](https://github.com/n0madic/KopruluSector/releases)
hold: the game and `kp_convert` of one platform with no original data, in `dist/release/koprulu-<VERSION>-<platform>.zip`
(`.tar.gz` on Linux), the web player (`koprulu-<VERSION>-web.zip`: `index.html`, `koprulu.js`, `koprulu.wasm`, no
converter) or a phone's player (`koprulu-<VERSION>-android.zip` and `-ios.zip`: the APK or the IPA, no converter). It
needs the tools of the platform's build (macOS: a Mac with Xcode; Windows: mingw-w64 and NASM
on macOS or Linux; Linux: Docker, the build runs in Ubuntu 24.04's container so that the glibc it needs is 2.39; the
web: Emscripten; Android: the SDK, NDK 29 and a JDK on a Mac or Linux, and the project's signing key, which the release
workflow takes from the repository's secrets: `KOPRULU_KEYSTORE`, `KOPRULU_KEYSTORE_PASSWORD`, `KOPRULU_KEY_ALIAS`, or
`KOPRULU_ANDROID_DEBUG_KEY=1` for a try that is not published; iOS: a Mac with Xcode, the IPA is not signed) and checks
the result: no file outside the list of `tools/release_check.sh` (an APK or an IPA holds the fonts as its only data), the
libraries it links, the oldest macOS and glibc it needs, and that the program starts (the web player: that it fetches its
core and holds no data file; the APK: that its signature is the project's, whose certificate's SHA-256 is
`tools/release/android-signing-cert.sha256`). The `release` workflow runs it for a `v*` tag and opens a draft release;
a manual run of the workflow only builds the archives. The vector fonts are built into the program, and the game's
icon, which `kp_convert icon` makes from `StarCraft.exe`, is not in a release
([ADR 0029](docs/adr/0029-release-builds-without-data.md), [ADR 0030](docs/adr/0030-players-without-data-web.md),
[ADR 0031](docs/adr/0031-phones-without-data.md)).

### Desktop build for development

The [Quick start](#quick-start)'s commands. Run from the repository root without `--data`, `build/app/koprulu` finds
`generated/` by itself.

A compiler's warnings are printed and do not stop a build, so that a newer compiler's new warning stops nobody's.
With `-DKP_WERROR=ON` they are errors, as in every CI build (`tools/ci.sh`, `tools/fuzz.sh` and the hosted workflow).
For `tools/product.sh`, set `KOPRULU_WERROR=ON`.

Every build has the cinematics player and the WebM decoder (libvpx and nestegg, fetched by `tools/toolchain/fetch.sh`; ADR 0015, ADR 0018).

## Hotkeys

The commands have the original's hotkeys. In a game, Menu (F10), Options, Hotkeys changes them:

| Layout | Commands | View |
|---|---|---|
| Standard | the original's keys | the arrow keys |
| Grid | by the button's place: `QWE` / `ASD` / `ZXC` | the arrow keys |
| WASD | by the button's place: `RTY` / `FGH` / `VBN` | `W`, `A`, `S`, `D` and the arrow keys |
| Custom | any letter for any command | the arrow keys |

The function keys, the control groups and Esc (cancel) stay as they are. The layout is kept in your profile and changes
nothing for the other players of a network game ([ADR 0032](docs/adr/0032-hotkey-layouts.md)). Grid and WASD go by the
key's place on the keyboard; in Firefox and Safari the letters shown for them are a QWERTY keyboard's.

## Command-line options

The game is played from its menus, and the in-game Video Options hold the graphics settings. These options override
the settings for one run:

| Option | Meaning |
|---|---|
| `--data DIR` | the data folder (default: the current folder when it holds `generated/`, else `data/` beside the executable; with no source named, its `generated/repack-single`, else `generated/repack`, is the original data; with none of these, the folder you chose before, the platform's usual folders or a folder dialog, see [how the game reads your files](#how-the-game-reads-your-files)); any number of times: a folder with a 1.17 install, StarCraft: Remastered's install or a repack (`koprulu.mpq`, or `koprulu-core.mpq` and its groups: `kp_convert repack`) is the original data, read and checked at run time ([ADR 0018](docs/adr/0018-original-data-at-run-time.md)): a 1.17 install or StarCraft: Remastered's runs the game, its interface, sounds and music with no conversion (Remastered's files that only its own formats hold, DDS, XML and WebM, rebuilt when read; its HD portraits read from it too; the cinematics played from it as they are, the 1.17 Smacker files or Remastered's WebM with the subtitles of its language, or from a repack's cinematics groups; the languages' text and speech built from it or from the repack's language groups; the HD world laid out from its anims and the HD interface by the placement table, or read from the repack's HD sets and interface groups) |
| `--res-log PATH` | the original files read, their status and source, written when the program ends |
| `--graphics original\|hd2\|hd` | the art (HD needs a Remastered install or the repack's HD sets) |
| `--lighting on\|off` | the HD sprites' lighting |
| `--fog original\|smooth\|off` | the fog of war's look |
| `--water on\|off` | animated water |
| `--font original\|vector` | the original bitmap text or smooth vector text |
| `--locale LOC`, `--speech LOC` | the language of the text and of the speech (also in the main menu's Language) |
| `--window WxH` | the window's size (a window for this run, also when you last played full screen) |
| `--fullscreen` | full screen for this run (macOS, Windows, Linux); in the game Alt+Enter or the video options' Full screen switches it, and the game remembers how you left it |
| `--gfx auto\|gl\|gpu` | the drawing's API: OpenGL, or SDL_GPU (Metal on macOS, Vulkan on Windows and Linux); `auto` is SDL_GPU on macOS and OpenGL elsewhere, and the video options' Renderer switches it at their OK (the window made anew); a software Vulkan device (lavapipe) only under `--gfx gpu` ([ADR 0028](docs/adr/0028-sdl-gpu-backend.md)) |
| `--gfx-debug` | SDL_GPU's checks of every call (slower) |
| `--scale-mode integer\|sharp` | how the picture is scaled to the window |
| `--console edges\|ornaments` | the console's shape on wide screens |
| `--no-vsync` | turns vertical sync off |
| `--lan-port PORT` | the local network's UDP port (default 6111, the original's; the next port is used too) |
| `--lan-map BASE:HOSTS:SELF` | several games on one machine: game SELF of HOSTS, on the ports from BASE (for testing) |
| `--lan-host NAME[:PORT]` | the host to ask for its game besides the local network's broadcast, as the join screen's Address sets it (PORT: the host's `--lan-port`, default 6111) |
| `--watch NAME[:PORT]` | watch the network game that host is playing, as a replay that grows (PORT default 6120); runs without the menus |
| `--watch-delay SECONDS` | how far behind the games you host are shown to their viewers (default 60, 0 none) |
| `--watch-port PORT` | the UDP port your hosted games are served to viewers on (default 6120; `off`: not served) |

Your profile, saves and settings are kept in the system's per-user application folder. Saves do not carry over between
builds whose saved state differs: the load screen says that such a save is of another version.

### Network play over the internet

The original's Local Area Network provider finds games by a broadcast, which does not cross the internet. In Koprulu
the join screen's **Address** (or `--lan-host`) names the host, by its name or IP and its port when it is not 6111;
the game list then asks that host too, and its game is listed beside the local ones. The address is kept in the
profile. For this the host forwards UDP ports 6111 and 6112 (its `--lan-port` and the next port) from its router to
its machine.

In a game of three or more, the joiners talk to each other directly, as the original does: that may pass most home
routers, since both sides send to each other, but not a carrier-grade or symmetric NAT. A virtual LAN such as
ZeroTier or Tailscale avoids all of this: every player is on one network, the game list works as on a LAN, and the
original 1.17 can join too (it has no Address of its own).

On iOS, finding games by broadcast needs a permission Apple grants per app (the multicast entitlement), so an iPhone
or iPad finds games by their address; the first search asks for access to the local network.

A phone has no maps of its own. A phone that joins downloads the host's map, as any joiner does. To host, first copy a
map in with Play Custom's **Import**; the network's Create Game then lists it.

## FAQ

**Do I have to run `kp_convert`?** No. On a computer the game runs straight from your StarCraft install, see the
[Quick start](#quick-start). `kp_convert` is for packaged builds (phones, the web, self-contained apps) and for the
tests.

**Where do I get a build to play?** From the [releases](https://github.com/n0madic/KopruluSector/releases) for macOS
(Apple silicon), Windows and Linux ([Quick start](#quick-start)); they carry no game data, you bring your own StarCraft.
The web player and the two phones' players are releases too (they need your repack: `kp_convert serve` for the web,
`kp_convert package` or a folder for a phone, [above](#quick-start)); no one needs the Android SDK or Xcode to play. The
other platforms are built from the source ([Build and run](#2-build-and-run)).

**Which versions of StarCraft does it need?** StarCraft: Brood War 1.17.0.1 or StarCraft: Remastered; a 1.16.1 install
reads the same as 1.17.0.1's (its data files are byte-equal, [docs/research/classic-1161.md](docs/research/classic-1161.md)),
and so does a 1.18.8 one (the Battle.net app's, 2017: the same simulation data, its audio compressed again,
[docs/research/classic-118.md](docs/research/classic-118.md)). But everything is built and checked against 1.17.0.1's
engine: the original 1.16.1 and 1.18.8 were not run beside it (1.18.8's code is encrypted). Other versions are not
supported.

**Has every mission been played by hand?** No. A script wins each of the 64 missions and Koprulu is compared with the
original along the way ([what is verified](#what-is-verified)). The campaigns are long, and the author has not played
them through by hand.

**Why are there no screenshots or videos here?** The repository holds nothing from the original game, screenshots
included, and a screenshot would look almost the same as the original's.

**Can I play online?** Not through Battle.net. Games run on a local network, and over the internet by the host's address
([how](#network-play-over-the-internet)).

**Was an LLM used to write this?** Yes. A project of this size is more than one person could write alone. What the result
rests on is the comparison with the original, see [what is verified](#what-is-verified).

## Legal

StarCraft and StarCraft: Brood War are trademarks of Blizzard Entertainment. This is an unofficial fan project and is
not affiliated with or endorsed by Blizzard. No original game data, art, sound or code is part of this repository.

The project's own code and documentation are under the [MIT License](LICENSE); third-party components keep their own licenses (see [third_party/README.md](third_party/README.md)). The golden oracle data (`tests/golden/`) is recorded from the original game and is not published, so it is not part of this repository.
