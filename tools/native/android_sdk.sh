# Sourced: ANDROID_HOME, the Android SDK's folder (tools/native/android_app.sh builds in it, tools/release.sh finds
# apksigner in it): the environment's, else the usual place of the host (Android Studio's).
if [ -z "${ANDROID_HOME:-}" ]; then
  case "$(uname -s)" in
    Darwin) ANDROID_HOME="$HOME/Library/Android/sdk" ;;
    *) ANDROID_HOME="${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}" ;;
  esac
fi
export ANDROID_HOME
