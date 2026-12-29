"""S05 actual canonical dynamic scenario, physical P08 DUT / monitor / F06.
Full generator TB L0 separate from real adapted Verilator class simulation.
All runtime counts cross-check independent sampled DUT wires and E03 identity.
"""
import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from p08_protocol import rtl, config, invoke
from p08_class import bench, replace, rows

def source(tagged=False):
    code=rtl(tagged)
    code=code.replace("int cycle=0, n=0, offer_wait=0;",
        """int cycle=0,n=0,offer_wait=0,actual_accept=0,actual_complete=0;
  bit missing_fifth=$test$plusargs("TC=tc_missing");
  bit corrupt_fifth=$test$plusargs("TC=tc_bad");
  wire [31:0] physical_wait=actual_accept==4?3:0;""")
    code=code.replace("offer_wait>=req_stall","offer_wait>=physical_wait")
    code=code.replace("!no_response;","!no_response && !(missing_fifth&&actual_complete==4);")
    code=code.replace("if(corrupt) rsp_data", "if(corrupt||(corrupt_fifth&&actual_complete==4)) rsp_data")
    code=code.replace('zero=$test$plusargs("ZERO");','zero=$test$plusargs("ZERO")||$test$plusargs("TC=tc_zero");')
    code=code.replace("cycle<=0; n<=0; offer_wait<=0;",
        "cycle<=0; n<=0; offer_wait<=0;actual_accept<=0;actual_complete<=0;")
    code=code.replace("cycle<=cycle+1;","""cycle<=cycle+1;
      if(req_valid&&req_ready)actual_accept<=actual_accept+1;
      if(rsp_valid&&rsp_ready)actual_complete<=actual_complete+1;""")
    return code

def plan(timeout=8,tagged=False,epoch=1):
    lines=["events=1 budget=120","set pin.rsp_ready=1",
        "override accept=5 pin.req_data=0xa5","cover drive=5","cover accept=5","cover complete=5"]
    for i in range(1,7):
        tags=f" pin.req_epoch={epoch} pin.req_seq={i-1}" if tagged else ""
        lines.append(f"send timeout={timeout if i==5 else 8} pin.req_data=rand"+tags)
        lines.append(f"await complete={i} timeout=8")
    lines.append("delay ticks=2")
    return "\n".join(lines)+"\n"

def wrapper(tagged):
    h=bench(tagged)
    old='if(!$value$plusargs("CASE=%s",scenario))$fatal(1,"Missing CASE");'
    assert h.count(old)==1
    h=h.replace(old,'if(!$value$plusargs("CASE=%s",scenario)) scenario="s05_replay";')
    old='        if(scenario=="request_unstable") begin'
    assert h.count(old)==1
    h=h.replace(old,'''        if (scenario=="s05_epoch_probe") begin
            $display("S05_ACTUAL_EPOCH %0d",pins.ut_epoch);$finish;
        end else if(scenario=="s05_replay") pins.s13_run_plusargs();
        else if(scenario=="request_unstable") begin''')
    old="    always #5 clk=~clk;"
    obs="""
    int wire_tick=0;
    always @(posedge clk) if(!pins.is_reset_active()) begin
      wire_tick++;
      if(pins.req_valid)$display("[S05_WIRE_REQ] T=%0d R=%0d D=%02h",wire_tick,pins.req_ready,pins.req_data);
      if(pins.rsp_valid&&pins.rsp_ready)$display("[S05_WIRE_RSP] T=%0d D=%02h",wire_tick,pins.rsp_data);
    end
"""
    assert h.count(old)==1;h=h.replace(old,old+obs)
    assert h.count("repeat(620) @(negedge clk);")==1
    h=h.replace("repeat(620) @(negedge clk);","if(!pins.s05_failed) repeat(8) @(negedge clk);")
    h=h.replace('(observer&&pass)?"PASS":"FAIL"','(observer&&pass&&!pins.s05_failed)?"PASS":"FAIL"')
    return h

def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument("cli",type=Path);ap.add_argument("verilator",type=Path)
    ap.add_argument("--evidence",type=Path,required=True);ap.add_argument("--ui-fixture",type=Path);a=ap.parse_args()
    cli=a.cli.resolve();verilator=a.verilator.resolve();base=a.evidence.resolve();base.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="s05-",dir=base));print("S05 evidence",work,flush=True)
    if a.ui_fixture:a.ui_fixture.unlink(missing_ok=True)
    for tagged in (False,True):
        folder=work/("tagged" if tagged else "ordinary");folder.mkdir()
        rtlPath=folder/"dut.sv";rtlPath.write_text(source(tagged))
        decl=folder/"p08.json";decl.write_text(json.dumps(config(tagged)))
        project=folder/"project"
        invoke([cli,"project-ir","create",rtlPath,project,"--clk","clk","--rst","rst_n","--elastic",decl],folder)
        stim=folder/"probe.stim";stim.write_text(plan(tagged=tagged))
        probe=folder/"probe"
        # Intentional old-product red before any simulator adaptation.
        layout=json.loads(invoke([cli,"scenario",stim,"--project",project,"--seed","00042","-o",probe],folder).stdout)
        assert layout["schema_minor"]==1 and (probe/"scenario.program.memh").is_file()
        root=Path(__file__).resolve().parents[2]
        lint=invoke([sys.executable,"-B",root/"benchmarks/lint.py"],project/"sim")
        (folder/"L0.log").write_text(lint.stdout+lint.stderr)
        env=project/"tb/env";copy=folder/"env";shutil.copytree(env,copy)
        replace(copy/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
        replace(copy/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
        replace(copy/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
        replace(copy/"dut_driver.sv","            #0;","            #1ps;",1)
        rm=copy/"dut_rm.sv";raw=rm.read_text();start=raw.index("// USER_CODE_BEGIN: rm0");end=raw.index("// USER_CODE_END: rm0",start)
        rm.write_text(raw[:start]+"// USER_CODE_BEGIN: rm0\n        exp_txn.rsp_data = in_txn.req_data;\n        exp_txn.check_rsp_data = 1'b1;\n        "+raw[end:])
        harness=folder/"bench.sv";harness.write_text(wrapper(tagged));obj=folder/"obj"
        build=invoke([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20","-j","1",
            "--top-module","p08_dynamic","--Mdir",obj,"-I"+str(copy),rtlPath,harness],folder,timeout=420)
        (folder/"build.log").write_text(build.stdout+build.stderr);binary=obj/"Vp08_dynamic"
        epoch=1
        if tagged:
            actual=invoke([binary,"+CASE=s05_epoch_probe","+SVUT_EVENT_RUN=probe","+SVUT_EVENT_TASK=probe"],folder)
            epoch=int(re.search(r"S05_ACTUAL_EPOCH (\d+)",actual.stdout)[1])
        def gen(name,code,ok=True):
            path=folder/(name+".stim");path.write_text(code);bundle=folder/name
            r=invoke([cli,"scenario",path,"--project",project,"--seed","00042","-o",bundle],folder,ok)
            if not ok:
                assert not bundle.exists();return None
            return bundle
        bundle=gen("normal",plan(tagged=tagged,epoch=epoch))
        timeout=gen("short",plan(timeout=2,tagged=tagged,epoch=epoch))
        gen("bad_valid",plan(tagged=tagged,epoch=epoch).replace("pin.req_data=rand","pin.req_valid=0 pin.req_data=rand",1),False)
        gen("bad_output",plan(tagged=tagged,epoch=epoch).replace("set pin.rsp_ready=1","set pin.rsp_valid=1"),False)
        dangling=plan(tagged=tagged,epoch=epoch)+"set pin.rsp_ready=0\ncover accept=6\nawait complete=6 timeout=8\n"
        dangling_path=folder/"dangling.stim";dangling_path.write_text(dangling)
        output=folder/"dangling"
        invalid=invoke([cli,"scenario",dangling_path,"--project",project,"-o",output],folder,False)
        line=dangling[:dangling.index("set pin.rsp_ready=0")].count("\n")+1
        assert not output.exists() and f"line {line}, column 1:" in invalid.stderr,invalid.stderr
        gen("sampled_final_set",plan(tagged=tagged,epoch=epoch)+"set pin.rsp_ready=0\ndelay ticks=1\n")
        def replay(name,b,case,success):
            receipt=folder/(name+".json")
            r=invoke([cli,"scenario","run",project,b,"--sim",binary,"--case",case,"--audit",receipt],folder,success,timeout=110)
            assert receipt.is_file(),(r.stdout,r.stderr)
            j=json.loads(receipt.read_text());assert j["scenario_seed"]=="00042"
            assert j["qualification"]!="FULL" and j["judgment"]["formal_pass"] is False
            log=folder/(name+".json.s05.log");assert log.is_file()
            wire=log.read_text()
            rs=rows(wire)
            events={k:[e for e in rs if e["event"]==k]for k in ("OFFER","ACCEPT","COMPLETE")}
            request=[(int(t),int(ready),int(data,16))for t,ready,data in re.findall(r"\[S05_WIRE_REQ\] T=(\d+) R=(\d+) D=([0-9a-fA-F]+)",wire)]
            response=[(int(t),int(d,16))for t,d in re.findall(r"\[S05_WIRE_RSP\] T=(\d+) D=([0-9a-fA-F]+)",wire)]
            accepted=[(t,d)for t,r,d in request if r]
            assert len(accepted)==len(events["ACCEPT"]) and len(response)==len(events["COMPLETE"])
            assert j["schedule"]["prefix_verified"] is True,j
            assert j["schedule"]["drive"]==len(events["OFFER"]) and j["schedule"]["accept"]==len(accepted)
            assert j["schedule"]["complete"]==len(response),j
            return j,events,request,accepted,response,wire
        j,ev,req,acc,rsp,wire=replay("normal_run",bundle,"tc_sanity",True)
        assert j["schedule"]["status"]=="COMPLETE" and len(acc)==len(rsp)==6
        detached=subprocess.run([str(cli),"audit",str(folder/"normal_run.json.s05.log"),"--json"],cwd=folder,text=True,capture_output=True)
        result=json.loads(detached.stdout)
        assert result["verdict"]=="COMPLETE" and result["judgment"]["qualification"]=="LIMITED" and not result["judgment"]["formal_pass"],result
        d5,a5,c5=(ev[k][4]for k in ("OFFER","ACCEPT","COMPLETE"))
        assert a5["tick"]-d5["tick"]==3 and c5["input_seq"]==a5["input_seq"] and c5["epoch"]==a5["epoch"]
        assert [c["hit"] for c in j["schedule"]["cover"]]==[True,True,True],j
        assert [(c["physical_event"]["epoch"],c["physical_event"]["tick"],c["physical_event"]["input_seq"]) for c in j["schedule"]["cover"]]==[
            (e["epoch"],e["tick"],e["input_seq"]) for e in (d5,a5,c5)],j
        preview=json.loads(invoke([cli,"scenario",bundle/"scenario.stim","--project",project,"--seed","00042","--preview"],folder).stdout)
        assert preview["program"]==(bundle/"scenario.program.memh").read_text() and preview["layout"]==json.loads((bundle/"scenario.layout.json").read_text())
        t5,raw5=acc[4];assert raw5==0xa5 and req[4:8]==[(t5-3,0,0xa5),(t5-2,0,0xa5),(t5-1,0,0xa5),(t5,1,0xa5)],req
        again,ev2,req2,acc2,rsp2,_=replay("same_seed",bundle,"tc_sanity",True)
        assert (req2,acc2,rsp2)==(req,acc,rsp)
        j,ev,req,acc,rsp,wire=replay("early_timeout",timeout,"tc_sanity",False)
        assert j["schedule"]["status"]=="FAIL" and j["schedule"]["reason"]=="WAIT_READY_TIMEOUT"
        assert (len(ev["OFFER"]),len(acc),len(rsp))==(5,4,4) and req[-1][2]==0xa5
        assert [c["hit"] for c in j["schedule"]["cover"]]==[True,False,False]
        j,ev,req,acc,rsp,wire=replay("missing",bundle,"tc_missing",False)
        assert j["schedule"]["reason"]=="WAIT_COMPLETE_TIMEOUT" and (len(acc),len(rsp))==(5,4)
        j,ev,req,acc,rsp,wire=replay("bad_data",bundle,"tc_bad",False)
        assert "KIND=DIFF" in wire and not j["judgment"]["formal_pass"]
        if not tagged:
            j,ev,req,acc,rsp,_=replay("zero",bundle,"tc_zero",True)
            assert all(x["tick"]==y["tick"] for x,y in zip(ev["ACCEPT"],ev["COMPLETE"]))
        if not tagged:
            # Malformed external wrappers use the same real simulator and its
            # physical E03/P08/F06 output, alter only one claimed proof. Even
            # LIMITED external harnesses cannot claim COMPLETE from a forged
            # dynamic playback trace.
            for fault in ("drop_tick","change_pin","remove_stop","alter_receipt","remove_e03"):
                fake=folder/("tamper_"+fault)
                fake.write_text(fr"""#!{sys.executable}
import sys,subprocess,json,re
from pathlib import Path
p=subprocess.run([{str(binary)!r},*sys.argv[1:]],text=True,capture_output=True)
assert p.returncode==0
out=p.stdout
fault={fault!r}
if fault=="drop_tick":
    out,n=re.subn(r'^\[S05_TICK_V1\].*\n','',out,count=1,flags=re.M);assert n==1
elif fault=="change_pin":
    out,n=re.subn(r'(^\[S05_TICK_V1\].* PINS=[0-9a-f]+)([0-9a-f])$',lambda m:m[1]+('1' if m[2]=='0' else '0'),out,count=1,flags=re.M);assert n==1
elif fault=="remove_stop":
    out,n=re.subn(r'^\[SVUT_S05_STOP_V1\].*\n','',out,count=1,flags=re.M);assert n==1
elif fault=="remove_e03":
    out='\n'.join(l for l in out.splitlines() if not l.startswith(('[SVUT_EVENTS_','[SVUT_EVENT_V2]'))) +'\n'
else:
    path=Path(next(a.split('=',1)[1] for a in sys.argv[1:] if a.startswith('+SVUT_SCENARIO_AUDIT=')))
    j=json.loads(path.read_text());j['completed']=1;path.write_text(json.dumps(j))
sys.stdout.write(out);sys.stderr.write(p.stderr)
""")
                fake.chmod(0o755);receipt=folder/(fault+".json")
                invoke([cli,"scenario","run",project,bundle,"--sim",fake,"--audit",receipt],folder,False,timeout=110)
                j=json.loads(receipt.read_text())
                assert not j["schedule"]["prefix_verified"] and j["schedule"]["status"]=="UNVERIFIED" and j["judgment"]["audit"]!="COMPLETE",j
        bad=folder/"tampered";shutil.copytree(bundle,bad)
        program=bad/"scenario.program.memh";b=program.read_bytes()
        program.write_bytes((b"1" if b[:1]==b"0" else b"0")+b[1:])
        invoke([cli,"scenario","verify",project,bad],folder,False)
        assert all((project/"tb/env"/name).read_bytes()==(env/name).read_bytes() for name in ("dut_if.sv","dut_scenario.svh","dut_monitor.sv"))
        print("S05 actual",tagged,"accepted fifth, timeout prefix, exact replay, physical audit verified",flush=True)
        if not tagged and a.ui_fixture:ui_fixture={"project":str(project),"bundle":str(bundle),"sim":str(binary)}
    if a.ui_fixture:a.ui_fixture.write_text(json.dumps(ui_fixture))
if __name__=="__main__":main()
