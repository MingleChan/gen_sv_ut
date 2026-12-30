#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
build=$(realpath "$1")
out=$(realpath -m "$2")
repo=$(git rev-parse --show-toplevel)
test ! -e "$out"
mkdir -p "$out"
git rev-parse HEAD > "$out/subject"
git status --short > "$out/status"
fixture="$repo/native/tests/fixtures/ux04/wide_increment.sv"
export QT_QPA_PLATFORM=xcb SVUT_UX04_IV=$(command -v iverilog) SVUT_UX04_VVP=$(command -v vvp)
sha256sum "$build/ux04_keyboard_contract_test" "$build/svut" "$fixture" "$SVUT_UX04_IV" "$SVUT_UX04_VVP" > "$out/versions.sha256"
for size in 800x560 1280x760
do
    mkdir "$out/$size"
    export SVUT_U02_SCREENSHOT_DIR="$out/$size"
    code=0
    timeout 180s xvfb-run -a -s "-screen 0 $size"x24" -dpi 96" dbus-run-session -- bash "$(dirname "$0")/keyboard-wm.sh" "$build/ux04_keyboard_contract_test" "$build/svut" "$fixture" >"$out/$size/studio.log" 2>&1 || code=$?
    echo "$code" >"$out/$size/exit"
    echo "$size Qt xcb exit $code"
    grep 'wide-first-error-tail' "$out/$size/studio.log" || true
    tail -3 "$out/$size/studio.log" |cut -c1-175
    test "$code" -eq 0
done
