#!/bin/bash
# Build only the three tests that include ux04_keyboard_driver.hpp.
# Use the exact release implementation objects that generated the larger run.
set -euo pipefail
source /workspace/toolchain/env.sh
ulimit -c 0
cd /workspace/svut-key-test
q=/workspace/qa/wave4/keyboard-release
x=/workspace/build/chief-keyboard-release
test -z "$(git status --porcelain)"
test "$(git rev-parse HEAD)" = "$(cat "$q/subject")"
git rev-parse HEAD^ > "$q/base"
test "$(cat "$q/base")" = "$(cat "$q/../candidate5/subject")"
test "$(git diff --name-only HEAD^ HEAD)" = native/tests/ux04_keyboard_driver.hpp
git diff HEAD^ HEAD >"$q/driver.diff"
assets=(libsvut_{sim,core,desktop}.a CMakeFiles/svut_desktop_resources_1.dir/.qt/rcc/qrc_studio_icons_init.cpp.o svut svut-studio u02_screen_probe)
(cd "$B"; sha256sum "${assets[@]}") >"$q/assets.sha256"
for f in "${assets[@]}";do mkdir -p "$(dirname "$x/$f")"; cp -p "$B/$f" "$x/$f";done
(cd "$x";sha256sum -c "$q/assets.sha256")
for test in ux04_keyboard_contract ux04_bulk_contract on03_gui_policy_contract;do
    target=$test"_test"
    obj=CMakeFiles/$target.dir/native/tests/$test.cpp.o
    # Ninja's single-target commands keep the configured C++ flags and link line.
    (cd "$x";ninja -t commands -s "$obj" "$target") >"$q/$test.commands"
    test "$(wc -l <"$q/$test.commands")" = 2
    (cd "$x";nice -n10 bash -e "$q/$test.commands")
    test -x "$x/$target"
done
(cd "$x"; sha256sum *_test) > "$q/tests.sha256"
python3 -B tools/v3_qa/capture_ctest.py "$x" "$q/ctest" on03_gui_policy_contract ux04_bulk_contract ux04_keyboard_matrix --evidence-dir ux04-keyboard-evidence --evidence-dir on03-gui-policy-evidence --artifact SVUT_U02_SCREENSHOT_DIR=shots
python3 -IB - "$q/ctest/ux04-keyboard-evidence" <<'PY'
import sys
from pathlib import Path
sys.path.insert(0,'tools/v3_qa')
from check_ux04_results import verify_matrix
assert verify_matrix(Path(sys.argv[1]))==36
print("Secondary keyboard check: 36 profiles, 216 screenshots")
PY
