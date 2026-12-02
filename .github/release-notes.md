**No game data is included.** Koprulu Sector plays from your own copy of StarCraft: Brood War 1.17.0.1 or StarCraft: Remastered; it reads the install as it runs, so there is nothing to convert first.

Download the archive for your system, unpack it and start the game:

| File | System |
|---|---|
| `koprulu-<version>-macos-arm64.zip` | macOS 15 or later on Apple silicon: open `KopruluSector.app` |
| `koprulu-<version>-windows-x86_64.zip` | Windows 10 (1903) or later, 64-bit: run `koprulu.exe` |
| `koprulu-<version>-linux-x86_64.tar.gz` | Linux with glibc 2.39 or later (Ubuntu 24.04 or newer) and OpenGL or Vulkan drivers: run `./koprulu` |
| `koprulu-<version>-web.zip` | A browser with WebGL 2 (tried in Chrome): the web player, no data in it. Make a repack of your install with `kp_convert repack`, then `kp_convert serve` (the README inside) |

The game looks for your install in the usual folders and asks for the folder when it finds none; `koprulu --data /path/to/StarCraft` names it. Each computer's archive holds `kp_convert`, the converter of the project's repack for phones, the web and self-contained bundles (you do not need it to play on a computer; the web player needs its repack and `kp_convert serve`), and every archive holds the licenses of the libraries built in.

The programs are not signed by a certificate: macOS asks to confirm `KopruluSector.app` (right-click, Open) and Windows SmartScreen may warn. `SHA256SUMS` lists the archives' digests. More in the [README](https://github.com/n0madic/KopruluSector#readme).
