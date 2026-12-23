#!/bin/sh
# Build Escher.app (macOS test app). usage: desktop_app/macos/build.sh [WEIGHTS.bin [SAMPLE.wav]]
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$HERE/../../build"
APP="$OUT/new/Escher.app"       # moved into place at the end, so a running copy is left alone
RES="$APP/Contents/Resources"
OLD="$OUT/Escher.app"
rm -rf "$OUT/new"
mkdir -p "$APP/Contents/MacOS" "$RES"
# the C library, by way of CMake (only the library: not the desktop app or its downloads)
cmake -S "$HERE/../.." -B "$OUT/swift-lib" -DCMAKE_BUILD_TYPE=Release -DESCHER_BUILD_CLI=OFF -DESCHER_BUILD_DESKTOP=OFF -DBUILD_TESTING=OFF >/dev/null
cmake --build "$OUT/swift-lib" --target escher radiosim >/dev/null
swiftc -O -swift-version 5 -parse-as-library -I "$HERE/include/CEscher" \
    "$HERE/src/App.swift" "$HERE/src/Engine.swift" "$OUT/swift-lib/libescher.a" "$OUT/swift-lib/libradiosim.a" -o "$APP/Contents/MacOS/Escher"
cp "$HERE/Info.plist" "$APP/Contents/Info.plist"
# the icon, from docs/icon.png
SET="$OUT/AppIcon.iconset"
mkdir -p "$SET"
for s in 16 32 128 256 512; do
    sips -z $s $s "$HERE/../../docs/icon.png" --out "$SET/icon_${s}x${s}.png" >/dev/null
    sips -z $((2 * s)) $((2 * s)) "$HERE/../../docs/icon.png" --out "$SET/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$SET" -o "$RES/AppIcon.icns"
rm -rf "$RES/voices"; mkdir "$RES/voices"; cp "$HERE/../voices/"*.wav "$RES/voices/"
# without arguments: the weights and sample of the last build
if [ -n "$1" ]; then cp "$1" "$RES/escher.bin"; else cp "$OLD/Contents/Resources/escher.bin" "$RES/"; fi
if [ -f "$HERE/../../weights/escher_lite.bin" ]; then cp "$HERE/../../weights/escher_lite.bin" "$RES/"; fi     # Escher Lite, for the Transmit and Receive switches
if [ -n "$2" ]; then cp "$2" "$RES/sample.wav"; fi
xattr -cr "$APP"
codesign --force -s - "$APP" >/dev/null 2>&1 || echo "not signed"
rm -rf "$OLD"; mv "$APP" "$OLD"; rmdir "$OUT/new"
echo "built build/Escher.app"
