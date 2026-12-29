"""C01/C02 actual generated P08 physical producer and F06 negative.

The test starts with canonical project generation through the new opt-in
configuration.  The older product must reject this real entrypoint.  The
later assertions use real generated monitor/RM/SCB and a physical DUT.
No synthetic coverage record is used for a positive result.  An independent
pin counter and original E03/F06 audit are not the coverage consumer.
"""
import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from p08_class import bench, replace, rows
from p08_protocol import config

DUT = """module elastic_pipe(input logic clk,rst_n,req_valid,
output logic req_ready,input logic [7:0] req_data,output logic rsp_valid,
input logic rsp_ready,output logic [7:0] rsp_data,input logic unused);
int wait_count=0;
assign req_ready=rst_n && req_data!=8'hff && (!rsp_valid||rsp_ready) &&
                 (!(req_data==8'd32&&unused)||wait_count>=3);
always_ff @(posedge clk or negedge rst_n)begin
    if(!rst_n)begin rsp_valid<=0;rsp_data<=0;wait_count<=0;end
    else begin
        if(req_valid&&!req_ready)wait_count<=wait_count+1;else wait_count<=0;
        if(rsp_ready&&rsp_valid)rsp_valid<=0;
        if(req_valid&&req_ready)begin rsp_valid<=1;rsp_data<=req_data;end
    end
end
endmodule
"""

def declaration():
    # Stable authored bin identifiers; raw names resolve against the exact IR
    # physical port identity + packed width. Cross is a conjunction in a
    # single physical snapshot, not independent per-signal bin hits.
    def value(port, bits):
        return {"kind": "value", "port": port, "bits": bits}
    def point(id, predicate, phase="accept", disposition="normal", minimum=1, reason=""):
        return dict(id=id, phase=phase, predicate=predicate,
                    disposition=disposition, min_hits=minimum, reason=reason)
    return dict(schema="svut.coverage.plan.v1", points=[
        point("target_cross", dict(kind="cross", terms=[value("req_data", "00000111"),value("unused", "1")])),
        point("disjoint_cross", dict(kind="cross", terms=[value("req_data", "00000101"),value("unused", "1")])),
        point("target_min2", value("req_data", "00000111"), minimum=2),
        point("observed_range", dict(kind="range",port="req_data",low_bits="00000001",high_bits="00000011",signed=False)),
        point("missed_check",value("req_data","01000110")),
        point("illegal_abort",value("req_data","11111111"),phase="drive",disposition="illegal",reason="invalid request"),
        point("ignored_abort",value("req_data","11111111"),phase="drive",disposition="ignore",reason="excluded control"),
        point("waived_target",value("req_data","00000111"),disposition="waiver",reason="reviewed waiver"),
        point("never",value("req_data","10000000")),
        point("reset_first",dict(kind="reset")),
        point("stall_zero",dict(kind="stall",min_cycles=0,max_cycles=0)),
        point("stall_three",dict(kind="stall",min_cycles=3,max_cycles=3)),
        point("sequence67",dict(kind="sequence",terms=[value("req_data","00000110"),value("req_data","00000111")])),
        point("cross_epoch_never",dict(kind="sequence",terms=[value("req_data","11111111"),value("req_data","11111111")]),phase="drive"),
        point("boundary_abort",dict(kind="boundary",port="req_data",edge="max"),phase="drive"),
    ])

def make_harness():
    h = bench(False)
    h=h.replace('if(!$value$plusargs("CASE=%s",scenario))$fatal(1,"Missing CASE");',
        'if(!$value$plusargs("CASE=%s",scenario))scenario="s05_replay";',1)
    old = "    always #5 clk=~clk;"
    # Real independent observation of physical pins (not the event monitor
    # and not coverage producer). An offer is held until accepted/reset.
    h = h.replace(old, old + """
    longint unsigned independent_offers=0, independent_accepts=0,
                     independent_completes=0, independent_abort=0;
    bit offered=0;
    always @(posedge clk or negedge pins.rst_n) begin
        if(!pins.rst_n)begin
            if(offered)independent_abort++;
            offered=0;
        end else begin
            if(pins.req_valid)begin
                if(!offered)independent_offers++;
                offered=1;
                if(pins.req_ready)begin independent_accepts++;offered=0;end
            end
            if(pins.rsp_valid&&pins.rsp_ready)independent_completes++;
        end
    end
""", 1)
    old = '        if(scenario=="request_unstable") begin'
    assert h.count(old)==1
    # The 30 requests 0xff physically assert valid but cannot handshake.
    # Actual asynchronous reset aborts each offered request. Then 70 real,
    # distinct accepted values 1..70, only value7 has unused=1; the RM
    # intentionally disables 10 required output checks at values 61..70.
    # The test cannot fake either a wire transfer or a compare.
    h=h.replace(old,'''        if(scenario=="s05_replay")begin pins.s13_run_plusargs();end
        else if(scenario=="funnel")begin
            repeat(30)begin
                pins.ut_drv_unused=0;
                step(1,8'hff,0,1);
                pins.rst_n=0;
                mon.on_reset();scb.on_reset();rm.on_reset();
                pins.ut_valid_slot=0;pins.ut_drv_req_valid=0;
                @(negedge clk);
                pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
                step(0,0,0,1);
            end
            for(int i=1;i<=70;i++)begin
                pins.ut_drv_unused=(i==7);
                step(1,8'(i),0,1);
                step(0,0,0,1);
            end
        end else if(scenario=="empty")begin
            step(0,0,0,1);
        end else if(scenario=="request_unstable") begin''', 1)
    old='        dut_scb::end_events();'
    assert h.count(old)==1
    h=h.replace(old,'''        $display("[C01_PHYSICAL] OFFER=%0d ACCEPT=%0d COMPLETE=%0d ABORT=%0d",
            independent_offers,independent_accepts,independent_completes,independent_abort);
        dut_scb::end_events();''',1)
    h=h.replace('(observer&&pass)?"PASS":"FAIL"','(observer&&pass&&!pins.s05_failed)?"PASS":"FAIL"',1)
    return h

def digest(b): return hashlib.sha256(b).hexdigest()
def put(path, content): path.write_text(content, encoding="utf-8")
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("cli",type=Path)
    ap.add_argument("repo",type=Path)
    ap.add_argument("verilator",type=Path)
    ap.add_argument("--evidence",type=Path,required=True)
    ap.add_argument("--ui-fixture",type=Path)
    a=ap.parse_args();cli=a.cli.resolve();repo=a.repo.resolve();verilator=a.verilator.resolve()
    a.evidence.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="c01-c02-",dir=a.evidence.resolve()))
    print("C01/C02 evidence",work,flush=True)
    def run(argv,label,ok=True,cwd=work,timeout=120):
        argv=list(map(str,argv))
        r=subprocess.run(argv,cwd=cwd,text=True,capture_output=True,timeout=timeout)
        put(work/(label+".command.log"),"COMMAND: "+repr(argv)+"\nEXIT:"+str(r.returncode)+"\n"+r.stdout+"\n"+r.stderr)
        assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-6000:],r.stderr[-10000:])
        return r
    rtl=work/"elastic_pipe.sv";put(rtl,DUT)
    elastic=work/"elastic.json";put(elastic,json.dumps(config(False)))
    spec=work/"scenario-coverage.json";put(spec,json.dumps(declaration(),indent=2))
    project=work/"project"
    # Actual new product entrypoint: the accepted baseline fails here before
    # any new producer or synthetic receipt can be involved.
    doc=json.loads(run([cli,"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n",
                        "--elastic",elastic,"--scenario-coverage",spec],"canonical_create").stdout)
    assert doc==json.loads((project/"svut.project.json").read_text())
    assert doc["extensions"]["scenario_coverage"]["schema"]=="svut.coverage.plan.v1"
    # Actual independent canonical in-place preview and atomic apply on a
    # separate pristine project: no staged writes before exact accept.
    review_project=work/"review-project"
    run([cli,"project-ir","create",rtl,review_project,"--clk","clk","--rst","rst_n","--elastic",elastic],"review_base")
    def snapshot(root):
        return {str(p.relative_to(root)):digest(p.read_bytes())for p in root.rglob("*")if p.is_file()}
    original=snapshot(review_project)
    review=json.loads(run([cli,"project-ir","scenario-coverage",review_project,spec],"review_preview").stdout)
    assert not review["committed"] and review["files"] and len(review["review_digest"])==64
    assert snapshot(review_project)==original
    run([cli,"project-ir","scenario-coverage",review_project,spec,"--accept","0"*64],"stale_review",ok=False)
    assert snapshot(review_project)==original
    reviewed=json.loads(run([cli,"project-ir","scenario-coverage",review_project,spec,"--accept",review["review_digest"]],"review_apply").stdout)
    assert reviewed["committed"] and reviewed["document"]["extensions"]["scenario_coverage"]["schema"]=="svut.coverage.plan.v1"
    assert json.loads((review_project/"svut.project.json").read_text())==reviewed["document"]
    # Tampering with generated capture outside the named user region must
    # not acquire authority by accepting disk; retain/restore exact original.
    scb=review_project/"tb/env/dut_scb.sv";frozen=scb.read_text()
    assert "dut_coverage_capture::event_row" in frozen
    put(scb,frozen.replace("dut_coverage_capture::event_row","dut_coverage_capture::removed_row",1))
    before=snapshot(review_project)
    run([cli,"sync",review_project,"--save","--accept-disk"],"producer_tamper_refused",ok=False)
    assert snapshot(review_project)==before
    put(scb,frozen)
    env=project/"tb/env"
    rm=env/"dut_rm.sv";src=rm.read_text();start=src.index("// USER_CODE_BEGIN: rm0");end=src.index("// USER_CODE_END: rm0",start)
    put(rm,src[:start]+"""// USER_CODE_BEGIN: rm0
        exp_txn.rsp_data = in_txn.req_data;
        exp_txn.check_rsp_data = in_txn.req_data <= 8'd60;
        """+src[end:])
    run([cli,"sync",project,"--save","--accept-disk"],"reviewed_rm")
    run([sys.executable,"-B",repo/"benchmarks/lint.py"],"actual_full_l0",cwd=project/"sim")
    copy=work/"env";shutil.copytree(env,copy)
    # Existing accepted Verilator portability adaptations only. No coverage
    # implementation, monitor gates, scoreboard, RM or DUT are substituted.
    replace(copy/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
    replace(copy/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
    replace(copy/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
    replace(copy/"dut_driver.sv","            #0;","            #1ps;",1)
    harness=work/"bench.sv";put(harness,make_harness())
    obj=work/"obj"
    run([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20","-j","1",
         "--top-module","p08_dynamic","--Mdir",obj,"-I"+str(copy),rtl,harness],"actual_component_build",timeout=420)
    binary=obj/"Vp08_dynamic"

    def simulate(case):
        runid="c01-physical-"+case;task="tc_00042"
        r=run([binary,"+CASE="+case,"+MAX_ERR=1000","+SVUT_EVENT_RUN="+runid,
               "+SVUT_EVENT_TASK="+task],"sim_"+case)
        path=work/(case+".log");put(path,r.stdout)
        return path,runid,task
    def analyze(path,runid,task,label,sha=None,ok=True,proof=()):
        sha=sha or digest(path.read_bytes())
        r=run([cli,"coverage","analyze",project,path,"--run",runid,"--task",task,
               "--log-sha256",sha,*proof],label,ok=ok)
        result=json.loads(r.stdout)
        assert result["schema"]=="svut.coverage.result.v1" and result["formal_signoff"] is False,result
        return result
    path,runid,task=simulate("funnel")
    raw=path.read_text()
    assert "[C01_PHYSICAL] OFFER=100 ACCEPT=70 COMPLETE=70 ABORT=30" in raw,raw[-12000:]
    audit=json.loads(run([cli,"audit",path,"--json"],"independent_audit",ok=False).stdout)
    assert audit["verdict"]=="FAIL",audit
    p08=audit["elastic"]
    assert [p08[k]for k in ("offered","accepted","completed","cancelled","errors")]==[100,70,70,0,0],p08
    events=rows(raw)
    accepted=[r for r in events if r["event"]=="ACCEPT"]
    assert len(accepted)==70 and len({(r["domain"],r["epoch"],r["channel"],r["input_seq"])for r in accepted})==70
    assert len([r for r in events if r["event"]=="OFFER"])==100
    assert len([r for r in events if r["event"]=="COMPLETE"])==70
    assert len([r for r in events if r["event"]=="CANCEL" and r["field"]=="OFFER_RESET"])==30
    compares=[r for r in events if r["event"]=="COMPARE"]
    assert len(compares)==70 and sum(r["result"]=="MATCH"for r in compares)==60 and sum(r["result"]=="SKIP"for r in compares)==10
    result=analyze(path,runid,task,"funnel_analysis")
    assert result["evidence"]["state"]=="complete",result
    assert result["evidence"]["raw_sha256"]==digest(path.read_bytes())
    assert result["evidence"]["run_id"]==runid and result["evidence"]["task_id"]==task
    counts=result["funnel"]["counts"]
    expected=dict(generated=None,driven=100,accepted=70,offer_aborted=30,
                  accepted_cancelled=0,planned_outputs=70,completed_outputs=70,
                  compared_transactions=60,matched_transactions=60,
                  required=70,checked=60,missed=10)
    for key,value in expected.items():assert counts[key]["count"]==value,(key,counts)
    assert counts["driven"]["unit"]==counts["accepted"]["unit"]==counts["compared_transactions"]["unit"]=="input_transaction"
    assert counts["planned_outputs"]["unit"]==counts["completed_outputs"]["unit"]=="output_beat"
    assert counts["required"]["unit"]==counts["checked"]["unit"]=="field_obligation"
    rates=result["funnel"]["rates"]
    assert rates["accepted_per_driven"]["numerator"]==70 and rates["accepted_per_driven"]["denominator"]==100
    assert rates["compared_per_accepted"]["numerator"]==60 and rates["compared_per_accepted"]["denominator"]==70
    assert result["funnel"]["configured_weights"]["state"]=="unavailable"  # Raw directed harness has none
    pts={p["id"]:p for p in result["points"]}
    assert set(pts)=={p["id"]for p in declaration()["points"]}
    def counts_for(id,stimulated,verified):
        p=pts[id];assert p["stimulated"]["hits"]==stimulated and p["verified"]["hits"]==verified,p
        return p
    target=counts_for("target_cross",1,1)
    assert target["stimulated"]["covered"] and target["verified"]["covered"]
    first=target["stimulated"]["first"]
    ev=next(r for r in events if r["event_seq"]==first["event_seq"])
    assert (ev["run_id"],ev["task_id"],ev["event"],ev["epoch"],ev["input_seq"])==(runid,task,"ACCEPT",first["epoch"],first["input_seq"])
    assert first["raw_sha256"]==digest(path.read_bytes())
    counts_for("disjoint_cross",0,0)
    minimum=counts_for("target_min2",1,1)
    assert not minimum["stimulated"]["covered"] and not minimum["verified"]["covered"]
    counts_for("observed_range",3,3)
    counts_for("missed_check",1,0)
    assert pts["illegal_abort"]["stimulated"]["hits"]==30 and not pts["illegal_abort"]["in_denominator"]
    assert not pts["ignored_abort"]["in_denominator"] and not pts["waived_target"]["in_denominator"]
    counts_for("never",0,0)
    counts_for("reset_first",1,1)
    counts_for("stall_zero",70,60)
    counts_for("stall_three",0,0)
    counts_for("sequence67",1,1)
    counts_for("cross_epoch_never",0,0)
    counts_for("boundary_abort",30,0)
    empty,erun,etask=simulate("empty")
    e=analyze(empty,erun,etask,"zero_denominator")
    assert e["funnel"]["counts"]["driven"]["count"]==0
    assert e["funnel"]["rates"]["accepted_per_driven"]["state"]=="not_reached"
    assert e["funnel"]["rates"]["accepted_per_driven"]["value"] is None
    # Genuine dynamic authored program: generation counts SEND dispatches,
    # not source rows, stalls, offers or precomputed plan cardinality.
    scene=work/"s05.stim";bundle=work/"s05-bundle";receipt=work/"s05-receipt.json"
    put(scene,"\n".join(["events=1 budget=120","set pin.rsp_ready=1","set pin.unused=0",
        "send timeout=8 pin.req_data=6","await complete=1 timeout=8","set pin.unused=1",
        "send timeout=8 pin.req_data=7","await complete=2 timeout=8",
        "send timeout=8 pin.req_data=32","await complete=3 timeout=8",
        "set pin.unused=0","send timeout=8 pin.req_data=9","await complete=4 timeout=8","delay ticks=2"])+"\n")
    run([cli,"scenario",scene,"--project",project,"--seed","00042","-o",bundle],"actual_s05_generate")
    run([cli,"scenario","run",project,bundle,"--sim",binary,"--case","tc_sanity","--audit",receipt],"actual_s05_run")
    sj=json.loads(receipt.read_text());assert sj["schedule"]["prefix_verified"] and sj["scenario_seed"]=="00042",sj
    spath=receipt.parent/sj["capture_file"]
    dynamic=analyze(spath,sj["run_id"],sj["task_id"],"actual_s05_coverage",proof=("--receipt",receipt))
    assert dynamic["evidence"]["qualification"]=="scenario_receipt_limited"
    assert dynamic["evidence"]["original_audit"]=="COMPLETE"
    assert [dynamic["funnel"]["counts"][k]["count"]for k in ("generated","driven","accepted","compared_transactions")]==[4,4,4,4]
    dp={p["id"]:p for p in dynamic["points"]}
    assert dp["stall_three"]["stimulated"]["hits"]==dp["stall_three"]["verified"]["hits"]==1
    assert dp["target_cross"]["verified"]["hits"]==1 and dp["sequence67"]["verified"]["hits"]==1
    # Retained reply is tied to this exact raw capture, current canonical IR,
    # and original S05 schedule proof, not just a user-provided digest.
    changed=work/"s05-receipt-tampered.json";bad_sj=dict(sj,run_id="foreign")
    put(changed,json.dumps(bad_sj))
    bad_dynamic=analyze(spath,sj["run_id"],sj["task_id"],"actual_s05_wrong_receipt",ok=False,proof=("--receipt",changed))
    assert bad_dynamic["evidence"]["state"]=="invalid"
    # Wrong task identity and replaced digest refuse any certified numerator.
    for label,bad_run,bad_task,sha in [("wrong_run","other",task,None),
                                       ("wrong_seed",runid,"tc_42",None),
                                       ("bad_digest",runid,task,"0"*64)]:
        bad=analyze(path,bad_run,bad_task,label,sha,ok=False)
        assert bad["evidence"]["state"]!="complete"
    lines=raw.splitlines(keepends=True)
    capture=[i for i,line in enumerate(lines)if line.startswith("[SVUT_COVERAGE_ROW_V1] ")]
    assert capture,"new capture must be real producer output"
    end=[i for i,line in enumerate(lines)if line.startswith("[SVUT_COVERAGE_END_V1]")]
    assert len(end)==1
    variants={
        "missing_end": "".join(line for i,line in enumerate(lines)if i not in end),
        "duplicate_row":"".join(lines[:capture[0]]+[lines[capture[0]]]+lines[capture[0]:]),
        "missing_stream":"".join(line for line in lines if not line.startswith("[SVUT_COVERAGE_")),
    }
    for label,contents in variants.items():
        target_path=work/(label+".log");put(target_path,contents)
        bad=analyze(target_path,runid,task,label,ok=False)
        assert bad["evidence"]["state"]!="complete",bad
        assert bad["funnel"]["counts"]["accepted"]["count"] is None,bad
    # Explicitly diagnostic fault-injection checks the consumer X/Z policy.
    # This is NOT a claim of four-state Verilator simulation: modify only the
    # additive physical-value sideband and never credit unknown as a hit.
    plan_doc=json.loads((project/"svut.project.json").read_text())
    data_id=next(p["id"]for p in plan_doc["ports"]if p["name"]=="req_data")
    unknown_lines=[]
    for line in lines:
        if line.startswith("[SVUT_COVERAGE_ROW_V1] "):
            j=json.loads(line.split(" ",1)[1])
            if j["kind"] in ("OFFER","ACCEPT","COMPLETE") and j["values"].get(data_id)=="00000111":
                j["values"][data_id]="0000011x"
                line="[SVUT_COVERAGE_ROW_V1] "+json.dumps(j,separators=(",",":"))+"\n"
        unknown_lines.append(line)
    unknown=work/"diagnostic_unknown.log";put(unknown,"".join(unknown_lines))
    u=analyze(unknown,runid,task,"diagnostic_unknown")
    target_u=next(p for p in u["points"]if p["id"]=="target_cross")
    assert u["evidence"]["qualification"]=="diagnostic_only" and target_u["stimulated"]["hits"]==0
    assert target_u["stimulated"]["unknown_samples"]==1 and target_u["stimulated"]["covered"] is None
    if a.ui_fixture:
        a.ui_fixture.parent.mkdir(parents=True,exist_ok=True)
        def descriptor(log,r,t):
            return {"project":str(project),"log":str(log),"run":r,"task":t,"log_sha256":digest(log.read_bytes()),
                    "proof_args":[],"seed":"00042","plan":str(spec),"elastic":str(elastic),"dut":str(rtl),"simulator":str(binary)}
        result_descriptor=descriptor(path,runid,task)
        result_descriptor["zero"]=descriptor(empty,erun,etask)
        result_descriptor["scenario"]={**descriptor(spath,sj["run_id"],sj["task_id"]),"proof_args":["--receipt",str(receipt)]}
        put(a.ui_fixture,json.dumps(result_descriptor,indent=2)+"\n")
    print("C01/C02 physical funnel 100/70/60, exact cross and first locator, no-data/identity/tamper gates PASS",flush=True)

if __name__=="__main__":main()
