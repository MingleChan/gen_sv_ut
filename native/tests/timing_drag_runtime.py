"""P02: reviewed 4/2/2 -> 4/0/2 fixed latency, actual three-input-beat DUT,
generated monitor, RM and independent F06 masks. L0 plus limited real HDL.
No simulator output/mutant is synthesized by the host test."""
import argparse
import hashlib
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile

p=argparse.ArgumentParser()
p.add_argument("cli",type=pathlib.Path)
p.add_argument("verilator",type=pathlib.Path)
p.add_argument("--evidence",type=pathlib.Path,required=True)
a=p.parse_args()
cli=a.cli.resolve()
verilator=a.verilator.resolve()
a.evidence.mkdir(parents=True,exist_ok=True)
evidence=a.evidence.resolve()
repo=pathlib.Path(__file__).resolve().parents[2]

def run(label,*args,cwd=None,ok=True,timeout=120):
    args=list(map(str,args))
    print(label,*args,flush=True)
    r=subprocess.run(args,cwd=cwd,text=True,capture_output=True,timeout=timeout)
    (evidence/(label+".log")).write_text("COMMAND "+repr(args)+"\nEXIT "+str(r.returncode)+"\n"+r.stdout+"\n"+r.stderr)
    assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-6000:],r.stderr[-8000:])
    return r.stdout

def replace(path,old,new,count=1):
    text=path.read_text()
    assert text.count(old)==count,(path,old)
    path.write_text(text.replace(old,new))

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

with tempfile.TemporaryDirectory(prefix="p02-real-") as td:
    root=pathlib.Path(td)
    rtl=root/"packet.sv"
    rtl.write_text("""module packet(input logic clk,rst_n,valid_i,
        input logic [7:0] data_i,output logic valid_o,output logic [7:0] result_o);
        logic [3:0] delay_valid;
        logic [7:0] head[4], middle;
        bit corrupt;
        initial corrupt=$test$plusargs("CORRUPT_DRAGGED");
        always_ff @(posedge clk or negedge rst_n) begin
            if(!rst_n)begin
                delay_valid<=0; foreach(head[i])head[i]<=0;middle<=0;
            end else begin
                delay_valid<={delay_valid[2:0],valid_i};
                head[0]<=data_i; for(int i=1;i<4;i++)head[i]<=head[i-1];
                if(delay_valid[0])middle<=data_i;
            end
        end
        assign valid_o=rst_n&&(valid_i||delay_valid[1]||delay_valid[3]);
        // At T0 only beat-1's low nibble is required. T2 observes
        // all three physical input words; T4 independently uses head.
        wire [7:0] sum_head=data_i+8'd1;
        wire [7:0] earlier=head[1]+8'd1;
        wire [7:0] all_beats=head[1]^middle^data_i;
        assign result_o=valid_i ?
            {4'h0,sum_head[3:0]^(corrupt?4'h1:4'h0)}:
            delay_valid[1]?{all_beats[7:4],earlier[3:0]}:
            delay_valid[3]?head[3]+8'h40:8'h00;
    endmodule
    """)
    project=root/"project";run("create",cli,"project-ir","create",rtl,project)
    cfg=json.loads(run("initial_sync",cli,"sync",project))
    cfg["gui"]["instrs"]=[dict(name="PACKET",beats="3",lat="4 2 2",cond="valid_i")]
    req=root/"request.json";req.write_text(json.dumps(cfg))
    run("initial_patch",cli,"patch",project,req,"--apply")
    env=project/"tb/env"
    # Actual user-owned reference and independent F06 rules. Commit these via
    # explicit reviewed-disk sync before requesting the latency edit.
    replace(env/"dut_rm.sv","// USER_CODE_BEGIN: rm1","""// USER_CODE_BEGIN: rm1
        case(out_beat_idx)
            0: exp_txn.result_o=win[0].data_i+8'h40;
            1: exp_txn.result_o=win[0].data_i+8'd1;
            2: exp_txn.result_o=win[0].data_i^win[1].data_i^win[2].data_i;
        endcase
        exp_txn.check_result_o=1'b1;
        """)
    replace(env/"dut_scb.sv","// USER_CODE_BEGIN: required_fields","""// USER_CODE_BEGIN: required_fields
        require_output("PACKET",0,"result_o",8'hff);
        require_output("PACKET",1,"result_o",8'h0f);
        require_output("PACKET",2,"result_o",8'hf0);
        """)
    run("accept_real_user_regions",cli,"sync",project,"--save","--accept-disk")
    before=json.loads((project/"svut.project.json").read_text())
    ids=before["instructions"][0]["output_beats"]
    immutable={name:digest(env/name) for name in ("dut_rm.sv","dut_scb.sv","dut_monitor.sv")}
    desired=json.loads(json.dumps(before))
    desired["instructions"][0]["configuration"]["lat"]="4 0 2"
    req.write_text(json.dumps(desired))
    original={str(f.relative_to(project)):digest(f)for f in project.rglob("*")if f.is_file()}
    preview=json.loads(run("real_review",cli,"project-ir","patch",project,req))
    assert preview["document"]["instructions"][0]["output_beats"]==ids
    assert preview["document"]["obligations"]==before["obligations"]
    assert all(digest(project/name)==sha for name,sha in original.items())
    run("real_apply",cli,"project-ir","patch",project,req,"--accept",preview["review_digest"])
    assert all(digest(env/name)==sha for name,sha in immutable.items())
    assert "{4, 0, 2}" in (env/"dut_protocol.sv").read_text()
    canonical=json.loads((project/"svut.project.json").read_text())
    assert canonical["instructions"][0]["output_beats"]==ids
    run("actual_full_l0",sys.executable,"-B",repo/"benchmarks/lint.py",cwd=project/"sim")
    canonical_files={str(f.relative_to(project)):digest(f)for f in project.rglob("*")if f.is_file()}
    copy=root/"env";shutil.copytree(env,copy)
    # Established Verilator portability-only component copy; production
    # actual clocking, scheduling, comparison and source ordinals unchanged.
    replace(copy/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;")
    replace(copy/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
    replace(copy/"dut_rm.sv","const ref dut_txn win","input dut_txn win")
    for name in ("dut_if.sv","dut_protocol.sv","dut_scb.sv","dut_txn.sv"):
        assert (copy/name).read_bytes()==(env/name).read_bytes()
    harness=root/"bench.sv"
    harness.write_text("""event mon_step_ev;
`include "dut_if.sv"
typedef virtual dut_if dut_vif_t;
`include "dut_logger.sv"
`include "dut_txn.sv"
`include "dut_protocol.sv"
`include "dut_scb.sv"
`include "dut_monitor.sv"
`include "dut_rm.sv"
module p02_actual;
    timeunit 1ns;timeprecision 1ps;
    bit clk=0;
    always #5 clk=~clk;
    dut_if pins(clk);
    packet dut(.clk(clk),.rst_n(pins.rst_n),.valid_i(pins.valid_i),
        .data_i(pins.data_i),.valid_o(pins.valid_o),.result_o(pins.result_o));
    dut_monitor mon;dut_scb scb;dut_rm_multicycle #(3) rm;dut_logger logger;
    mailbox #(dut_txn) in_box,exp_box,act_box;
    task automatic step(bit slot,bit head,logic[7:0] data);
        pins.ut_valid_slot=slot;pins.ut_drv_valid_i=head;pins.ut_drv_data_i=data;
        @(negedge clk);
    endtask
    initial begin
        bit pass,observer;
        in_box=new();exp_box=new();act_box=new();logger=new();
        mon=new("mon",pins,act_box,null,null,logger);
        scb=new("scb",exp_box,act_box,logger);rm=new("rm",3);
        mon.connect_obligations(scb);mon.add_rm_in_mbx(in_box);rm.bind_channels(pins,in_box,exp_box,logger);
        dut_scb::begin_events();
        fork mon.monitor_main_loop();scb.collect_exp_loop();scb.collect_act_loop();rm.run();join_none
        @(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
        step(1,1,8'h15);step(1,0,8'h2b);step(1,0,8'h38);
        repeat(6)step(0,0,0);
        step(1,1,8'h57);step(1,0,8'ha3);step(1,0,8'hbc);
        repeat(8)step(0,0,0);
        if(mon.in_pkt_cnt!=6||mon.out_pkt_cnt!=6||rm.produced_cnt!=6)$fatal(1,"P02 physical input/output count");
        observer=mon.observer_ok();pass=scb.check_and_report();
        dut_scb::end_events();
        $display("[TB_TOP] SIMULATION %s",observer&&pass?"PASS":"FAIL");
        $finish;
    end
    initial begin #10000ns;$fatal(1,"P02 watchdog");end
endmodule
""")
    obj=root/"obj"
    run("actual_class_build",verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20",
        "-j","1","--top-module","p02_actual","--Mdir",obj,"-DPACKET_SVUT_OUT_VALID=valid_o","-I"+str(copy),rtl,harness,
        cwd=root,timeout=400)
    binary=obj/"Vp02_actual"
    schedules={0:4,1:0,2:2}
    masks={0:"11111111",1:"00001111",2:"11110000"}
    result_docs=[]
    for name,flags,bad in (("normal",[],False),("dragged_beat_corrupt",["+CORRUPT_DRAGGED"],True)):
        actual=run(name,binary,"+SVUT_EVENT_RUN=p02","+SVUT_EVENT_TASK="+name,*flags,cwd=root)
        raw=evidence/(name+"-raw.log");raw.write_text(actual)
        audit=json.loads(run(name+"_audit",cli,"audit",raw,"--json","--project",project,
                             "--execution","SUCCESS","--qualification","LIMITED",ok=not bad))
        assert audit["verdict"]==("FAIL" if bad else "COMPLETE"),audit
        assert not audit["judgment"]["formal_pass"] # limited two-state component
        assert audit["event_evidence"]["complete"],audit
        obligations={r["beat"]:r for r in audit["obligations"]}
        assert set(obligations)==set(schedules),obligations
        for b,row in obligations.items():
            assert row["required"]==2 and row["checked"]==2 and row["missed"]==0 and row["diff"]==(2 if bad and b==1 else 0),row
        events=[json.loads(line.split(" ",1)[1])for line in actual.splitlines()if line.startswith("[SVUT_EVENT_V2] ")]
        accepted={r["input_seq"]:r["tick"]for r in events if r["event"]=="ACCEPT" and r["channel"]=="PACKET"}
        compared=[r for r in events if r["event"]=="COMPARE" and r["channel"]=="PACKET" and r["field"]=="result_o"]
        assert len(accepted)==2 and len(compared)==6,(accepted,compared)
        for row in compared:
            assert row["tick"]-accepted[row["input_seq"]]==schedules[row["beat"]],row
            assert row["compare_mask"]==masks[row["beat"]],row
            assert row["result"]==("DIFF" if bad and row["beat"]==1 else "MATCH"),row
        assert len({(r["input_seq"],r["beat"]) for r in compared})==6
        result_docs.append(dict(name=name,verdict=audit["verdict"],obligations=audit["obligations"],events=compared))
    assert all(digest(project/name)==sha for name,sha in canonical_files.items())
    (evidence/"p02-physical-results.json").write_text(json.dumps(result_docs,indent=2))
print("P02 actual three-input-beat fixed DUT real F06 keyed masks and observed sample deadlines; corrupted dragged beat only fails, no formal signoff")
