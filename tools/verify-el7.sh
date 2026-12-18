#!/usr/bin/env bash
# Run from an extracted preview. No Python, network, or elevated privileges.
set -euo pipefail
cd "$(dirname "$0")"
case "${1:-}" in
    --gui|"") ;;
    *) echo "Usage: bash verify-el7.sh [--gui]" >&2; exit 2 ;;
esac
uname -smr
getconf GNU_LIBC_VERSION
rpm -q libstdc++
sha256sum --check --quiet SHA256SUMS
exe=$PWD/bin/gen_sv_ut
"$exe" --version
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
ut="$scratch/测试 project"
args=(-f "$PWD/examples/increment.sv" -o "$ut")
"$exe" "${args[@]}" --dry-run >"$scratch/preview"
test ! -e "$ut"
"$exe" "${args[@]}" >"$scratch/generated"
"$exe" "${args[@]}" --update >"$scratch/updated"
grep -F 'Written: 0 files' "$scratch/updated"
"$exe" sync "$ut" >"$scratch/doc.json"
test -s "$scratch/doc.json"
echo 'CLI passed'
if [[ "${1:-}" == --gui ]]; then
    : "${DISPLAY:?An X11 display is required for --gui}"
    export QT_QPA_PLATFORM=xcb
    for file in bin/gen_sv_ut_gui lib/*.so.* plugins/platforms/*.so; do
        report=$(LC_ALL=C ldd -r "$file" 2>&1) || { echo "$report" >&2; exit 1; }
        if grep -E 'not found|undefined symbol' <<<"$report"; then
            echo "Unresolved dependency in $file" >&2
            exit 1
        fi
    done
    "$exe" --gui --check-gui -o "$ut"
    echo 'X11 project load and render passed'
fi
