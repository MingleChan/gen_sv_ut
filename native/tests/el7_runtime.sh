#!/usr/bin/env bash
# Run in a disposable CentOS 7 container with just the installed CLI and RTL.
set -eu
exe=$1
examples=$2
cd "$(mktemp -d)"
getconf GNU_LIBC_VERSION
rpm -q libstdc++
"$exe" --version
for rtl in "$examples"/*.sv; do
    ut=$(basename "$rtl" .sv)
    "$exe" -f "$rtl" -o "$ut" >generate.log
    test -s "$ut/tb/tb_top.sv" && test -s "$ut/.ut-state.json"
    "$exe" -f "$rtl" -o "$ut" --update >update.log
    grep -F "Written: 0 files" update.log
done
cp "$examples/increment.sv" dut.sv
"$exe" -f dut.sv -o old >old.log
rm_file=tb/env/dut_rm.sv
sed -i '/USER_CODE_BEGIN: rm0/a\        // custom model' "old/$rm_file"
source_sum=$(cksum "old/$rm_file")
"$exe" -f dut.sv -o ut >new.log
"$exe" migrate old ut >preview.log
grep -F "custom model" preview.log
if grep -F "custom model" "ut/$rm_file"; then exit 1; fi
"$exe" migrate old ut --apply >migrate.log
test "$source_sum" = "$(cksum "old/$rm_file")"
sed -i 's/] dout/] extra, dout/' dut.sv
"$exe" -f dut.sv -o ut --update --dry-run >diff.log
grep -F "[PORT] extra: None ->" diff.log
if grep -F "exp_txn.extra" "ut/$rm_file"; then exit 1; fi
"$exe" -f dut.sv -o ut --update >update.log
grep -F "custom model" "ut/$rm_file"
grep -F "exp_txn.extra" "ut/$rm_file"
printf '\n// outside block\n' >>"ut/$rm_file"
sed -i 's/extra, dout/another, dout/' dut.sv
if "$exe" -f dut.sv -o ut --update >conflict.log 2>&1; then exit 1; fi
grep -F "conflict" conflict.log
"$exe" -f dut.sv -o ut --force >force.log
grep -F "outside block" ut/.ut-backup-*/"$rm_file"
echo "CentOS 7 update and migration smoke checks passed"
"$exe" sync increment >doc.json
sed -i 's/"in_cond": ""/"in_cond": "in_valid"/' doc.json
"$exe" draft increment doc.json >draft.json
grep -F '"draft": true' draft.json
"$exe" patch increment >preview.log
grep -F "Preview: 1 SV files" preview.log
"$exe" patch increment --apply >patch.log
grep -F "vif.mon_cb.in_valid" increment/tb/env/dut_protocol.sv
"$exe" patch increment --apply >noop.log
grep -F "Written: 0 SV files" noop.log
echo "CentOS 7 workbench smoke checks passed"

# No Python or make required for this native-helper smoke test. Exercise
# actual GNU make separately in simulation_parity on the EL7 build image.
test ! -e increment/sim/uvs_tools.py
cd increment/sim
cat >fake-compiler <<'EOF'
#!/bin/sh
touch uvsim
chmod +x uvsim
EOF
cat >fake-make <<'EOF'
#!/bin/sh
tag=${3#TC=}_${4#SEED=}
echo '[TB_TOP] SIMULATION PASS  | DUT: increment' > "log/sim_$tag.log"
printf 'BEGIN 2\nIN pin 4 3\nOUT pout 4 3\nEND\n' > "log/regress_$tag.bins"
EOF
chmod +x fake-compiler fake-make
"$exe" uvs compile ./fake-compiler -filelist ../tb/tb.f
"$exe" uvs compile ./fake-compiler -filelist ../tb/tb.f | grep -F 'reusing uvsim'
# The marker-only fake worker is not formal verification. It still
# exercises the native process/log/coverage path on this old runtime.
rc=0
SVUT_SMOKE=1 "$exe" uvs regress ./fake-make log increment 2 "tc_a tc_b" "1 2" 0 0 100 "TEST_FAIL" || rc=$?
test "$rc" = 1
grep -F 'Total=4, PASS=0, SMOKE_PASS=0, UNCHECKED=4, FAIL=0, ERROR=0, TIMEOUT=0' log/regress_summary.log
grep -F '"accepted": false' log/regress_policy.json
grep -F '"policy": "strict"' log/regress_policy.json
"$exe" uvs report log
grep -q '50.00%' log/report.html
echo "CentOS 7 native simulation smoke checks passed"
