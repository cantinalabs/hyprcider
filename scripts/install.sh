#!/bin/sh
# builds Hyprcider.app and installs it into /Applications
# run it again to update
set -eu

ID=io.github.cantinalabs.hyprcider
SRC="$(cd "$(dirname "$0")/.." && pwd)"
TO=/Applications
OPEN=1

usage() {
    echo "scripts/install.sh [--to FOLDER] [--no-open]"
    echo "  Builds Hyprcider.app, puts it into /Applications (or FOLDER) and opens it."
    echo "  HYPRCIDER_SIGN=\"identity\" signs it with your certificate, so macOS keeps the Accessibility permission across updates."
}
fail() { echo "$1" >&2; exit 1; }

while [ $# -gt 0 ]; do
    case "$1" in
        --to) [ $# -gt 1 ] || fail "--to needs a folder"; TO="$2"; shift ;;
        --no-open) OPEN=0 ;;
        -h | --help) usage; exit 0 ;;
        *) usage >&2; exit 1 ;;
    esac
    shift
done

[ "$(uname)" = Darwin ] || fail "This only works on a Mac."
[ "$(id -u)" != 0 ] || fail "Run this without sudo."
command -v cmake > /dev/null || fail "CMake is missing. Install it with: brew install cmake"
xcrun --find clang++ > /dev/null 2>&1 || fail "Apple's command line tools are missing. Install them with: xcode-select --install"
mkdir -p "$TO" 2> /dev/null || true
[ -d "$TO" ] && [ -w "$TO" ] || fail "You can't write to $TO. Use an administrator account, or: scripts/install.sh --to ~/Applications"
TO="$(cd "$TO" && pwd)"
APP="$TO/Hyprcider.app"

idOf() { /usr/libexec/PlistBuddy -c "Print :CFBundleIdentifier" "$1/Contents/Info.plist" 2> /dev/null || true; }
hashOf() { codesign -dvvv "$1" 2>&1 | sed -n 's/^CDHash=//p'; }

if [ -e "$APP" ] && [ "$(idOf "$APP")" != "$ID" ]; then
    fail "$APP is something else. Move it away first."
fi

# build
cmake -S "$SRC" -B "$SRC/build" -DCMAKE_BUILD_TYPE=Release > /dev/null
cmake --build "$SRC/build" --target app -j "$(sysctl -n hw.ncpu)"
NEW="$SRC/build/Hyprcider.app"

# quit the running one so its windows come back
if [ $OPEN = 1 ] && pkill -INT -u "$(id -u)" -x hyprcider; then
    echo "Quitting the running Hyprcider"
    n=0
    while pgrep -u "$(id -u)" -x hyprcider > /dev/null; do
        n=$((n + 1))
        [ $n -lt 50 ] || fail "Hyprcider is still running. Quit it from its menu bar icon and run this again."
        sleep 0.2
    done
fi

# the old one stays until the new one is copied
OLDHASH=""
rm -rf "$TO/.Hyprcider.new"
trap 'rm -rf "$TO/.Hyprcider.new"' EXIT
ditto "$NEW" "$TO/.Hyprcider.new"
if [ -e "$APP" ]; then
    OLDHASH="$(hashOf "$APP")"
    rm -rf "$APP"
fi
mv "$TO/.Hyprcider.new" "$APP"
rm -rf "$NEW" # or spotlight finds two
echo "Installed $APP"

# an ad hoc build loses the permission when it changes
if [ -n "$OLDHASH" ] && [ "$OLDHASH" != "$(hashOf "$APP")" ] && [ -z "${HYPRCIDER_SIGN:-}" ]; then
    tccutil reset Accessibility "$ID" > /dev/null 2>&1 || true
    echo "macOS sees an update as a new app: allow Hyprcider under Accessibility again when it asks."
fi
if [ $OPEN = 1 ]; then open "$APP"; else echo "Open it from there when you like."; fi
