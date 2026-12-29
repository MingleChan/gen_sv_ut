"""P08 L2 candidate: generated real driver/monitor/RM/SCB, actual DUT RTL.
Use the same narrow two-state class compatibility adaptation as E03.
No claim about the full virtual-interface commercial TB or X/Z in Verilator.
"""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile
import re
from p08_protocol import project,invoke

def replace(path,old,new,expected=None):
    raw=path.read_text(encoding="utf8")
    assert old in raw,(path,old)
    if expected is not None:assert raw.count(old)==expected,(path,raw.count(old),expected)
    path.write_text(raw.replace(old,new),encoding="utf8")

def bench(tagged):
    connections="""
    ,.req_epoch(pins.req_epoch), .req_seq(pins.req_seq),
    .rsp_epoch(pins.rsp_epoch), .rsp_seq(pins.rsp_seq),
    .flush(pins.flush), .kill(pins.kill), .kill_epoch(pins.kill_epoch), .kill_seq(pins.kill_seq)
""" if tagged else ""
    raw_tags="""
        pins.ut_drv_req_epoch=pins.ut_epoch;
        pins.ut_drv_req_seq=tag;
        pins.ut_drv_flush=flush;
        pins.ut_drv_kill=kill;
        pins.ut_drv_kill_epoch=pins.ut_epoch;
        pins.ut_drv_kill_seq=kill_tag;
""" if tagged else ""
    cancel_tests="""
        else if (scenario=="flush_same") begin
            step(1,8'h11,0,0);
            step(1,8'h22,1,0);
            step(1,8'h33,2,0,1);
            step(0,0,0,1);
        end else if (scenario=="kill_nonhead") begin
            step(1,8'h11,0,0);
            step(1,8'h22,1,0);
            step(1,8'h33,2,0);
            step(0,0,0,0,0,1,1);
            step(0,0,0,1);
        end else if (scenario=="all_cancel") begin
            step(1,8'h11,0,0);
            step(1,8'h22,1,0);
            step(0,0,0,0,1);
            step(0,0,0,1);
        end
""" if tagged else ""
    return f"""event mon_step_ev;
`include "dut_if.sv"
typedef virtual dut_if dut_vif_t;
`include "dut_logger.sv"
`include "dut_txn.sv"
`include "dut_protocol.sv"
`include "dut_scb.sv"
`include "dut_monitor.sv"
`include "dut_rm.sv"
`include "dut_driver.sv"

// Fault-only subclass. Case 1 repeats the real physical transfer twice
// within one ordinary driver call; case 2 claims a second returned request
// while no second physical transfer occurs. The generated monitor, SCB,
// RM, wire DUT, and independent count-check method are not replaced.
class p08_fault_driver extends dut_driver;
    int fault_kind;
    int attempts=0;
    function new(string driver_name,dut_vif_t interface_vif,
                 mailbox #(dut_txn) box,dut_logger logger,int selected_fault);
        super.new(driver_name,interface_vif,box,logger);
        fault_kind=selected_fault;
    endfunction
    virtual task drive_one_txn(dut_txn txn);
        attempts++;
        if(fault_kind==2&&attempts==2) begin
            p08_accepted=1;
            return;
        end
        super.drive_one_txn(txn);
        if(fault_kind==1&&p08_accepted) begin
            @(vif.mon_cb);
            super.drive_one_txn(txn);
        end
    endtask
endclass

module p08_dynamic;
    timeunit 1ns;timeprecision 1ps;
    bit clk=0;
    dut_if pins(clk);
    { 'tagged_fifo' if tagged else 'elastic_pipe' } dut(
        .clk(clk),.rst_n(pins.rst_n),
        .req_valid(pins.req_valid),.req_ready(pins.req_ready),.req_data(pins.req_data),
        .rsp_valid(pins.rsp_valid),.rsp_ready(pins.rsp_ready),.rsp_data(pins.rsp_data),
        .unused(pins.unused)
        {connections}
    );
    dut_monitor mon;
    dut_scb scb;
    dut_rm_comb rm;
    dut_driver drv;
    p08_fault_driver faulty;
    dut_logger logger;
    mailbox #(dut_txn) in_box,exp_box,act_box,drv_box,cov_in,cov_out;
    string scenario;
    always #5 clk=~clk;

    // A negative directed raw input changes physical pins at the opposite
    // edge, bypassing only the normal driver. The real DUT and generated
    // monitor, RM, F06 and event emitter remain unchanged.
    task automatic step(bit valid,logic [7:0] data,longint unsigned tag,bit ready,
                        bit flush=0,bit kill=0,longint unsigned kill_tag=0);
        pins.ut_drive_epoch=pins.ut_epoch;
        pins.ut_valid_slot=valid;
        pins.ut_drv_req_valid=valid;
        pins.ut_drv_req_data=data;
        pins.ut_drv_rsp_ready=ready;
{raw_tags}
        @(negedge clk);
    endtask

    initial begin
        int unsigned n=1;
        dut_txn item;
        bit pass,observer,normal_driver=0;
        longint unsigned returned;
        if(!$value$plusargs("CASE=%s",scenario))$fatal(1,"Missing CASE");
        void'($value$plusargs("N=%d",n));
        in_box=new();exp_box=new();act_box=new();drv_box=new(1);cov_in=new();cov_out=new();
        logger=new();
        mon=new("mon",pins,act_box,cov_in,cov_out,logger);
        scb=new("scb",exp_box,act_box,logger);
        rm=new("rm");
        if(scenario=="driver_duplicate") begin
            faulty=new("drv",pins,drv_box,logger,1);
            drv=faulty;
        end else if(scenario=="driver_overclaims") begin
            faulty=new("drv",pins,drv_box,logger,2);
            drv=faulty;
        end else drv=new("drv",pins,drv_box,logger);
        mon.connect_obligations(scb);
        mon.add_rm_in_mbx(in_box);
        rm.bind_channels(pins,in_box,exp_box,logger);
        dut_scb::begin_events();
        fork
            mon.monitor_main_loop();
            scb.collect_exp_loop();
            scb.collect_act_loop();
            rm.run();
        join_none
        @(negedge clk);
        pins.rst_n=1;
        pins.ut_drive_epoch=pins.ut_epoch;
        if(scenario=="request_unstable") begin
            step(1,8'h11,0,1);
            step(1,8'h22,0,1);
            repeat(9) step(1,8'h22,0,1);
            step(0,0,0,1);
        end else if(scenario=="withdraw") begin
            step(1,8'h11,0,1);
            step(0,0,0,1);
        end else if(scenario=="reset_offer") begin
            step(1,8'h11,0,1);
            pins.rst_n=0;
            mon.on_reset();scb.on_reset();rm.on_reset();
            @(negedge clk);
            pins.rst_n=1;
            pins.ut_drive_epoch=pins.ut_epoch;
            repeat(9) step(1,8'h22,0,1);
            step(0,0,0,1);
        end
{cancel_tests}
        else begin
            normal_driver=1;
            fork drv.run();join_none
            repeat(n) begin
                item=new();
                item.req_data=8'h55; // Equal payloads test ordered-mode honesty.
                dut_protocol::apply_ctrl_defaults(item);
                returned=drv.p08_returned_cnt;
                drv_box.put(item);
                // Tool backend evaluates a level-sensitive class-member
                // wait trigger before module initial class construction.
                // Poll on actual opposite clock edges after construction;
                // never synthesize driver progress or ACCEPT.
                for(int waited=0; drv.p08_returned_cnt==returned; waited++) begin
                    if(waited>=512)$fatal(1,"P08 actual driver did not return");
                    @(negedge clk);
                end
            end
        end
        repeat(620) @(negedge clk);
        // Same generated count guard called by dut_env.check_and_report.
        // Raw pin scenarios have no normal driver owner (as in S13 replay).
        if(normal_driver) void'(mon.p08_check_driver_count(drv.p08_accepted_cnt));
        observer=mon.observer_ok();
        pass=scb.check_and_report();
        $display("P08_ACTUAL_COVERAGE IN=%0d OUT=%0d DRIVER_ACCEPT=%0d",cov_in.num(),cov_out.num(),drv.driven_cnt);
        dut_scb::end_events();
        $display("[TB_TOP] SIMULATION %s", (observer&&pass)?"PASS":"FAIL");
        $finish;
    end
    initial begin #1000000ns;$fatal(1,"p08 dynamic watchdog");end
endmodule
"""

def rows(log):
    return [json.loads(line.split(" ",1)[1]) for line in log.splitlines() if line.startswith("[SVUT_EVENT_V2] ")]

def verify(cli,work,log,mode,case,verdict,expect):
    path=work/(mode+"-"+case+".log")
    path.write_text(log,encoding="utf8")
    result=json.loads(invoke([cli,"audit",path,"--json","--event-window"],work,verdict=="COMPLETE").stdout)
    (work/(mode+"-"+case+".json")).write_text(json.dumps(result,indent=2))
    assert result["verdict"]==verdict,(result,log[-10000:])
    assert result["judgment"]["formal_pass"] is False and result["judgment"]["qualification"]=="LIMITED",result
    assert result["elastic"]["mode"]==mode
    for key,value in expect.items():
        if key=="issue":
            assert f"[FLOW_ISSUE] KIND={value} " in log,log[-8000:]
        else:assert result["elastic"][key]==value,(key,value,result)
    rs=rows(log)
    assert result["event_evidence"]["complete"],result
    assert [r["event_seq"] for r in rs]==list(range(1,len(rs)+1)),rs
    assert all(r["run_id"]=="p08" and r["task_id"]==case for r in rs)
    accepted=[r for r in rs if r["event"]=="ACCEPT"]
    available=[r for r in rs if r["event"]=="AVAILABLE"]
    complete=[r for r in rs if r["event"]=="COMPLETE"]
    assert len(accepted)==result["elastic"]["accepted"]
    assert len(complete)==result["elastic"]["completed"]
    assert len({(r["epoch"],r["input_seq"]) for r in available})==len(available)
    assert all(r["input_seq"] is None for r in rs if r["result"]=="EXTRA")
    if case.startswith("rsp_stall") or case=="consume_boundary":
        n=int(case.split("_")[-1]) if case.startswith("rsp_stall") else 128
        by={(r["epoch"],r["input_seq"]):r["tick"] for r in complete}
        assert all(by[(r["epoch"],r["input_seq"])]-r["tick"]==n for r in available),rs
    if case=="zero":
        assert accepted[0]["tick"]==available[0]["tick"]==complete[0]["tick"],rs
    if case=="flush_same":
        cancel=[r for r in rs if r["event"]=="CANCEL" and r["field"]=="FLUSH"]
        assert len(cancel)==2 and cancel[0]["tick"]==accepted[-1]["tick"]
        assert cancel[-1]["event_seq"]<accepted[-1]["event_seq"],rs
    if case=="full_exchange":
        assert {r["tick"] for r in accepted}&{r["tick"] for r in complete},rs
    if case in ("driver_duplicate","driver_overclaims"):
        # Both actually consumed words that physically existed still match.
        # Only the independent driver-versus-physical count gate rejects.
        f06=result["obligations"][0]
        assert f06["checked"]==f06["required"]==result["elastic"]["completed"] and f06["missed"]==0,result
        first=result["event_evidence"]["first_error"]
        assert first["event"]=="ISSUE" and first["result"]=="FAIL" and first["field"]=="DRIVER_COUNT",result
        cov=re.search(r"P08_ACTUAL_COVERAGE IN=(\d+) OUT=(\d+) DRIVER_ACCEPT=(\d+)",log)
        assert cov and int(cov[1])==result["elastic"]["accepted"] and int(cov[2])==result["elastic"]["completed"],log
        assert int(cov[3])==(1 if case=="driver_duplicate" else 2),log
        assert int(cov[3])!=int(cov[1]),log
    if verdict=="COMPLETE":
        assert result["obligations"][0]["checked"]==result["elastic"]["completed"],result
        assert result["obligations"][0]["required"]==result["elastic"]["accepted"]-result["elastic"]["cancelled"],result
        cov=re.search(r"P08_ACTUAL_COVERAGE IN=(\d+) OUT=(\d+) DRIVER_ACCEPT=(\d+)",log)
        assert cov and int(cov[1])==len(accepted) and int(cov[2])==len(complete),log[-8000:]
        if case not in ("flush_same","kill_nonhead","reset_offer"):
            assert int(cov[3])==len(accepted)
    print("P08",mode,case,verdict,"actual",result["elastic"],flush=True)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli",type=Path);parser.add_argument("verilator",type=Path)
    parser.add_argument("--evidence",type=Path,required=True)
    args=parser.parse_args();cli=args.cli.resolve();verilator=args.verilator.resolve()
    base=args.evidence.resolve();base.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="run-",dir=base));print("P08 evidence",work,flush=True)
    # Use exact generated native files, never the independent old FLOW bench.
    for tagged in (False,True):
        mode="ordered_tagged" if tagged else "ordered_untagged"
        src,generated,doc=project(cli,work,tagged)
        env=generated/"tb/env"
        # Original complete TB + SVA lint is a separate L0 evidence command.
        # Tool limitations: virtual-interface event and const-ref class array
        # are the same two established E03 constraints. #0 yield is converted
        # to 1ps in this *test copy* only (10ns clock; no accepting edge moved).
        replace(env/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
        replace(env/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
        replace(env/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
        replace(env/"dut_driver.sv","            #0;","            #1ps;",1)
        # User-owned RM calculates an independently specified echo result.
        rm=env/"dut_rm.sv";raw=rm.read_text()
        begin=raw.index("// USER_CODE_BEGIN: rm0")
        finish=raw.index("// USER_CODE_END: rm0",begin)
        raw=raw[:begin]+"""// USER_CODE_BEGIN: rm0
        if($test$plusargs("SILENT")) begin exp_txn=null;return;end
        exp_txn.rsp_data = in_txn.req_data;
        exp_txn.check_rsp_data = 1'b1;
        """+raw[finish:]
        rm.write_text(raw,encoding="utf8")
        harness=work/(mode+"_bench.sv");harness.write_text(bench(tagged),encoding="utf8")
        obj=work/(mode+"_obj")
        command=[verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps",
                 "-CFLAGS","-std=c++20","-j","1","--top-module","p08_dynamic",
                 "--Mdir",obj,"-I"+str(env),src,harness]
        r=subprocess.run(list(map(str,command)),cwd=work,capture_output=True,text=True,timeout=360)
        (work/(mode+"-build.log")).write_text(r.stdout+"\n"+r.stderr)
        assert r.returncode==0,(mode,r.stdout[-5000:],r.stderr[-9000:])
        exe=obj/"Vp08_dynamic"
        # One compile per distinct physical DUT. Runtime variants mutate the
        # real RTL or source driver pins, not expected audit text.
        tests=[
            ("normal",["+N=3"],"COMPLETE",dict(accepted=3,completed=3,errors=0)),
            ("req_stall_1",["+REQ_STALL=1"],"COMPLETE",dict(accepted=1,completed=1)),
            ("req_stall_8",["+REQ_STALL=8"],"COMPLETE",dict(accepted=1,completed=1)),
            ("req_stall_100",["+REQ_STALL=100"],"COMPLETE",dict(accepted=1,completed=1)),
            ("rsp_stall_1",["+SVUT_RSP_STALL=1"],"COMPLETE",dict(accepted=1,completed=1)),
            ("rsp_stall_8",["+SVUT_RSP_STALL=8"],"COMPLETE",dict(accepted=1,completed=1)),
            ("rsp_stall_100",["+SVUT_RSP_STALL=100"],"COMPLETE",dict(accepted=1,completed=1)),
            ("ready_boundary",["+REQ_STALL=128"],"COMPLETE",dict(accepted=1,wait_ready=0)),
            ("ready_late",["+REQ_STALL=129"],"FAIL",dict(wait_ready=1,issue="WAIT_READY")),
            ("available_boundary",["+DUT_LAT=500"],"COMPLETE",dict(accepted=1,wait_available=0)),
            ("available_late",["+DUT_LAT=501"],"FAIL",dict(wait_available=1,issue="WAIT_AVAILABLE")),
            ("permanent_missing",["+NO_RESPONSE"],"FAIL",dict(wait_available=1,issue="WAIT_AVAILABLE")),
            ("consume_boundary",["+SVUT_RSP_STALL=128"],"COMPLETE",dict(accepted=1,wait_consume=0)),
            ("consume_late",["+SVUT_RSP_STALL=129"],"FAIL",dict(wait_consume=1,issue="WAIT_CONSUME")),
            ("request_unstable",["+REQ_STALL=8"],"FAIL",dict(issue="REQ_UNSTABLE")),
            ("withdraw",["+REQ_STALL=8"],"FAIL",dict(issue="REQ_UNSTABLE")),
            ("rsp_unstable",["+RSP_UNSTABLE","+SVUT_RSP_STALL=8"],"FAIL",dict(issue="RSP_UNSTABLE")),
            ("corrupt",["+CORRUPT"],"FAIL",dict(accepted=1,completed=1)),
            ("silent",["+SILENT"],"FAIL",dict(accepted=1,completed=1)),
            ("full_exchange",["+N=8","+SVUT_RSP_STALL=8"],"COMPLETE",dict(accepted=8,completed=8,errors=0)),
            ("reset_offer",["+REQ_STALL=8"],"COMPLETE",dict(accepted=1,completed=1,cancelled=0)),
        ]
        if not tagged:
            tests.extend([
                ("zero",["+ZERO"],"COMPLETE",dict(accepted=1,completed=1,errors=0)),
                ("driver_duplicate",[],"FAIL",dict(accepted=2,completed=2,errors=1,issue="DRIVER_COUNT")),
                ("driver_overclaims",["+N=2"],"FAIL",dict(accepted=1,completed=1,errors=1,issue="DRIVER_COUNT")),
            ])
        else:
            tests.extend([
                ("tag_gap",["+TAG_GAP"],"FAIL",dict(issue="GAP")),
                ("tag_replay",["+TAG_REPLAY","+N=2"],"FAIL",dict(issue="REPLAY")),
                ("tag_stale",["+TAG_STALE"],"FAIL",dict(issue="STALE")),
                ("flush_same",[],"COMPLETE",dict(accepted=3,cancelled=2,completed=1)),
                ("kill_nonhead",[],"COMPLETE",dict(accepted=3,cancelled=1,completed=2)),
                ("all_cancel",[],"FAIL",dict(accepted=2,cancelled=2,completed=0)),
            ])
        for case,plus,verdict,expect in tests:
            r=invoke([exe,"+CASE="+case,"+SVUT_EVENT_RUN=p08","+SVUT_EVENT_TASK="+case]+plus,work,timeout=60)
            verify(cli,work,r.stdout,mode,case,verdict,expect)
    print("P08 real generated class/RTL subset complete. Full UVS/UVD four-state and Reactive SVA remain separate.")

if __name__=="__main__":main()
