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
    +covdir=*) db=${arg#*=} ;;
    +usdbfile=*) wave=${arg#*=} ;;
    +UT_BIN_FILE=*) bins=${arg#*=} ;;
  esac
done
pass_result() {
  printf '%s\n' '[SVUT_FIELD_V1] CH=default FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' \
    '[SVUT_FIELDS_END_V1] COUNT=1' '  [TB_TOP] SIMULATION PASS  | DUT: e | TIME: 100'
}
case "$SCENARIO" in
 COVER)
   case "$bins" in
     log/regress_tc_a_1.bins) mask=3 ;;
     log/regress_tc_b_1.bins) mask=6 ;;
     *) exit 1 ;;
   esac
   if [ -n "$db" ]; then
     tag=${bins#log/regress_}
     tag=${tag%.bins}
     test "$db" = "cov/$tag/uvs.cdb" && test -f "$db/base" || exit 2
     test "$wave" = "wave/wave_$tag.usdb" || exit 2
     echo "$tag" > "$wave"
     echo "$tag" > "$db/hit"
     # Neither job can finish until its peer has started.
     i=0
     while ! test -s cov/tc_a_1/uvs.cdb/hit || ! test -s cov/tc_b_1/uvs.cdb/hit; do
       i=$((i+1))
       test "$i" -lt 100 || exit 3
       sleep 0.05
     done
     if [ "$tag" = tc_a_1 ]; then sleep 0.2; fi
   fi
   printf "BEGIN 2\\nIN cp_x 4 %s\\nOUT cp_y 4 3\\nEND\\n" "$mask" >> "$bins"
   echo '  [COVERAGE SUMMARY] IN Sampled: 1 (50.00%) | OUT Sampled: 1 (50.00%)'
   pass_result ;;
 PASS) pass_result ;;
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
  # Keep the original all selector exercising the frozen Python helper.
  # Native E01 requires attribution to one explicit testcase.
  tc=all
  if [[ -n ${SVUT:-} ]]; then tc=tc_a; fi
  SCENARIO=$status "${MAKE:-make}" regress UVS=true REGRESS_COV=0 REGRESS_SEEDS=1 REGRESS_TCS="$tc" >/dev/null 2>&1 || rc=$?
  grep -q ": $status" log/regress_summary.log
  if [[ $status = PASS ]]; then test "$rc" = 0; else test "$rc" != 0; fi
done
"${MAKE:-make}" report PYTHON=python
grep -q TIMEOUT log/report.html
grep -q '总覆盖率 N/A' log/report.html
echo 'stale data' > log/regress_tc_a_1.bins
cat >mock_comp <<'EOF'
#!/bin/sh
mkdir -p cov/uvs.cdb
touch cov/uvs.cdb/base mock.db
echo compile >> compiles
EOF
chmod +x mock_comp
SCENARIO=COVER "${MAKE:-make}" regress UVS=./mock_comp REGRESS_COV=1 REGRESS_WAVE=1 \
    REGRESS_JOBS=2 REGRESS_TCS="tc_a tc_b" REGRESS_SEEDS="1 1"
test "$(wc -l < compiles)" -eq 1
test "$(awk '/SEED=/{print $1}' log/regress_summary.log | xargs)" = "tc_a tc_b"
for tag in tc_a_1 tc_b_1; do
  grep -qx "$tag" "wave/wave_$tag.usdb"
  grep -qx "$tag" "cov/$tag/uvs.cdb/hit"
done
"${MAKE:-make}" report PYTHON=python
grep -q '总覆盖率 62.50%' log/report.html
grep -q 'IN 75.00% · OUT 50.00%' log/report.html
# A stopped sweep must not report partial coverage as the full run.
sed -i 's/TASKS=2/TASKS=3/' log/regress_summary.log
"${MAKE:-make}" report PYTHON=python
grep -q '总覆盖率 N/A' log/report.html
if "${MAKE:-make}" regress REGRESS_JOBS=0 UVS=./mock_comp; then exit 1; fi
test "$(wc -l < compiles)" -eq 1
touch keep.sv
"${MAKE:-make}" clean
test -f keep.sv
echo "Regression status tests passed"
