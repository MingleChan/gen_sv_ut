"""Icarus exercises exact generated four-state predicates, not full class TB."""
import argparse
import re
from pathlib import Path
import tempfile
from p08_protocol import project,invoke
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("cli",type=Path)
    args=ap.parse_args()
    with tempfile.TemporaryDirectory(prefix="svut-p08-xz-") as tmp:
        work=Path(tmp);_,dest,_=project(args.cli.resolve(),work,False)
        monitor=(dest/"tb/env/dut_monitor.sv").read_text()
        accept=re.search(r"accepted=sample\.req_valid === 1'b1 && sample\.req_ready === 1'b1;",monitor)
        consume=re.search(r"consumed=sample\.rsp_valid === 1'b1 && sample\.rsp_ready === 1'b1;",monitor)
        assert accept and consume
        for sig in ("req_valid","req_ready","rsp_valid","rsp_ready"):
            assert f"$isunknown(sample.{sig})" in monitor
        source=f"""module generated_wire_predicates;
typedef struct packed {{logic req_valid,req_ready,rsp_valid,rsp_ready;}} sample_t;
sample_t sample;
bit accepted,consumed;
logic vals[0:3];
integer fires=0,unknowns=0;
initial begin
 vals[0]=0;vals[1]=1;vals[2]=1'bx;vals[3]=1'bz;
 for(integer a=0;a<4;a++)for(integer b=0;b<4;b++)begin
   sample.req_valid=vals[a];sample.req_ready=vals[b];
   sample.rsp_valid=vals[a];sample.rsp_ready=vals[b];
   {accept[0]} {consume[0]}
   if(accepted!==(a==1&&b==1)||consumed!==accepted)$fatal(1,"Invalid handshake");
   if(accepted)fires++;
   if($isunknown(sample.req_valid)||$isunknown(sample.req_ready))unknowns++;
 end
 if(fires!=1||unknowns!=12)$fatal(1,"bad four-state predicate counts");
 $display("P08 exact generated predicates: 16 true wire combinations, 1 accept/consume, 12 unknown control");
 $finish;
end
endmodule
"""
        file=work/"predicates.sv";file.write_text(source)
        invoke(["iverilog","-g2012","-s","generated_wire_predicates","-o",work/"predicates",file],work)
        print(invoke(["vvp",work/"predicates"],work).stdout.strip())
        print("L1 isolated four-state signal predicates only; full physical class TB and SVA require commercial backend.")
if __name__=="__main__":main()
