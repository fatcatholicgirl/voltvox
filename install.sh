#!/bin/bash
# Installs VoltVox.app into /Applications (or ~/Applications if /Applications is not writable).
set -euo pipefail

APP="$(cd "$(dirname "$0")" && pwd)/build/VoltVox_artefacts/Release/VoltVox.app"
DEST="/Applications"
if [ ! -w "$DEST" ]; then DEST="$HOME/Applications"; mkdir -p "$DEST"; fi
if [ ! -d "$APP" ]; then echo "Build first: cmake --build build --target VoltVox"; exit 1; fi

running=0
if pgrep -f "VoltVox.app/Contents/MacOS/VoltVox" >/dev/null 2>&1; then
    running=1
fi

if [ "$running" -eq 1 ]; then
    echo "VoltVox is running. Installing will quit it, and unsaved work will be lost."
    if [ -t 0 ]; then
        printf "Quit the running copy and continue? [y/N] "
        read -r answer
        case "$answer" in
            y|Y|yes|YES) ;;
            *) echo "Install cancelled."; exit 1 ;;
        esac
    else
        echo "No terminal is available to confirm. Quit VoltVox and run ./install.sh again."
        exit 1
    fi
    pkill -f "VoltVox.app/Contents/MacOS/VoltVox" || true
    sleep 0.4
fi

rm -rf "$DEST/VoltVox.app"
cp -R "$APP" "$DEST/VoltVox.app"

# Locally built apps are not notarized. Clearing the quarantine flag lets macOS
# open this copy without the unidentified-developer prompt. Only do this for a
# build you produced yourself.
echo "Removing the quarantine attribute from this locally built app so macOS will open it."
xattr -dr com.apple.quarantine "$DEST/VoltVox.app" 2>/dev/null || true
echo "Installed to $DEST/VoltVox.app"
