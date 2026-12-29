"""Prepare synthetic, noncommercial *inputs only*. No prior judgment/history is supplied.
The application runs make + a controlled Icarus adapter using the real RTL/bench.
"""
import pathlib,sys,shutil,subprocess,os
root=pathlib.Path(sys.argv[1]).resolve(); root.mkdir(parents=True,exist_ok=True)
assert not (root/'project').exists()
(root/'bin').mkdir(exist_ok=True)
(root/'increment.sv').write_text('''module increment(input logic clk,rst_n,in_valid,input logic [15:0] din,output logic [15:0] dout);
    assign dout=din+(din==16'd37 ? 16'd2 : 16'd1);
endmodule
''')
(root/'check.sv').write_text('''module check;
  logic clk=0,rst_n=1,in_valid=1;logic [15:0] din,dout;integer errors=0;
  increment dut(.*);always #1 clk=~clk;
  initial begin
    $dumpfile("observed.vcd");$dumpvars(0,check);
    for(integer i=0;i<50;i++) begin
      din=i; @(negedge clk);
      if(dout !== i+1) begin
        errors++;
        $display("[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=%0d CYCLE=%0d FIELD=dout EXP=0x%04h ACT=0x%04h",i+1,i+1,16'(i+1),dout);
        $display("[SCB MISMATCH][ch=ADD] RM txn_id=%0d out_seq=0 (matched)",i+1);
        $display("[SVUT_FAIL_V1] tc=tc_sanity seed=00041 ch=ADD epoch=0 sample=%0d out_seq=0",i+1);
        $display("[DIFF] dout | EXP: %0d | ACT: %0d",i+1,dout);
      end
    end
    $display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=50 CHECKED=50 MISSED=0 UNKNOWN=0 DIFF=%0d",errors);
    $display("[SVUT_FIELDS_END_V1] COUNT=1");
    if(errors) $display("[TB_TOP] SIMULATION FAIL"); else $display("[TB_TOP] SIMULATION PASS");
    $finish;
  end
endmodule
''')
# Adapter modeled after repository native/tests/hot_reverify.cpp, with a real 50-beat DUT
# and an independently programmed expected-value loop. Never claims a licensed backend.
(root/'bin/uvs').write_text('''#!/bin/sh
set -eu
base="$SVUT_F4"
"$UX_ICARUS" -g2012 -s check -o f4.vvp "$base/increment.sv" "$base/check.sv"
cat > uvsim <<'SIM'
#!/bin/sh
set -eu
log=; next=
for a do
 if [ "$next" = log ];then log=$a;next=;continue;fi
 case "$a" in -logfile) next=log;; esac
done
test -n "$log"; mkdir -p "$(dirname "$log")"
scratch=$(mktemp ./f4.XXXXXX)
trap 'rm -f "$scratch"' EXIT HUP INT TERM
cat > "$scratch" <<'PAYLOAD'
SIM
cat f4.vvp >> uvsim
cat >> uvsim <<'SIM'
PAYLOAD
"$UX_VVP" "$scratch" > "$log"
cat "$log"
SIM
chmod +x uvsim
''')
(root/'bin/uvs').chmod(0o755)
subprocess.run([sys.argv[2],"project-ir","create",str(root/'increment.sv'),str(root/'project'),"-m","increment",
                "--clk","clk","--rst","rst_n","--rst_pol","low"],check=True)
