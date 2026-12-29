#!/usr/bin/env bash
# Configure the caller's matching Qt/Studio/iverilog runtime paths first.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${STUDIO:?exact studio executable}" "${UX_ROOT:?new scratch directory}" "${OBSERVER:?observer.so matching target Qt and C++ ABI}" "${FIXTURES:?path to native/tests/fixtures/on02}"
sc=${1:?scenario}; shift
export SVUT_UX_SCRATCH="$UX_ROOT"; export SVUT_UX_WORK="$UX_ROOT/$sc" SVUT_UX_OUT="$UX_ROOT/captures/$sc"
mkdir -p "$SVUT_UX_WORK" "$SVUT_UX_OUT"
if [[ -e $SVUT_UX_OUT/trace.jsonl ]]; then echo "Refusing to append another trial; use a fresh root" >&2; exit 2; fi
export HOME="$SVUT_UX_WORK/home" XDG_CONFIG_HOME="$SVUT_UX_WORK/config" XDG_DATA_HOME="$SVUT_UX_WORK/data" XDG_CACHE_HOME="$UX_ROOT/cache" XDG_RUNTIME_DIR="$UX_ROOT/runtime"
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
if [[ $sc == J2* ]]; then cp -r "$FIXTURES" "$SVUT_UX_WORK/fixture"; if [[ $sc == *fault ]]; then
    sed -i 's/sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum/sum/g' "$SVUT_UX_WORK/fixture/rtl/sat_add13.sv"
fi; fi
if [[ -n ${SVUT_F4:-} ]]; then
    export PATH="$SVUT_F4/bin:$(dirname "$STUDIO"):$PATH" XDG_DATA_HOME="$SVUT_F4/data" SVUT_QUALIFICATION=LIMITED SVUT_SMOKE=1
fi
export QT_QPA_PLATFORM="offscreen:configfile=$here/desktop.json" LD_PRELOAD="$OBSERVER" SVUT_UX_SCENARIO="$sc"
exec "$STUDIO" "$@"
