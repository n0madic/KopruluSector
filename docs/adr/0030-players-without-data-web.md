# ADR 0030: Players that carry no data: the web first

Status: accepted (2026-12-02); the web player is built, the phones' are not yet. The user asked how a person could have the
phones' and the web builds without compiling the game, and approved the scheme below, to be built web first. It builds on
[ADR 0029](0029-release-builds-without-data.md) (releases of the desktop programs and the converter) and on
[ADR 0018](0018-original-data-at-run-time.md) and [ADR 0019](0019-install-or-repack-converter-in-c.md) (the game reads an
install or the converter's repack).

## Context

A phone's or the web's build was always made from the source: the data of the player's own repack is part of the build,
not of the player. The web page preloads the repack's core into `koprulu.data` at link time (`--preload-file`), an APK
holds the repack as assets, and an iOS bundle as resources. So anyone who wants the web or a phone has to install
Emscripten, the NDK and Gradle, or Xcode, and the project cannot publish these builds: they hold Blizzard's data.

The program and its data can be told apart, as the desktop programs already are (ADR 0029). The scheme for the phones and
the web is the same: a player that holds no data, published by the project, and the player's repack beside it, made by the
player with `kp_convert` (already in the releases) on their own computer.

## Decision

1. **A player is published without data; its repack is brought.** The web player is one folder, `index.html`,
   `koprulu.js` and `koprulu.wasm`, built from the same sources as the product's page. The Android and iOS players follow
   the same line in later stages (an APK that looks for the repack in the app's own folder, an IPA that takes it through
   file sharing): they are not built yet.
2. **The web page fetches its core when it starts.** The build with `KP_WEB_FETCH_CORE=ON` (CMakeLists.txt: the shell
   page `native/kp_app/web/shell.html` is written with that choice) preloads nothing. Before the program runs the page
   fetches `generated/repack/koprulu-core.mpq` (about 50 MB) and `generated/web_sizes.txt` from beside itself, shows the
   progress, and writes both where a preloaded build has them (`/data/generated/...` in memory): the program, its group
   fetches and its language groups are not changed. The page holds the program's start (a run dependency) until the core
   is in memory; without the core it says where the data comes from and stops. Without `web_sizes.txt` the page runs
   without the HD art and the cinematics. The vector fonts are the program's own (ADR 0029), so the page needs no `fonts/`.
   The product's page (`tools/product.sh web`, KP_WEB_FETCH_CORE off) is as before: its data is preloaded, for the
   builder's own use and the checks.
3. **`kp_convert serve PLAYER [--repack DIR] [--port N] [--host ADDR]` serves the player and the repack in place.** One
   address answers `/` from the player's folder, `/generated/repack/NAME` from the repack folder (a `koprulu-*.mpq`
   name only) and `/generated/web_sizes.txt`, which it makes from the repack folder: the groups the page fetches by
   ranges, chosen as `tools/product.sh web` chooses (the cinematics of HD2, else of SD; the HD2 art, its interface and the
   portraits when the HD art is there). Nothing is copied or staged; `--repack` takes the folder of `koprulu-core.mpq` or
   the one that holds `repack/` or `generated/repack/` (by default the working folder's), and says what it found (the
   repack of `--single` is refused with the reason). The code is `kp_serve.c` (`tests/c/test_serve.c`): the pure parts (what
   a URL names, a `Range` header, the `Host` check, the sizes' text) apart from the sockets, which are the same on POSIX and
   Windows.
   - It answers GET and HEAD with HTTP/1.1 and `Connection: close`, one range per request (206, 416 past the end; a
     range list is ignored and the file sent whole), 16 workers (`kp_work`), a timeout on a silent client. Python's
     `http.server` has no ranges, and Python is not on every machine that plays: a server in the converter needs nothing.
   - It listens on 127.0.0.1 (`--host 0.0.0.0` for a phone's browser on the local network). The data is the player's own and
     not for others, so it also refuses a request whose `Host` is a name rather than an address or `localhost`, or is too
     long to be read (a name may be 253 characters): a page of another site that points its name at this address cannot
     read the repack (DNS rebinding). A URL is checked character by character (letters, digits and `._-/`, no segment
     that starts or ends with a dot, nothing under `generated` in any case but the repack's `koprulu-*.mpq` and the sizes
     file, nothing outside the player's folder: macOS and Windows folders read `GENERATED` and `generated.` as
     `generated`). A request's head has one timeout, and the log shows a client's text with its control characters
     replaced.
4. **A release holds the web player as `koprulu-<version>-web.zip`.** `tools/release.sh web [VERSION]` builds it with
   Emscripten and packs the three files, the project's licence, the licenses of the libraries built in (and of the
   runtime Emscripten links in: its own, musl, libc++, libc++abi, compiler-rt) and a
   `README.txt` that tells the three steps (`kp_convert repack`, `kp_convert serve`, open the address). It holds no
   converter: the computer archives of the same release do. `tools/release_check.sh` allows the three files and fails on
   `koprulu.data` and on a repack; the script itself fails when the build made a data file, when the page does not fetch
   its core, or when `koprulu.wasm` is no module. The `release` workflow builds it with the other packages (Ubuntu with
   Emscripten from emsdk).
5. **Other servers work with the same layout.** Any static server that answers Range requests, with
   `generated/repack/koprulu*.mpq` and `generated/web_sizes.txt` ("path size" lines) beside `index.html`; the README says
   so. `kp_convert serve` is the supported way and the only one with the sizes made for the player.

## Consequences

- The web player is built once by the project and used by anyone with a repack: no Emscripten, no compiler. The repack
  needs the player's own install (`kp_convert repack`, minutes) and the converter of their computer.
- Each page load fetches the core again (about 50 MB, `cache: 'no-cache'`); on the local address that is quick.
  `kp_convert serve` sends no `ETag` or `Last-Modified`, so it never answers 304; a server that does would.
- The core is held twice at the start (the downloaded bytes, then the file in the page's memory) until the first is freed.
- The address of the local network (`--host 0.0.0.0`) is not a secure context for the browser; the game needs none.
- A hosted copy of the player on a public server would not hold data either, but it would have to be given the repack
  by each player: a page that chooses a local folder instead is not built (below).

## Not done

- The phones' players: an Android APK that finds the repack in its own folder (`adb push` or MTP), an iOS IPA with file
  sharing for the repack, signing and sideloading, and the release jobs for them.
- `kp_convert repack --for web|android|ios`: the choice of sets and the layout `tools/product.sh` makes in bash (languages,
  cinematics, the phones' texture formats), so that nobody needs the repository.
- A page hosted by the project that reads a local folder through the browser (File System Access API) by the page's own
  range layer (`kp_app_fetch.c`), so that nothing is served.
- Multi-range requests, HTTPS, and a cache key for the core.
