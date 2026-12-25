Koprulu Sector @VERSION@

A from-scratch reimplementation of StarCraft + Brood War 1.17 over SDL3.
https://github.com/n0madic/KopruluSector

THIS PACKAGE HOLDS NO GAME DATA. You need your own copy of StarCraft: Brood War 1.17.0.1
(or 1.16.1, or 1.18.8) or StarCraft: Remastered; the game reads it from the install, as it
runs. Nothing is converted and nothing is cached on disk. Please do not share the game's files.

Starting
  macOS    open KopruluSector.app
  Windows  run koprulu.exe
  Linux    run ./koprulu
The game looks for your install in the usual folders (macOS /Applications/StarCraft, Windows
C:\Program Files (x86)\StarCraft) and the folder you chose before. If it finds none it asks you
to choose the folder (the one with StarCraft.exe, or with .build.info and Data) and remembers it.
To name the folder yourself, or to use another one for one run:

  koprulu --data /path/to/StarCraft

The other options are in the project's README (Command-line options).

kp_convert (optional)
  The converter: it checks an install and writes a compact repack (koprulu*.mpq) for phones,
  the web and self-contained bundles, and the test scenarios. You do NOT need it to play on a
  computer. Run it without arguments to list its commands.

If the system will not open the program
  macOS    The app is not notarized. Right-click KopruluSector.app and choose Open, or, once:
             xattr -dr com.apple.quarantine KopruluSector.app kp_convert
  Windows  SmartScreen may warn about an unsigned program: More info, then Run anyway.
  Linux    chmod +x koprulu kp_convert. The window needs OpenGL or Vulkan drivers (Mesa is enough).
           It is a Wayland or an X11 window, as SDL chooses; SDL_VIDEO_DRIVER=x11 or =wayland before the
           command chooses it yourself. On GNOME the libdecor library draws a Wayland window's title bar.

Licenses
  The project's own code is under the MIT License (LICENSE). The libraries built into the program
  keep their own licenses: LICENSES/INDEX.txt lists them. StarCraft and StarCraft: Brood War are
  trademarks of Blizzard Entertainment; this is an unofficial fan project and is not affiliated
  with or endorsed by Blizzard.
