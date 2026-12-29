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
set -eu
# Validate the actual native worker contract instead of relying on argv
# positions or silently writing to a fixed, possibly different log folder.
tc= seed= log_dir= ran_sim=0 bins= txns=
for arg do
    case "$arg" in
        sim) ran_sim=1;;
        TC=*) tc=${arg#TC=};;
        SEED=*) seed=${arg#SEED=};;
        LOG_DIR=*) log_dir=${arg#LOG_DIR=};;
        REGRESS_BINS=*) bins=${arg#REGRESS_BINS=};;
        TXN_NUM=*) txns=${arg#TXN_NUM=};;
    esac
done
test "$ran_sim" = 1
test "$log_dir" = log
test "$bins" = 1
test "$txns" = 100
case "$tc" in tc_a|tc_b) ;; *) exit 11;; esac
case "$seed" in 1|2) ;; *) exit 12;; esac
test "${SVUT_SMOKE:-missing}" = 0
test "${SVUT_REGRESS_POLICY:-missing}" = strict
tag=${tc}_${seed}
# A syntactically valid bare terminal marker deliberately has NO field or
# obligation checks. Do not invent DUT/TIME evidence in this process fixture.
# The old truncated 'PASS | DUT: increment' is malformed, not UNCHECKED.
printf '%s\n' '[TB_TOP] SIMULATION PASS' > "$log_dir/sim_$tag.log"
printf 'BEGIN 2\nIN pin 4 3\nOUT pout 4 3\nEND\n' > "$log_dir/regress_$tag.bins"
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
for tc in tc_a tc_b; do
    for seed in 1 2; do
        tag=${tc}_${seed}
        grep -Fx '[TB_TOP] SIMULATION PASS' "log/sim_$tag.log"
        test -s "log/regress_$tag.bins"
        grep -qF '"execution":"SUCCESS"' "log/judgment_$tag.json"
        grep -qF '"audit":"UNVERIFIED"' "log/judgment_$tag.json"
        grep -qF '"status":"UNCHECKED"' "log/judgment_$tag.json"
        grep -qF '"formal_pass":false' "log/judgment_$tag.json"
        grep -qF '"smoke_pass":false' "log/judgment_$tag.json"
    done
done
# Preserve the stricter E01 negative: an incomplete terminal suffix must
# still be an ERROR, never misreported as a syntactically valid marker.
printf '%s\n' '[TB_TOP] SIMULATION PASS  | DUT: increment' > malformed-terminal.log
rc=0
"$exe" audit malformed-terminal.log --json > malformed-terminal.json || rc=$?
test "$rc" = 1
grep -F '"audit":"INVALID"' malformed-terminal.json
grep -F '"status":"ERROR"' malformed-terminal.json
"$exe" uvs report log
grep -q '50.00%' log/report.html
echo "CentOS 7 native simulation smoke checks passed"
