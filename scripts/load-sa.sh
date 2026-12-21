#!/bin/sh
# Loads hyprmac-sa into Dock so animations, hiding and transforms work.
#
# Before this works you have to turn SIP partly off yourself. That is your
# step, from Recovery; this script never changes SIP or boot settings. The
# steps are in the plan's "Cost of SIP off" section (Apple Silicon):
#   csrutil enable --without fs --without debug --without nvram   (in Recovery)
#   sudo nvram boot-args=-arm64e_preview_abi                       (then reboot)
#
# Usage: scripts/load-sa.sh [path/to/hyprmac-sa.dylib]
# It asks for your password because attaching to Dock needs root.
# Restarting Dock (killall Dock) or rebooting unloads the payload.
set -eu

DYLIB="${1:-$(cd "$(dirname "$0")/.." && pwd)/build/hyprmac-sa.dylib}"
SOCK="/tmp/hyprmac-sa_${USER}.socket"

if [ ! -f "$DYLIB" ]; then
    echo "Can't find $DYLIB. Build first: cmake --build build" >&2
    exit 1
fi

STATUS="$(csrutil status 2>/dev/null || true)"
if ! printf '%s' "$STATUS" | grep -qi "debugging restrictions: disabled\|status: disabled"; then
    echo "SIP still blocks attaching to Dock. Turning SIP partly off is your step; see the plan's" >&2
    echo "\"Cost of SIP off\" section. Current status:" >&2
    printf '%s\n' "$STATUS" >&2
    exit 1
fi
if [ "$(uname -m)" = "arm64" ] && ! nvram boot-args 2>/dev/null | grep -q arm64e_preview_abi; then
    echo "The -arm64e_preview_abi boot argument isn't set, so Dock won't load a third-party arm64e library." >&2
    echo "Setting it is part of your SIP step (see the plan's \"Cost of SIP off\" section)." >&2
    exit 1
fi

if [ -S "$SOCK" ] && printf 'ping\n' | nc -U -w 1 "$SOCK" 2>/dev/null | grep -q pong; then
    echo "hyprmac-sa is already loaded in Dock."
    exit 0
fi

DOCK_PID="$(pgrep -x Dock)"
echo "Loading $DYLIB into Dock (pid $DOCK_PID)..."
sudo lldb --batch -p "$DOCK_PID" -o "process load \"$DYLIB\"" -o "process detach" >/tmp/hyprmac-sa-load.log 2>&1 || true

sleep 0.5
if printf 'ping\n' | nc -U -w 1 "$SOCK" 2>/dev/null | grep -q pong; then
    echo "Loaded. Restart hyprmac (or run: hyprctl animstats) to pick it up."
else
    echo "Dock didn't answer on $SOCK. lldb's output is in /tmp/hyprmac-sa-load.log." >&2
    exit 1
fi
