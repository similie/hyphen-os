#!/bin/sh
# Checks the Bluetooth link of a device next to this Mac. Hold its button for 3 seconds, then type the code
# from the USB console into the window of macOS. Needs the command line tools of Xcode.
#   ./check.sh [seconds to follow the payloads, 75] [seconds to look for a device, 120]
set -e
here=$(cd "$(dirname "$0")" && pwd); app="${TMPDIR:-/tmp}/hyphen-ble-check/Hyphen BLE check.app"; log="$app/../check.log"
mkdir -p "$app/Contents/MacOS"
# macOS gives Bluetooth only to a program that says why.
cat > "$app/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>com.similie.hyphen.ble-check</string>
<key>CFBundleName</key><string>Hyphen BLE check</string>
<key>CFBundleExecutable</key><string>check</string>
<key>LSUIElement</key><true/>
<key>NSBluetoothAlwaysUsageDescription</key><string>To check the Bluetooth link of the device next to you.</string>
</dict></plist>
PLIST
swiftc -O "$here/main.swift" -o "$app/Contents/MacOS/check"
codesign --force --sign - "$app" 2>/dev/null
: > "$log"
tail -f "$log" & tail=$!
trap 'kill $tail 2>/dev/null' EXIT
open -W -n "$app" --args --out "$log" --watch "${1:-75}" --wait "${2:-120}"
sleep 1
