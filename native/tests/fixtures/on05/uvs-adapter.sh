#!/bin/sh
# Test-only Make transport. The generated executable embeds the compiled
# physical Icarus image. Never used as proof of a commercial tool or license.
set -eu
base=$(cd ../.. && pwd)
step=$(cat "$base/step")
printf 'compile %s\n' "$step" >> "$base/trace"
"$F4_IVERILOG" -g2012 -s check -Pcheck.STEP="$step" -o f4.vvp "$base/increment.sv" "$base/check.sv"
cat > uvsim <<'SIM'
#!/bin/sh
set -eu
base=$(cd ../.. && pwd)
take= log= seed= tc= txn=
for arg do
    if [ "$take" = log ]; then log=$arg; take=; continue; fi
    if [ "$take" = seed ]; then seed=$arg; take=; continue; fi
    case "$arg" in
        -logfile) take=log;;
        -fixed_seed) take=seed;;
        +TC=*) tc=${arg#*=};;
        +TXN_NUM=*) txn=${arg#*=};;
    esac
done
test -n "$SVUT_EVENT_RUN"
test "$tc" = tc_sanity
test "$txn" = 50
case "$seed" in 00041|00057) ;; *) exit 8;; esac
task=$tc"_"$seed
test "$log" = "log/run-$SVUT_EVENT_RUN/sim_$task.log"
step=$(cat "$base/step")
kind=$(cat "$base/kind")
printf 'sim %s %s %s %s %s %s\n' "$step" "$tc" "$seed" "$txn" "$SVUT_EVENT_RUN" "$kind" >> "$base/trace"
mkdir -p "log/run-$SVUT_EVENT_RUN" "wave/run-$SVUT_EVENT_RUN"
scratch=$(mktemp ./f4-image.XXXXXX)
trap 'rm -f "$scratch"' EXIT HUP INT TERM
cat > "$scratch" <<'SVUT_PHYSICAL_VVP'
SIM
cat f4.vvp >> uvsim
cat >> uvsim <<'SIM'
SVUT_PHYSICAL_VVP
set -- "+EVENT_RUN=$SVUT_EVENT_RUN" "+EVENT_TASK=$task" "+GOLDEN_STEP=$step"
wave="+VCD_PATH=wave/run-$SVUT_EVENT_RUN/wave_$task.vcd"
case "$kind" in
    small) set -- "$@" "$wave";;
    large) set -- "$@" "$wave" +LARGE;;
    none) ;;
    watchdog) set -- "$@" +WATCHDOG;;
    cancel)
        # Stream the actual simulator's first comparison to Make and write
        # the same bytes to the scoped log before the user interrupts it.
        "$F4_VVP" -n -i -l "$log" "$scratch" "$@" +CANCEL_AFTER_FIRST
        exit 0;;
    *) exit 9;;
esac
"$F4_VVP" "$scratch" "$@" > "$log"
cat "$log"
SIM
chmod +x uvsim
