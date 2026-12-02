Koprulu Sector @VERSION@ - Android player

A from-scratch reimplementation of StarCraft + Brood War 1.17 over SDL3.
https://github.com/n0madic/KopruluSector

THIS PACKAGE HOLDS NO GAME DATA. The player plays from a repack that you make, on your own
computer, from your own copy of StarCraft: Brood War 1.17.0.1 or StarCraft: Remastered. Please
do not share the repack, nor an APK that has the repack put into it.

Needs a 64-bit Arm phone or tablet with Android 7.0 or later and OpenGL ES 3.0. The repack is
about 1.4 GB (less without the cinematics and the HD art).

1. Make the repack, once (minutes; kp_convert is in the macOS, Windows and Linux archives of the
   same release):

     kp_convert repack /path/to/StarCraft --for android

   It writes generated/repack in the current folder. From StarCraft: Remastered the repack also
   holds the HD art, the HD interface and the Remastered cinematics (a phone without ASTC
   texture support draws the original art). From a 1.17 install it has the original art and the
   cinematics converted to WebM.

2. Give the repack to the player, in one of two ways.

   A. A folder on the phone. Copy generated/repack to the phone (USB file transfer, or a card):
      put it in a folder of your own, such as Documents/Koprulu/repack. Install
      koprulu-@VERSION@-android.apk (the browser or the Files app asks to allow installs from
      it), start Koprulu Sector and choose the folder that HOLDS repack (Android 11 and later do
      not let an app be given a storage's top folder, nor Download itself). The player keeps the
      choice and the permission and reads the files where they are, nothing is copied. Use a
      folder on the phone or a card, not a cloud drive that streams its files.

   B. The repack inside the APK. On the computer:

        kp_convert package koprulu-@VERSION@-android.apk --repack generated/repack

      It writes koprulu-@VERSION@-android-with-data.apk beside it, signed again with a key it
      makes the first time (koprulu-android.key in the current folder: KEEP IT, an APK signed
      with another key cannot update this one). No Android SDK is needed. Install that APK
      (adb install, or copy it to the phone). It is signed by your key, not by the project's, so
      uninstall the release's APK first. --cinematics none and --locales none leave out part of
      the data; the APK stays under 4 GB.

This APK is signed by the project's key. The SHA-256 of its certificate is
  @CERT_SHA256@
(apksigner verify --print-certs koprulu-@VERSION@-android.apk). An update of the app from a later
release asks the same key.

Licenses
  The project's own code is under the MIT License (LICENSE). The libraries built into the player
  keep their own licenses: LICENSES/INDEX.txt lists them. StarCraft and StarCraft: Brood War are
  trademarks of Blizzard Entertainment; this is an unofficial fan project and is not affiliated
  with or endorsed by Blizzard.
