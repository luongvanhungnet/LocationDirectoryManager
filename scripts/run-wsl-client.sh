#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

client=${1:-./build/client/ldm-client}
if [[ ! -x "$client" ]]; then
    echo "Client executable not found at $client. See docs/manual-testing.txt for build steps." >&2
    exit 1
fi

export QT_QPA_PLATFORM=xcb

if ! command -v ibus >/dev/null || ! command -v ibus-daemon >/dev/null; then
    echo "For Vietnamese typing, install ibus-unikey. Opening the client with X11 clipboard support." >&2
    exec "$client"
fi

# Use the same display and session bus for IBus and the X11 client.
unset WAYLAND_DISPLAY IBUS_ADDRESS
session_bus="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/bus"
if [[ -S "$session_bus" ]]; then
    export DBUS_SESSION_BUS_ADDRESS="unix:path=$session_bus"
fi

if ! ibus list-engine >/dev/null 2>&1; then
    ibus-daemon --daemonize --xim || true
fi

for attempt in {1..40}; do
    if [[ $(ibus engine 2>/dev/null) == Unikey ]]; then
        exec env QT_IM_MODULE=ibus "$client"
    fi
    # IBus can switch engines successfully even if its X11 layout helper fails.
    ibus engine Unikey >/dev/null 2>&1 || true
    sleep 0.25
done

echo "Could not activate Unikey. Opening the client with X11 clipboard support." >&2
exec "$client"
