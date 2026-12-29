"""P06 actual generated ID-ordered protocol. The DUT owns its response
scheduler. No expected result is derived from monitor-selected response data.
Run canonical generation and unmodified full project L0; the actual
Verilator classes only use the established P08 E03 compatibility adaptations.
"""
import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from p08_class import replace, rows
from p08_protocol import ROOT

def configuration(witness=False,exclusive=False):
    d=dict(mode="id_ordered",request_valid="req_valid",request_ready="req_ready",
        response_valid="rsp_valid",response_ready="rsp_ready",
        request_id="req_id",response_id="rsp_id",request_payload=["req_data"],response_payload=["rsp_data"],
        flush="flush",same_id_depth=1 if exclusive else 2,reuse="exclusive" if exclusive else "ordered_reuse",
        capacity=4,wait_ready=16,wait_available=30,wait_consume=12)
    if witness:
        d.update(request_epoch="req_epoch",request_seq="req_seq",response_epoch="rsp_epoch",response_seq="rsp_seq")
    return d

def rtl(witness):
    tags=",input logic [63:0] req_epoch,req_seq,output logic [63:0] rsp_epoch,rsp_seq" if witness else ""
    save_tags="epochs[free_slot]=req_epoch; seqs[free_slot]=req_seq;" if witness else ""
    show_tags="rsp_epoch=epochs[pick]; rsp_seq=seqs[pick];" if witness else ""
    reset_tags="rsp_epoch=0; rsp_seq=0;" if witness else ""
    # DUT stores and schedules its real accepted words. B-first priority,
    # then per-ID order; fault mode chooses a younger A (identical data
    # in witness variant) or returns a genuinely unaccepted wire ID.
    return r"""module id_pipe(input logic clk,rst_n,flush,
 input logic req_valid,output logic req_ready,input logic [1:0] req_id,input logic [7:0] req_data,
 output logic rsp_valid,input logic rsp_ready,output logic [1:0] rsp_id,output logic [7:0] rsp_data
 TAG_PORTS);
 logic[7:0] live;
 logic[1:0] ids[8];
 logic[7:0] words[8];
 longint unsigned ages[8],epochs[8],seqs[8];
 int accepted_total,completed_total,cycle,rsp_slot,threshold,req_stall;
 bit started,bad_id,reorder,unstable,corrupt,no_response,no_ready;
 initial begin
   threshold=3;req_stall=0;
   void'($value$plusargs("THRESHOLD=%d",threshold));
   void'($value$plusargs("REQ_STALL=%d",req_stall));
   bad_id=$test$plusargs("BAD_ID");reorder=$test$plusargs("REORDER_A");
   unstable=$test$plusargs("RSP_UNSTABLE");corrupt=$test$plusargs("CORRUPT");
   no_response=$test$plusargs("NO_RESPONSE");no_ready=$test$plusargs("NO_READY");
 end
 assign req_ready=rst_n&&!no_ready&&cycle>=req_stall&&live!=8'hff;
 always @(posedge clk or negedge rst_n) begin
    int free_slot,pick;
    if(!rst_n) begin
       live=0;accepted_total=0;completed_total=0;cycle=0;rsp_slot=-1;
       rsp_valid=0;rsp_id=0;rsp_data=0;started=0;RESET_TAGS
    end else begin
       cycle=cycle+1;
       if(flush) begin
          $display("[P06_TEST_WIRE] FLUSH TICK=%0d",cycle);
          live=0;rsp_valid=0;rsp_slot=-1;
       end
       if(rsp_valid&&rsp_ready) begin
          $display("[P06_TEST_WIRE] COMPLETE ID=%0d DATA=%0d AGE=%0d",rsp_id,rsp_data,ages[rsp_slot]);
          live[rsp_slot]=0;rsp_valid=0;completed_total=completed_total+1;
       end else if(rsp_valid&&unstable) begin
          rsp_id=rsp_id^2'b01;
       end
       if(req_valid&&req_ready) begin
          free_slot=-1;
          for(int i=0;i<8;i++)if(!live[i]&&free_slot<0)free_slot=i;
          if(free_slot<0)$fatal(1,"test DUT physical overflow");
          live[free_slot]=1;ids[free_slot]=req_id;words[free_slot]=req_data;
          ages[free_slot]=accepted_total;SAVE_TAGS
          $display("[P06_TEST_WIRE] ACCEPT ID=%0d DATA=%0d AGE=%0d",req_id,req_data,accepted_total);
          accepted_total=accepted_total+1;
       end
       if(accepted_total>=threshold)started=1;
       if(!rsp_valid&&started&&!no_response) begin
          pick=-1;
          // First choose one older B if present, physically crossing A.
          if(completed_total==0)
            for(int i=0;i<8;i++)if(live[i]&&ids[i]==2&&(pick<0||ages[i]<ages[pick]))pick=i;
          if(pick<0)
            for(int i=0;i<8;i++)if(live[i]&&(pick<0||
              ((reorder&&completed_total>0&&ids[i]==1&&ids[pick]==1)?ages[i]>ages[pick]:ages[i]<ages[pick])))pick=i;
          if(pick>=0) begin
             rsp_slot=pick;rsp_valid=1;rsp_id=(bad_id&&completed_total==0)?2'd3:ids[pick];
             rsp_data=words[pick]^8'h5a^(corrupt?8'h01:8'h00);SHOW_TAGS
          end
       end
    end
 end
endmodule
""".replace("TAG_PORTS",tags).replace("SAVE_TAGS",save_tags).replace("SHOW_TAGS",show_tags).replace("RESET_TAGS",reset_tags)

def harness(witness):
    pins=",.req_epoch(pins.req_epoch),.req_seq(pins.req_seq),.rsp_epoch(pins.rsp_epoch),.rsp_seq(pins.rsp_seq)" if witness else ""
    raw_tags="pins.ut_drv_req_epoch=pins.ut_epoch; pins.ut_drv_req_seq=seq;" if witness else ""
    # Keep the genuine generated class monitor, SCB, RM, driver and emitter.
    # Explicit opposite-edge raw stimulus is used only for the reset/flush,
    # same-edge and unstable-offer cases where the normal driver isn't owner.
    return r"""event mon_step_ev;
TICKinclude "dut_if.sv"
typedef virtual dut_if dut_vif_t;
TICKinclude "dut_logger.sv"
TICKinclude "dut_txn.sv"
TICKinclude "dut_protocol.sv"
TICKinclude "dut_scb.sv"
TICKinclude "dut_monitor.sv"
TICKinclude "dut_rm.sv"
TICKinclude "dut_driver.sv"
module p06_dynamic;
 timeunit 1ns;timeprecision 1ps;
 bit clk=0;
 dut_if pins(clk);
 id_pipe dut(.clk(clk),.rst_n(pins.rst_n),.flush(pins.flush),.req_valid(pins.req_valid),
 .req_ready(pins.req_ready),.req_id(pins.req_id),.req_data(pins.req_data),
 .rsp_valid(pins.rsp_valid),.rsp_ready(pins.rsp_ready),.rsp_id(pins.rsp_id),.rsp_data(pins.rsp_data) WITNESS_PINS);
 dut_monitor mon;dut_scb scb;dut_rm_comb rm;dut_driver drv;dut_logger logger;
 mailbox #(dut_txn) in_box,exp_box,act_box,drv_box,cov_in,cov_out;
 string scenario;
 always #5 clk=~clk;
 task automatic step(bit valid,logic[1:0] id,logic[7:0] data,longint unsigned seq,bit ready,bit flush=0);
    pins.ut_drive_epoch=pins.ut_epoch;pins.ut_valid_slot=valid;
    pins.ut_drv_req_valid=valid;pins.ut_drv_req_id=id;pins.ut_drv_req_data=data;
    pins.ut_drv_rsp_ready=ready;pins.ut_drv_flush=flush;RAW_TAGS
    @(negedge clk);
 endtask
 initial begin
    dut_txn item;
    bit observer,pass,normal_driver=0;
    longint unsigned returned;
    int n;
    if(!$value$plusargs("CASE=%s",scenario))$fatal(1,"missing case");
    in_box=new();exp_box=new();act_box=new();drv_box=new(1);cov_in=new();cov_out=new();logger=new();
    mon=new("mon",pins,act_box,cov_in,cov_out,logger);
    scb=new("scb",exp_box,act_box,logger);
    rm=new("rm");drv=new("drv",pins,drv_box,logger);
    mon.connect_obligations(scb);mon.add_rm_in_mbx(in_box);
    rm.bind_channels(pins,in_box,exp_box,logger);dut_scb::begin_events();
    fork mon.monitor_main_loop();scb.collect_exp_loop();scb.collect_act_loop();rm.run();join_none
    @(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
    if(scenario=="flush_same"||scenario=="all_cancel")begin
      step(1,1,8'h11,0,0);step(1,2,8'h22,1,0);
      if(scenario=="flush_same")step(1,1,8'h33,2,0,1);
      else step(0,0,0,2,0,1);
      step(0,0,0,0,1);
    end else if(scenario=="reset_pending")begin
      step(1,1,8'h11,0,0);step(1,2,8'h22,1,0);
      pins.rst_n=0;mon.on_reset();scb.on_reset();rm.on_reset();
      @(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
      step(1,1,8'h33,0,1);step(0,0,0,0,1);
    end else if(scenario=="same_edge")begin
      step(1,1,8'h11,0,0);step(0,0,0,0,0);
      step(1,2,8'h22,1,1);step(0,0,0,0,1);
    end else if(scenario=="exclusive_reuse")begin
      step(1,1,8'h11,0,1);repeat(4) step(0,0,0,0,1);
      step(1,1,8'h33,1,1);step(0,0,0,0,1);
    end else if(scenario=="request_id_unstable")begin
      step(1,1,8'h11,0,1);step(1,2,8'h11,0,1);
      repeat(20) step(1,2,8'h11,0,1);step(0,0,0,0,1);
    end else begin
      normal_driver=1;fork drv.run();join_none
      n=(scenario=="global_overflow")?5:((scenario=="exclusive_overuse")?2:3);
      for(int i=0;i<n;i++)begin
         item=new();dut_protocol::apply_ctrl_defaults(item);
         if(scenario=="same_depth"||scenario=="exclusive_overuse")item.req_id=1;
         else if(scenario=="global_overflow")item.req_id=2'(i%3);
         else item.req_id=(i==1)?2:1;
         item.req_data=(i==0)?8'h11:(i==1)?8'h22:$test$plusargs("EQUAL_A")?8'h11:8'h33;
         returned=drv.p08_returned_cnt;drv_box.put(item);
         for(int wait_tick=0;drv.p08_returned_cnt==returned;wait_tick++)begin
            if(wait_tick>=80)$fatal(1,"generated actual driver did not return");@(negedge clk);
         end
      end
    end
    repeat(100) @(negedge clk);
    if(normal_driver)void'(mon.p08_check_driver_count(drv.p08_accepted_cnt));
    observer=mon.observer_ok();pass=scb.check_and_report();
    $display("[P06_TEST_COUNTS] IN=%0d OUT=%0d DRIVER=%0d",cov_in.num(),cov_out.num(),drv.driven_cnt);
    dut_scb::end_events();
    $display("[TB_TOP] SIMULATION %s",(observer&&pass)?"PASS":"FAIL");
    $finish;
 end
 initial begin #100000ns;$fatal(1,"P06 watchdog");end
endmodule
""".replace("TICK",chr(96)).replace("WITNESS_PINS",pins).replace("RAW_TAGS",raw_tags)

def ledger(log):
    def parts(prefix):return [json.loads(line[len(prefix):])for line in log.splitlines()if line.startswith(prefix)]
    begins,ops,ends=(parts("[SVUT_P06_"+p+"_V1] ")for p in ("BEGIN","OP","END"))
    assert len(begins)==len(ends)==1,(begins,ends,log[-4000:])
    b,summary=begins[0],ends[0]
    assert summary["ops"]==len(ops)
    return b,ops,summary

def wire(log,phase):
    return [tuple(map(int,m))for m in re.findall(r"\[P06_TEST_WIRE\] "+phase+r" ID=(\d+) DATA=(\d+) AGE=(\d+)",log)]

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("cli",type=Path);p.add_argument("verilator",type=Path)
    p.add_argument("--evidence",type=Path,required=True)
    p.add_argument("--iverilog",type=Path);p.add_argument("--vvp",type=Path)
    a=p.parse_args();cli=a.cli.resolve();verilator=a.verilator.resolve()
    a.evidence.mkdir(parents=True,exist_ok=True);root=Path(tempfile.mkdtemp(prefix="p06-",dir=a.evidence.resolve()))
    print("P06 real evidence",root,flush=True)
    def run(argv,cwd,label,ok=True,timeout=120):
        argv=list(map(str,argv));r=subprocess.run(argv,cwd=cwd,capture_output=True,text=True,timeout=timeout)
        (cwd/(label+".command.log")).write_text("COMMAND: "+repr(argv)+"\nEXIT:"+str(r.returncode)+"\n"+r.stdout+"\n"+r.stderr)
        if ok is not None:assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-3500:],r.stderr[-9000:])
        return r
    for name,witness,exclusive in (("id_only",False,False),("id_with_witness",True,False),("id_exclusive",False,True)):
        work=root/name;work.mkdir();dut=work/"id_pipe.sv";dut.write_text(rtl(witness))
        config=configuration(witness,exclusive);decl=work/"protocol.json";decl.write_text(json.dumps(config))
        project=work/"project"
        # Test-first RED: old canonical implementation rejects valid id_ordered.
        result=run([cli,"project-ir","create",dut,project,"--clk","clk","--rst","rst_n","--elastic",decl],work,"canonical_create")
        doc=json.loads(result.stdout);assert doc==json.loads((project/"svut.project.json").read_text())
        assert len(doc["channels"])==1 and doc["channels"][0]["mode"]=="id_ordered"
        ports={p["name"]:p["id"] for p in doc["ports"]}
        canonical=doc["channels"][0]["protocol"]
        assert canonical["request_id"]==ports["req_id"] and canonical["response_id"]==ports["rsp_id"]
        assert canonical["reuse"]==config["reuse"] and canonical["same_id_depth"]==config["same_id_depth"]
        assert len(doc["obligations"])==1 and doc["obligations"][0]["port_id"]==ports["rsp_data"]
        assert doc["obligations"][0]["independent_obligations"]
        clone=work/"regenerated";clone_doc=json.loads(run([cli,"project-ir","generate",project/"svut.project.json",clone],work,"regenerate").stdout)
        assert clone_doc["channels"]==doc["channels"]
        for f in ("dut_monitor.sv","dut_driver.sv","dut_rm.sv","dut_scb.sv"):
            assert (project/"tb/env"/f).read_bytes()==(clone/"tb/env"/f).read_bytes()
        if name=="id_only":
            invalids=[dict(config,request_id="rsp_id"),dict(config,response_id="rsp_data"),dict(config,same_id_depth=0),
                      dict(config,same_id_depth=5),dict(config,reuse="exclusive"),dict(config,request_seq="req_data")]
            for i,c in enumerate(invalids):
                f=work/f"invalid-{i}.json";f.write_text(json.dumps(c));out=work/f"bad-{i}"
                run([cli,"project-ir","create",dut,out,"--clk","clk","--rst","rst_n","--elastic",f],
                    work,f"invalid_declaration_{i}",ok=False)
                assert not out.exists()
        env=project/"tb/env"
        # The actual generated full class executes under Verilator (two-state).
        # Independently exercise its exact production wire-known predicate
        # in genuine four-state Icarus, not a reimplemented/mocked guard.
        if not exclusive:
            iv=a.iverilog or shutil.which("iverilog");vvp=a.vvp or shutil.which("vvp")
            assert iv and vvp,"four-state gate requires real Icarus/vvp"
            mon=(env/"dut_monitor.sv").read_text()
            guard=mon.split("// P06_WIRE_GUARD_BEGIN",1)[1].split("// P06_WIRE_GUARD_END",1)[0]
            width=130 if witness else 2
            guard_tb=work/"guard.sv"
            guard_tb.write_text("module actual_wire_guard;\n"+guard+f"""
logic [{width}-1:0] value;
initial begin
 value='0;if(p06_wire_known(value)!==1'b1)$fatal(1,"known zero");
 value='1;if(p06_wire_known(value)!==1'b1)$fatal(1,"known ones");
 value='0;value[0]=1'bx;if(p06_wire_known(value)!==1'b0)$fatal(1,"unknown bit");
 value='0;value[{width}-1]=1'bz;if(p06_wire_known(value)!==1'b0)$fatal(1,"high impedance");
 value='1;value[{width}//2]=1'bx;if(p06_wire_known(value)!==1'b0)$fatal(1,"middle unknown bit");
 $display("P06 GENERATED EXACT WIRE GUARD ACTUAL FOUR-STATE PASS");
 $finish;
end
endmodule
""")
            # Integer division in an SV constant index is supported by both
            # backends; use an exact Python-computed literal for clarity.
            guard_tb.write_text(guard_tb.read_text().replace(f"{width}//2",str(width//2)))
            guard_exe=work/"wire_guard"
            run([iv,"-g2012","-s","actual_wire_guard","-o",guard_exe,guard_tb],work,"actual_4state_guard_build")
            r=run([vvp,guard_exe],work,"actual_4state_guard")
            assert "P06 GENERATED EXACT WIRE GUARD ACTUAL FOUR-STATE PASS" in r.stdout
        rm=env/"dut_rm.sv";text=rm.read_text()
        begin=text.index("// USER_CODE_BEGIN: rm0");end=text.index("// USER_CODE_END: rm0",begin)
        rm.write_text(text[:begin]+"""// USER_CODE_BEGIN: rm0
        if($test$plusargs("SILENT")) begin exp_txn=null;return;end
        exp_txn.rsp_data=in_txn.req_data^8'h5a;
        exp_txn.check_rsp_data=1'b1;
        """+text[end:])
        run([cli,"sync",project,"--save","--accept-disk"],work,"reviewed_user_rm")
        run([sys.executable,"-B",ROOT/"benchmarks/lint.py"],project/"sim","actual_full_l0")
        copy=work/"env";shutil.copytree(env,copy)
        replace(copy/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
        replace(copy/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
        replace(copy/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
        replace(copy/"dut_driver.sv","            #0;","            #1ps;",1)
        bench=work/"bench.sv";bench.write_text(harness(witness));obj=work/"obj"
        run([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps",
            "-CFLAGS","-std=c++20","-j","1","--top-module","p06_dynamic","--Mdir",obj,"-I"+str(copy),dut,bench],
            work,"actual_class_build",timeout=420)
        exe=obj/"Vp06_dynamic"
        # Verilator PCH is a transient compiler cache, sometimes >250 MiB
        # per profile. The compiled executable, generated RTL and all
        # actual raw logs/receipts remain unchanged and available for review.
        for transient in obj.rglob("*.gch"):
            if transient.is_file() and not transient.is_symlink():transient.unlink()
        def audit(path,label,positive):
            r=run([cli,"audit",path,"--project",project,"--json","--qualification","LIMITED","--event-window"],
                work,"audit_"+label,ok=positive)
            j=json.loads(r.stdout);assert (j["verdict"]=="COMPLETE")==positive and not j["judgment"]["formal_pass"],(label,j)
            return j
        def simulate(case,positive,flags=(),expected=None):
            label=case+"_"+"_".join(x.replace("+","").replace("=","_")for x in flags)
            r=run([exe,"+CASE="+case,"+MAX_ERR=1000","+SVUT_EVENT_RUN=p06-"+name,
                "+SVUT_EVENT_TASK="+label,*flags],work,"actual_"+label,ok=True if positive else None)
            log=r.stdout;path=work/(label+".log");path.write_text(log)
            j=audit(path,label,positive);rs=rows(log)
            wa,wc=wire(log,"ACCEPT"),wire(log,"COMPLETE")
            if positive or case not in ("same_depth","global_overflow","exclusive_overuse"):
                assert j["event_evidence"]["complete"],j
            if expected:
                for k,v in expected.items():
                    if k=="issue":assert f"[FLOW_ISSUE] KIND={v} " in log,(label,log[-6000:])
                    else:assert j["elastic"][k]==v,(label,k,j)
            if positive:
                ea=[x for x in rs if x["event"]=="ACCEPT"];ec=[x for x in rs if x["event"]=="COMPLETE"]
                assert j["elastic"]["mode"]=="id_ordered"
                assert len(ea)==len(wa)==j["elastic"]["accepted"] and len(ec)==len(wc)==j["elastic"]["completed"]
                assert len(j["obligations"])==1
                f=j["obligations"][0]
                assert f["required"]==f["checked"]==len(ec) and f["missed"]==f["unknown"]==f["diff"]==0,j
                b,ops,end=ledger(log)
                assert b["id_width"]==2 and b["same_id_depth"]==config["same_id_depth"]
                assert b["reuse"]==config["reuse"] and b["witness"]==witness
                assert end["accepted"]==len(ea) and end["completed"]==len(ec) and end["pending"]==end["errors"]==0
                byseq={x["event_seq"]:x for x in rs}
                for op in ops:
                    row=byseq[op["event_seq"]]
                    assert op["op"]==row["event"] and all(op[k]==row[k]for k in ("epoch","tick","input_seq"))
                    if op["op"] in ("ACCEPT","AVAILABLE","COMPLETE","CANCEL"):
                        bits=op["id_bits"]
                        if witness:
                            prefix="request_" if op["op"] in ("ACCEPT","CANCEL") else "response_"
                            bits+=op[prefix+"epoch_bits"]+op[prefix+"seq_bits"]
                        assert row["field"]=="P06_WIRE_ID" and row["width"]==len(bits) and row["actual"]==bits,(op,row)
                ao=[x for x in ops if x["op"]=="ACCEPT"];co=[x for x in ops if x["op"]=="COMPLETE"]
                assert [int(x["id_bits"],2)for x in ao]==[x[0]for x in wa]
                assert [int(x["id_bits"],2)for x in co]==[x[0]for x in wc]
                if case=="normal":
                    assert [x[0]for x in wa]==[1,2,1] and [x[0]for x in wc]==[2,1,1]
                    assert [x[2]for x in wc]==[1,0,2]
                    assert [x["input_seq"]for x in ec]==[ea[1]["input_seq"],ea[0]["input_seq"],ea[2]["input_seq"]]
                    assert [x["ordinal"]for x in ao]==[0,0,1] and [x["ordinal"]for x in co]==[0,0,1]
                    if witness:
                        assert all(x["request_seq_bits"]==x["response_seq_bits"] and x["request_epoch_bits"]==x["response_epoch_bits"] for x in co)
                if case=="same_edge":
                    assert {x["tick"]for x in ea}&{x["tick"]for x in ec}
                if case=="flush_same":
                    cancelled=[x for x in rs if x["event"]=="CANCEL"]
                    assert len(cancelled)==2 and cancelled[-1]["event_seq"]<ea[-1]["event_seq"]
                print("P06",name,label,"COMPLETE physical",wa,wc,flush=True)
            else:
                print("P06",name,label,j["verdict"],"physical",wa,wc,flush=True)
            return log,j,wa,wc
        if exclusive:
            simulate("exclusive_reuse",True,["+THRESHOLD=1"],dict(accepted=2,completed=2))
            simulate("exclusive_overuse",False,["+THRESHOLD=2"],dict(issue="ID_REUSE"))
            continue
        good,_,_,_=simulate("normal",True,["+EQUAL_A"] if witness else [],dict(accepted=3,completed=3))
        bad,j,wa,wc=simulate("normal",False,["+REORDER_A"]+(["+EQUAL_A"]if witness else []))
        assert [x[2]for x in wc]==[1,2,0],"real DUT did not physically reorder same ID"
        if witness:assert "[FLOW_ISSUE] KIND=ID_ORDER " in bad,bad[-8000:]
        else:assert j["obligations"][0]["diff"]>=1
        bad,j,wa,wc=simulate("normal",False,["+BAD_ID"],dict(issue="UNKNOWN_ID"))
        assert wc and wc[0][0]==3
        assert any(x["event"]=="ISSUE" and x["field"]=="UNKNOWN_ID" and x["input_seq"]is None for x in rows(bad))
        simulate("same_depth",False,[],dict(issue="SAME_ID_DEPTH"))
        simulate("global_overflow",False,["+THRESHOLD=5"],dict(issue="CAPACITY"))
        simulate("normal",True,["+SVUT_RSP_STALL=5"]+(["+EQUAL_A"]if witness else []))
        simulate("normal",False,["+SVUT_RSP_STALL=13"],dict(issue="WAIT_CONSUME"))
        simulate("normal",False,["+NO_RESPONSE"],dict(issue="WAIT_AVAILABLE"))
        simulate("normal",False,["+NO_READY"],dict(issue="WAIT_READY"))
        simulate("normal",False,["+CORRUPT"])
        silent,sj,_,_=simulate("normal",False,["+SILENT"])
        assert sj["obligations"][0]["required"]==3 and sj["obligations"][0]["missed"]==3
        simulate("normal",False,["+RSP_UNSTABLE","+SVUT_RSP_STALL=5"],dict(issue="RSP_UNSTABLE"))
        simulate("request_id_unstable",False,["+REQ_STALL=20"],dict(issue="REQ_UNSTABLE"))
        simulate("same_edge",True,["+THRESHOLD=1"],dict(accepted=2,completed=2))
        simulate("flush_same",True,[],dict(accepted=3,completed=1,cancelled=2))
        simulate("all_cancel",False,[],dict(accepted=2,completed=0,cancelled=2))
        simulate("reset_pending",True,["+THRESHOLD=1"],dict(accepted=3,completed=1,cancelled=2))
        # These are mutations of an actual successful generated raw log. The
        # independent project-aware verifier must not trust shortened or
        # contradictory receipt rows even if the old terminal says PASS.
        source=good.splitlines()
        indexes=[i for i,x in enumerate(source)if x.startswith("[SVUT_P06_OP_V1] ")]
        first=indexes[0];end=next(i for i,x in enumerate(source)if x.startswith("[SVUT_P06_END_V1] "))
        def edit(i,key,val):
            x=source.copy();prefix,raw=x[i].split(" ",1);j=json.loads(raw);j[key]=val;x[i]=prefix+" "+json.dumps(j,separators=(",",":"));return x
        mutations={"missing":source[:first]+source[first+1:],"duplicate":source[:first]+[source[first]]+source[first:],
          "id":edit(first,"id_bits","11"),"ordinal":edit(first,"ordinal",99),"summary":edit(end,"accepted",1),
          "missing_block":[x for x in source if not x.startswith("[SVUT_P06_")]}
        # Consistently rename *every* typed physical ID: the per-ID
        # order and counts alone still reconcile. Only exact independent
        # E03 raw wire evidence can reject that false identity.
        renamed=source.copy()
        for idx in indexes:
            prefix,raw=source[idx].split(" ",1);op=json.loads(raw)
            op["id_bits"]={"01":"10","10":"01"}.get(op["id_bits"],op["id_bits"])
            renamed[idx]=prefix+" "+json.dumps(op,separators=(",",":"))
        mutations["all_typed_ids_permuted"]=renamed
        for label,edited in mutations.items():
            path=work/("altered_"+label+".log");path.write_text("\n".join(edited)+"\n")
            audit(path,"typed_"+label,False)
    print("P06 actual generated ID-order, independent F06/E03, witness/unknown/reuse/stall/reset/receipt negatives",flush=True)
if __name__=="__main__":main()
