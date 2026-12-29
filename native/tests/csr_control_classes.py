"""Actual generated P09 control agent, interface, primary driver, monitor,
immutable txn copy, declared reference model, F06 scoreboard, E01 receipt.
Full generated unmodified commercial TB static lint is separate from the
real Verilator generated-component simulation; no commercial qualification.
"""
import argparse
import json
import os
import re
from pathlib import Path
import subprocess
import tempfile
from csr_control_contract import declaration,dut_source,APB_NAMES,AXI_NAMES,P08,run

def replace(path,old,new):
    s=path.read_text();assert s.count(old)==1,(path,old,s.count(old))
    path.write_text(s.replace(old,new))

def static(project):
    from pyslang.driver import Driver
    before=Path.cwd()
    try:
        os.chdir(project/"sim");d=Driver();d.addStandardArgs()
        assert d.parseCommandLine("slang --top tb_top --timescale 1ns/1ps -DUT_ENABLE_SVA -f ../rtl/rtl.f -f ../tb/tb.f")
        assert d.processOptions() and d.parseAllSources()
        c=d.createCompilation();d.reportCompilation(c,False);assert d.reportDiagnostics(False)
        assert [x.name for x in c.getRoot().topInstances]==["tb_top"]
    finally:os.chdir(before)

def bench(protocol,agent_wiring):
    ports=APB_NAMES if protocol=="apb4" else AXI_NAMES
    ctlpins=",".join(f".{name}(pins.{name})" for name in ports)
    return f"""
event mon_step_ev;
`include "dut_if.sv"
typedef virtual dut_if dut_vif_t;
`include "dut_logger.sv"
`include "dut_txn.sv"
`include "dut_protocol.sv"
`include "dut_scb.sv"
`include "dut_monitor.sv"
`include "dut_rm.sv"
`include "dut_driver.sv"

module p09_classes;
    timeunit 1ns;timeprecision 1ps;
    bit clk=0;always #5 clk=~clk;
    dut_if pins(clk);
{agent_wiring}
    csr_datapath dut(.clk(clk),.rst_n(pins.rst_n),
        .req_valid(pins.req_valid),.req_ready(pins.req_ready),.req_data(pins.req_data),
        .rsp_valid(pins.rsp_valid),.rsp_ready(pins.rsp_ready),.rsp_data(pins.rsp_data),{ctlpins});
    dut_monitor mon;
    dut_scb scb;
    p09_declared_rm rm;
    dut_driver drv;
    dut_logger logger;
    mailbox #(dut_txn) in_box,exp_box,act_box,drv_box,cov_in,cov_out;

    task automatic send_data(input logic [7:0] raw);
        dut_txn item=new();
        longint unsigned old=drv.p08_returned_cnt;
        item.req_data=raw;
        dut_protocol::apply_ctrl_defaults(item);
        drv_box.put(item);
        for(int i=0;drv.p08_returned_cnt==old;i++)begin
            if(i>256)$fatal(1,"generated driver waiting too long");
            @(negedge clk);
        end
    endtask
    task automatic drain();
        repeat(80) @(negedge clk);
        if(mon.has_pending_out_windows()||!scb.is_idle()||rm.busy())
            $fatal(1,"production data pipeline did not drain");
    endtask
    initial begin
        dut_txn saved,clone,expected;
        bit observer_ok,scb_ok,control_ok,guard_ok;
        in_box=new();exp_box=new();act_box=new();drv_box=new(1);cov_in=new();cov_out=new();logger=new();
        mon=new("mon",pins,act_box,cov_in,cov_out,logger);
        scb=new("scb",exp_box,act_box,logger);
        rm=new("p09_production_model");drv=new("drv",pins,drv_box,logger);
        mon.connect_obligations(scb);mon.add_rm_in_mbx(in_box);rm.bind_channels(pins,in_box,exp_box,logger);
        dut_scb::begin_events();
        fork
            mon.monitor_main_loop();
            scb.collect_exp_loop();
            scb.collect_act_loop();
            rm.run();
            drv.run();
        join_none
        repeat(3)@(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
        pins.p09_start_phase(0);
        if(pins.p09_phase_ready&&!pins.p09_failed)begin
            send_data(8'h3);send_data(8'h8);drain();
            // Real accepted monitor txn stores the prior committed image.
            if(!cov_in.try_get(saved)||!saved.p09_valid||saved.p09_snapshot!==32'h005af034)
                $fatal(1,"physical ACCEPT snapshot missing / wrong");
            clone=saved.clone();
            if(clone.p09_snapshot!==saved.p09_snapshot||clone.p09_epoch!=saved.p09_epoch||clone.p09_version!=saved.p09_version)
                $fatal(1,"production clone lost immutable snapshot");
            pins.rst_n=0;
            drv.on_reset();mon.on_reset();scb.on_reset();rm.on_reset();
            repeat(3)@(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
            pins.p09_start_phase(1);
            if(pins.p09_phase_ready&&!pins.p09_failed)begin
                send_data(8'h2);drain();
                if(pins.p09_snapshot!==32'h005aff09||pins.p09_epoch==clone.p09_epoch)
                    $fatal(1,"new physical epoch config not installed");
                // Delay consuming the actual original sample until AFTER
                // a later configuration/reset. The actual generated RM
                // must return 0x37 based on old stable snapshot, not 0x0c.
                rm.calc_expected(clone,expected);
                if(expected==null||expected.rsp_data!==8'h37||!expected.check_rsp_data)
                    $fatal(1,"declared RM read mutable CSR instead of captured ACCEPT value");
                $display("P09_ACTUAL_IMMUTABLE_SNAPSHOT OLD=%h NEW=%h EXPECTED=%h",clone.p09_snapshot,pins.p09_snapshot,expected.rsp_data);
            end
        end
        guard_ok=mon.p08_check_driver_count(drv.p08_accepted_cnt);
        observer_ok=mon.observer_ok();scb_ok=scb.check_and_report();
        control_ok=pins.p09_report_ok();pins.p09_report();
        dut_scb::end_events();
        $display("[TB_TOP] SIMULATION %s",(guard_ok&&observer_ok&&scb_ok&&control_ok&&!logger.error_cnt)?"PASS":"FAIL");
        $finish;
    end
    initial begin #30000ns;$fatal(1,"P09 actual classes watchdog");end
endmodule
"""

def main():
    ap=argparse.ArgumentParser();ap.add_argument("cli",type=Path);ap.add_argument("verilator",type=Path)
    ap.add_argument("--evidence",type=Path,required=True);a=ap.parse_args()
    cli=a.cli.resolve();verilator=a.verilator.resolve();a.evidence.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="p09-class-",dir=a.evidence))
    for protocol in ("apb4","axi4_lite"):
        folder=work/protocol;folder.mkdir();rtl=folder/"dut.sv";rtl.write_text(dut_source(protocol))
        csr=folder/"csr.json";csr.write_text(json.dumps(declaration(protocol)))
        p08=folder/"p08.json";p08.write_text(json.dumps(P08))
        project=folder/"project"
        run([cli,"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--elastic",p08,"--csr",csr],folder)
        static(project)
        env=project/"tb/env"
        # Established P08/E03 Verilator-only adaptation of generated class
        # copy: no P09 logic, model, monitor snapshot or physical FSM change.
        replace(env/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;")
        s=(env/"dut_rm.sv").read_text();assert s.count("@(vif.mon_step_ev)")==2
        (env/"dut_rm.sv").write_text(s.replace("@(vif.mon_step_ev)","@(mon_step_ev)"))
        replace(env/"dut_rm.sv","const ref dut_txn win","input dut_txn win")
        replace(env/"dut_driver.sv","            #0;","            #1ps;")
        top=(project/"tb/tb_top.sv").read_text()
        begin=top.index("// SVUT_P09_AGENT_BEGIN")
        end=top.index("// SVUT_P09_AGENT_END",begin)
        wiring=top[begin:end].replace("dut_if_inst.","pins.")
        h=folder/"class_tb.sv";h.write_text(bench(protocol,wiring))
        obj=folder/"obj";build=run([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-j","1",
            "-CFLAGS","-std=c++20","--top-module","p09_classes","--Mdir",obj,"-I"+str(env),rtl,env/"dut_csr_agent.sv",h],
            folder,success=None,timeout=420)
        (folder/"build.log").write_text(build.stdout+build.stderr);assert build.returncode==0,build.stderr[-12000:]
        for case,options,ok in [("normal",[],True),("bad_effect",["+BAD_EFFECT"],False),("response_error",["+ERROR_WRITE"],False)]:
            sim=run([obj/"Vp09_classes","+SVUT_EVENT_RUN=p09_"+case,"+SVUT_EVENT_TASK=tc_sanity_1",*options],
                folder,success=None,timeout=50)
            log=folder/(case+".log");log.write_text(sim.stdout+sim.stderr)
            result=json.loads(run([cli,"audit",log,"--json","--project",project,"--qualification","LIMITED","--smoke"],folder,success=None).stdout)
            assert (result["verdict"]=="COMPLETE")==ok and not result["judgment"]["formal_pass"],(case,sim.stdout[-10000:],result)
            if case=="normal":
                assert "P09_ACTUAL_IMMUTABLE_SNAPSHOT" in sim.stdout
                assert result["elastic"]["accepted"]==3 and result["elastic"]["completed"]==3,result
                # Real class receipt bound to the canonical P09 plan: a
                # shortened but internally balanced command denominator must
                # not pass; neither may detached ordinary PASS replace real
                # P08 and E03 evidence. No synthetic positive receipt.
                lowered,n=re.subn(r"(\[SVUT_P09_SUMMARY_V1\].*? STARTED=)8( COMPLETED=)8",r"\g<1>1\g<2>1",sim.stdout)
                assert n==1,sim.stdout
                stripped_events="\n".join(line for line in sim.stdout.splitlines()
                    if not line.startswith(("[SVUT_EVENTS_", "[SVUT_EVENT_V2]"))) +"\n"
                stripped_p08="\n".join(line for line in sim.stdout.splitlines()
                    if not line.startswith("[P08_SUMMARY]"))+"\n"
                assert stripped_events!=sim.stdout and "[SVUT_EVENTS_" not in stripped_events
                assert stripped_p08!=sim.stdout and "[P08_SUMMARY]" not in stripped_p08
                for label,lines in [("shortened",lowered),("no_e03",stripped_events),("no_p08",stripped_p08)]:
                    tampered=folder/(label+".log");tampered.write_text(lines)
                    bad=json.loads(run([cli,"audit",tampered,"--json","--project",project,"--qualification","LIMITED","--smoke"],folder,success=None).stdout)
                    assert bad["verdict"]!="COMPLETE" and not bad["judgment"]["formal_pass"],(label,bad)

            elif case=="bad_effect":
                assert result["elastic"]["accepted"]==3 and "KIND=DIFF" in sim.stdout,(case,result)
            else:
                assert result["elastic"]["accepted"]==0 and result["elastic"]["completed"]==0,result
        print("P09 actual generated class integration",protocol,"pass",flush=True)
if __name__=="__main__":main()
