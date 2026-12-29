"""S07 actual canonical lanes, shared physical P08 monitor and S05 VM.
Independent DUT wire trace + E03, resource transcript, no plan-only counts.
"""
import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from p08_protocol import config,invoke
from p08_class import replace,rows
from scenario_events_test import source,wrapper

POSITIVE="""events=1 budget=120
resource name=slot capacity=1
set pin.rsp_ready=1
delay ticks=1
override accept=5 pin.req_data=0xa5
cover accept=5
cover complete=5
parallel
lane name=req
acquire resource=slot units=1 timeout=16
repeat count=2
send timeout=8 pin.req_data=rand
end
release resource=slot units=1
repeat count=2
repeat count=2
send timeout=8 pin.req_data=rand
end
end
await complete=6 timeout=32
lane name=ready
acquire resource=slot units=1 timeout=16
delay ticks=1
release resource=slot units=1
await complete=4 timeout=32
set pin.rsp_ready=0
delay ticks=6
set pin.rsp_ready=1
delay ticks=1
await complete=6 timeout=32
join
"""
DEADLOCK="""events=1 budget=40
resource name=a capacity=1
resource name=b capacity=1
set pin.rsp_ready=1
send timeout=8 pin.req_data=7
await complete=1 timeout=8
parallel
lane name=req
acquire resource=a units=1 timeout=8
delay ticks=1
acquire resource=b units=1 timeout=8
release resource=b units=1
release resource=a units=1
send timeout=8 pin.req_data=8
lane name=side
acquire resource=b units=1 timeout=8
delay ticks=1
acquire resource=a units=1 timeout=8
release resource=a units=1
release resource=b units=1
delay ticks=1
join
"""
RESOURCE_TIMEOUT="""events=1 budget=40
resource name=slot capacity=1
set pin.rsp_ready=1
send timeout=8 pin.req_data=7
await complete=1 timeout=8
parallel
lane name=holder
acquire resource=slot units=1 timeout=8
delay ticks=8
release resource=slot units=1
lane name=waiter
acquire resource=slot units=1 timeout=2
delay ticks=1
release resource=slot units=1
join
"""
BUDGET="""events=1 budget=3
set pin.rsp_ready=1
send timeout=8 pin.req_data=7
await complete=1 timeout=8
parallel
lane name=req
delay ticks=12
lane name=side
set pin.unused=1
delay ticks=12
join
"""
CONFLICT="""events=1 budget=40
set pin.rsp_ready=1
send timeout=8 pin.req_data=7
parallel
lane name=left
set pin.rsp_ready=0
delay ticks=2
lane name=right
set pin.rsp_ready=1
delay ticks=2
join
"""
def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument("cli",type=Path);ap.add_argument("verilator",type=Path)
    ap.add_argument("--evidence",type=Path,required=True);a=ap.parse_args()
    cli=a.cli.resolve();verilator=a.verilator.resolve();base=a.evidence.resolve();base.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="s07-",dir=base));print("S07 evidence",work,flush=True)
    rtlPath=work/"dut.sv";rtlPath.write_text(source())
    decl=work/"p08.json";decl.write_text(json.dumps(config(False)))
    project=work/"project"
    invoke([cli,"project-ir","create",rtlPath,project,"--clk","clk","--rst","rst_n","--elastic",decl],work)
    def compile_plan(name,stim,ok=True):
        p=work/(name+".stim");p.write_text(stim);dest=work/name
        r=invoke([cli,"scenario",p,"--project",project,"--seed","00042","-o",dest],work,ok)
        if not ok:
            assert not dest.exists();return r.stderr
        layout=json.loads(r.stdout);assert layout["schema_minor"]==1 and layout["program"]["parallel"] is True
        return dest,layout
    # Intentional test-first old S05 red at real CLI compilation.
    bundle,layout=compile_plan("parallel",POSITIVE)
    assert layout["program"]["planned_sends"]==6
    dead,_=compile_plan("deadlock",DEADLOCK)
    budget,_=compile_plan("budget",BUDGET)
    locked,_=compile_plan("resource_timeout",RESOURCE_TIMEOUT)
    error=compile_plan("conflict",CONFLICT,False)
    assert "line 9, column 5" in error and "line 6, column 5" in error and "rsp_ready" in error,error
    compile_plan("bad_release",DEADLOCK.replace("release resource=b units=1","release resource=b units=2",1),False)
    compile_plan("bad_repeat",POSITIVE.replace("repeat count=2","repeat count=65536",1),False)
    compile_plan("bad_lane",POSITIVE.replace("lane name=ready","lane name=req"),False)
    root=Path(__file__).resolve().parents[2]
    lint=invoke([sys.executable,"-B",root/"benchmarks/lint.py"],project/"sim")
    (work/"L0.log").write_text(lint.stdout+lint.stderr)
    env=project/"tb/env";copy=work/"env";shutil.copytree(env,copy)
    replace(copy/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
    replace(copy/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
    replace(copy/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
    replace(copy/"dut_driver.sv","            #0;","            #1ps;",1)
    rm=copy/"dut_rm.sv";raw=rm.read_text();start=raw.index("// USER_CODE_BEGIN: rm0");end=raw.index("// USER_CODE_END: rm0",start)
    rm.write_text(raw[:start]+"// USER_CODE_BEGIN: rm0\n        exp_txn.rsp_data = in_txn.req_data;\n        exp_txn.check_rsp_data = 1'b1;\n        "+raw[end:])
    h=wrapper(False).replace('if(pins.rsp_valid&&pins.rsp_ready)$display', 'if(pins.rsp_valid)$display("[S07_WIRE_RSP] T=%0d R=%0d D=%02h",wire_tick,pins.rsp_ready,pins.rsp_data);\n      if(pins.rsp_valid&&pins.rsp_ready)$display')
    harness=work/"bench.sv";harness.write_text(h);obj=work/"obj"
    result=invoke([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20","-j","1",
        "--top-module","p08_dynamic","--Mdir",obj,"-I"+str(copy),rtlPath,harness],work,timeout=420)
    (work/"build.log").write_text(result.stdout+result.stderr);binary=obj/"Vp08_dynamic"
    def run(name,b,success=True,sim=binary):
        receipt=work/(name+".json")
        invoke([cli,"scenario","run",project,b,"--sim",sim,"--audit",receipt],work,success,timeout=110)
        result=json.loads(receipt.read_text());raw=(work/(name+".json.s05.log")).read_text()
        assert result["scenario_seed"]=="00042" and result["judgment"]["formal_pass"] is False
        return result,raw
    j,log=run("normal",bundle)
    assert j["schedule"]["status"]=="COMPLETE" and j["schedule"]["prefix_verified"]
    assert (j["schedule"]["drive"],j["schedule"]["accept"],j["schedule"]["complete"])==(6,6,6)
    detached=subprocess.run([str(cli),"audit",str(work/"normal.json.s05.log"),"--json"],cwd=work,text=True,capture_output=True)
    detached_result=json.loads(detached.stdout)
    assert detached_result["verdict"]=="COMPLETE" and detached_result["judgment"]["qualification"]=="LIMITED" and not detached_result["judgment"]["formal_pass"],detached_result
    req=[(int(t),int(r),int(d,16))for t,r,d in re.findall(r"\[S05_WIRE_REQ\] T=(\d+) R=(\d+) D=([0-9a-f]+)",log)]
    rsp=[(int(t),int(r),int(d,16))for t,r,d in re.findall(r"\[S07_WIRE_RSP\] T=(\d+) R=(\d+) D=([0-9a-f]+)",log)]
    acc=[(t,d)for t,r,d in req if r];t5=acc[4][0]
    assert acc[4][1]==0xa5 and [(t,r,d)for t,r,d in req if t5-3<=t<=t5]==[(t5-3,0,0xa5),(t5-2,0,0xa5),(t5-1,0,0xa5),(t5,1,0xa5)],req
    assert any(r==0 and d==0xa5 for _,r,d in rsp),rsp
    ev=rows(log);assert len([e for e in ev if e["event"]=="COMPLETE"])==6
    locks=[(int(lane),action,int(used))for lane,action,used in re.findall(r"\[S07_RESOURCE_V1\] N=\d+ LANE=(\d+) ID=\d+ ACTION=(ACQUIRE|RELEASE) UNITS=\d+ USED=(\d+)",log)]
    assert locks==[(0,"ACQUIRE",1),(0,"RELEASE",0),(1,"ACQUIRE",1),(1,"RELEASE",0)],log[-12000:]
    j,log=run("deadlock_run",dead,False)
    assert j["schedule"]["status"]=="FAIL" and j["schedule"]["reason"]=="RESOURCE_DEADLOCK" and j["schedule"]["prefix_verified"],j
    assert (j["schedule"]["drive"],j["schedule"]["accept"],j["schedule"]["complete"])==(1,1,1)
    j,log=run("budget_run",budget,False)
    assert j["schedule"]["reason"]=="BUDGET" and j["schedule"]["prefix_verified"] and j["schedule"]["ticks"]==3,j
    j,log=run("resource_timeout_run",locked,False)
    assert j["schedule"]["reason"]=="RESOURCE_TIMEOUT" and j["schedule"]["prefix_verified"],j
    assert (j["schedule"]["drive"],j["schedule"]["accept"],j["schedule"]["complete"])==(1,1,1)
    assert j["schedule"]["parallel"]["actual_resource_transitions"]==1,j
    # Same real dynamic backend, alter ONLY its resource transition proof.
    fake=work/"omit_resource"
    fake.write_text(fr"""#!{sys.executable}
import subprocess,sys,re
p=subprocess.run([{str(binary)!r},*sys.argv[1:]],text=True,capture_output=True)
out,n=re.subn(r'^\[S07_RESOURCE_V1\].*\n','',p.stdout,count=1,flags=re.M)
assert n==1 and p.returncode==0
sys.stdout.write(out);sys.stderr.write(p.stderr)
""")
    fake.chmod(0o755)
    j,log=run("tampered_resource",bundle,False,fake)
    assert not j["schedule"]["prefix_verified"] and j["judgment"]["audit"]!="COMPLETE",j
    # A different failure mode: correct original raw evidence and trace, but
    # the actual bound source changes DURING execution. This invalidates
    # coverage and resource applicability, even though raw log is real.
    changed=work/"changed_bundle";shutil.copytree(bundle,changed)
    fake=work/"change_source"
    fake.write_text(fr"""#!{sys.executable}
import subprocess,sys
from pathlib import Path
p=subprocess.run([{str(binary)!r},*sys.argv[1:]],text=True,capture_output=True)
assert p.returncode==0
f=Path({str(changed/"scenario.stim")!r})
f.write_text(f.read_text()+'\n# actual external edit during run\n')
sys.stdout.write(p.stdout);sys.stderr.write(p.stderr)
""")
    fake.chmod(0o755)
    j,log=run("changed_source",changed,False,fake)
    assert j["raw_log_verified"] and j["identity_error"] and not j["schedule"]["prefix_verified"],j
    assert not j["schedule"]["parallel"]["proof_verified"] and all(not x["hit"] and x["physical_event"] is None for x in j["schedule"]["cover"]),j
    assert j["judgment"]["audit"]!="COMPLETE",j
    print("S07 actual parallel join, disjoint pins, repeat, resource occupancy/deadlock/budget and proof refusal passed",flush=True)
if __name__=="__main__":main()
