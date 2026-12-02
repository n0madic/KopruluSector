Koprulu Sector @VERSION@ - iOS player

A from-scratch reimplementation of StarCraft + Brood War 1.17 over SDL3.
https://github.com/n0madic/KopruluSector

THIS PACKAGE HOLDS NO GAME DATA. The player plays from a repack that you make, on your own
computer, from your own copy of StarCraft: Brood War 1.17.0.1 or StarCraft: Remastered. Please
do not share the repack, nor an IPA that has the repack put into it.

Needs an iPhone or iPad with iOS 15 or later (64-bit Arm). The repack is about 1.4 GB (less
without the cinematics and the HD art).

THE IPA IS NOT SIGNED. iOS will not start it until a tool signs it with your own Apple ID: a
sideloading tool such as AltStore or Sideloadly, or Xcode's Devices and Simulators window. With a
free Apple ID the app lasts 7 days and is then signed again by the same tool.

1. Make the repack, once (minutes; kp_convert is in the macOS, Windows and Linux archives of the
   same release):

     kp_convert repack /path/to/StarCraft --for ios

   It writes generated/repack in the current folder. From StarCraft: Remastered the repack also
   holds the HD art, the HD interface and the Remastered cinematics. From a 1.17 install it has
   the original art and the cinematics converted to WebM.

2. Give the repack to the player, in one of three ways.

   A. The repack inside the IPA. On the computer:

        kp_convert package koprulu-@VERSION@-ios.ipa --repack generated/repack

      It writes koprulu-@VERSION@-ios-with-data.ipa beside it (--cinematics none and --locales
      none leave out part of the data; the IPA stays under 4 GB). No Xcode is needed. Sign and
      install that IPA with your tool.

   B. The Files app. Install koprulu-@VERSION@-ios.ipa with your tool, start the app once, and
      copy generated/repack into "On My iPhone", "Koprulu Sector" (Finder on a Mac, the Apple
      Devices app on Windows, or the Files app from any other place the phone can reach).
      The player finds it there.

   C. A folder chosen in the app. Install koprulu-@VERSION@-ios.ipa and start it: it asks for a
      folder; choose the one that holds repack, in "On My iPhone" or on a disk the Files app
      shows. The player keeps the choice and reads the files in place. Files of iCloud Drive must
      be downloaded to the phone first (Keep Downloaded).

Licenses
  The project's own code is under the MIT License (LICENSE). The libraries built into the player
  keep their own licenses: LICENSES/INDEX.txt lists them. StarCraft and StarCraft: Brood War are
  trademarks of Blizzard Entertainment; this is an unofficial fan project and is not affiliated
  with or endorsed by Blizzard.
