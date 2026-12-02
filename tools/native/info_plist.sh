# The macOS bundle's Info.plist, sourced by tools/product.sh (a bundle with the repack) and tools/release.sh (a release
# without data; ADR 0029).
#   . tools/native/info_plist.sh; kp_write_info_plist <file> <version> <icon file's name or ""> <oldest macOS or "">
kp_write_info_plist() {
  local file="$1" version="$2" icon="$3" min_macos="$4"
  {
    echo '<?xml version="1.0" encoding="UTF-8"?>'
    echo '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">'
    echo '<plist version="1.0"><dict>'
    echo '  <key>CFBundleExecutable</key><string>koprulu</string>'
    if [ -n "$icon" ]; then echo "  <key>CFBundleIconFile</key><string>$icon</string>"; fi
    echo '  <key>CFBundleIdentifier</key><string>com.koprulusector.game</string>'
    echo '  <key>CFBundleName</key><string>Koprulu Sector</string>'
    echo '  <key>CFBundleDisplayName</key><string>Koprulu Sector</string>'
    echo '  <key>CFBundlePackageType</key><string>APPL</string>'
    echo "  <key>CFBundleShortVersionString</key><string>$version</string>"
    if [ -n "$min_macos" ]; then echo "  <key>LSMinimumSystemVersion</key><string>$min_macos</string>"; fi
    echo '  <key>NSHighResolutionCapable</key><true/>'
    echo '</dict></plist>'
  } >"$file"
}
