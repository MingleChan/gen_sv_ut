"""S14 real authored waveform -> same compiler -> actual generated P08/S05/S07.
Qt mouse drawing on genuine review project yields the exact replay bundle.
Whole SV L0 and actual adapted Verilator classes are reported distinctly;
no commercial backend or FULL qualification is claimed.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from p08_protocol import rtl, config, invoke
from p08_class import replace, rows
from scenario_events_test import wrapper

PLAN="""events=1 budget=80
set pin.rsp_ready=1
parallel
lane name=req
send timeout=8 pin.req_data=0x5a
await complete=1 timeout=16
lane name=ready
delay ticks=1
delay ticks=5
delay ticks=1
join
"""

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("cli",type=Path)
    ap.add_argument("wave_core",type=Path)
    ap.add_argument("wave_ui",type=Path)
    ap.add_argument("verilator",type=Path)
    ap.add_argument("--evidence",type=Path,required=True)
    a=ap.parse_args()
    cli=a.cli.resolve();core=a.wave_core.resolve();gui=a.wave_ui.resolve();verilator=a.verilator.resolve()
    base=a.evidence.resolve();base.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="s14-",dir=base));print("S14 evidence",work,flush=True)
    decl=work/"config.json";decl.write_text(json.dumps(config(False)))
    wide=work/"wide.sv";wide.write_text(rtl(False).replace("[7:0]","[128:0]"))
    wide_project=work/"wide-project"
    invoke([cli,"project-ir","create",wide,wide_project,"--clk","clk","--rst","rst_n","--elastic",decl],work)
    c=invoke([core,"--contracts",wide_project],work)
    (work/"core.log").write_text(c.stdout+c.stderr);print(c.stdout.strip(),flush=True)
    dut=work/"dut.sv";dut.write_text(rtl(False))
    project=work/"project"
    invoke([cli,"project-ir","create",dut,project,"--clk","clk","--rst","rst_n","--elastic",decl],work)
    scene=work/"before.stim";scene.write_text(PLAN)
    before=work/"before";after=work/"after";reference=work/"reference"
    invoke([cli,"scenario",scene,"--project",project,"--seed","00042","-o",before],work)
    env=dict(os.environ,QT_QPA_PLATFORM=os.environ.get("QT_QPA_PLATFORM","offscreen"),
             SVUT_S14_REPLAY_BEFORE=str(work/"gui-ready-before.png"),SVUT_S14_REPLAY_AFTER=str(work/"gui-ready-after.png"))
    gui_run=subprocess.run([str(gui),str(cli),"--replay",str(project),str(scene),str(after)],cwd=work,
                           env=env,text=True,encoding="utf8",errors="replace",capture_output=True,timeout=70)
    (work/"gui.log").write_text(gui_run.stdout+gui_run.stderr)
    assert gui_run.returncode==0,(gui_run.returncode,gui_run.stdout[-5000:],gui_run.stderr[-5000:])
    assert (work/"gui-ready-before.png").stat().st_size>0 and (work/"gui-ready-after.png").stat().st_size>0
    invoke([cli,"scenario",after/"scenario.stim","--project",project,"--seed","00042","-o",reference],work)
    for n in ("scenario.stim","scenario.memh","scenario.layout.json","scenario.program.memh"):
        assert (after/n).read_bytes()==(reference/n).read_bytes(),n
    # The actual source and compiler artifact must differ only by ready
    # drawing: no fabricated request data, additional SEND or event identity.
    assert "set pin.rsp_ready=0\ndelay ticks=3\nset pin.rsp_ready=1" in (after/"scenario.stim").read_text()
    b=json.loads((before/"scenario.layout.json").read_text());d=json.loads((after/"scenario.layout.json").read_text())
    assert b["program"]["planned_sends"]==d["program"]["planned_sends"]==1
    (work/"L0.log").write_text(invoke([sys.executable,"-B",
        Path(__file__).resolve().parents[2]/"benchmarks/lint.py"],project/"sim").stdout)
    copy=work/"env";shutil.copytree(project/"tb/env",copy)
    replace(copy/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
    replace(copy/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
    replace(copy/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
    replace(copy/"dut_driver.sv","            #0;","            #1ps;",1)
    rm=copy/"dut_rm.sv";raw=rm.read_text();start=raw.index("// USER_CODE_BEGIN: rm0");end=raw.index("// USER_CODE_END: rm0",start)
    rm.write_text(raw[:start]+"// USER_CODE_BEGIN: rm0\n        exp_txn.rsp_data = in_txn.req_data;\n        exp_txn.check_rsp_data = 1'b1;\n        "+raw[end:])
    h=wrapper(False)
    old='      if(pins.rsp_valid&&pins.rsp_ready)$display("[S05_WIRE_RSP] T=%0d D=%02h",wire_tick,pins.rsp_data);'
    assert h.count(old)==1
    h=h.replace(old,old+'\n      if(pins.rsp_valid&&!pins.rsp_ready)$display("[S14_WIRE_STALL] T=%0d D=%02h",wire_tick,pins.rsp_data);')
    harness=work/"bench.sv";harness.write_text(h)
    obj=work/"obj"
    build=invoke([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20","-j","1",
        "--top-module","p08_dynamic","--Mdir",obj,"-I"+str(copy),dut,harness],work,timeout=420)
    (work/"build.log").write_text(build.stdout+build.stderr);binary=obj/"Vp08_dynamic"
    reports=[]
    for name,bundle in (("before",before),("after",after)):
        receipt=work/(name+".json")
        replay=invoke([cli,"scenario","run",project,bundle,"--sim",binary,"--case","tc_sanity","--audit",receipt],work,timeout=90)
        (work/(name+"-host.log")).write_text(replay.stdout+replay.stderr)
        j=json.loads(receipt.read_text());log=(work/(name+".json.s05.log")).read_text()
        assert j["scenario_seed"]=="00042" and j["schedule"]["status"]=="COMPLETE"
        assert j["schedule"]["prefix_verified"] and j["schedule"]["accept"]==j["schedule"]["complete"]==1
        assert j["qualification"]!="FULL" and j["judgment"]["formal_pass"] is False
        events=rows(log)
        accepted=[e for e in events if e["event"]=="ACCEPT"];complete=[e for e in events if e["event"]=="COMPLETE"]
        assert len(accepted)==len(complete)==1 and accepted[0]["input_seq"]==complete[0]["input_seq"] and accepted[0]["epoch"]==complete[0]["epoch"]
        physical_req=[(int(t),int(v,16))for t,r,v in re.findall(r"\[S05_WIRE_REQ\] T=(\d+) R=(\d+) D=([0-9a-fA-F]+)",log)if r=="1"]
        physical_rsp=[(int(t),int(v,16))for t,v in re.findall(r"\[S05_WIRE_RSP\] T=(\d+) D=([0-9a-fA-F]+)",log)]
        stalls=[(int(t),int(v,16))for t,v in re.findall(r"\[S14_WIRE_STALL\] T=(\d+) D=([0-9a-fA-F]+)",log)]
        assert len(physical_req)==len(physical_rsp)==1 and physical_req[0][1]==physical_rsp[0][1]==0x5a
        assert int(j["schedule"]["complete"])==1 and not j["judgment"]["formal_pass"]
        reports.append(dict(name=name,accepted=accepted[0],complete=complete[0],req=physical_req,rsp=physical_rsp,stall=stalls))
    first,second=reports
    assert first["stall"]==[],first
    assert len(second["stall"])==3 and all(v==0x5a for _,v in second["stall"]),second
    assert [t for t,_ in second["stall"]]==list(range(second["stall"][0][0],second["stall"][0][0]+3))
    assert second["rsp"][0][0]==second["stall"][-1][0]+1
    assert first["accepted"]["input_seq"]==second["accepted"]["input_seq"] and first["accepted"]["epoch"]==second["accepted"]["epoch"]
    (work/"physical-evidence.json").write_text(json.dumps(reports,indent=2)+"\n")
    print("S14 real Qt 3-slot ready waveform -> four-file CLI exact -> actual P08 response stalled 3 samples with stable 0x5a; E03 identity and host replay retained, non-FULL qualification",flush=True)

if __name__=="__main__":main()
