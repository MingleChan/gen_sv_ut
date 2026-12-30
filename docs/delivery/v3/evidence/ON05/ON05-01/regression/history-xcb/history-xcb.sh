#!/usr/bin/env bash
set -euo pipefail
build=$(realpath "$1")
out=$(realpath -m "$2")
repo=$(git rev-parse --show-toplevel)
test ! -e "$out"
mkdir -p "$out"/{home,config,runtime,cache,data,shots}
chmod 700 "$out/runtime"
git rev-parse HEAD > "$out/subject"
git status --short > "$out/status"
export HOME="$out/home" XDG_RUNTIME_DIR="$out/runtime" XDG_CACHE_HOME="$out/cache" XDG_DATA_HOME="$out/data" XDG_CONFIG_HOME="$out/config"
export SVUT_HISTORY_UI_SHOTS="$out/shots" QT_QPA_PLATFORM=xcb
cd "$out"
sha256sum "$build/run_history_ui_test" "$build/svut" "$repo/examples/demo_alu.sv" > inputs.sha256
s=0
timeout 50s xvfb-run -a -s '-screen 0 1920x1080x24 -dpi 96' "$build/run_history_ui_test" "$build/svut" "$repo/examples/demo_alu.sv" >test.log 2>&1 || s=$?
echo "$s" > test.exit
grep '^history-' test.log || true
tail -n 5 test.log |cut -c1-155
exit "$s"
