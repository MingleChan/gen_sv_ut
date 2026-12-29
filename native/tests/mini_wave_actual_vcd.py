"""Icarus emits real VCD and physical sample lines, not a hand-authored wave.
Controlled E03-format records are made from those actual sample times and
bit values for the UI/index contract; no commercial/formal claim."""
import argparse, hashlib, json, pathlib, re, subprocess
p=argparse.ArgumentParser()
p.add_argument("probe",type=pathlib.Path);p.add_argument("iverilog",type=pathlib.Path)
p.add_argument("vvp",type=pathlib.Path);p.add_argument("evidence",type=pathlib.Path)
a=p.parse_args();out=a.evidence.resolve();out.mkdir(parents=True,exist_ok=True)
def run(*cmd,label):
    r=subprocess.run(list(map(str,cmd)),cwd=out,text=True,capture_output=True,timeout=90)
    (out/(label+".log")).write_text("COMMAND "+str(list(map(str,cmd)))+"\n"+r.stdout+"\n"+r.stderr)
    assert r.returncode==0,(label,r.stdout,r.stderr);return r
regs="\n".join(f"reg sig{i:03d}=0;"for i in range(128))
changes="\n".join(f"sig{i:03d} <= 1'((tick+{i})%2);"for i in range(128))
source=chr(96)+"""timescale 1ns/1ps
module top;
reg clk=0, rst_n=0, req_valid=0, req_ready=1;
reg [3:0] bus=4'bx101;
integer tick=0;
"""+regs+"""
always #5 clk=~clk;
always @(negedge clk) begin
  if(tick>2) req_valid<=tick%2;
"""+changes+"""
end
always @(posedge clk) begin
  $display("CAPTURE tick=%0d ns=%0d sig=%b bus=%b",tick,$time,sig000,bus);
  tick=tick+1;
end
initial begin
  $dumpfile("actual.vcd");$dumpvars(0,top);
  #2 rst_n=1;
  #398 bus=4'bz100;
  #450 $finish;
end
endmodule
"""
sv=out/"actual.sv";sv.write_text(source)
run(a.iverilog.resolve(),"-g2012","-s","top","-o",out/"actual.vvp",sv,label="compile")
raw=run(a.vvp.resolve(),out/"actual.vvp",label="actual_run").stdout
rows=[];first=None
def row(seq,tick,ns,kind,actual,*,expected=None,mask=None,result="OK",channel="PIN",field="sig000",input_seq=None,beat=None):
    return dict(schema="svut.event.v2",run_id="actual-d10",task_id="tc_wave_00042",event_seq=seq,
        domain="clk",epoch=1,tick=tick,sim_time_fs=str(ns*1000000),sample_region="observed_fixture_edge",
        channel=channel,input_seq=input_seq,beat=beat,event=kind,field=field,width=len(actual),
        expected=expected,actual=actual,compare_mask=mask,result=result)
for m in re.finditer(r"CAPTURE tick=(\d+) ns=(\d+) sig=([01xz]) bus=([01xz]{4})",raw):
    tick,ns=map(int,m.group(1,2));sig,bus=m.group(3,4)
    assert ns==5+tick*10
    rows.append(row(len(rows)+1,tick,ns,"SAMPLE",sig))
    if tick==40:
        assert bus=="z100";first=len(rows)+1
        rows.append(row(first,tick,ns,"COMPARE",bus,expected="x101",mask="0111",result="DIFF",channel="ADD",field="bus",input_seq=7,beat=0))
assert first and len(rows)>=75
event=out/"actual-events.log";event.write_text("[SVUT_EVENTS_BEGIN_V2]\n"+"\n".join("[SVUT_EVENT_V2] "+json.dumps(r,separators=(",",":"))for r in rows)+f"\n[SVUT_EVENTS_END_V2] COUNT={len(rows)}\n")
wave=out/"actual.vcd";assert wave.exists() and wave.stat().st_size>0
(out/"actual-source.json").write_text(json.dumps({"scope":"Icarus actual physical VCD and observed sample transport only","first_seq":first,"run_id":"actual-d10","task_id":"tc_wave_00042","event_sha256":hashlib.sha256(event.read_bytes()).hexdigest(),"wave_sha256":hashlib.sha256(wave.read_bytes()).hexdigest()},indent=2))
print(run(a.probe.resolve(),"--actual-vcd",event,wave,label="real_vcd_projection").stdout)
