#!/bin/sh
# loads hyprmac-sa into dock for the live animations
# needs sip partly off which you have to do yourself from recovery
# run csrutil enable --without fs --without debug --without nvram
# then sudo nvram boot-args=-arm64e_preview_abi and reboot
# takes the dylib path as an optional argument
# killall Dock unloads it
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
