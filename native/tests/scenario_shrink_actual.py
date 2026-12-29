"""R04 real generated S13/P08 monitor + F06 / E03, 50 concrete authored slots.
Baseline truly fails, candidates executed by independent real DUT, never a
planner-only fake oracle. Exact immutable source and bounded retries.
"""
import argparse
import json
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path
from p08_protocol import config,invoke
from p08_class import bench,replace

DUT="""module elastic_pipe(input logic clk,rst_n,req_valid,
output logic req_ready,input logic [7:0] req_data,output logic rsp_valid,
input logic rsp_ready,output logic [7:0] rsp_data,input logic unused);
logic configured,dependency,guard_seen;
assign req_ready=(!rsp_valid||rsp_ready)&&!(req_valid&&req_data==8'he7&&!guard_seen);
always_ff @(posedge clk or negedge rst_n)begin
 if(!rst_n)begin configured<=0;dependency<=0;guard_seen<=0;rsp_valid<=0;rsp_data<=0;end
 else begin
  if(unused)configured<=1;
  if(rsp_valid&&rsp_ready)rsp_valid<=0;
  if(req_valid&&req_ready)begin
   if(req_data==8'h3c)dependency<=1;
   if(req_data==8'h66)guard_seen<=1;
   rsp_valid<=1;
   if(configured&&dependency&&req_data==8'ha5)rsp_data<=req_data^($test$plusargs("OTHER_BIT")?8'h04:8'h01);
   else if(req_data==8'hd1)rsp_data<=req_data^8'h02;
   else rsp_data<=req_data;
  end
 end
end
endmodule
"""
def wrapper():
    h=bench(False)
    h=h.replace('if(!$value$plusargs("CASE=%s",scenario))$fatal(1,"Missing CASE");',
                'if(!$value$plusargs("CASE=%s",scenario))scenario="r04_replay";')
    h=h.replace('        if(scenario=="request_unstable") begin',
                '        if(scenario=="r04_replay")pins.s13_run_plusargs();\n        else if(scenario=="request_unstable")begin')
    return h

def rows():
    # 4 protected actual slots, 46 separately reconstructable transactions.
    items=[i%31+1 for i in range(46)]
    items[3]=0x3c;items[8]=0x66;items[24]=0xa5;items[33]=0xe7;items[40]=0xd1
    return ["reset=1 active=0","active=0","active=0 pin.unused=1 pin.rsp_ready=1","active=0 pin.rsp_ready=1"]+[
        f"wait=1 pin.req_valid=1 pin.req_data={'rand' if i in (0,1) else f'0x{x:02x}'} pin.rsp_ready=1"
        for i,x in enumerate(items)],items

def make_plan(layout,items,only_guard=False):
    fragments=[dict(id="init",first=0,last=3,protected=True,requires=[],reason="power-on reset, recovery, configuration")]
    for i,v in enumerate(items):
        name="dependency" if v==0x3c else "guard" if v==0x66 else "target" if v==0xa5 else "trap" if v==0xe7 else "decoy" if v==0xd1 else f"txn{i}"
        # A target candidate must keep the explicitly reviewed dependency.
        requires=["init"]+(["dependency"]if name=="target"else [])
        protected=only_guard and name!="guard"
        fragments.append(dict(id=name,first=i+4,last=i+4,protected=protected,requires=requires,reason="protected by timeout fixture"if protected else "complete bounded untagged request"))
    return dict(schema="svut.scenario.shrink.plan.v1",layout_sha256=layout["layout_sha256"],fragments=fragments)

def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument("cli",type=Path);ap.add_argument("verilator",type=Path)
    ap.add_argument("--evidence",type=Path,required=True);a=ap.parse_args()
    cli=a.cli.resolve();verilator=a.verilator.resolve();base=a.evidence.resolve();base.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="r04-",dir=base));print("R04 evidence",work,flush=True)
    rtl=work/"dut.sv";rtl.write_text(DUT);decl=work/"p08.json";decl.write_text(json.dumps(config(False)))
    project=work/"project";invoke([cli,"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--elastic",decl],work)
    source,items=rows();assert len(source)==50
    stim=work/"original.stim";stim.write_text("\n".join(source)+"\n")
    bundle=work/"original";layout=json.loads(invoke([cli,"scenario",stim,"--project",project,"--seed","00042","-o",bundle],work).stdout)
    assert layout["total_cycles"]==50
    plan=work/"plan.json";plan.write_text(json.dumps(make_plan(layout,items)))
    # The genuine old-product red must reach the missing CLI route (not wait
    # for a simulator build that cannot implement R04).
    usage=invoke([cli,"scenario","shrink",project,bundle,"--plan",plan,"--output",work/"missing_backend_probe","--attempts","2","--seconds","2"],work,False)
    assert "scenario INPUT" not in usage.stderr and "unknown option" not in usage.stderr and "Unexpected argument" not in usage.stderr,usage.stderr
    assert not (work/"missing_backend_probe").exists()
    root=Path(__file__).resolve().parents[2]
    lint=invoke([sys.executable,"-B",root/"benchmarks/lint.py"],project/"sim");(work/"L0.log").write_text(lint.stdout+lint.stderr)
    env=project/"tb/env";copy=work/"env";shutil.copytree(env,copy)
    replace(copy/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
    replace(copy/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
    replace(copy/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
    replace(copy/"dut_driver.sv","            #0;","            #1ps;",1)
    rm=copy/"dut_rm.sv";raw=rm.read_text();start=raw.index("// USER_CODE_BEGIN: rm0");end=raw.index("// USER_CODE_END: rm0",start)
    rm.write_text(raw[:start]+"// USER_CODE_BEGIN: rm0\n        exp_txn.rsp_data = in_txn.req_data;\n        exp_txn.check_rsp_data = 1'b1;\n        "+raw[end:])
    h=work/"bench.sv";h.write_text(wrapper());obj=work/"obj"
    r=invoke([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20","-j","1",
          "--top-module","p08_dynamic","--Mdir",obj,"-I"+str(copy),rtl,h],work,timeout=420)
    (work/"build.log").write_text(r.stdout+r.stderr);binary=obj/"Vp08_dynamic"
    original={f.name:f.read_bytes()for f in bundle.iterdir()if f.is_file()}
    for label,mutator in (("reset",lambda p:p["fragments"][0].update(protected=False)),
                          ("scope",lambda p:p.update(layout_sha256="0"*64)),
                          ("dependency",lambda p:p["fragments"][1].update(requires=["target"]))):
        bad=make_plan(layout,items);mutator(bad);path=work/(label+"_bad_plan.json");path.write_text(json.dumps(bad))
        invalid=work/(label+"_invalid")
        invoke([cli,"scenario","shrink",project,bundle,"--plan",path,"--output",invalid,"--attempts","2","--seconds","5","--sim",binary],work,False)
        assert not invalid.exists()
    def shrink(name,p=plan,attempts=80,seconds=180,sim=binary,ok=True,proj=project,scene=bundle):
        output=work/name
        r=invoke([cli,"scenario","shrink",proj,scene,"--plan",p,"--output",output,"--attempts",str(attempts),"--seconds",str(seconds),"--sim",sim],work,ok,timeout=210)
        report=json.loads((output/"report.json").read_text())
        assert report["seed"]=="00042" and report["formal_signoff"] is False
        assert report["budget"]["attempts_used"]<=attempts
        for attempt in report["attempts"]:
            assert (output/attempt["bundle"]/"scenario.memh").is_file()
            if attempt.get("capture_file"):assert (output/attempt["capture_file"]).is_file()
        return report,output

    j,out=shrink("shrunk")
    assert j["status"]=="DONE" and j["local_minimal"] and j["best_rows"]<50,j
    sig=j["baseline_signature"];assert sig["field"]=="rsp_data" and sig["result"]=="DIFF" and sig["relative_ticks"]==1 and sig["beat"]==0,sig
    assert j["best"]["signature"]==sig and len(j["best"]["confirmed_attempts"])>=2
    kept=j["best"]["kept_rows"];assert kept[:4]==[0,1,2,3] and 3+4 in kept and 24+4 in kept
    assert any(x["reason"]=="NO_RECONSTRUCTABLE_REQUEST" for x in j["blocked_single_deletions"]),j
    rawRows=(bundle/"scenario.memh").read_bytes().splitlines(keepends=True)
    assert (out/j["best"]["bundle"]/"scenario.memh").read_bytes()==b"".join(rawRows[i]for i in kept)
    # Removing only the FIRST random request must retain the second concrete
    # word verbatim, not re-evaluate its identical "rand" source token.
    random_plan=make_plan(layout,items)
    for fragment in random_plan["fragments"]:
        if fragment["id"]!="txn0":fragment["protected"]=True
    random_file=work/"random_plan.json";random_file.write_text(json.dumps(random_plan))
    random_result,random_out=shrink("rand_preservation",p=random_file,attempts=8)
    kept_random=random_result["best"]["kept_rows"]
    assert random_result["best_rows"]==49 and 4 not in kept_random and 5 in kept_random,random_result
    assert (random_out/random_result["best"]["bundle"]/"scenario.memh").read_bytes()==b"".join(rawRows[i]for i in kept_random)
    assert any(a.get("absolute_tick")!=j["baseline_absolute_tick"] and a.get("signature")==sig for a in j["attempts"] if a["status"]=="TARGET_MATCH"),j
    # Force the competing physical mismatch independently of ddmin's chosen
    # partition order: only the original target can be removed, leaving a
    # true decoy comparison fault in the same field but different bit value.
    competing=make_plan(layout,items)
    for fragment in competing["fragments"]:
        if fragment["id"]!="target":fragment["protected"]=True
    decoy=work/"decoy_plan.json";decoy.write_text(json.dumps(competing))
    comp,_=shrink("decoy_refusal",p=decoy,attempts=8)
    assert comp["best_rows"]==50 and comp["local_minimal"] and any(a["status"]=="OTHER_FAILURE" and a["signature"]!=sig for a in comp["attempts"]),comp
    j,out=shrink("budget",attempts=2)
    assert j["status"]=="BUDGET_EXHAUSTED" and j["best_rows"]==50 and not j["local_minimal"],j
    # Real bounded subprocess on the third invocation. The two baseline
    # executions still run the real independent DUT; the sleep is an actual
    # tool hang and cannot consume the remainder of an unbounded job.
    hung=work/"hung";counter=work/"hung_counter";pid=work/"hung_pid"
    hung.write_text(fr"""#!{sys.executable}
import os,sys,time,subprocess
from pathlib import Path
c=Path({str(counter)!r});n=int(c.read_text())+1 if c.exists() else 1;c.write_text(str(n))
if n==3:
 Path({str(pid)!r}).write_text(str(os.getpid()))
 print("R04 actual process hang",flush=True)
 time.sleep(30)
p=subprocess.run([{str(binary)!r},*sys.argv[1:]],text=True,capture_output=True)
sys.stdout.write(p.stdout);sys.stderr.write(p.stderr);sys.exit(p.returncode)
""");hung.chmod(0o755)
    j,out=shrink("wall_budget",sim=hung,seconds=4)
    assert j["status"]=="BUDGET_EXHAUSTED" and j["best_rows"]==50 and not j["local_minimal"] and j["budget"]["elapsed_ms"]<12000,j
    assert int(counter.read_text())==3 and any(a["status"]=="TIMEOUT"for a in j["attempts"]),j
    if os.name=="posix":
        try:os.kill(int(pid.read_text()),0)
        except ProcessLookupError:pass
        else:raise AssertionError("actual timed-out subprocess was left running")
    guard=work/"guard_only.json";guard.write_text(json.dumps(make_plan(layout,items,True)))
    j,out=shrink("timeout",p=guard,attempts=8)
    assert j["best_rows"]==50 and not j["local_minimal"] and any(x["status"]=="TIMEOUT"for x in j["attempts"]),j
    # Real original simulator executed normally but one known input source
    # changes after the second baseline. No subsequent candidate is launched.
    drift_project=work/"drift_project";shutil.copytree(project,drift_project)
    drift=work/"drift";counter=work/"drift_counter"
    drift.write_text(fr"""#!{sys.executable}
import sys,subprocess
from pathlib import Path
c=Path({str(counter)!r});n=int(c.read_text())+1 if c.exists() else 1;c.write_text(str(n))
p=subprocess.run([{str(binary)!r},*sys.argv[1:]],text=True,capture_output=True)
if n==3:
 f=Path({str(drift_project/"svut.project.json")!r});f.write_text(f.read_text()+" ")
sys.stdout.write(p.stdout);sys.stderr.write(p.stderr);sys.exit(p.returncode)
""");drift.chmod(0o755)
    j,out=shrink("drift_result",sim=drift,proj=drift_project,ok=False)
    assert j["status"]=="STALE" and j["best_rows"]==50 and not j["local_minimal"] and int(counter.read_text())==3,j
    # Same real DUT, alternate the sentinel bit fault on the second run.
    flaky=work/"flaky";counter=work/"flaky_counter"
    flaky.write_text(fr"""#!{sys.executable}
import sys,subprocess
from pathlib import Path
c=Path({str(counter)!r});n=int(c.read_text())+1 if c.exists() else 1;c.write_text(str(n))
p=subprocess.run([{str(binary)!r},*sys.argv[1:],*(["+OTHER_BIT"] if n%2==0 else [])],text=True,capture_output=True)
sys.stdout.write(p.stdout);sys.stderr.write(p.stderr);sys.exit(p.returncode)
""");flaky.chmod(0o755)
    j,out=shrink("flaky_result",sim=flaky,ok=False)
    assert j["status"]=="BASELINE_UNVERIFIED" and not j["local_minimal"] and int(counter.read_text())==2,j
    no_e03=work/"no_e03"
    no_e03.write_text(fr"""#!{sys.executable}
import sys,subprocess
p=subprocess.run([{str(binary)!r},*sys.argv[1:]],text=True,capture_output=True)
sys.stdout.write('\n'.join(l for l in p.stdout.splitlines() if not l.startswith(('[SVUT_EVENTS_','[SVUT_EVENT_V2]')))+'\n');sys.stderr.write(p.stderr);sys.exit(p.returncode)
""");no_e03.chmod(0o755)
    j,out=shrink("unknown",sim=no_e03,ok=False);assert j["status"]=="BASELINE_UNVERIFIED" and not j["local_minimal"],j
    assert {f.name:f.read_bytes()for f in bundle.iterdir()if f.is_file()}==original
    # Publish one private test-fixture pointer for the actual GUI workflow
    # test; no production feature reads this callback or launches a fake CLI.
    pointer=base/"current.json"
    staged=base/("current-"+work.name+".tmp")
    staged.write_text(json.dumps({"project":str(project),"bundle":str(bundle),"plan":str(plan),"simulator":str(binary),
        "report":str(work/"shrunk"/"report.json")}))
    staged.replace(pointer)
    print("R04 actual 50-slot shrink, exact signature and identity, budget/timeout/drift/flaky/unverified passed",flush=True)
if __name__=="__main__":main()
