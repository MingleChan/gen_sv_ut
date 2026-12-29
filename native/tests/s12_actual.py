"""S12 actual aligned AXI4 write burst template with real generated P06
monitor/driver + independent F06. The RTL deliberately responds OKAY even
to malformed bursts so the generated physical checker must refuse them.
"""
import argparse
import copy
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from p08_class import replace, rows
from p08_protocol import ROOT

P06=dict(mode="id_ordered",request_valid="awvalid",request_ready="awready",request_id="awid",
         response_valid="bvalid",response_ready="bready",response_id="bid",
         request_payload=["awaddr","awlen","awsize","awburst"],response_payload=["bresp"],
         capacity=4,same_id_depth=2,reuse="ordered_reuse",
         wait_ready=32,wait_available=2200,wait_consume=32)
ROLES=dict(aw_address="awaddr",aw_length="awlen",aw_size="awsize",aw_burst="awburst",
           w_valid="wvalid",w_ready="wready",w_data="wdata",w_strb="wstrb",w_last="wlast",b_resp="bresp")

def plan():
    short=dict(id_bits="01",address_hex="00000ffc",beats=1,data_bits=[f"{0x11223344:032b}"],
               strobe_bits=["0101"],aw_gap=0,w_gap=0,b_stall=5)
    long=dict(id_bits="10",address_hex="00001000",beats=256,
              data_bits=[f"{(0x10203040+i*0x01020408)&0xffffffff:032b}" for i in range(256)],
              strobe_bits=[["1111","0101","1010","0000"][i%4]for i in range(256)],
              aw_gap=2,w_gap=1,b_stall=3)
    return dict(schema="svut.axi_write_burst.v1",kind="axi4_write_incr",roles=ROLES,
                max_beats=256,wait_w_ready=16,wait_w_offer=24,plan_seed="00042",bursts=[short,long])

RTL=r"""module axi_write_mem(input logic clk,rst_n,
 input logic awvalid,output logic awready,input logic[1:0] awid,
 input logic[31:0] awaddr,input logic[7:0] awlen,input logic[2:0] awsize,input logic[1:0] awburst,
 input logic wvalid,output logic wready,input logic[31:0] wdata,input logic[3:0] wstrb,input logic wlast,
 output logic bvalid,input logic bready,output logic[1:0] bid,output logic[1:0] bresp);
 logic[7:0] memory[8192];
 int unsigned cycle,aw_stall,w_stall,w_period;
 bit active,force_w,early_b;
 logic[1:0] saved_id;
 logic[31:0] saved_address;
 int unsigned beats,next_beat;
 initial begin
   aw_stall=0;w_stall=0;w_period=0;
   void'($value$plusargs("AW_STALL=%d",aw_stall));
   void'($value$plusargs("W_STALL=%d",w_stall));
   void'($value$plusargs("W_PERIOD=%d",w_period));
   force_w=$test$plusargs("W_FORCE_READY");
   early_b=$test$plusargs("B_EARLY");
 end
 assign awready=rst_n&&!active&&!bvalid&&cycle>=aw_stall;
 assign wready=rst_n&&(active||force_w)&&cycle>=w_stall&&
               ((w_period==0)||(cycle%w_period!=0));
 always @(posedge clk or negedge rst_n)begin
   bit aw_handshake,w_handshake,b_handshake;
   aw_handshake=awvalid&&awready;w_handshake=wvalid&&wready;b_handshake=bvalid&&bready;
   if(!rst_n)begin
      cycle=0;active=0;saved_id=0;saved_address=0;next_beat=0;beats=0;bvalid=0;bid=0;bresp=0;
      for(int i=0;i<8192;i++)memory[i]=8'ha5;
   end else begin
      cycle=cycle+1;
      if(b_handshake)begin
         $display("[S12_TEST_WIRE] B ID=%0d RESP=%0d TICK=%0d",bid,bresp,cycle);
         bvalid=0;
      end
      if(aw_handshake)begin
         saved_id=awid;saved_address=awaddr;beats=int'(awlen)+1;next_beat=0;active=1;
         $display("[S12_TEST_WIRE] AW ID=%0d ADDR=%08h LENGTH=%0d SIZE=%0d BURST=%0d TICK=%0d",
             awid,awaddr,awlen,awsize,awburst,cycle);
         if(early_b)begin bvalid=1;bid=awid;bresp=0;end
      end
      // This deliberately permissive slave ignores WLAST / page boundary
      // / AW size and burst violations, so OKAY cannot replace an
      // independent actual protocol check in the generated environment.
      if(w_handshake)begin
         if(active)begin
            $display("[S12_TEST_WIRE] W ID=%0d BEAT=%0d DATA=%08h STRB=%04b LAST=%0d TICK=%0d",
                 saved_id,next_beat,wdata,wstrb,wlast,cycle);
            for(int lane=0;lane<4;lane++)
                if(wstrb[lane]&&({1'b0,saved_address}+next_beat*4+lane)<8192)
                    memory[saved_address+next_beat*4+lane]=wdata[lane*8+:8];
            next_beat=next_beat+1;
            if(next_beat==beats)begin active=0;bvalid=1;bid=saved_id;bresp=0;end
         end else $display("[S12_TEST_WIRE] W_WITHOUT_AW DATA=%08h STRB=%04b LAST=%0d TICK=%0d",wdata,wstrb,wlast,cycle);
      end
   end
 end
endmodule
"""

def harness(cfg):
    # Independently check actual fixture memory lane effects after the
    # positive run, without treating these as a product generic RAM model.
    mem={}
    for b in cfg["bursts"]:
        addr=int(b["address_hex"],16)
        for i,(data,strobe) in enumerate(zip(b["data_bits"],b["strobe_bits"])):
            word=int(data,2);mask=int(strobe,2)
            for lane in range(4):mem[addr+i*4+lane]=(word>>(lane*8))&255 if mask&(1<<lane) else 0xa5
    # A bounded subset includes all masks of the first/last few beats;
    # raw W proof below independently checks every actual beat and strobe.
    addresses=sorted(mem)
    picked=addresses[:36]+addresses[-16:]
    checks="\n".join("        if(dut.memory[%d]!==8'h%02x)$fatal(1,\"independent byte effect %d\");"%(x,mem[x],x)for x in picked)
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
module s12_dynamic;
 timeunit 1ns;timeprecision 1ps;
 bit clk=0;
 dut_if pins(clk);
 axi_write_mem dut(.clk(clk),.rst_n(pins.rst_n),
  .awvalid(pins.awvalid),.awready(pins.awready),.awid(pins.awid),.awaddr(pins.awaddr),.awlen(pins.awlen),
  .awsize(pins.awsize),.awburst(pins.awburst),.wvalid(pins.wvalid),.wready(pins.wready),
  .wdata(pins.wdata),.wstrb(pins.wstrb),.wlast(pins.wlast),
  .bvalid(pins.bvalid),.bready(pins.bready),.bid(pins.bid),.bresp(pins.bresp));
 dut_monitor mon;dut_scb scb;dut_rm_comb rm;dut_driver drv;dut_logger logger;
 mailbox #(dut_txn) in_box,exp_box,act_box,drv_box,cov_in,cov_out;
 string scenario;
 always #5 clk=~clk;
 // Negative tests drive explicitly invalid *physical* inputs at the
 // opposite edge, bypassing only the normal dedicated plan writer.
 // The generated W owner/monitor, P06/F06/RM and raw event producer remain.
 task automatic step(bit av,logic[1:0] id,logic[31:0] addr,logic[7:0] len,
   logic[2:0] size,logic[1:0] burst,bit wv,logic[31:0] data,logic[3:0] strb,bit last,bit br);
   pins.ut_drive_epoch=pins.ut_epoch;pins.ut_valid_slot=av;
   pins.ut_drv_awvalid=av;pins.ut_drv_awid=id;pins.ut_drv_awaddr=addr;pins.ut_drv_awlen=len;
   pins.ut_drv_awsize=size;pins.ut_drv_awburst=burst;pins.ut_drv_bready=br;
   pins.ut_p12_w_epoch=pins.ut_epoch;
   pins.ut_p12_w_valid=wv;pins.ut_p12_w_data=data;pins.ut_p12_w_strb=strb;pins.ut_p12_w_last=last;
   @(negedge clk);
 endtask
 task automatic aw(logic[1:0] id,logic[31:0] address,logic[7:0] length,logic[2:0] size=2,logic[1:0] burst=1);
    step(1,id,address,length,size,burst,0,0,0,0,1);
 endtask
 task automatic w(logic[31:0] data,logic[3:0] strb,bit last);
    step(0,0,0,0,0,0,1,data,strb,last,1);
 endtask
 task automatic idle();
    step(0,0,0,0,0,0,0,0,0,0,1);
 endtask
 initial begin
    bit observer,pass,normal_driver;
    if(!$value$plusargs("CASE=%s",scenario))$fatal(1,"missing case");
    in_box=new();exp_box=new();act_box=new();drv_box=new(1);cov_in=new();cov_out=new();logger=new();
    mon=new("mon",pins,act_box,cov_in,cov_out,logger);
    scb=new("scb",exp_box,act_box,logger);rm=new("rm");drv=new("drv",pins,drv_box,logger);
    mon.connect_obligations(scb);mon.add_rm_in_mbx(in_box);
    rm.bind_channels(pins,in_box,exp_box,logger);dut_scb::begin_events();
    fork mon.monitor_main_loop();scb.collect_exp_loop();scb.collect_act_loop();rm.run();join_none
    @(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
    if(scenario=="normal")begin
        normal_driver=1;
        drv.run_burst_plan();
        repeat(5)@(negedge clk);
        MEMORY_CHECKS
        $display("[S12_TEST_MEMORY] independently expected physical byte lanes PASS");
    end else if(scenario=="cross_4k")begin
        aw(1,32'h00000ffc,1);w(32'h11223344,4'b1111,0);w(32'h55667788,4'b1111,1);idle();
    end else if(scenario=="address_overflow")begin
        aw(1,32'hfffffffc,1);w(32'h11223344,4'b1111,0);w(32'h55667788,4'b1111,1);idle();
    end else if(scenario=="early_last")begin
        aw(1,32'h00000000,1);w(32'h11223344,4'b0101,1);w(32'h55667788,4'b1010,1);idle();
    end else if(scenario=="missing_last")begin
        aw(1,32'h00000000,1);w(32'h11223344,4'b0101,0);w(32'h55667788,4'b1010,0);idle();
    end else if(scenario=="wrong_size")begin
        aw(1,32'h00000000,0,1,1);w(32'h11223344,4'b1111,1);idle();
    end else if(scenario=="wrong_burst")begin
        aw(1,32'h00000000,0,2,0);w(32'h11223344,4'b1111,1);idle();
    end else if(scenario=="w_before_aw")begin
        w(32'h11223344,4'b0101,1);idle();
    end else if(scenario=="early_b")begin
        aw(1,32'h00000000,1);repeat(3)idle();w(32'h11223344,4'b0101,0);w(32'h55667788,4'b1010,1);idle();
    end else if(scenario=="w_unstable")begin
        aw(1,32'h00000000,0);
        w(32'h11223344,4'b0101,1);repeat(14)w(32'h11223344,4'b1010,1);idle();
    end else if(scenario=="w_offer_timeout")begin
        aw(1,32'h00000000,0);repeat(28)idle();w(32'h11223344,4'b1111,1);idle();
    end else if(scenario=="w_ready_timeout")begin
        aw(1,32'h00000000,0);repeat(40)w(32'h11223344,4'b1111,1);idle();
    end else if(scenario=="reset_partial")begin
        aw(1,32'h00000000,1);w(32'h11223344,4'b0101,0);
        pins.rst_n=0;mon.on_reset();scb.on_reset();rm.on_reset();
        @(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
        aw(2,32'h00000010,0);w(32'h99aabbcc,4'b1010,1);idle();
    end else $fatal(1,"unknown raw scenario");
    repeat(40) @(negedge clk);
    if(normal_driver)void'(mon.p08_check_driver_count(drv.p08_accepted_cnt));
    observer=mon.observer_ok();pass=scb.check_and_report();dut_scb::end_events();
    $display("[TB_TOP] SIMULATION %s",(observer&&pass)?"PASS":"FAIL");
    $finish;
 end
 initial begin #200000ns;$fatal(1,"S12 watchdog");end
endmodule
""".replace("TICK",chr(96)).replace("MEMORY_CHECKS",checks)

def actual_records(log,kind):
    return [json.loads(x.split(" ",1)[1])for x in log.splitlines()if x.startswith("[SVUT_S12_"+kind+"_V1] ")]

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("cli",type=Path);p.add_argument("verilator",type=Path)
    p.add_argument("--evidence",type=Path,required=True)
    a=p.parse_args();cli=a.cli.resolve();verilator=a.verilator.resolve()
    a.evidence.mkdir(parents=True,exist_ok=True);work=Path(tempfile.mkdtemp(prefix="s12-",dir=a.evidence.resolve()))
    print("S12 actual evidence",work,flush=True)
    def run(argv,label,ok=True,cwd=None,timeout=120):
        r=subprocess.run(list(map(str,argv)),cwd=cwd or work,capture_output=True,text=True,timeout=timeout)
        (work/(label+".command.log")).write_text("COMMAND: "+repr(list(map(str,argv)))+"\nEXIT:"+str(r.returncode)+"\n"+r.stdout+"\n"+r.stderr)
        if ok is not None:assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-4000:],r.stderr[-8000:])
        return r
    cfg=plan();rtl=work/"axi_write_mem.sv";rtl.write_text(RTL);elastic=work/"p06.json";elastic.write_text(json.dumps(P06))
    decl=work/"burst.json";decl.write_text(json.dumps(cfg));project=work/"project"
    def create(config,path,label,ok=True):
        return run([cli,"project-ir","create",rtl,path,"--clk","clk","--rst","rst_n","--elastic",elastic,"--burst",config],label,ok)
    # Test-first: P06 candidate knows actual AW/B but not the new S12
    # reviewed burst declaration and real W-channel single owner.
    doc=json.loads(create(decl,project,"canonical_burst_create").stdout)
    assert len(doc["channels"])==1 and doc["channels"][0]["mode"]=="id_ordered"
    ext=doc["extensions"]["axi_write_burst"]
    assert ext["schema"]==cfg["schema"] and ext["kind"]==cfg["kind"] and ext["plan_seed"]=="00042"
    ids={p["name"]:p["id"]for p in doc["ports"]}
    assert len(doc["obligations"])==1 and doc["obligations"][0]["port_id"]==ids["bresp"]
    clone=work/"regenerated";same=json.loads(run([cli,"project-ir","generate",project/"svut.project.json",clone],"regenerate").stdout)
    assert same["extensions"]["axi_write_burst"]==ext
    for name in ("dut_monitor.sv","dut_driver.sv","dut_scb.sv","dut_if.sv"):
        assert (project/"tb/env"/name).read_bytes()==(clone/"tb/env"/name).read_bytes()
    # Static reviewed plan negatives: reject before project writes.
    variants={}
    c=copy.deepcopy(cfg);c["bursts"][0]["beats"]=2;c["bursts"][0]["data_bits"]*=2;c["bursts"][0]["strobe_bits"]*=2;variants["cross_4k"]=c
    c=copy.deepcopy(cfg);c["bursts"][0]["address_hex"]="fffffffc";c["bursts"][0]["beats"]=2;c["bursts"][0]["data_bits"]*=2;c["bursts"][0]["strobe_bits"]*=2;variants["overflow"]=c
    c=copy.deepcopy(cfg);c["bursts"][0]["address_hex"]="00000ffd";variants["unaligned"]=c
    c=copy.deepcopy(cfg);c["bursts"][1]["beats"]=257;c["bursts"][1]["data_bits"].append("0"*32);c["bursts"][1]["strobe_bits"].append("1111");variants["overlong"]=c
    c=copy.deepcopy(cfg);c["bursts"][0]["strobe_bits"]=["111"];variants["bad_strobe_width"]=c
    c=copy.deepcopy(cfg);c["bursts"][0]["data_bits"]=[];variants["missing_data"]=c
    c=copy.deepcopy(cfg);c["roles"]["w_last"]="wvalid";variants["overlap"]=c
    c=copy.deepcopy(cfg);c["plan_seed"]=42;variants["seed_number"]=c
    for name,v in variants.items():
        f=work/(name+".json");f.write_text(json.dumps(v));dest=work/(name+"-bad")
        rejected=create(f,dest,"reject_"+name,False);assert not dest.exists()
        if name=="overflow":assert "overflow" in (rejected.stdout+rejected.stderr).lower()
    # Explicitly bounded plan evidence, before allocation or source writes.
    c=copy.deepcopy(cfg);c["bursts"][0]["data_bits"]=["0"*1024]*1000
    huge=work/"oversized.json";huge.write_text(json.dumps(c));dest=work/"oversized-bad"
    rejected=create(huge,dest,"reject_oversized_plan",False)
    assert not dest.exists() and "900 KiB" in rejected.stdout+rejected.stderr
    # A valid separately owned disjoint req/ack responder must not make
    # this unreviewed AW/W/B scheduling combination silently legal.
    disjoint=work/"disjoint.sv"
    disjoint.write_text(RTL.replace("output logic[1:0] bid,output logic[1:0] bresp);",
        "output logic[1:0] bid,output logic[1:0] bresp,output logic aux_req,aux_cancel,input logic aux_ack);")
        .replace(" logic[7:0] memory[8192];"," assign aux_req=awvalid; assign aux_cancel=0; logic[7:0] memory[8192];"))
    rsp=work/"responder.json";rsp.write_text(json.dumps({"schema":"svut.responders.v1","responders":[
        {"name":"ack0","kind":"req_ack","req":"aux_req","ack":"aux_ack","cancel":"aux_cancel",
         "mode":"level","latency":2,"timeout":8,"trace":True}]}))
    standalone=work/"only_disjoint_responder"
    run([cli,"project-ir","create",disjoint,standalone,"--clk","clk","--rst","rst_n","--elastic",elastic,"--responders",rsp],
        "disjoint_responder_alone")
    denied=work/"disjoint_combination"
    run([cli,"project-ir","create",disjoint,denied,"--clk","clk","--rst","rst_n","--elastic",elastic,"--responders",rsp,"--burst",decl],
        "disjoint_responder_combination_refused",False)
    assert not denied.exists()
    env=project/"tb/env";rm=env/"dut_rm.sv";s=rm.read_text()
    start=s.index("// USER_CODE_BEGIN: rm0");end=s.index("// USER_CODE_END: rm0",start)
    rm.write_text(s[:start]+"""// USER_CODE_BEGIN: rm0
        exp_txn.bresp=2'b00; exp_txn.check_bresp=1'b1;
        """+s[end:])
    run([cli,"sync",project,"--save","--accept-disk"],"reviewed_user_rm")
    run([sys.executable,"-B",ROOT/"benchmarks/lint.py"],"actual_full_l0",cwd=project/"sim")
    copydir=work/"env";shutil.copytree(env,copydir)
    replace(copydir/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
    replace(copydir/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
    replace(copydir/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
    replace(copydir/"dut_driver.sv","            #0;","            #1ps;",1)
    bench=work/"bench.sv";bench.write_text(harness(cfg));obj=work/"obj"
    run([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20",
        "-j","1","--top-module","s12_dynamic","--Mdir",obj,"-I"+str(copydir),rtl,bench],
        "actual_class_build",timeout=480)
    exe=obj/"Vs12_dynamic"
    # Only transient generated compiler precompiled headers may be discarded.
    for transient in obj.rglob("*.gch"):
        if transient.is_file()and not transient.is_symlink():transient.unlink()
    def audit(path,label,positive):
        j=json.loads(run([cli,"audit",path,"--project",project,"--json","--qualification","LIMITED","--event-window"],
                        "audit_"+label,positive).stdout)
        assert (j["verdict"]=="COMPLETE")==positive and not j["judgment"]["formal_pass"],(label,j)
        return j
    def sim(case,positive,flags=()):
        r=run([exe,"+CASE="+case,"+MAX_ERR=1000","+SVUT_EVENT_RUN=s12-physical","+SVUT_EVENT_TASK="+case,*flags],
             "actual_"+case,True if positive else None)
        log=r.stdout;f=work/(case+".log");f.write_text(log);j=audit(f,case,positive)
        return log,j
    log,j=sim("normal",True,["+AW_STALL=5","+W_PERIOD=3"])
    assert j["elastic"]["mode"]=="id_ordered" and j["elastic"]["accepted"]==j["elastic"]["completed"]==2
    assert len(j["obligations"])==1 and j["obligations"][0]["required"]==j["obligations"][0]["checked"]==2
    assert "[S12_TEST_MEMORY] independently expected physical byte lanes PASS" in log
    aw=re.findall(r"\[S12_TEST_WIRE\] AW ID=(\d+) ADDR=([0-9a-fA-F]+) LENGTH=(\d+) SIZE=(\d+) BURST=(\d+) TICK=(\d+)",log)
    ws=re.findall(r"\[S12_TEST_WIRE\] W ID=(\d+) BEAT=(\d+) DATA=([0-9a-fA-F]+) STRB=([01]+) LAST=(\d+) TICK=(\d+)",log)
    bs=re.findall(r"\[S12_TEST_WIRE\] B ID=(\d+) RESP=(\d+) TICK=(\d+)",log)
    assert len(aw)==len(bs)==2 and len(ws)==257
    expected=[(int(b["id_bits"],2),int(b["address_hex"],16),b["beats"]-1,2,1)for b in cfg["bursts"]]
    assert [(int(i),int(addr,16),int(n),int(sz),int(kind))for i,addr,n,sz,kind,_ in aw]==expected
    exact=[(int(b["id_bits"],2),i,int(data,2),strobe,int(i==b["beats"]-1))
           for b in cfg["bursts"]for i,(data,strobe)in enumerate(zip(b["data_bits"],b["strobe_bits"]))]
    assert [(int(i),int(beat),int(data,16),strb,int(last))for i,beat,data,strb,last,_ in ws]==exact
    assert [(int(i),int(resp))for i,resp,_ in bs]==[(1,0),(2,0)]
    begin,op,end=actual_records(log,"BEGIN"),actual_records(log,"OP"),actual_records(log,"END")
    assert len(begin)==len(end)==1 and begin[0]["plan_seed"]=="00042"
    assert end[0]["aw"]==end[0]["b"]==2 and end[0]["w_beats"]==end[0]["w_offers"]==257 and end[0]["errors"]==end[0]["pending"]==0
    erows=rows(log);byseq={x["event_seq"]:x for x in erows}
    accepted=[x for x in erows if x["event"]=="ACCEPT"];completed=[x for x in erows if x["event"]=="COMPLETE"]
    assert len(accepted)==len(completed)==2 # W must not inflate P06/F06.
    aw_op=[x for x in op if x["op"]=="AW"];w_op=[x for x in op if x["op"]=="W"];offers=[x for x in op if x["op"]=="W_OFFER"];b_op=[x for x in op if x["op"]=="B"]
    assert len(aw_op)==len(b_op)==2 and len(w_op)==len(offers)==257
    for x in op:
        e=byseq[x["event_seq"]]
        assert all(x[k]==e[k]for k in ("epoch","tick","input_seq","beat")),(x,e)
        assert e["event"]=="SAMPLE"
        if x["op"]=="AW":raw=x["address_bits"]+x["length_bits"]+x["size_bits"]+x["burst_bits"];field="S12_WIRE_AW"
        elif x["op"] in ("W","W_OFFER"):raw=x["data_bits"]+x["strobe_bits"]+x["last"];field="S12_WIRE_W"
        else:
            assert x["op"]=="B";raw=x["id_bits"]+x["bresp_bits"];field="S12_WIRE_B"
        assert e["field"]==field and e["width"]==len(raw) and e["actual"]==raw,(x,e)
    assert [(int(x["id_bits"],2),x["beat"],int(x["data_bits"],2),x["strobe_bits"],int(x["last"]))for x in w_op]==exact
    for x,source in zip(aw_op,accepted):assert x["input_seq"]==source["input_seq"]
    for x,source in zip(b_op,completed):assert x["input_seq"]==source["input_seq"]
    aw_offer=[x for x in erows if x["event"]=="OFFER"];b_available=[x for x in erows if x["event"]=="AVAILABLE"]
    assert any(v["tick"]>u["tick"] for u,v in zip(aw_offer,accepted)),"no actual AW ready stall"
    assert any(v["tick"]>u["tick"] for u,v in zip(offers,w_op)),"no actual W ready stall"
    assert any(v["tick"]>u["tick"] for u,v in zip(b_available,completed)),"no actual B consumption stall"
    print("S12 actual 1+256, exact 257 W lanes, independent AW/W/B stalls and 2 F06 responses",flush=True)
    # All failures use physical pin actions or actual DUT mutants, even
    # when the permissive DUT returns OKAY. Error must locate the actual
    # first illegal zero-based beat and ID, or explicit unknown source.
    negatives=[
      ("cross_4k",(),"BOUNDARY_4K","01",1),
      ("address_overflow",(),"AW_OVERFLOW","01",1),
      ("early_last",(),"EARLY_LAST","01",0),
      ("missing_last",(),"MISSING_LAST","01",1),
      ("wrong_size",(),"AW_SIZE","01",0),
      ("wrong_burst",(),"AW_BURST","01",0),
      ("w_before_aw",("+W_FORCE_READY",),"W_NO_AW",None,None),
      ("early_b",("+B_EARLY",),"B_BEFORE_W","01",0),
      ("w_unstable",("+W_STALL=12",),"W_UNSTABLE","01",0),
      ("w_offer_timeout",(),"WAIT_W_OFFER","01",0),
      ("w_ready_timeout",("+W_STALL=100",),"WAIT_W_READY","01",0)]
    for case,flags,reason,identity,beat in negatives:
        evidence,negative=sim(case,False,flags)
        issues=[x for x in actual_records(evidence,"OP")if x["op"]=="ISSUE"and x["reason"]==reason]
        assert issues,(case,reason,evidence[-8000:])
        assert issues[0]["id_bits"]==identity and issues[0]["beat"]==beat,(case,issues)
        if identity is None:assert issues[0]["input_seq"]is None
        if case in ("early_last","missing_last","cross_4k","address_overflow"):
            assert re.search(r"\[S12_TEST_WIRE\] B ID=1 RESP=0 ",evidence),"actual permissive DUT did not physically answer"
        print("S12 actual",case,negative["verdict"],"exact",identity,beat,reason,flush=True)
    # A real mid-burst reset cancels only the actual old AW and never
    # calls the canceled partial W a B completion or an F06 comparison.
    # It is not the frozen reviewed positive plan, so remains non-COMPLETE.
    reset_log,reset=sim("reset_partial",False)
    cancels=[x for x in actual_records(reset_log,"OP")if x["op"]=="CANCEL"]
    assert len(cancels)==1 and cancels[0]["id_bits"]=="01" and cancels[0]["beat"]==1 and cancels[0]["tick"]is None
    assert reset["elastic"]["accepted"]==2 and reset["elastic"]["cancelled"]==reset["elastic"]["completed"]==1
    assert reset["obligations"][0]["required"]==reset["obligations"][0]["checked"]==1
    original=log.splitlines()
    iw=next(i for i,x in enumerate(original)if x.startswith("[SVUT_S12_OP_V1] ")and json.loads(x.split(" ",1)[1])["op"]=="W")
    ie=next(i for i,x in enumerate(original)if x.startswith("[SVUT_S12_END_V1] "))
    def edit(i,key,value):
        out=original.copy();prefix,raw=out[i].split(" ",1);what=json.loads(raw);what[key]=value;out[i]=prefix+" "+json.dumps(what,separators=(",",":"));return out
    tamper={"missing":original[:iw]+original[iw+1:],"duplicate":original[:iw]+[original[iw]]+original[iw:],
            "raw_strobe":edit(iw,"strobe_bits","1111"),"wrong_beat":edit(iw,"beat",3),
            "wrong_id":edit(iw,"id_bits","11"),"summary":edit(ie,"w_beats",1),
            "entire_block":[x for x in original if not x.startswith("[SVUT_S12_")]}
    # Change both adjacent S12 copies, but not the original independently
    # compared F06 BRESP. The frozen W/AW plan cannot corroborate BRESP.
    ib=next(i for i,x in enumerate(original)if x.startswith("[SVUT_S12_OP_V1] ")and json.loads(x.split(" ",1)[1])["op"]=="B")
    b_row=json.loads(original[ib].split(" ",1)[1])
    ib_raw=next(i for i,x in enumerate(original)if x.startswith("[SVUT_EVENT_V2] ")and json.loads(x.split(" ",1)[1])["event_seq"]==b_row["event_seq"])
    raw_b=json.loads(original[ib_raw].split(" ",1)[1])
    assert raw_b["field"]=="S12_WIRE_B" and raw_b["actual"]==b_row["id_bits"]+"00" and b_row["bresp_bits"]=="00"
    def same_physical(a,b):
        return all(a[k]==b[k]for k in ("run_id","task_id","domain","epoch","tick","sim_time_fs","sample_region","channel","input_seq","beat"))
    b_compare=next(x for x in erows if x["event"]=="COMPARE" and x["field"]=="bresp" and same_physical(raw_b,x))
    assert b_compare["actual"]==b_compare["expected"]=="00" and b_compare["result"]=="MATCH" and b_compare["compare_mask"]=="11"
    double_mutation=edit(ib,"bresp_bits","11")
    double_mutation[ib_raw]=edit(ib_raw,"actual",b_row["id_bits"]+"11")[ib_raw]
    tamper["raw_b_and_op_disagree_f06"]=double_mutation
    tamper["anchor_time_changed"]=edit(ib_raw,"sim_time_fs",str(int(raw_b["sim_time_fs"])+1))
    ib_cmp=next(i for i,x in enumerate(original)if x.startswith("[SVUT_EVENT_V2] ")and json.loads(x.split(" ",1)[1])["event_seq"]==b_compare["event_seq"])
    tamper["partial_b_compare_mask"]=edit(ib_cmp,"compare_mask","10")
    tamper["indented_op"]=original[:iw]+["  "+original[iw]]+original[iw+1:]
    tamper["malformed_reserved"]=original+["[SVUT_S12 BROKEN]"]
    for label,mutated in tamper.items():
        path=work/("tamper_"+label+".log");path.write_text("\n".join(mutated)+"\n");audit(path,label,False)
        if label in ("partial_b_compare_mask","indented_op","malformed_reserved"):
            detached=json.loads(run([cli,"audit",path,"--json","--qualification","LIMITED"],"detached_"+label,False).stdout)
            assert detached["verdict"]!="COMPLETE" and not detached["judgment"]["formal_pass"]
    print("S12 actual boundary/template, 257 physical beats, exact ID/beat and raw evidence negatives",flush=True)
if __name__=="__main__":main()
