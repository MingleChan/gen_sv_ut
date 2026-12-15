#!/usr/bin/env bash
# Run in a disposable generated sim/ directory only, using a mock UVS process.
set -eu
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
cp templates/sim/Makefile.tpl "$root/Makefile"
cp templates/sim/uvs_tools.py.tpl "$root/uvs_tools.py"
cd "$root"
cat >uvsim <<'EOF'
#!/bin/sh
case "$SCENARIO" in
 PASS) echo '  [TB_TOP] SIMULATION PASS  | DUT: e' ;;
 UNCHECKED) echo '[TB_TOP] SIMULATION PASS (BYPASS_SCB UNCHECKED)' ;;
 TIMEOUT) echo 'WATCHDOG TIMEOUT'; exit 1 ;;
 ERROR) exit 0 ;;
 FAIL) echo '[TB_TOP] SIMULATION FAIL' ;;
esac > "$2"
EOF
chmod +x uvsim
for status in PASS FAIL UNCHECKED ERROR TIMEOUT; do
  mkdir -p log
  echo '[TB_TOP] SIMULATION PASS  |' > log/sim_all_1.log
  rc=0
  SCENARIO=$status "${MAKE:-make}" regress UVS=true REGRESS_COV=0 REGRESS_SEEDS=1 >/dev/null 2>&1 || rc=$?
  grep -q ": $status" log/regress_summary.log
  if [[ $status = PASS ]]; then test "$rc" = 0; else test "$rc" != 0; fi
done
"${MAKE:-make}" report PYTHON=python
grep -q TIMEOUT log/report.html
touch keep.sv
"${MAKE:-make}" clean
test -f keep.sv
echo "Regression status tests passed"
