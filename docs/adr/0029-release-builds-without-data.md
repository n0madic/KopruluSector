# ADR 0029: Release builds that carry no original data

Status: accepted (2026-12-02). The user asked for self-contained binaries of the game and of the converter that can be
published as a GitHub release without any original game data, and that run without a repack, and approved the design
the same day. It builds on [ADR 0018](0018-original-data-at-run-time.md) (the game reads an install as it runs) and
[ADR 0019](0019-install-or-repack-converter-in-c.md) (the converter is `kp_convert`, in C).

## Context

The game has run straight from an install since ADR 0018, but the only builds were the product's bundles
(`tools/product.sh`), which carry the repack of the builder's own StarCraft and so must never be shared (the README says
so). A program with no data had three gaps for a player who double-clicks it:

- With no `--data`, no `generated/` in the working folder and no `data/` beside it, it showed "no original data" and
  ended. A desktop launcher passes no arguments.
- The vector fonts (SIL Open Font License, not Blizzard's) were read from the bundle's `data/fonts` or from
  `third_party/fonts` of the working folder: a release has neither.
- The icon is made by `kp_convert icon` from `StarCraft.exe`: it is Blizzard's art, so a release cannot carry it.

The converter was cross-built for Windows in the hosted CI as a check only; nothing was published, the Linux image of the
dev build is Ubuntu 25.10 (glibc 2.42, so its programs would not start on the current LTS), and the version was a
constant.

## Decision

1. **A release is the program and the converter of one desktop platform, and nothing else.** The archive of each holds
   the executables, the project's `LICENSE`, the licenses of the libraries built in (`LICENSES/`, with an index) and a
   `README.txt`. The files are `koprulu-<version>-macos-arm64.zip` (`KopruluSector.app`, ad-hoc signed, and
   `kp_convert`), `koprulu-<version>-windows-x86_64.zip` (static, no DLLs) and `koprulu-<version>-linux-<machine>.tar.gz`
   (with the desktop entry). Phones and the web are not released: their data is inside the bundle, and nothing lets a
   player bring their own yet.
2. **The program finds the install.** With no folder named, the first that holds an install or a repack (`kp_res_detect`)
   wins: `--data`, the working folder's `generated/`, `data/` beside the program (a bundle: unchanged), then, new:
   the folder chosen before, the platform's usual folders, and a question with a folder dialog.
   - The pure part is `kp_install.c` (`tests/c/test_install.c`): the usual folders (macOS `/Applications/StarCraft` and
     `~/Applications/StarCraft`; Windows `%ProgramFiles(x86)%\StarCraft` and `%ProgramFiles%\StarCraft`; Linux the
     default Wine prefix's), the order, the parse of the remembered file. `kp_app_install.c` asks the system.
   - The state is one file, `install.txt`, in the profile's folder (`SDL_GetPrefPath`): the folder's path on one line,
     written when a folder is chosen or found. A folder that no longer holds an install is passed over and replaced at
     the next choice. The profile, the saves and their schema do not change (a save's identity is the profile and the
     CRCs of the original inputs, ADR 0018 item 6).
   - Only a game a person plays on a desktop asks and searches: a script, the checks, `--screenshot`, `--bench-frames`,
     `--cine-check` and a hidden window keep the error they had (a check must read the data it names, never one it
     found). A phone and the web have their data in the bundle.
   - The question is a message box ("Choose folder..." or "Quit"), then `SDL_ShowFileDialogWithProperties` for a folder,
     waited for in a loop that pumps events, since the dialog's answer may come from another thread and its callback
     writes into the waiting frame. A folder that holds no install asks again. Where no folder dialog exists (Linux
     without a portal or zenity) the program says so and names `--data`. Quitting the question ends the program with no
     error box.
3. **The program carries its fonts.** `tools/embed_fonts.cmake` turns the two `.ttf` files of `third_party/fonts` into C
   arrays at build time (no Python); `read_vector_fonts` looks in the data root's `fonts/`, then `third_party/fonts`,
   then the program's own copy, so a bundle and a source tree read what they did.
4. **One script builds a release, here and in CI.** `tools/release.sh macos|windows|linux [VERSION]`:
   - The game (`-DKP_APP=ON`) and the converter (`-DKP_ENCODERS=ON -DKP_ASTC=ON`, with the Arm encoder of the phones'
     HD sets) are built apart, as in the hosted CI. The version (`KP_APP_VERSION`) is the tag's, or `git describe`.
   - macOS: arm64, deployment target `METAL_MACOS` of `kp_gfx_gpu_gen.c` (15.0: the metallibs' floor, ADR 0028; a lower
     one would compile every stage's MSL at each start), checked in the executables with `otool`, which also finds any
     library that is not the system's; ad-hoc signed (Apple Silicon runs signed code only; notarizing needs a
     developer account).
   - Windows: mingw-w64 cross build, as `tools/product.sh windows`, with a check that no runtime DLL is needed.
   - Linux: in a container of `tools/native/linux-release.Dockerfile` (Ubuntu 24.04: glibc 2.39, `KOPRULU_GLIBC_MAX`),
     libstdc++ and libgcc linked in, `readelf` and `objdump` checking that the executables need only libc, libm and
     OpenGL and no newer glibc symbol.
   - x86-64 builds need NASM (libvpx's SIMD): without it the script stops, unless told that plain C is accepted.
   - The program is started once with no data and must say what it lacks (Windows' only where `wine` is installed), and
     the converter must print its usage.
5. **A guard stops a package that holds anything else.** `tools/release_check.sh` allows a fixed list of paths (the
   executables, the plist and its signature, the licenses' texts, `README.txt`, the desktop entry) and a size, and fails
   on a link, a folder among the licenses, an archive or an icon under any name. Its self-test (made-up folders, each bad
   one expected to fail) is a step of `tools/ci.sh`.
6. **A workflow publishes nothing by itself.** `.github/workflows/release.yml` builds the three packages in parallel on a
   `v*` tag, then opens a draft release with the archives and `SHA256SUMS` (`.github/release-notes.md`); the maintainer
   publishes it. A manual run builds the packages as the run's artifacts only.

## Consequences

- The releases have no icon (the platform's default), the icon being derived from the original executable. A project
  icon of its own would need a place in `tools/release_check.sh`'s list.
- The Linux program needs OpenGL (`libGL.so.1`) at start, as the dev build did; SDL loads the display, sound and
  Vulkan libraries when it runs.
- A downloaded macOS app is quarantined and unsigned by a developer: the first start needs a right-click, Open (the
  `README.txt` says so).
- The packages are built by the maintainer's checkout or the hosted workflow; the data checks of `tools/ci.sh` do not
  run on a release.

## Addition: the Wayland driver of the Linux package (2026-12-25)

SDL's configuration leaves out a window driver whose development files it does not find, without a word: neither Linux
image had Wayland's, so every Linux build up to 0.1.2 was an X11 program. On a Wayland desktop it ran through XWayland, and
where there is none it stopped with `No available video device`.

- Both images, the hosted build and the README's package list now have `libwayland-dev`, `libxkbcommon-dev` and
  `libdecor-0-dev`. SDL loads the libraries as it runs: the program needs no more at start than before.
- `tools/release.sh` stops when the program does not name the libraries of the X11 driver, the Wayland driver and
  libdecor, so that a driver cannot be lost unnoticed again.
- SDL chooses, and the game does not change that: Wayland where the compositor has the `fifo-v1` protocol (KWin 6.4 and
  Mutter 49 here), else X11, and Wayland again where X11 cannot be opened. `SDL_VIDEO_DRIVER` overrides it.
- On GNOME a program draws its own title bar, which SDL leaves to libdecor. Without libdecor's plugins the window has
  none, where the XWayland one had; Alt+Enter and the options work. The package's `README.txt` names the library.

Checked with the aarch64 package in a container (software GL, a repack of the 1.17 install): labwc without XWayland (a
package of the image before stops there); KWin and Mutter choosing by themselves; X11 alone; the Wayland libraries taken
away (X11 again); Mutter without libdecor's plugins; `--gfx gpu` on lavapipe; an output scaled by 2 (a click on the console's Menu, a
hotkey) and by 1.5; full screen there and back under Mutter, at the scale of 1.5 and, by `tests/scripts/fullscreen.kps`,
under KWin and for `--gfx gpu`. `determinism.kps`, `hotkeys.kps` and `play_1.kps` with a hidden window write the same files
on Wayland as on X11, byte for byte. Not checked: the x86-64 package, a real desktop, a hardware driver.

## Not done

- Release builds of the phones and the web, arm64 Linux and Windows, a universal macOS program, notarization and Windows
  signing.
- Finding the Windows install by the registry (the usual folders and the dialog cover it).
- Replacing the fonts' disk lookups by the embedded copy alone: bundles still carry `fonts/`.
