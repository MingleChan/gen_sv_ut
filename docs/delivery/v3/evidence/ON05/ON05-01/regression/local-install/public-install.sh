#!/bin/bash
set -euo pipefail
build=$(realpath "$1")
d=$(realpath -m "$2")
test ! -e "$d"
mkdir -p "$d"/{home,logs,config,runtime,cache,data}
chmod 700 "$d/runtime"
git rev-parse HEAD >"$d/logs/subject"
git status --short >"$d/logs/status"
cmake --install "$build" --prefix "$d/apps" >"$d/logs/install.log" 2>&1
export HOME="$d/home" XDG_RUNTIME_DIR="$d/runtime" XDG_CACHE_HOME="$d/cache" XDG_CONFIG_HOME="$d/config" XDG_DATA_HOME="$d/data"
cd "$d"
sha256sum apps/bin/svut* >logs/installed.sha256
apps/bin/svut --version |tee logs/version.log
apps/bin/svut blueprint list >logs/catalog.json
ls -lh apps/bin
head -c 320 logs/catalog.json
echo
s=0
QT_QPA_PLATFORM=xcb xvfb-run -a -s '-screen 0 1280x760x24 -dpi 96' apps/bin/svut --gui --check-gui >logs/start.log 2>&1 || s=$?
echo "$s" >logs/start.exit
tail -4 logs/start.log |cut -c1-180
exit "$s"
