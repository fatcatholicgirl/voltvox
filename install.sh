#!/bin/bash
# Installs VoltVox.app into /Applications (or ~/Applications if /Applications is not writable).
set -e
APP="$(cd "$(dirname "$0")" && pwd)/build/VoltVox_artefacts/Release/VoltVox.app"
DEST="/Applications"
if [ ! -w "$DEST" ]; then DEST="$HOME/Applications"; mkdir -p "$DEST"; fi
if [ ! -d "$APP" ]; then echo "Build first: cd build && make -j8 VoltVox"; exit 1; fi
pkill -f "VoltVox.app/Contents/MacOS/VoltVox" 2>/dev/null || true
rm -rf "$DEST/VoltVox.app"
cp -R "$APP" "$DEST/VoltVox.app"
xattr -dr com.apple.quarantine "$DEST/VoltVox.app" 2>/dev/null || true
echo "Installed to $DEST/VoltVox.app"
