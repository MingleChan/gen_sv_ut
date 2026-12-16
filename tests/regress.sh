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
for arg in "$@"; do
  case "$arg" in
    +UT_BIN_FILE=*) bins=${arg#*=} ;;
  esac
done
case "$SCENARIO" in
 COVER)
   case "$bins" in
     log/regress_tc_a_1.bins) mask=3 ;;
     log/regress_tc_b_1.bins) mask=6 ;;
     *) exit 1 ;;
   esac
   printf "BEGIN 2\\nIN cp_x 4 %s\\nOUT cp_y 4 3\\nEND\\n" "$mask" >> "$bins"
   echo '  [COVERAGE SUMMARY] IN Sampled: 1 (50.00%) | OUT Sampled: 1 (50.00%)'
   echo '  [TB_TOP] SIMULATION PASS  | DUT: e' ;;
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
grep -q '总覆盖率 N/A' log/report.html
echo 'stale data' > log/regress_tc_a_1.bins
SCENARIO=COVER "${MAKE:-make}" regress UVS=true REGRESS_COV=0 REGRESS_TCS="tc_a tc_b" REGRESS_SEEDS=1
"${MAKE:-make}" report PYTHON=python
grep -q '总覆盖率 62.50%' log/report.html
grep -q 'IN 75.00% · OUT 50.00%' log/report.html
touch keep.sv
"${MAKE:-make}" clean
test -f keep.sv
echo "Regression status tests passed"
