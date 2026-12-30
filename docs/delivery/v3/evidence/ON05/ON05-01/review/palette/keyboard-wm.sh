#!/usr/bin/env bash
set -euo pipefail
home=$(mktemp -d)
export HOME="$home" XDG_RUNTIME_DIR="$home" XDG_CONFIG_HOME="$home/config" XDG_DATA_HOME="$home/data" XDG_CACHE_HOME="$home/cache"
xfwm4 --compositor=off --vblank=off --sm-client-disable > "$SVUT_U02_SCREENSHOT_DIR/window-manager.log" 2>&1 &
manager=$!
trap 'kill "$manager" 2>/dev/null || :; wait "$manager" || :' EXIT
for (( i=0; i<60; i++ )); do
    if xprop -root _NET_SUPPORTING_WM_CHECK |grep -q 'window id #'; then break;fi
    sleep 0.05
done
xprop -root _NET_SUPPORTING_WM_CHECK |grep 'window id #' || exit 10
"$@"
