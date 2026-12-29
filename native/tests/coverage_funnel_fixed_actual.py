"""C01 independent units with actual fixed two-output-beat RTL and F06 RM.
Each input emits two physical output beats, with three required fields total.
Actual static canonical S13 coverage transcript is retained and re-audited.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from p08_class import replace, rows

DUT="""module cov_multi(input logic clk,rst_n,in_valid,
    input logic [7:0] data_i,output logic out_valid,
    output logic [7:0] result_o,output logic carry_o);
    logic valid0,valid1;
    logic [7:0] data0,data1;
    always_ff @(posedge clk or negedge rst_n)begin
        if(!rst_n)begin valid0<=0;valid1<=0;data0<=0;data1<=0;end
        else begin valid0<=in_valid;valid1<=valid0;data0<=data_i;data1<=data0;end
    end
    assign out_valid=rst_n&&(in_valid||valid1);
    assign result_o=in_valid?data_i+8'd1:valid1?data1+8'd2:0;
    assign carry_o=in_valid?data_i[0]:valid1?data1[0]:0;
endmodule
"""
BENCH="""event mon_step_ev;
`include "dut_if.sv"
typedef virtual dut_if dut_vif_t;
`include "dut_logger.sv"
`include "dut_txn.sv"
`include "dut_protocol.sv"
`include "dut_scb.sv"
`include "dut_monitor.sv"
`include "dut_rm.sv"

class independent_rm extends dut_rm_pipe #(0);
    function new();super.new("independent_rm",0);endfunction
    virtual function void calc_pipe_expected(dut_txn in_txn,int unsigned out_beat_idx,ref dut_txn exp_txn);
        exp_txn=init_exp_from_in(in_txn);
        exp_txn.result_o=in_txn.data_i+8'(out_beat_idx+1);
        exp_txn.check_result_o=1;
        exp_txn.carry_o=in_txn.data_i[0];
        exp_txn.check_carry_o=(out_beat_idx==0);
    endfunction
endclass
module c01_multibeat;
    timeunit 1ns;timeprecision 1ps;
    bit clk=0;always #5 clk=~clk;
    dut_if pins(clk);
    cov_multi dut(.clk(clk),.rst_n(pins.rst_n),.in_valid(pins.in_valid),
       .data_i(pins.data_i),.out_valid(pins.out_valid),.result_o(pins.result_o),.carry_o(pins.carry_o));
    dut_monitor mon;
    dut_scb scb;
    independent_rm rm;
    dut_logger logger;
    mailbox #(dut_txn) in_box,exp_box,act_box;
    int inputs=0,outputs=0;
    always @(posedge clk) if(!pins.is_reset_active())begin
        if(pins.in_valid)inputs++;
        if(pins.out_valid)outputs++;
    end
    initial begin
        bit pass,observer;
        in_box=new();exp_box=new();act_box=new();logger=new();
        mon=new("mon",pins,act_box,null,null,logger);
        scb=new("scb",exp_box,act_box,logger);
        mon.connect_obligations(scb);mon.add_rm_in_mbx(in_box);
        rm=new();rm.bind_channels(pins,in_box,exp_box,logger);
        dut_scb::begin_events();
        fork
            mon.monitor_main_loop();scb.collect_exp_loop();scb.collect_act_loop();rm.run();
            begin forever begin @(negedge pins.rst_n);mon.on_reset();scb.on_reset();rm.on_reset();end end
        join_none
        @(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
        pins.s13_run_plusargs();
        repeat(20)@(negedge clk);
        observer=mon.observer_ok();pass=scb.check_and_report();
        $display("[C01_MULTI_PHYSICAL] IN=%0d OUT=%0d",inputs,outputs);
        dut_scb::end_events();$display("[TB_TOP] SIMULATION %s",(observer&&pass)?"PASS":"FAIL");$finish;
    end
    initial begin #100000ns;$fatal(1,"coverage fixed watchdog");end
endmodule
"""
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("cli",type=Path);p.add_argument("repo",type=Path);p.add_argument("verilator",type=Path);p.add_argument("--evidence",type=Path,required=True)
    a=p.parse_args();cli=a.cli.resolve();repo=a.repo.resolve();verilator=a.verilator.resolve()
    a.evidence.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="c01-fixed-",dir=a.evidence.resolve()))
    def put(p,s):p.write_text(s,encoding="utf-8")
    def run(argv,label,cwd=work,ok=True,timeout=120):
        argv=list(map(str,argv));r=subprocess.run(argv,cwd=cwd,text=True,capture_output=True,timeout=timeout)
        put(work/(label+".log"),"COMMAND: "+repr(argv)+"\nRC: "+str(r.returncode)+"\n"+r.stdout+"\n"+r.stderr)
        assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-5000:],r.stderr[-10000:])
        return r
    rtl=work/"cov_multi.sv";put(rtl,DUT);project=work/"project"
    def point(id,phase,predicate):
        return dict(id=id,phase=phase,predicate=predicate,disposition="normal",min_hits=1,reason="")
    plan=dict(schema="svut.coverage.plan.v1",points=[
        point("accepted_5","accept",dict(kind="value",port="data_i",bits="00000101")),
        point("two_outputs","complete",dict(kind="value",port="data_i",bits="00000101")),
        point("second_output","complete",dict(kind="cross",terms=[
            dict(kind="value",port="data_i",bits="00000101"),dict(kind="value",port="result_o",bits="00000111")])),
    ])
    spec=work/"plan.json";put(spec,json.dumps(plan))
    run([cli,"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--scenario-coverage",spec],"canonical_create")
    env=project/"tb/env";protocol=env/"dut_protocol.sv"
    replace(protocol,"tbl = '{ '{\"default\", 0, '{0}} };","tbl = '{ '{\"default\", 1, '{0,2}} };",1)
    replace(protocol,"return auto_out_fire;","return auto_out_fire && (vif.mon_cb.out_valid === 1'b1);",1)
    replace(env/"dut_scb.sv","// USER_CODE_BEGIN: required_fields","""// USER_CODE_BEGIN: required_fields
        require_output("default",0,"result_o");
        require_output("default",0,"carry_o");
        require_output("default",1,"result_o");
        """,1)
    run([cli,"sync",project,"--save","--accept-disk"],"reviewed_user_rules")
    run([sys.executable,"-B",repo/"benchmarks/lint.py"],"whole_project_l0",cwd=project/"sim")
    copy=work/"env";shutil.copytree(env,copy)
    replace(copy/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
    replace(copy/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
    replace(copy/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
    harness=work/"bench.sv";put(harness,BENCH)
    obj=work/"obj"
    run([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20","-j","1",
         "--top-module","c01_multibeat","--Mdir",obj,"-I"+str(copy),rtl,harness],"actual_build",timeout=420)
    binary=obj/"Vc01_multibeat"
    stim=work/"scene.stim";bundle=work/"bundle";receipt=work/"actual.json"
    authored=["idle=1"]
    for v in (5,19,43,55):authored += [f"active=1 pin.in_valid=1 pin.data_i={v}","idle=3"]
    put(stim,"\n".join(authored)+"\n")
    run([cli,"scenario",stim,"--project",project,"--seed","00042","-o",bundle],"canonical_scene")
    replay=json.loads(run([cli,"scenario","run",project,bundle,"--sim",binary,"--case","tc_sanity","--audit",receipt],"actual_static_run").stdout)
    raw=receipt.parent/replay["capture_file"];assert raw.is_file() and replay["coverage_capture_scope_verified"] and replay["raw_log_verified"],replay
    log=raw.read_text();assert "[C01_MULTI_PHYSICAL] IN=4 OUT=8" in log,log[-12000:]
    event=rows(log);assert sum(e["event"]=="ACCEPT"for e in event)==4 and sum(e["event"]=="COMPLETE"for e in event)==8
    audit=json.loads(run([cli,"audit",raw,"--json"],"raw_e01").stdout)
    assert audit["verdict"]=="COMPLETE" and sum(o["required"]for o in audit["obligations"])==12,audit
    result=json.loads(run([cli,"coverage","analyze",project,raw,"--run",replay["run_id"],"--task",replay["task_id"],
        "--log-sha256",hashlib.sha256(raw.read_bytes()).hexdigest(),"--receipt",receipt],"coverage_analysis").stdout)
    assert result["evidence"]["state"]=="complete" and result["evidence"]["qualification"]=="scenario_receipt_limited",result
    assert result["formal_signoff"] is False
    c=result["funnel"]["counts"]
    for name,n,unit in (("accepted",4,"input_transaction"),("compared_transactions",4,"input_transaction"),
        ("planned_outputs",8,"output_beat"),("completed_outputs",8,"output_beat"),("required",12,"field_obligation"),
        ("checked",12,"field_obligation"),("missed",0,"field_obligation")):
        assert c[name]["count"]==n and c[name]["unit"]==unit,(name,c)
    assert c["driven"]["count"] is None and c["generated"]["count"] is None
    p={x["id"]:x for x in result["points"]}
    for k,n in (("accepted_5",1),("two_outputs",2),("second_output",1)):
        assert p[k]["stimulated"]["hits"]==p[k]["verified"]["hits"]==n,p
    assert p["second_output"]["stimulated"]["first"]["beat"]==1
    print("C01 actual fixed multibeat independently proven: 4 transactions/8 beats/12 field obligations; raw scenario receipt verified",flush=True)

if __name__=="__main__":main()
