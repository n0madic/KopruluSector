Koprulu Sector @VERSION@ - web player

A from-scratch reimplementation of StarCraft + Brood War 1.17 over SDL3, in WebAssembly.
https://github.com/n0madic/KopruluSector

THIS PACKAGE HOLDS NO GAME DATA. The player plays from a repack that you make, on your own
computer, from your own copy of StarCraft: Brood War 1.17.0.1 or StarCraft: Remastered. Please
do not share the repack and do not put it on a public server.

1. Make the repack, once (minutes; it needs kp_convert, which is in the macOS, Windows and Linux
   archives of the same release):

     kp_convert repack /path/to/StarCraft

   It writes generated/repack in the current folder. From StarCraft: Remastered the repack also
   holds the HD art, the HD interface and the Remastered cinematics. From a 1.17 install it has
   the original art and the cinematics converted to WebM.

2. Serve this folder and the repack together (run it where this README is, or give the folder):

     kp_convert serve . --repack generated/repack

   It prints the address, http://127.0.0.1:8793/ by default (--port N, --host ADDR; 0.0.0.0
   serves the local network, for a phone's browser). The repack is read in place: nothing is
   copied. Stop it with Ctrl+C.

3. Open that address in a browser with WebGL 2 (tried in Chrome; Firefox and Safari are not tried
   yet). The page loads the repack's core (about 50 MB) and fetches the HD art, the cinematics, a
   mission's files and a language's text as the game asks for them.

Another web server works too if it answers HTTP Range requests (Python's http.server does not).
Lay the files out beside index.html:

  generated/repack/koprulu-core.mpq       the repack's groups, all of koprulu*.mpq you want
  generated/web_sizes.txt                 one line per group fetched by ranges: "path size", e.g.
                                          generated/repack/koprulu-cinematics.mpq 190238666
                                          (kp_convert serve makes this file itself)

The page keeps saves and settings in the browser's storage for its address. Network play is not
available on the web.

Licenses
  The project's own code is under the MIT License (LICENSE). The libraries built into the player
  keep their own licenses: LICENSES/INDEX.txt lists them. StarCraft and StarCraft: Brood War are
  trademarks of Blizzard Entertainment; this is an unofficial fan project and is not affiliated
  with or endorsed by Blizzard.
