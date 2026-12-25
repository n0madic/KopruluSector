#!/usr/bin/env bash
# The product's Android APK (plan phase S, stage S6): SDL 3.4's Gradle template (android-project) with kp_app as
# libmain.so and the staged data as the APK's assets (generated/...), which SDL_LoadFile reads.
#   tools/native/android_app.sh <release|debug> <staged data dir> <output dir> [run ARGS...]
#   tools/native/android_app.sh launch ARGS...
# KOPRULU_ICON=<the converter's generated/icon> puts the game's icon in as the launcher icon.
# KOPRULU_WERROR=ON makes the compiler's warnings errors (KP_WERROR; off without it).
# KOPRULU_VERSION=1.2.3 is the release's version: the APK's versionName (versionCode 1.2.3 -> 1002003; 0.1 and 1 without it).
# KOPRULU_KEYSTORE=FILE with KOPRULU_KEYSTORE_PASSWORD, KOPRULU_KEY_ALIAS (and KOPRULU_KEY_PASSWORD when it is not the
# store's) signs the APK with that key, which Gradle reads from the environment, so that no password is in a file; without
# a keystore the APK has Android's debug key (a build for a phone on the desk, not a release: ADR 0031).
# KOPRULU_GRADLE_ONLINE=1 lets Gradle use the network (a machine that has not built before: tools/release.sh android);
# without it Gradle works from its cache (--offline). ANDROID_HOME: the SDK (by default the Android Studio's folder).
# With "run" the APK is installed and started on the attached phone with ARGS as the program's arguments (the intent
# extra "args"), and its log is printed until the program's check line ("launch" starts the installed APK without
# building or installing it). tools/product.sh android calls this.
set -euo pipefail

APP_ID=com.koprulusector.game

# Starts the installed APK with the arguments and prints its log up to a development check's last line, or what came
# before ANDROID_TIMEOUT seconds passed or the connection dropped (perl's alarm: macOS has no timeout(1)). The log goes
# to a file, so the reading ends with that line (a pipe's logcat would wait for the next line, or the time limit).
# A script's (--script, ADR 0017) is its summary, its refusal or its watchdog's line alone: its checks' own lines
# (a palette check's) come before its end.
launch() {
  local last='SPIKE (autotest|frame bench|cine check: ([0-9]+ movies|no movies))' log pid
  case " $* " in
    *" --script "*) last='SPIKE script(: | [^ :]+: ([0-9]+ steps, [0-9]+ failures|no frame in ))' ;;
  esac
  log="$(mktemp)"
  adb wait-for-device
  adb logcat -c
  adb shell am start -S -n "$APP_ID/org.libsdl.app.SDLActivity" ${*:+--es args "'$*'"} >/dev/null
  perl -e 'alarm shift; exec @ARGV or die "exec: $!"' "${ANDROID_TIMEOUT:-600}" adb logcat -s SDL:V SDL/APP:V \
    >"$log" 2>/dev/null &
  pid=$!
  while kill -0 "$pid" 2>/dev/null && ! grep -qE "$last" "$log"; do sleep 1; done
  kill "$pid" 2>/dev/null || true
  wait "$pid" 2>/dev/null || true
  grep -E 'SPIKE|ERROR|Error' "$log" | sed -E "/$last/q" || true
  rm -f "$log"
}

# sed -i differs between BSD's (macOS) and GNU's: the last argument is the file, edited by a temporary copy
sed_i() { # <sed arguments...> <file>
  local file="${!#}" tmp
  tmp="$(mktemp)"
  sed "${@:1:$#-1}" "$file" >"$tmp" && cat "$tmp" >"$file"
  rm -f "$tmp"
}

if [ "${1:-}" = launch ]; then
  shift
  launch "$@"
  exit 0
fi

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
VARIANT="${1:?usage: android_app.sh <release|debug> <data> <out> [run ARGS...]}"
STAGE="$(cd "${2:?staged data}" && pwd)"
DEST="${3:?output dir}"
shift 3
OUT="$ROOT/build/app-android"
TEMPLATE="$ROOT/tools/toolchain/sdl/SDL3-3.4.18/android-project"
NDK_VERSION="${NDK_VERSION:-29.0.14206865}"
GRADLE_VERSION="${GRADLE_VERSION:-9.7.1}"
AGP_VERSION="${AGP_VERSION:-9.1.1}"
# The SDK's CMake 3.22 is older than the project needs: the host's CMake and Ninja.
CMAKE_BIN="$(dirname "$(command -v cmake)")"
CMAKE_VERSION="$(cmake --version | head -1 | awk '{print $3}')"
case "$VARIANT" in release | debug) ;; *) echo "${0##*/}: the variant is release or debug" >&2; exit 2 ;; esac
BUILD_TYPE=Release
[ "$VARIANT" = debug ] && BUILD_TYPE=RelWithDebInfo
. "$ROOT/tools/native/android_sdk.sh"
[ -d "$ANDROID_HOME" ] || { echo "${0##*/}: no Android SDK in $ANDROID_HOME (ANDROID_HOME)" >&2; exit 1; }

# The release's version (versionName) and its number (versionCode: major * 1000000 + minor * 1000 + patch, at least 1)
VERSION_NAME="${KOPRULU_VERSION:-0.1}"
VERSION_CODE=1
if [ -n "${KOPRULU_VERSION:-}" ]; then
  IFS=. read -r v_major v_minor v_patch <<<"${KOPRULU_VERSION%%[-+]*}"
  case "${v_major}.${v_minor:-0}.${v_patch:-0}" in *[!0-9.]* | .* | *..*) echo "${0##*/}: KOPRULU_VERSION $KOPRULU_VERSION is not 1.2.3" >&2; exit 2 ;; esac
  VERSION_CODE=$((10#$v_major * 1000000 + 10#${v_minor:-0} * 1000 + 10#${v_patch:-0}))
  [ "$VERSION_CODE" -ge 1 ] || VERSION_CODE=1
fi

# The signing: a keystore from the environment, else Android's debug key. Gradle reads the passwords from the environment.
SIGNING_CONFIGS=""
SIGNING_CONFIG='signingConfigs.debug'
if [ -n "${KOPRULU_KEYSTORE:-}" ]; then
  [ -f "$KOPRULU_KEYSTORE" ] || { echo "${0##*/}: no keystore $KOPRULU_KEYSTORE (KOPRULU_KEYSTORE)" >&2; exit 1; }
  : "${KOPRULU_KEYSTORE_PASSWORD:?the keystore's password (KOPRULU_KEYSTORE_PASSWORD)}" "${KOPRULU_KEY_ALIAS:?the key's alias (KOPRULU_KEY_ALIAS)}"
  KOPRULU_KEYSTORE="$(cd "$(dirname "$KOPRULU_KEYSTORE")" && pwd)/$(basename "$KOPRULU_KEYSTORE")"
  export KOPRULU_KEYSTORE
  SIGNING_CONFIGS='    signingConfigs {
        kpRelease {
            storeFile = file(System.getenv("KOPRULU_KEYSTORE"))
            storePassword = System.getenv("KOPRULU_KEYSTORE_PASSWORD")
            keyAlias = System.getenv("KOPRULU_KEY_ALIAS")
            keyPassword = System.getenv("KOPRULU_KEY_PASSWORD") ?: System.getenv("KOPRULU_KEYSTORE_PASSWORD")
        }
    }'
  SIGNING_CONFIG='signingConfigs.kpRelease'
fi

# The template's edition: a project of an earlier one is made again.
TEMPLATE_EDITION=8
if [ ! -d "$OUT/app/jni" ] || [ "$(cat "$OUT/.kp_template" 2>/dev/null)" != "$TEMPLATE_EDITION" ]; then
  rm -rf "$OUT"
  mkdir -p "$OUT"
  cp -R "$TEMPLATE/." "$OUT/"
  rm -rf "$OUT/app/jni"
  mkdir -p "$OUT/app/jni"
  sed_i "s/gradle-[0-9.]*-bin.zip/gradle-${GRADLE_VERSION}-bin.zip/" "$OUT/gradle/wrapper/gradle-wrapper.properties"
  sed_i "s/com.android.tools.build:gradle:[0-9.]*/com.android.tools.build:gradle:${AGP_VERSION}/" "$OUT/build.gradle"
  sed_i 's/^task clean.*/tasks.register("clean", Delete) {/; s/delete rootProject.buildDir/delete rootProject.layout.buildDirectory/' \
    "$OUT/build.gradle"
  # the template's GLES 2 feature line: the runtime needs GLES 3.0
  sed_i 's/android:glEsVersion="0x00020000"/android:glEsVersion="0x00030000"/' "$OUT/app/src/main/AndroidManifest.xml"
  # network play (kp_netplay.h): the sockets, and the Wi-Fi multicast lock without which a phone may drop the
  # broadcasts of the LAN game list
  python3 - "$OUT/app/src/main/AndroidManifest.xml" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = "    <!--\n    <uses-permission android:name=\"android.permission.INTERNET\" />\n    -->\n"
new = ("    <uses-permission android:name=\"android.permission.INTERNET\" />\n"
       "    <uses-permission android:name=\"android.permission.CHANGE_WIFI_MULTICAST_STATE\" />\n")
assert s.count(old) == 1, "AndroidManifest's INTERNET line changed"
open(p, "w").write(s.replace(old, new))
PY
  # the program's arguments from the intent extra "args" (the development checks and benchmarks)
  python3 - "$OUT/app/src/main/java/org/libsdl/app/SDLActivity.java" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = "    protected String[] getArguments() {\n        return new String[0];\n    }"
new = ("    protected String[] getArguments() {\n"
       "        String args = getIntent() != null ? getIntent().getStringExtra(\"args\") : null;\n"
       "        return args == null || args.trim().isEmpty() ? new String[0] : args.trim().split(\"\\\\s+\");\n"
       "    }")
assert old in s, "SDLActivity.getArguments changed"
open(p, "w").write(s.replace(old, new))
PY
  # Load Replay's Import and Export (kp_app_pick.c): a picked document's display name (its content:// URI names no
  # file), and the save dialog's suggested name (SDL drops the default location on Android: EXTRA_TITLE) and type (SDL's
  # */* for an unknown extension: the downloads provider then numbers a taken name after ".rep")
  python3 - "$OUT/app/src/main/java/org/libsdl/app/SDLActivity.java" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = ("        Intent intent = new Intent(forWrite ? Intent.ACTION_CREATE_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT);\n"
       "        intent.addCategory(Intent.CATEGORY_OPENABLE);\n")
new = old + ("        if (forWrite && kpFileDialogName != null) {\n"
             "            intent.putExtra(Intent.EXTRA_TITLE, kpFileDialogName);\n"
             "        }\n"
             "        kpFileDialogName = null;\n")
assert old in s, "SDLActivity.showFileDialog changed"
s = s.replace(old, new)
old = "        try {\n            mSingleton.startActivityForResult(intent, requestCode);"
assert s.count(old) == 1, "SDLActivity.showFileDialog changed"
s = s.replace(old, ("        if (forWrite && \"*/*\".equals(intent.getType())) {\n"
                    "            intent.setType(\"application/octet-stream\"); /* a taken name's number before its extension */\n"
                    "        }\n") + old)
old = "    public static boolean showFileDialog("
helpers = ("    /* Koprulu: the next save dialog's suggested name. */\n"
           "    static String kpFileDialogName;\n"
           "    public static void kpSetFileDialogName(String name) {\n"
           "        kpFileDialogName = name;\n"
           "    }\n\n"
           "    /* Koprulu: a content:// URI's display name (OpenableColumns.DISPLAY_NAME), null when it has none. */\n"
           "    public static String kpDisplayName(String uri) {\n"
           "        if (mSingleton == null) {\n"
           "            return null;\n"
           "        }\n"
           "        try (android.database.Cursor c = mSingleton.getContentResolver().query(android.net.Uri.parse(uri),\n"
           "                new String[] { android.provider.OpenableColumns.DISPLAY_NAME }, null, null, null)) {\n"
           "            return c != null && c.moveToFirst() ? c.getString(0) : null;\n"
           "        } catch (Exception e) {\n"
           "            return null;\n"
           "        }\n"
           "    }\n\n"
           "    /* Koprulu: \"1\" while a keyboard with letters is connected (the hotkeys' options, kp_app_flow.c). */\n"
           "    public static String kpHasKeyboard(String unused) {\n"
           "        if (mSingleton == null) {\n"
           "            return \"0\";\n"
           "        }\n"
           "        android.content.res.Configuration c = mSingleton.getResources().getConfiguration();\n"
           "        return c.keyboard == android.content.res.Configuration.KEYBOARD_QWERTY ? \"1\" : \"0\";\n"
           "    }\n\n"
           "    /* Koprulu: the Wi-Fi multicast lock while the LAN provider's sockets are open (\"1\") or not. */\n"
           "    static android.net.wifi.WifiManager.MulticastLock kpMulticast;\n"
           "    public static void kpMulticastLock(String on) {\n"
           "        try {\n"
           "            if (\"1\".equals(on)) {\n"
           "                if (kpMulticast == null && mSingleton != null) {\n"
           "                    android.net.wifi.WifiManager wifi = (android.net.wifi.WifiManager)\n"
           "                        mSingleton.getApplicationContext().getSystemService(Context.WIFI_SERVICE);\n"
           "                    if (wifi != null) {\n"
           "                        kpMulticast = wifi.createMulticastLock(\"koprulu-lan\");\n"
           "                        kpMulticast.setReferenceCounted(false);\n"
           "                    }\n"
           "                }\n"
           "                if (kpMulticast != null) {\n"
           "                    kpMulticast.acquire();\n"
           "                }\n"
           "            } else if (kpMulticast != null) {\n"
           "                kpMulticast.release();\n"
           "            }\n"
           "        } catch (Exception e) {\n"
           "            Log.w(TAG, \"multicast lock: \" + e);\n"
           "        }\n"
           "    }\n\n")
assert s.count(old) == 1, "SDLActivity.showFileDialog changed"
open(p, "w").write(s.replace(old, helpers + old))
PY
  # The player's repack folder (kp_app_tree.c, ADR 0031): a release player carries no data, so the folder of the repack
  # is chosen once with the system's folder picker (the Storage Access Framework: any disk the system shows), kept by a
  # read grant that outlives the process, and its files are opened as descriptors that StormLib reads in place
  python3 - "$OUT/app/src/main/java/org/libsdl/app/SDLActivity.java" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = "        super.onActivityResult(requestCode, resultCode, data);\n"
assert s.count(old) == 1, "SDLActivity.onActivityResult changed"
s = s.replace(old, old + ("\n        if (requestCode == KP_TREE_REQUEST) {\n"
                          "            kpTreeAnswer(resultCode, data);\n"
                          "            return;\n"
                          "        }\n"))
old = "    public static boolean showFileDialog("
assert s.count(old) == 1, "SDLActivity.showFileDialog changed"
helpers = r'''    /* Koprulu: the player's repack folder (kp_app_tree.c): the folder picker's answer, the folder in use and its
     * repack's files by name (display name to document URI). */
    static final int KP_TREE_REQUEST = 0x4b50;
    static volatile String kpTreePicked;
    static java.util.HashMap<String, String> kpTreeFiles = new java.util.HashMap<>();

    /* The system's folder picker, with a read grant that outlives the process asked for. */
    public static void kpTreePick(String unused) {
        kpTreePicked = null;
        try {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            mSingleton.startActivityForResult(intent, KP_TREE_REQUEST);
        } catch (Exception e) {
            Log.w(TAG, "folder picker: " + e);
            kpTreePicked = "";
        }
    }

    static void kpTreeAnswer(int resultCode, Intent data) {
        Uri uri = resultCode == Activity.RESULT_OK && data != null ? data.getData() : null;
        if (uri != null) {
            try {
                mSingleton.getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (Exception e) {
                Log.w(TAG, "folder grant kept for this run only: " + e);
            }
        }
        kpTreePicked = uri != null ? uri.toString() : "";
    }

    /* The picker's answer: "wait", "none" (cancelled), or the folder's URI. */
    public static String kpTreeResult(String unused) {
        String picked = kpTreePicked;
        if (picked == null) {
            return "wait";
        }
        return picked.isEmpty() ? "none" : picked;
    }

    /* The folder's files, or the ones of its subfolder repack or generated/repack, when it has the repack's core. */
    static boolean kpTreeScan(Uri tree, String id, int depth) {
        java.util.HashMap<String, String> files = new java.util.HashMap<>();
        java.util.HashMap<String, String> dirs = new java.util.HashMap<>();
        Uri children = android.provider.DocumentsContract.buildChildDocumentsUriUsingTree(tree, id);
        try (android.database.Cursor c = mSingleton.getContentResolver().query(children, new String[] {
                android.provider.DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                android.provider.DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                android.provider.DocumentsContract.Document.COLUMN_MIME_TYPE }, null, null, null)) {
            while (c != null && c.moveToNext()) {
                if (android.provider.DocumentsContract.Document.MIME_TYPE_DIR.equals(c.getString(2))) {
                    dirs.put(c.getString(1), c.getString(0));
                } else {
                    files.put(c.getString(1),
                        android.provider.DocumentsContract.buildDocumentUriUsingTree(tree, c.getString(0)).toString());
                }
            }
        }
        if (files.containsKey("koprulu-core.mpq")) {
            kpTreeFiles = files;
            return true;
        }
        if (depth > 0) {
            for (String name : new String[] { "repack", "generated" }) {
                String sub = dirs.get(name);
                if (sub != null && kpTreeScan(tree, sub, depth - 1)) {
                    return true;
                }
            }
        }
        return false;
    }

    /* The folder taken into use: the number of the repack's files ("0": it holds no repack), "" when it cannot be read
     * (the grant is gone, the folder deleted). */
    public static String kpTreeUse(String uri) {
        kpTreeFiles = new java.util.HashMap<>();
        try {
            Uri tree = Uri.parse(uri);
            kpTreeScan(tree, android.provider.DocumentsContract.getTreeDocumentId(tree), 2);
            return String.valueOf(kpTreeFiles.size());
        } catch (Exception e) {
            Log.w(TAG, "folder " + uri + ": " + e);
            return "";
        }
    }

    /* A file of the repack as "descriptor size" (the caller closes the descriptor), "absent" when the folder has no
     * such file, "" when it cannot be opened. */
    public static String kpTreeOpen(String name) {
        String uri = kpTreeFiles.get(name);
        if (uri == null) {
            return "absent";
        }
        try {
            ParcelFileDescriptor pfd = mSingleton.getContentResolver().openFileDescriptor(Uri.parse(uri), "r");
            if (pfd == null) {
                return "";
            }
            long size = pfd.getStatSize();
            if (size < 0) {
                pfd.close();
                return "";
            }
            return pfd.detachFd() + " " + size;
        } catch (Exception e) {
            Log.w(TAG, "folder file " + name + ": " + e);
            return "";
        }
    }

'''
open(p, "w").write(s.replace(old, helpers + old))
PY
  # the safe area (SDL_GetWindowSafeArea) is what the system bars, the display's cutout and the mandatory gesture zones
  # (the home bar's swipes) leave, where a game's panels and buttons lie (ADR 0014 point 6; a fixed 640 x 480 screen is
  # drawn over the whole drawable); the back gesture's zones along the sides take swipes only, the picture and its taps
  # go under them
  python3 - "$OUT/app/src/main/java/org/libsdl/app/SDLSurface.java" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = ("            Insets combined = insets.getInsets(WindowInsets.Type.systemBars() |\n"
       "                                               WindowInsets.Type.systemGestures() |\n"
       "                                               WindowInsets.Type.mandatorySystemGestures() |\n"
       "                                               WindowInsets.Type.tappableElement() |\n"
       "                                               WindowInsets.Type.displayCutout());")
new = ("            Insets combined = insets.getInsets(WindowInsets.Type.systemBars() |\n"
       "                                               WindowInsets.Type.mandatorySystemGestures() |\n"
       "                                               WindowInsets.Type.displayCutout());")
assert old in s, "SDLSurface.onApplyWindowInsets changed"
open(p, "w").write(s.replace(old, new))
PY
  echo "$TEMPLATE_EDITION" >"$OUT/.kp_template"
fi

# The launcher icons: the template's own, or the game's (KOPRULU_ICON: the converter's generated/icon, an adaptive icon
# and the legacy ones by density) over them.
RES="$OUT/app/src/main/res"
# (every mipmap dir goes: an earlier build's game icon has mipmap-anydpi-v26, which the template lacks)
rm -rf "$RES"/mipmap-*
cp -R "$TEMPLATE"/app/src/main/res/mipmap-* "$RES/"
rm -f "$RES/values/ic_launcher_background.xml"
if [ -n "${KOPRULU_ICON:-}" ]; then cp -R "$KOPRULU_ICON/android/res/." "$RES/"; fi

cat >"$OUT/app/jni/CMakeLists.txt" <<EOF
cmake_minimum_required(VERSION 3.24)
project(koprulu_android C CXX)
set(KP_APP ON CACHE BOOL "" FORCE)
set(KP_TOOLS OFF CACHE BOOL "" FORCE)
set(KP_WERROR ${KOPRULU_WERROR:-OFF} CACHE BOOL "" FORCE)
set(CMAKE_BUILD_TYPE ${BUILD_TYPE} CACHE STRING "" FORCE)
add_subdirectory("$ROOT" koprulu)
EOF

cat >"$OUT/app/build.gradle" <<EOF
plugins {
    id 'com.android.application'
}

android {
    namespace = "org.libsdl.app"
    compileSdk = 36
    ndkVersion = "${NDK_VERSION}"
    defaultConfig {
        applicationId = "${APP_ID}"
        minSdk = 24
        targetSdk = 36
        versionCode = ${VERSION_CODE}
        versionName = "${VERSION_NAME}"
        externalNativeBuild {
            cmake {
                arguments "-DANDROID_PLATFORM=android-24", "-DANDROID_STL=c++_static"
                abiFilters 'arm64-v8a'
            }
        }
    }
${SIGNING_CONFIGS}
    buildTypes {
        release {
            minifyEnabled = false
            signingConfig = ${SIGNING_CONFIG}
        }
    }
    sourceSets {
        main {
            assets.srcDirs = ['${STAGE}']
        }
    }
    androidResources {
        // stored: the app reads the containers' byte ranges and the repack's groups in place (AAsset_openFileDescriptor64)
        noCompress += ['kpd', 'kpm', 'mpq']
    }
    externalNativeBuild {
        cmake {
            path = 'jni/CMakeLists.txt'
            version = "${CMAKE_VERSION}"
        }
    }
    lint {
        abortOnError = false
    }
}
EOF
printf 'sdk.dir=%s\ncmake.dir=%s\n' "$ANDROID_HOME" "$(dirname "$CMAKE_BIN")" >"$OUT/local.properties"
sed_i 's/<string name="app_name">.*</<string name="app_name">Koprulu Sector</' "$OUT/app/src/main/res/values/strings.xml" || true

GRADLE_ARGS=(-q assembleRelease)
[ "${KOPRULU_GRADLE_ONLINE:-}" = 1 ] || GRADLE_ARGS=(--offline "${GRADLE_ARGS[@]}")
(cd "$OUT" && ./gradlew "${GRADLE_ARGS[@]}")
APK="$OUT/app/build/outputs/apk/release/app-release.apk"
mkdir -p "$DEST"
cp "$APK" "$DEST/KopruluSector.apk"
echo "product: $DEST/KopruluSector.apk ($(du -h "$DEST/KopruluSector.apk" | cut -f1))"

if [ "${1:-}" = run ]; then
  shift
  adb wait-for-device
  adb install -r "$DEST/KopruluSector.apk" >/dev/null
  launch "$@"
fi
