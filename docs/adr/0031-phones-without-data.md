# ADR 0031: Players that carry no data: the phones

Status: accepted (2026-12-02); built: the Android folder picker (M1), `kp_convert package` (M2), the iOS folder picker (M3)
and the release jobs of the two phones' players (M4, decision 10). The user asked, after the web player ([ADR 0030](0030-players-without-data-web.md)),
that a phone's data not be copied with `adb`, that the player choose a folder on a disk it can reach (as on iOS), and that
`kp_convert` put the game's data into an already built, empty APK or IPA, so that no build environment is needed. It
builds on [ADR 0029](0029-release-builds-without-data.md) (releases without data) and
[ADR 0018](0018-original-data-at-run-time.md) (the repack is read in place by path or by a slice of a file descriptor).

## Context

A phone's build held the repack as assets (APK) or resources (IPA), so a person who wanted the game on a phone had to
install the NDK and Gradle, or Xcode, and the project could not publish a phone's build: it would hold Blizzard's data.
The player on a computer or the web already finds its data apart from the program (ADR 0029, ADR 0030). The phones lacked
two things: a way to be told where the data is, and a way to put the data into the program's package without building it.

## Decision

1. **The data and the package may be together or apart; the player looks in this order.** The repack inside the package
   (APK assets, `koprulu.app/data`), then the folder the player was told (remembered), then it asks. A package that carries
   the repack plays as before, and the builds of `tools/product.sh` are unchanged; `KOPRULU_REPACK=none` makes the release
   builds of android, ios and ios-sim carry the fonts and the program only (a package for `kp_convert package`).
2. **Android: a folder through the Storage Access Framework, read in place (M1).** The player asks for a folder
   (`ACTION_OPEN_DOCUMENT_TREE`; the text asks for a folder with `repack` or `generated/repack` in it, since Android 11 gives
   neither a storage's root nor `Download`), keeps the permission (`takePersistableUriPermission`) and the choice (the
   folder's URI) in `repack-folder.txt` of the profile's folder, and opens a group through `ContentResolver.openFileDescriptor`. The descriptor goes to StormLib as the slice
   name `fd:N:0:SIZE` that APK assets already use (`kp_mpq_slice_name`), so nothing is copied into the app's private folder
   (the repack is about 1.4 GB) and the reader does not change. A provider that cannot seek (some cloud drives) fails with a
   message; the text asks for a local folder. Code: `src/kp_app/sdl/kp_app_tree.c` (the second `repack_file` hook beside
   the APK's, `kp_app_files.c`; the question and the wait, `kp_app_install.c`) and the SDLActivity patches of
   `tools/native/android_app.sh` (`kpTreePick`, `kpTreeResult`, `kpTreeUse`, `kpTreeOpen`; `TEMPLATE_EDITION` 7 then), called
   through the JNI bridge the player already has (`kp_app_android_call`).
3. **`kp_convert package PACKAGE.apk|.ipa` puts the repack into a built, data-free package (M2);** a web player's zip takes
   the same command, `generated/repack/` beside its `index.html` and no signature ([ADR 0030](0030-players-without-data-web.md),
   decision 6). The files a platform plays
   from are appended to the archive's entries as they are, stored (an APK's assets are read in place by StormLib, and the
   groups are compressed already): `assets/generated/repack/NAME` in an APK, `Payload/APP.app/data/generated/repack/NAME` in an
   IPA (`APP` read from the archive's `Payload/*.app/Info.plist`). The package is written beside its target and renamed over
   it when whole (`--out`: another file; by default the name with `-with-data` before the extension). The choice of files is
   `kp_package_select` (the web's hd2; a phone's hd2-astc or hd2-etc2 with `--blocks`; their interface and the portraits;
   the cinematics `auto|none|sd|hd2|both`, auto taking hd2's group, else SD's, else none; the languages
   `auto|none|LIST`); `package --list --for PLATFORM` prints it. Its result is equal to the bash `repack_files` of
   `tools/product.sh` for android, ios, ios-sim and web over every cinematics and languages choice and both blocks
   (checked 2026-12-02).
4. **The archive is zlib's minizip, not a new engine.** The vendored zlib 1.3.2's `contrib/minizip` (`zip.c`, `unzip.c`,
   `ioapi.c`, `iowin32.c` on Windows, the encryption left out) appends to an existing archive (`APPEND_STATUS_ADDINZIP`),
   writes ZIP64 where it must and lists the entries. SDL 3.4.18 has no archive reader or writer (its `miniz.h` is internal, for PNG).
   The library is `kp_minizip` in `third_party/data/kp_data.cmake`. What is the project's own is the APK's layout alone
   (`kp_apk_sign.c`): finding the end record and the central directory, taking an old signing block out before entries are
   appended and putting the new one in after them.
5. **An APK is signed again with APK Signature Scheme v2** (Android 7.0 and up, the player's minSdk 24), one signer, ECDSA
   P-256 and SHA-256 (algorithm 0x0201): the chunks of 1 MiB are hashed by `kp_work` workers, the digests are signed and the
   block is put in front of the central directory. The signer's certificate is a self-signed X.509 v3 certificate the code
   writes in DER. The curve is `micro-ecc` (BSD-2, commit 24c60e2, pinned by SHA-256 in `tools/toolchain/fetch.sh data`,
   `kp_uecc`), SHA-256 is the project's own (`kp_sha256`). The key is a file (`--key`, `koprulu-android.key` in the working folder)
   that `kp_convert` makes at its first package and says to keep: an APK signed with another key does not update this one, and
   Android refuses the install over it. An APK built by Gradle with the debug key must be uninstalled first
   (`adb uninstall com.koprulusector.game`). The signing is checked by `kp_apk_verify` (the v2 block read as Android reads it),
   by `apksigner verify` of build-tools and by the install and run on an emulator. micro-ecc's deterministic nonce is not
   RFC 6979's (it reads its HMAC-DRBG bytes little-endian), which is valid ECDSA and the same on every little-endian host;
   the test pins the signature micro-ecc gives and checks that it verifies.
6. **An IPA is only appended to.** No signature is made: a sideloading tool (AltStore, Sideloadly and the like) signs it with
   the person's own Apple ID. The IPA's data is found where the app looks for it, in the bundle.
7. **A package stays under 4 GiB** (the 32-bit archive, which `apksig` requires): `package` refuses a bigger set with the size
   and says what to leave out (`--cinematics`, `--locales`). The full set of a phone is about 1.4 GB.
8. **`kp_convert repack --for web|android|ios|ios-sim`** makes the repack of one platform's player: the groups (not `--single`)
   and the one HD set the platform plays (`--hd` and `--for` do not go together), with the same choice `package` makes.
9. **iOS: the Files app's folder, or a folder chosen through the document picker (M3).** After the bundle (`koprulu.app/data`),
   the player looks in the app's Documents folder (`UIFileSharingEnabled` and `LSSupportsOpeningDocumentsInPlace` show it in the
   Files app as "On My iPhone, Koprulu Sector", where the repack is put and found without a picker), then at the folder chosen
   before, then asks: a message (text of the Android one, for iOS), and `UIDocumentPickerViewController` on a folder opened in
   place. The security-scoped URL's scope stays open for the process's life, a bookmark in the profile's folder
   (`repack-folder.bookmark`) opens it at the next start, and the reader is the one of a computer's folder (StormLib by path;
   `kp_data_dir` takes the folder itself, `generated/repack` or `repack` under it). Code: `src/kp_app/ios/kp_app_folder.m`
   (Objective-C with ARC: `enable_language(OBJC)` for iOS only), the iOS branch of `kp_app_install.c`. Two pitfalls found on
   the Simulator: SDL's event pump turns the run loop for an instant only, too short for the picker to be drawn, so the wait
   is a run loop turning `NSDefaultRunLoopMode` (as SDL's own message box waits); and the display link calls `SDL_AppIterate`
   inside that wait, with the data not loaded yet, so `SDL_AppIterate` returns at once while `start_data` runs (`Main.starting`).
10. **A release holds the two phones' players without data (M4).** `tools/release.sh android|ios` builds each with
    `tools/product.sh` (`KOPRULU_REPACK=none`, `KOPRULU_NO_ICON=1`: the icon is made from `StarCraft.exe`, so it is not the
    project's to publish) into `koprulu-<version>-android.zip` and `koprulu-<version>-ios.zip`, each a folder of the
    same name like the other platforms': `koprulu-<version>-android.apk` or `-ios.ipa`, the README of the steps, the
    project's licence and those of the libraries built in (no converter's: the desktops' archives hold `kp_convert`).
    - The Android APK is built on Ubuntu (the runner's SDK, NDK 29, JDK 17, Gradle with the network) and signed by the
      **project's key**, a 4096-bit RSA key in a PKCS12 keystore that the repository's secrets hold
      (`ANDROID_KEYSTORE_BASE64`, `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS`); the maintainer keeps a copy of the
      keystore and its password outside the repository. `tools/native/android_app.sh` reads the key from the
      environment (`KOPRULU_KEYSTORE`, ...), so no password is in a file, and the release's version as `versionName` and
      `versionCode` (1.2.3 gives 1002003). `tools/release.sh` checks the APK with `apksigner` (the v2 signature, the
      package, the version, minSdk 24) and that its certificate's SHA-256 is the one pinned in
      `tools/release/android-signing-cert.sha256`, which is also the README's: a build with another key, or the debug
      key (`KOPRULU_ANDROID_DEBUG_KEY=1`, a try that is never published), does not pass.
    - The IPA is built on macOS (Xcode, `CODE_SIGNING_ALLOWED=NO`) and zipped as `Payload/koprulu.app`; no signature is
      made (decision 6). `tools/release.sh` checks the program (arm64, iOS, 15.0 at most, system libraries only), the
      bundle's identifier and version.
    - `tools/release_check.sh` allows `koprulu-*-android.apk` and `koprulu-*-ios.ipa` and lists their entries: no
      `.mpq`, and of the data a bundle carries the fonts only (`assets/fonts`, `Payload/NAME.app/data/fonts`), no icon
      of the game's (`AppIcon*`); its self-test makes small archives of each kind.
    - The project's key signs the data-free APK only: a person's `kp_convert package` signs the result with the key of
      their own, which is why that result and the released APK do not update one another (uninstall first).

## Consequences

- A person needs the release's APK or IPA, the repack from their own StarCraft (`kp_convert repack`), and either a folder the
  Android player is shown, or `kp_convert package`. No NDK, Gradle, Xcode or Emscripten.
- The data in an Android folder is read through the provider: slower than the app's own assets on some providers, and a
  provider without seek is no use. The permission lasts until the person revokes it or removes the folder; then the player asks
  again.
- A package made by `kp_convert package` is bigger than the data-free one by the repack (1.4 GB at most); a package with data is
  the player's own use and is not published.
- Files outside the APK's archive are not covered by its signature (a picked folder); their integrity rests on the sizes and
  SHA-256 of the core's listing (`kp_res.h`), as for a computer's repack.
- `tools/product.sh` keeps its own bash choice of files: it serves the computers too (a `repack-single`, the HD set `hd`) and it
  runs where `kp_convert` is not built yet. The two choices are equal for the phones and the web today; they could differ later.
  TODO: make `tools/product.sh` take `kp_convert package --list` once every caller has `kp_convert` built first.

## Not done

- The released APK has not been installed on a device. The hosted workflow's manual run of 2026-12-02 (`0.2.0-dev`) built
  both packages (Ubuntu's SDK and NDK installs, the secrets' key; macOS 15) and the downloaded APK passed `apksigner verify`
  with the pinned certificate; on a Mac `kp_convert package` signed and verified a package made of each. The runner's
  `apksigner` prints the digest on a line named `V2 Signer:`, the Mac's on `Signer #1`, which `tools/release.sh` accepts.
- A real iPhone and the Galaxy Z Fold7 are not tried: the Android package was installed and played on an emulator, the IPA and
  the iOS folder picker on the iOS Simulator (a folder picked, its bookmark opened again at the next start, the Documents
  folder found); iCloud Drive files that are not downloaded, a folder without a repack in it (the second question's text) and
  a cloud folder on Android that cannot seek have not been seen.
- APK Signature Scheme v3 and v4, key rotation, and ZIP64 packages over 4 GiB.
