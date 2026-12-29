#!/usr/bin/env python3
"""P10 canonical native configuration, pure-SV physical responders and real DUT.
Tests are written before implementation; no mock-only acceptance.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import subprocess
import re
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[2]
RTL="""module peripheral_dut(
input logic clk,rst_n,
input logic req_valid,rsp_ready,
input logic [7:0] req_data,
output logic req_ready,rsp_valid,
output logic [15:0] rsp_data,
output logic [2:0] ram_addr,
output logic ram_read,ram_write,
output logic [15:0] ram_wdata,
output logic [1:0] ram_mask,
input logic [15:0] ram_rdata,
output logic aux_req,aux_cancel,
input logic aux_ack,
output logic out_valid,
output logic [7:0] out_data,
input logic out_ready
);
assign req_ready=1;
assign rsp_valid=req_valid;
assign rsp_data=ram_rdata;
assign ram_addr=req_data[2:0];
assign ram_read=req_valid;
assign ram_write=0;
assign ram_wdata=16'h1234;
assign ram_mask=2'b11;
assign aux_req=req_valid;
assign aux_cancel=0;
assign out_valid=req_valid;
assign out_data=req_data;
endmodule
"""
ELASTIC=dict(mode="ordered_untagged",request_valid="req_valid",request_ready="req_ready",
             response_valid="rsp_valid",response_ready="rsp_ready",request_payload=["req_data"],
             response_payload=["rsp_data"],capacity=4,wait_ready=6,wait_available=6,wait_consume=8)
CONFIG={"schema":"svut.responders.v1","responders":[
    {"name":"mem0","kind":"sram","depth":5,"address_unit":"word","read_latency":1,
     "collision":"read_first","dual_write":"error","mask_mode":"byte",
     "init":{"mode":"fixed","bits":"0001001000110100"},
     "reset":{"memory":"retain","output_bits":"1010101010101010"},"trace":True,
     "ports":[{"address":"ram_addr","read":"ram_read","write":"ram_write",
               "wdata":"ram_wdata","rdata":"ram_rdata","mask":"ram_mask"}]},
    {"name":"ack0","kind":"req_ack","req":"aux_req","ack":"aux_ack","cancel":"aux_cancel",
     "mode":"level","latency":2,"timeout":8,"trace":True},
    {"name":"sink0","kind":"sink","valid":"out_valid","ready":"out_ready","payload":["out_data"],
     "seed":"18446744073709551615","stall_ppm":1000000,"max_stall":3,
     "reset_rng":"restart","trace":True}
]}

def run(argv,cwd,ok=True,timeout=90):
    p=subprocess.run([str(a) for a in argv],cwd=cwd,text=True,capture_output=True,timeout=timeout)
    assert (p.returncode==0)==ok,(argv,p.returncode,p.stdout[-4000:],p.stderr[-5000:])
    return p

def write(path,obj):path.write_text(json.dumps(obj,indent=2)+"\n")

def typed_contract(cli,work):
    src=work/"peripheral_dut.sv";src.write_text(RTL)
    ep=work/"elastic.json";cp=work/"responders.json";write(ep,ELASTIC);write(cp,CONFIG)
    project=work/"p10"
    def make(dest,conf,ok=True):
        write(cp,conf)
        return run([cli,"project-ir","create",src,dest,"--elastic",ep,"--responders",cp],work,ok)
    make(project,CONFIG)
    doc=json.loads((project/"svut.project.json").read_text())
    rows=doc["extensions"]["p10_responders"]["responders"]
    assert {r["name"] for r in rows}=={"mem0","ack0","sink0"}
    assert next(r for r in rows if r["kind"]=="sink")["seed"]=="18446744073709551615"
    assert len({r["id"] for r in rows})==3 and all(r.get("source_id") for r in rows)
    lib=project/"tb/peripheral/svut_responders.sv"
    assert lib.is_file()
    top=(project/"tb/tb_top.sv").read_text()
    iface=(project/"tb/env/dut_if.sv").read_text()
    for pin in ["ram_rdata","aux_ack","out_ready"]:
        assert "dut_if_inst."+pin in top
        assert "ut_drv_"+pin not in iface
    assert "svut_p10_finish" in top
    # Ordinary default path must not emit optional library.
    default=work/"default"
    run([cli,"project-ir","create",src,default,"--elastic",ep],work)
    assert not (default/"tb/peripheral/svut_responders.sv").exists()
    # Canonical regenerated root reconstructs exact modules and stable IDs.
    regen=work/"regen"
    run([cli,"project-ir","generate",project/"svut.project.json",regen],work)
    assert (regen/"tb/peripheral/svut_responders.sv").read_bytes()==lib.read_bytes()
    assert (regen/"tb/tb_top.sv").read_bytes()==(project/"tb/tb_top.sv").read_bytes()
    mutations=[
        (0,"depth",0),(0,"mask_mode","bit"),(0,"read_latency",0),
        (0,"collision","invented"),(0,"address_unit","invalid"),
        (0,"name","ack0"),(1,"latency",9),(1,"ack","ram_rdata"),
        (2,"ready","rsp_ready"),(2,"seed","18446744073709551616"),
        (2,"max_stall",-1),(2,"stall_ppm",1000001)
    ]
    for i,key,value in mutations:
        conf=copy.deepcopy(CONFIG);conf["responders"][i][key]=value
        bad=work/"invalid"
        make(bad,conf,False);assert not bad.exists(),(key,value)
    print("P10 CLI typed responders, exclusive ownership, regeneration, default and invalid inputs: PASS")
    return project
def sums(log):
    pattern=(r"\[SVUT_P10_SUMMARY_V1\] ID=(\w+) KIND=(\w+) TICKS=(\d+) STARTED=(\d+) "
             r"COMPLETED=(\d+) CANCELLED=(\d+) PENDING=(\d+) ERRORS=(\d+)")
    rows={}
    for m in re.finditer(pattern,log):
        ident,kind,*values=m.groups(); assert ident not in rows,log
        rows[ident]={"kind":kind,**dict(zip(("ticks","started","completed","cancelled","pending","errors"),map(int,values)))}
        row=rows[ident];assert row["started"]==row["completed"]+row["cancelled"]+row["pending"],row
    assert rows,log
    return rows

def physical_issues(log):
    return re.findall(r"\[SVUT_P10_ISSUE_V1\] ID=(\w+) KIND=(\w+) PORT=(\w+) TICK=(\d+)",log)

def observe(log):
    return {m[0]:(m[1],m[2]) for m in re.findall(r"P10_OBS (\w+) A=([01xz]+) B=([01xz]+)",log)}

def word(v):
    return format(v,"016b") if isinstance(v,int) else v

def expected_pair(obs,key,a,b=None):
    if b is None:b=a
    assert obs.get(key)==(word(a),word(b)),(key,a,b,obs)

def check_summary(log,issues=(),cancelled=None,complete=None):
    rows=sums(log);assert len(rows)==1,rows
    row=next(iter(rows.values()))
    actual=physical_issues(log);kinds={r[1] for r in actual}
    assert kinds==set(issues) and row["errors"]==len(actual),(issues,actual,log)
    assert row["completed"]>0 and row["pending"]==0,log
    if complete is not None:assert row["completed"]==complete,log
    if cancelled is not None:assert row["cancelled"]==cancelled,log
    assert f"P10_FINISH={int(not issues)}" in log,log
    # Every optional trace row carries actual bit strings (or '-') for
    # address/data/mask. Missing textual evidence is a real parser defect.
    for line in log.splitlines():
        if line.startswith("[SVUT_P10_TXN_V1]"):
            assert re.fullmatch(r"\[SVUT_P10_TXN_V1\] ID=\w+ TICK=\d+ OP=\w+ PORT=\w+ ADDR=(?:[01xz]+|-) MASK=(?:[01xz]+|-) DATA=(?:[01xz]+|-) STATUS=\w+",line),line
    return row

def standalone(args,lib,work):
    # Real Icarus pure SV behavioral model with independently specified
    # observed outputs. The original generated library is compiled verbatim.
    work.mkdir();bench=ROOT/"native/tests/p10_responder_bench.sv"
    evidence={}
    def sim(name,top,case,params=(),plus=()):
        dest=work/(name+".out")
        command=[args.iverilog,"-g2012","-s",top,"-o",dest]
        command.extend(f"-P{top}.{k}={v}" for k,v in params)
        run(command+[lib,bench],work)
        output=run([args.vvp,dest,"+CASE="+case,*plus],work,timeout=30).stdout
        evidence[name]=output
        return output
    cases=[
      ("storage",(),(),"storage"),("reset_clear",(("RESET_MEM",1),),(),"storage"),
      ("reset_reinitialize",(("RESET_MEM",2),),(),"storage"),
      ("read_first",(("RD",0),),(),"collision"),
      ("write_first",(("RD",1),),(),"collision"),
      ("no_change",(("RD",2),),(),"collision"),
      ("illegal_read_write",(("RD",3),),("READ_WRITE_COLLISION",),"collision"),
      ("dual_error",(("WR",0),),("WRITE_COLLISION",),"dual"),
      ("dual_a",(("WR",1),),(),"dual"),("dual_b",(("WR",2),),(),"dual"),
      ("dual_merge",(("WR",3),),(),"dual"),
      ("dual_overlap",(("WR",3),),("WRITE_COLLISION",),"overlap"),
      ("bad_address",(),("ADDRESS_OOB","ADDRESS_ALIGN","ADDRESS_X"),"bad_address"),
      ("unknown_mask",(),("MASK_X","WRITE_DATA_X"),"unknown_mask"),
      ("latency_reset_pending",(("LAT",3),),(),"latency"),
      ("file_image",(("INIT_MODE",3),),(),"file"),
      ("uninitialized",(("INIT_MODE",0),),(),"unknown_init"),
      ("combinational",(("LAT",0),("RD",1)),(),"combo"),
    ]
    for name,params,issues,case in cases:
        log=sim(name,"p10_sram_tb",case,params)
        row=check_summary(log,issues)
        obs=observe(log);expected_pair(obs,"poweron",0xbeef)
        if name=="storage":
            expected_pair(obs,"initial",0x1234);expected_pair(obs,"masked",0x12bb,0xcc34)
            expected_pair(obs,"reset_out",0xbeef);expected_pair(obs,"reset_memory",0x12bb,0xcc34)
        elif name=="reset_clear":
            expected_pair(obs,"initial",0);expected_pair(obs,"masked",0x00bb,0xcc00);expected_pair(obs,"reset_memory",0)
        elif name=="reset_reinitialize":
            expected_pair(obs,"masked",0x12bb,0xcc34);expected_pair(obs,"reset_memory",0x1234)
        elif name in {"read_first","write_first","no_change","illegal_read_write"}:
            # Different previously observed output distinguishes NO_CHANGE
            # from actual old memory. Independent values, not a stub function.
            exp={"read_first":0x12bb,"write_first":0x55bb,"no_change":0xcc34,"illegal_read_write":0xcc34}[name]
            assert obs["collision"][0]==word(exp),(name,obs)
            back=0x12bb if name=="illegal_read_write" else 0x55bb
            expected_pair(obs,"collision_back",back)
        elif name.startswith("dual_"):
            exp={"dual_error":0x12bb,"dual_a":0x1211,"dual_b":0x22bb,"dual_merge":0x2211,"dual_overlap":0x12bb}[name]
            expected_pair(obs,"dual_back",exp)
        elif name=="bad_address":expected_pair(obs,"after_bad_address",0x12bb,0xcc34)
        elif name=="unknown_mask":
            expected_pair(obs,"masked_x_inactive",0x1277,0xcc34);expected_pair(obs,"after_active_x",0x1277,0xcc34)
        elif name=="latency_reset_pending":
            assert row["cancelled"]==1,log
            assert obs["lat1"][0]==word(0xbeef) and obs["lat2"][0]==word(0xbeef) and obs["lat3"][0]==word(0x1234),obs
            expected_pair(obs,"cancel_reset",0xbeef);expected_pair(obs,"no_stale",0xbeef)
            assert obs["after_reset_read"][0]==word(0x1234),obs
        elif name=="file_image":expected_pair(obs,"file_words",1,5)
        elif name=="uninitialized":
            expected_pair(obs,"initial","x"*16);expected_pair(obs,"written",0x7ebb,"x"*16)
        elif name=="combinational":
            assert obs["comb_before"][0]==word(0x1234) and obs["comb_after"][0]==word(0x7734),obs
            expected_pair(obs,"comb_readback",0x7734)
    for name,pulse,issues in [
        ("healthy",0,()),("early_drop",0,("EARLY_DROP",)),
        ("repeat",1,("REPEATED_REQUEST",)),("release_timeout",0,("RELEASE_TIMEOUT",)),
        ("response_timeout",0,("RESPONSE_TIMEOUT",)),("cancel",0,()),
        ("reset_pending",0,()),("unknown",0,("CONTROL_X",)),("pulse",1,())]:
        log=sim("ack_"+name,"p10_ack_tb","healthy" if name=="pulse" else name,(("PULSE",pulse),))
        row=check_summary(log,issues)
        obs=dict(re.findall(r"ACK_OBS (\w+) ACK=([01xz])",log))
        assert obs["accept"]=="0" and obs["scheduled"]=="1" and obs["released"]=="0",log
        assert obs["sampled"]==("0" if pulse else "1"),log
        if name in {"cancel","reset_pending"}:assert row["cancelled"]==1 and obs["no_stale"]=="0",log
    def rng_check(log,seed,prob,max_stall):
        # Independent Python exact64 recurrence and actual sample stream,
        # including idle draws; no model code shared with SV.
        state=seed;expected=1;stalls=0;consumed=[]
        for _,valid,ready,data in re.findall(r"SINK_OBS (\d+) V=([01]) R=([01]) D=([01]{8})",log):
            v,r=int(valid),int(ready);assert r==expected,(seed,prob,valid,ready,log)
            if v and not r:stalls+=1;assert stalls<=max_stall
            else:stalls=0
            if v and r:consumed.append(int(data,2))
            state=(state*6364136223846793005+1442695040888963407)&((1<<64)-1)
            expected=int(max_stall==0 or stalls>=max_stall or (state>>32)%1000000>=prob)
        assert consumed==list(range(40,46)),consumed
    for seed in [0,(1<<64)-1]:
        params=(("SEED",f"64'd{seed}"),("PROB",500000),("MAX_STALL",3))
        a=sim("sink_seed"+str(seed),"p10_sink_tb","healthy",params)
        b=sim("sink_noise"+str(seed),"p10_sink_tb","healthy",params,("+NOISE",))
        check_summary(a,(),complete=6);check_summary(b,(),complete=6)
        rng_check(a,seed,500000,3);rng_check(b,seed,500000,3)
        assert re.findall(r"SINK_OBS .*",a)==re.findall(r"SINK_OBS .*",b)
    for max_stall in [0,3]:
        log=sim("sink_bound"+str(max_stall),"p10_sink_tb","healthy",(("PROB",1000000),("MAX_STALL",max_stall)))
        check_summary(log,(),complete=6);rng_check(log,0,1000000,max_stall)
    for name,issues in [("data_mutant",("DATA_STABLE",)),("valid_mutant",("VALID_HOLD",)),("reset_pending",())]:
        log=sim("sink_"+name,"p10_sink_tb",name,(("PROB",1000000),("MAX_STALL",3)))
        check_summary(log,issues)
    print(f"P10 actual Icarus independent peripheral cases: {len(evidence)} PASS")
    return evidence
def full_generated(args,work):
    work.mkdir()
    cli=args.svut.resolve();src=ROOT/"native/tests/p10_full_dut.sv"
    config=copy.deepcopy(CONFIG)
    ep=work/"elastic.json";cp=work/"responders.json"
    elastic={**ELASTIC,"request_payload":["req_addr","req_wdata","req_mask"],"wait_ready":64,"wait_available":64}
    write(ep,elastic);write(cp,config)
    project=work/"generated"
    run([cli,"project-ir","create",src,project,"--elastic",ep,"--responders",cp],work)
    # Complete generated native TB, pure library and bind, before any
    # narrow class-simulator compatibility adaptation.
    lint=run([sys.executable,ROOT/"benchmarks/lint.py"],project/"sim",timeout=120)
    assert "0 errors" in (lint.stdout+lint.stderr).lower() or "build succeeded" in (lint.stdout+lint.stderr).lower(),lint
    # Pure native template includes actual physical DUT connection and all
    # generated responder instances; the harness only renames the interface
    # variable to pins. Never reconstruct/proxy the peripheral connection.
    top=(project/"tb/tb_top.sv").read_text()
    import re
    dut_inst=re.search(r"(?ms)^    p10_full_dut u_dut \(.*?^    \);",top)
    assert dut_inst,top
    start=top.index("    svut_p10_sram ")
    end=top.index("    endfunction",start)+len("    endfunction")
    instances=top[start:end]
    assert all(x in instances for x in ["svut_p10_req_ack","svut_p10_sink","svut_p10_finish"]),instances
    body=(dut_inst.group()+"\n"+instances).replace("dut_if_inst.","pins.")
    env=project/"tb/env"
    # Same exact narrow class adapter used by accepted P08/E03 tests:
    # virtual-interface event -> existing global event, const ref signature
    # and #0 yield -> 1ps on original 10ns clock. No model/monitor substitution.
    def replace(path,old,new,expected):
        raw=path.read_text();assert raw.count(old)==expected,(path,old,raw.count(old));path.write_text(raw.replace(old,new))
    replace(env/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
    replace(env/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
    replace(env/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
    replace(env/"dut_driver.sv","            #0;","            #1ps;",1)
    rm=env/"dut_rm.sv";raw=rm.read_text()
    begin=raw.index("// USER_CODE_BEGIN: rm0");finish=raw.index("// USER_CODE_END: rm0",begin)
    # Independent reference; each request is to a fresh distinct address.
    # Explicit expected base bytes are specification, not SRAM implementation.
    raw=raw[:begin]+"""// USER_CODE_BEGIN: rm0
        exp_txn.rsp_data[15:8] = in_txn.req_mask[1] ? in_txn.req_wdata[15:8] : 8'h12;
        exp_txn.rsp_data[7:0] = in_txn.req_mask[0] ? in_txn.req_wdata[7:0] : 8'h34;
        exp_txn.check_rsp_data = 1'b1;
        """+raw[finish:]
    rm.write_text(raw)
    harness=work/"p10_class.sv"
    harness.write_text("""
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
module p10_actual;
    timeunit 1ns;timeprecision 1ps;
    bit clk=0;
    dut_if pins(clk);
    wire rst_n=pins.rst_n;
"""+body+"""
    dut_monitor mon; dut_scb scb; dut_rm_comb rm; dut_driver drv; dut_logger logger;
    mailbox #(dut_txn) in_box,exp_box,act_box,drv_box,cov_in,cov_out;
    always #5 clk=~clk;
    initial begin
        dut_txn item;
        bit pass,observer,aux;
        longint unsigned returned;
        in_box=new();exp_box=new();act_box=new();drv_box=new(1);cov_in=new();cov_out=new();
        logger=new();mon=new("mon",pins,act_box,cov_in,cov_out,logger);
        scb=new("scb",exp_box,act_box,logger);rm=new("rm");drv=new("drv",pins,drv_box,logger);
        mon.connect_obligations(scb);mon.add_rm_in_mbx(in_box);rm.bind_channels(pins,in_box,exp_box,logger);
        dut_scb::begin_events();
        fork mon.monitor_main_loop();scb.collect_exp_loop();scb.collect_act_loop();rm.run();join_none
        @(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
        fork drv.run();join_none
        for(int i=0;i<3;i++)begin
            item=new();item.req_addr=3'(i);item.req_wdata=16'ha1b2+16'(i);item.req_mask=2'(i+1);
            dut_protocol::apply_ctrl_defaults(item);returned=drv.p08_returned_cnt;drv_box.put(item);
            for(int waited=0;drv.p08_returned_cnt==returned;waited++)begin
                if(waited>=256)$fatal(1,"Actual driver did not accept");
                @(negedge clk);
            end
        end
        repeat(128) @(negedge clk);
        void'(mon.p08_check_driver_count(drv.p08_accepted_cnt));
        observer=mon.observer_ok();pass=scb.check_and_report();
        // Use the ACTUAL generated top helper, no sum or receipt synthesized.
        if($test$plusargs("OMIT_P10_FINISH"))aux=1;else aux=svut_p10_finish();
        dut_scb::end_events();
        $display("P10_PHYSICAL_COUNTS IN=%0d OUT=%0d DRIVER=%0d",cov_in.num(),cov_out.num(),drv.p08_accepted_cnt);
        $display("[TB_TOP] SIMULATION %s",(observer&&pass&&aux)?"PASS":"FAIL");
        $finish;
    end
    initial begin #1000000ns;$fatal(1,"p10 actual watchdog");end
endmodule
""")
    obj=work/"obj"
    build=run([args.verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps",
             "-CFLAGS","-std=c++20","-j","1","--top-module","p10_actual","--Mdir",obj,
             "-I"+str(env),src,project/"tb/peripheral/svut_responders.sv",harness],work,timeout=360)
    exe=obj/"Vp10_actual";evidence={"lint":lint.stdout+lint.stderr,"build":(build.stdout+build.stderr)[-5000:]}
    def audit(name,log,ok,qual="LIMITED"):
        path=work/(name+".log");path.write_text(log)
        p=run([cli,"audit",path,"--json","--project",project,"--execution","SUCCESS","--qualification",qual],work,ok)
        return json.loads(p.stdout)
    for name,flags,expect,kind in [
        ("normal",[],"COMPLETE",None),
        ("mask_mutant",["+MASK_MUTATE"],"FAIL",None),
        ("out_of_bounds",["+BAD_ADDRESS"],"FAIL","ADDRESS_OOB"),
        ("req_mutant",["+BAD_REQ"],"FAIL","EARLY_DROP"),
        ("sink_mutant",["+BAD_SINK"],"FAIL","DATA_STABLE"),
        ("missing_summary",["+OMIT_P10_FINISH"],"INVALID","AUX_SUMMARY_MISSING")]:
        log=run([exe,"+SVUT_EVENT_RUN=p10","+SVUT_EVENT_TASK="+name,*flags],work,timeout=60).stdout
        result=audit(name,log,expect=="COMPLETE")
        assert result["verdict"]==expect,(name,result,log[-9000:])
        assert not result["judgment"]["formal_pass"],result # two-state subset, not L3
        assert result["elastic"]["accepted"]==3 and result["elastic"]["completed"]==3,(name,result,log)
        assert result["event_evidence"]["complete"],result
        assert result["obligations"] and result["obligations"][0]["required"]==3,result
        if name=="normal":
            rows=sums(log);assert len(rows)==3 and all(not a["errors"] and not a["pending"] and a["completed"] for a in rows.values()),rows
            assert result["obligations"][0]["checked"]==3 and result["obligations"][0]["diff"]==0,result
            # Remove all actual P10 trace + mandatory begin/summary, keeping a
            # complete proven primary field ledger. Canonical project-bound
            # audit must refuse even though detached raw transcript could pass.
            stripped="\n".join(line for line in log.splitlines() if not line.startswith("[SVUT_P10_"))+"\n"
            rejected=audit("all_receipts_removed",stripped,False,"FULL")
            assert rejected["verdict"]=="INVALID" and not rejected["judgment"]["formal_pass"],rejected
            altered=re.sub(r"(\[SVUT_P10_SUMMARY_V1\].*? PENDING=)0",r"\g<1>1",log,count=1)
            bad=audit("occupancy_mismatch",altered,False,"FULL")
            assert bad["verdict"]=="INVALID" and not bad["judgment"]["formal_pass"],bad
            evidence["removed"]=rejected;evidence["occupancy_mismatch"]=bad
        if name=="mask_mutant":
            assert result["obligations"][0]["diff"]>0 and any(x["source"]=="SCB" for x in result["judgment"]["failure_sources"]),result
            assert all(a["errors"]==0 for a in sums(log).values()),log
        if name in ("req_mutant","sink_mutant"):
            assert result["obligations"][0]["checked"]==3 and result["obligations"][0]["diff"]==0,result
        if kind:
            assert any(x["source"]=="P10" and x["kind"]==kind for x in result["judgment"]["failure_sources"]),(name,result)
        evidence[name]={"log":log,"audit":result}
    print("P10 full generated SV pyslang + real Verilator P08 generated Driver/Monitor/F06/SCB + exact responder top binding, normal and real pin-level mutants: PASS")
    return evidence

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("svut",type=Path);p.add_argument("--iverilog",type=Path)
    p.add_argument("--vvp",type=Path);p.add_argument("--verilator",type=Path)
    p.add_argument("--evidence",type=Path);args=p.parse_args()
    with tempfile.TemporaryDirectory(prefix="p10-responders-") as tmp:
        project=typed_contract(args.svut.resolve(),Path(tmp))
        evidence={}
        if args.iverilog and args.vvp:
            evidence["standalone"]=standalone(args,project/"tb/peripheral/svut_responders.sv",Path(tmp)/"standalone")
        else: print("P10 four-state acceptance NOT RUN: Icarus tools missing")
        if args.verilator:
            evidence["generated"]=full_generated(args,Path(tmp)/"generated-test")
        else: print("P10 L0 + actual generated class acceptance NOT RUN: Verilator missing")
        if args.evidence: write(args.evidence.resolve(),evidence)
if __name__=="__main__":main()
