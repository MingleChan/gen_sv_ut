"""P09 test-first: two generated physical CSR buses, independent arithmetic DUT.
The pure production CSR agent is run by real Icarus (including four state).
The canonical complete generated TB is independently elaborated at L0;
the production class-adapter path has its own companion test.
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile

APB_PORTS = """
input logic psel,penable,pwrite,input logic [31:0] paddr,pwdata,input logic [3:0] pstrb,
output logic pready,pslverr,output logic [31:0] prdata
"""
AXI_PORTS = """
input logic awvalid,input logic [31:0] awaddr,output logic awready,
input logic wvalid,input logic [31:0] wdata,input logic [3:0] wstrb,output logic wready,
output logic bvalid,output logic [1:0] bresp,input logic bready,
input logic arvalid,input logic [31:0] araddr,output logic arready,
output logic rvalid,input logic rready,output logic [31:0] rdata,output logic [1:0] rresp
"""
APB_NAMES="psel penable pwrite paddr pwdata pstrb pready pslverr prdata".split()
AXI_NAMES="awvalid awaddr awready wvalid wdata wstrb wready bvalid bresp bready arvalid araddr arready rvalid rready rdata rresp".split()
P08=dict(mode="ordered_untagged",request_valid="req_valid",request_ready="req_ready",
    response_valid="rsp_valid",response_ready="rsp_ready",request_payload=["req_data"],response_payload=["rsp_data"],
    capacity=2,wait_ready=20,wait_available=20,wait_consume=20)

def run(cmd,cwd,success=True,timeout=60):
    p=subprocess.run(list(map(str,cmd)),cwd=cwd,text=True,capture_output=True,timeout=timeout)
    if success is not None:assert (p.returncode==0)==success,(cmd,p.returncode,p.stdout[-5000:],p.stderr[-5000:])
    return p

def command(op,data="0x0",strb="0x0",aw=0,w=0,stall=0):
    c=dict(op=op,reg="mode",aw_delay=aw,w_delay=w,response_stall=stall)
    if op=="write":c.update(data=data,strobe=strb)
    return c

def declaration(protocol):
    axi=protocol=="axi4_lite"
    first=[
        command("write","0xabcd1234","0x1",aw=0,w=3 if axi else 0,stall=3 if axi else 0),
        command("read",stall=2 if axi else 0),
        command("write","0x00ff0f00","0x6",aw=4 if axi else 0,w=0,stall=2 if axi else 0),
        command("read",stall=3 if axi else 0),
        command("write","0x00000000","0x2",stall=1 if axi else 0),
        command("read")]
    second=[command("write","0x00000009","0x1",stall=2 if axi else 0),command("read")]
    return dict(schema="svut.csr.v1",protocol=protocol,
        ports={name:name for name in AXI_NAMES if axi} if axi else {name:name for name in APB_NAMES},
        timeout=64,effect_delay=2,registers=[dict(name="mode",address="0x0",fields=[
            dict(name="bias",lsb=0,width=8,access="RW",reset="0x1"),
            dict(name="status",lsb=8,width=8,access="W1C",reset="0xff"),
            dict(name="ro",lsb=16,width=8,access="RO",reset="0x5a")])],
        phases=[dict(reset_before=False,commands=first,data=[{"req_data":"0x3"},{"req_data":"0x8"}]),
                dict(reset_before=True,commands=second,data=[{"req_data":"0x2"}])],
        models=[dict(output="rsp_data",input="req_data",register="mode",op="add")])

COMMON="""
logic [31:0] reg_value;
logic [7:0] effective_bias;
integer writes,reads;
task automatic apply_write(input logic [31:0] value,input logic [3:0] mask);
    // Independently specified DUT behavior, never copied from CSR shadow.
    if(mask[0] || $test$plusargs("BAD_STROBE")) begin
        reg_value[7:0]<=value[7:0];
        if(!$test$plusargs("BAD_EFFECT"))effective_bias<=value[7:0];
    end
    if(mask[1])reg_value[15:8]<=reg_value[15:8]&~value[15:8];
    if(mask[2] && $test$plusargs("BAD_RO"))reg_value[23:16]<=value[23:16];
    writes<=writes+1;
endtask
logic extra_sent;
assign req_ready=(!rsp_valid||rsp_ready);
always @(posedge clk or negedge rst_n) begin
    if(!rst_n) begin rsp_valid<=0;rsp_data<=0;extra_sent<=0;end
    else begin
        if(rsp_valid&&rsp_ready)begin
            rsp_valid<=0;
            if($test$plusargs("EXTRA_RESPONSE")&&!extra_sent)begin
                rsp_valid<=1;rsp_data<=8'hcc;extra_sent<=1;
            end
        end
        if(req_valid&&req_ready) begin rsp_valid<=1;rsp_data<=req_data+effective_bias;end
    end
end
"""
APB_BODY="""
integer wait_count,wait_cfg;
initial begin wait_cfg=3; if($value$plusargs("APB_WAIT=%d",wait_cfg)) begin end end
assign pready=psel&&penable&&(wait_count>=wait_cfg);
assign pslverr=$test$plusargs("X_RESPONSE")?1'bx:($test$plusargs("ERROR_WRITE")&&pwrite);
assign prdata=reg_value;
always @(posedge clk or negedge rst_n) begin
  if(!rst_n) begin reg_value<=32'h005aff01;effective_bias<=1;wait_count<=0;writes<=0;reads<=0;end
  else begin
    if(psel&&penable) begin
      if(pready) begin
        wait_count<=0;
        if(!pslverr)begin
          if(pwrite)apply_write(pwdata,pstrb);else reads<=reads+1;
        end
      end else begin
        wait_count<=wait_count+1;
        if($test$plusargs("REPEAT_ACCESS")&&pwrite)begin apply_write(pwdata,pstrb);reg_value[31:24]<=reg_value[31:24]+1;end
      end
    end else wait_count<=0;
  end
end
"""
AXI_BODY="""
logic have_aw,have_w;
logic [31:0] captured_addr,captured_data;
logic [3:0] captured_strb;
integer aw_tick,w_tick,ticks,aw_first,w_first,same_edge,b_stalls,r_stalls;
assign awready=!have_aw&&!bvalid;
assign wready=!have_w&&!bvalid;
assign arready=!rvalid;
always @(posedge clk or negedge rst_n) begin
  if(!rst_n)begin
    reg_value<=32'h005aff01;effective_bias<=1;writes<=0;reads<=0;
    have_aw<=0;have_w<=0;bvalid<=0;rvalid<=0;rdata<=0;bresp<=0;rresp<=0;
    ticks<=0;aw_first<=0;w_first<=0;same_edge<=0;b_stalls<=0;r_stalls<=0;
  end else begin
    ticks<=ticks+1;
    if(awvalid&&awready)begin have_aw<=1;captured_addr<=awaddr;aw_tick<=ticks;end
    if(wvalid&&wready)begin have_w<=1;captured_data<=wdata;captured_strb<=wstrb;w_tick<=ticks;end
    if(!bvalid&&(have_aw||(awvalid&&awready))&&(have_w||(wvalid&&wready)))begin
      have_aw<=0;have_w<=0;bvalid<=1;
      if((have_aw?aw_tick:ticks)<(have_w?w_tick:ticks))aw_first<=aw_first+1;
      else if((have_aw?aw_tick:ticks)>(have_w?w_tick:ticks))w_first<=w_first+1;
      else same_edge<=same_edge+1;
      bresp<=$test$plusargs("X_RESPONSE")?2'bx:$test$plusargs("ERROR_WRITE")?2'b10:2'b00;
      if(!$test$plusargs("ERROR_WRITE")&&!$test$plusargs("X_RESPONSE"))
        apply_write(have_w?captured_data:wdata,have_w?captured_strb:wstrb);
    end
    if(bvalid&&!bready)begin b_stalls<=b_stalls+1;if($test$plusargs("BAD_B_HOLD"))bresp<=2'b10;end
    if(bvalid&&bready)bvalid<=0;
    if(arvalid&&arready)begin rvalid<=1;rdata<=reg_value;rresp<=0;reads<=reads+1;end
    if(rvalid&&!rready)begin r_stalls<=r_stalls+1;if($test$plusargs("BAD_R_HOLD"))rdata<=rdata^1;end
    if(rvalid&&rready)rvalid<=0;
  end
end
"""
def dut_source(protocol):
    return """module csr_datapath(input logic clk,rst_n,req_valid,rsp_ready,
input logic [7:0] req_data,output logic req_ready,rsp_valid,output logic [7:0] rsp_data,
"""+(APB_PORTS if protocol=="apb4" else AXI_PORTS)+");\n"+COMMON+(APB_BODY if protocol=="apb4" else AXI_BODY)+"endmodule\n"

def harness(protocol):
    names=APB_NAMES if protocol=="apb4" else AXI_NAMES
    wires=[]
    for name in names:
        width=32 if name in ["paddr","pwdata","prdata","awaddr","wdata","araddr","rdata"] else 4 if name in ["pstrb","wstrb"] else 2 if name in ["bresp","rresp"] else 1
        wires.append(f"logic [{width-1}:0] {name};")
    connections=",".join(f".{name}({name})" for name in names)
    order_check="""
        if(phase==0 && (dut.aw_first!=1||dut.w_first!=1||dut.same_edge!=1||dut.b_stalls<6||dut.r_stalls<5))
            $fatal(1,"Independent DUT AXI handshake/stall counts %d %d %d %d %d",dut.aw_first,dut.w_first,dut.same_edge,dut.b_stalls,dut.r_stalls);
""" if protocol!="apb4" else ""
    return f"""
module p09_physical;
timeunit 1ns;timeprecision 1ps;
logic clk=0,rst_n=0,req_valid=0,rsp_ready=1,req_ready,rsp_valid;
logic [7:0] req_data=0,rsp_data;
logic phase_start=0,phase_ready,phase_done,failed;
int unsigned phase_index=0;
logic [63:0] epoch=1,version,snapshot_epoch;
logic [31:0] snapshot;
logic [63:0] control_started,control_completed,control_cancelled,control_errors,data_accepted;
{chr(10).join(wires)}
always #5 clk=~clk;
csr_datapath dut(.clk(clk),.rst_n(rst_n),.req_valid(req_valid),.req_ready(req_ready),.req_data(req_data),
    .rsp_ready(rsp_ready),.rsp_valid(rsp_valid),.rsp_data(rsp_data),{connections});
dut_csr_agent agent(.clock(clk),.reset_active(!rst_n),.epoch(epoch),.phase_start(phase_start),
    .phase_epoch(epoch),.phase_index(phase_index),.data_accept(req_valid&&req_ready),.data_complete(rsp_valid&&rsp_ready),.phase_ready(phase_ready),.phase_done(phase_done),
    .failed(failed),.snapshot(snapshot),.snapshot_epoch(snapshot_epoch),.version(version),
    .control_started(control_started),.control_completed(control_completed),.control_cancelled(control_cancelled),
    .control_errors(control_errors),.data_accepted(data_accepted),{connections});
int checked=0,diffs=0;
bit expect_error;
task automatic data(input logic[7:0] stimulus,input logic[7:0] expected);
    req_data=stimulus;req_valid=1;
    do @(posedge clk);while(!req_ready);
    @(negedge clk);req_valid=0;
    while(!rsp_valid)@(negedge clk);
    checked++;
    if(rsp_data!==expected)diffs++;
    @(negedge clk);
endtask
initial begin
    expect_error=$test$plusargs("ERROR_WRITE")||$test$plusargs("X_RESPONSE")||
        $test$plusargs("BAD_STROBE")||$test$plusargs("BAD_RO")||
        $test$plusargs("BAD_B_HOLD")||$test$plusargs("BAD_R_HOLD")||
        $test$plusargs("REPEAT_ACCESS");
    repeat(3) @(negedge clk);rst_n=1;
    if($test$plusargs("EARLY_DATA"))begin
        req_valid=1;req_data=8'h11;@(negedge clk);req_valid=0;
        if(!failed||data_accepted!=1)$fatal(1,"pre-configuration physical accept was not rejected/accounted");
        agent.report_receipt();$display("[TB_TOP] SIMULATION FAIL");$finish;
    end
    if($test$plusargs("RESET_CANCEL"))begin
        @(negedge clk);phase_index=0;phase_start=1;
        @(negedge clk);phase_start=0;
        for(int i=0;control_started==0&&i<30;i++)@(negedge clk);
        if(control_started!=1||control_completed!=0)$fatal(1,"partial transaction fixture did not start");
        rst_n=0;epoch++;repeat(3)@(negedge clk);
        if(control_cancelled!=1||phase_ready)$fatal(1,"reset did not cancel the partial physical command");
        rst_n=1;repeat(2)@(negedge clk);
    end
    for(int phase=0;phase<2;phase++)begin
        if(phase!=0)begin rst_n=0;epoch++;repeat(3)@(negedge clk);rst_n=1;end
        @(negedge clk);phase_index=phase;phase_start=1;
        @(negedge clk);phase_start=0;
        for(int i=0;!(phase_ready||failed)&&i<800;i++)@(negedge clk);
        if(expect_error)begin
            if(!failed||phase_ready||data_accepted!=0)$fatal(1,"control fault not blocked before data");
            $display("P09_ACTUAL_NEGATIVE DATA=%d CONTROL_ERRORS=%d",data_accepted,control_errors);
            agent.report_receipt();
            $display("[TB_TOP] SIMULATION FAIL");$finish;
        end
        if(!phase_ready||failed||snapshot_epoch!=epoch)$fatal(1,"configuration did not sync");
        if(phase==0)begin
            if(snapshot!==32'h005af034 || dut.writes!=3 || dut.reads!=3)$fatal(1,"shadow vs independent physical counts");
            {order_check}
            if($test$plusargs("PIPELINED_DATA"))begin
                // Independent physical simultaneous old response and new
                // request. Do not serialize them in the testbench.
                req_data=8'h03;req_valid=1;
                @(negedge clk);
                if(!rsp_valid||rsp_data!==8'h37||!req_ready)$fatal(1,"first pipelined sample");
                checked++;
                req_data=8'h08;
                @(posedge clk);
                if(!(req_valid&&req_ready&&rsp_valid&&rsp_ready))
                    $fatal(1,"fixture did not exercise simultaneous physical handshakes");
                @(negedge clk);req_valid=0;
                if(!rsp_valid||rsp_data!==8'h3c)$fatal(1,"second pipelined sample");
                checked++;
                @(negedge clk);
            end else begin
                data(8'h03,8'h37);
                if($test$plusargs("EXTRA_RESPONSE"))begin
                    repeat(4)@(negedge clk);
                    if(!dut.extra_sent||!failed||data_accepted!=1||agent.data_completed!=2)
                        $fatal(1,"unmatched physical response not rejected/accounted");
                    agent.report_receipt();$display("P09_ACTUAL_DRAIN_NEGATIVE EXTRA_RESPONSE");
                    $display("[TB_TOP] SIMULATION FAIL");$finish;
                end
                if($test$plusargs("EARLY_PHASE")||$test$plusargs("RESET_DATA_PENDING"))begin
                    // Last requested item handshakes, but response is held
                    // by the real data-plane ready signal. Phase may not retire.
                    rsp_ready=0;req_data=8'h08;req_valid=1;
                    @(negedge clk);req_valid=0;
                    if(!rsp_valid||data_accepted!=2)$fatal(1,"fixture did not hold outstanding data");
                    if(phase_done||agent.data_completed!=1)$fatal(1,"physical phase retired before last response consumption");
                    if($test$plusargs("RESET_DATA_PENDING"))begin
                        rst_n=0;epoch++;repeat(3)@(negedge clk);
                        if(agent.data_cancelled!=1||!failed||agent.data_completed!=1)
                            $fatal(1,"outstanding accepted data was not explicitly cancelled");
                        rst_n=1;
                    end
                    @(negedge clk);phase_index=1;phase_start=1;
                    @(negedge clk);phase_start=0;
                    repeat(4)@(negedge clk);
                    if(!failed||phase_ready||control_started!=6)$fatal(1,"new control phase started over unfinished data");
                    agent.report_receipt();
                    if($test$plusargs("RESET_DATA_PENDING"))$display("P09_ACTUAL_DRAIN_NEGATIVE RESET_DATA_PENDING");
                    else $display("P09_ACTUAL_DRAIN_NEGATIVE EARLY_PHASE");
                    $display("[TB_TOP] SIMULATION FAIL");$finish;
                end
                data(8'h08,8'h3c);
            end
        end else begin
            if(snapshot!==32'h005aff09 || dut.writes!=1||dut.reads!=1)$fatal(1,"reset state incorrect");
            data(8'h02,8'h0b);
        end
        repeat(4)@(negedge clk);
    end
    if(checked!=3||data_accepted!=3||agent.data_completed!=3||agent.data_cancelled!=0||control_completed!=8||
       control_cancelled!=($test$plusargs("RESET_CANCEL")?1:0))$fatal(1,"incomplete accepted work");
    $display("[SVUT_FIELD_V1] CH=default FIELD=rsp_data REQUIRED=3 CHECKED=3 MISSED=0 UNKNOWN=0 DIFF=%0d",diffs);
    $display("[SVUT_FIELDS_END_V1] COUNT=1");
    agent.report_receipt();
    $display("P09_ACTUAL_DATA checked=%0d diff=%0d",checked,diffs);
    $display("[TB_TOP] SIMULATION %s",diffs?"FAIL":"PASS");
    $finish;
end
initial begin #30000ns;$fatal(1,"P09 watchdog");end
endmodule
"""

def main():
    p=argparse.ArgumentParser();p.add_argument("cli",type=Path);p.add_argument("iverilog",type=Path);p.add_argument("vvp",type=Path)
    args=p.parse_args();cli=args.cli.resolve();iverilog=args.iverilog.resolve();vvp=args.vvp.resolve()
    with tempfile.TemporaryDirectory(prefix="p09 physical ")as tmp:
        root=Path(tmp)
        for protocol in ["apb4","axi4_lite"]:
            work=root/protocol;work.mkdir();rtl=work/"csr_datapath.sv";rtl.write_text(dut_source(protocol))
            elastic=work/"elastic.json";elastic.write_text(json.dumps(P08))
            config=work/"csr.json";d=declaration(protocol);config.write_text(json.dumps(d))
            generated=work/"project"
            result=run([cli,"project-ir","create",rtl,generated,"--elastic",elastic,"--csr",config],work)
            ir=json.loads(result.stdout)
            assert ir["extensions"]["control_plane"]["protocol"]==protocol
            assert len(ir["channels"])==1 and ir["channels"][0]["mode"]=="ordered_untagged"
            agent=generated/"tb/env/dut_csr_agent.sv";assert agent.is_file()
            sv=(generated/"tb/env/dut_if.sv").read_text()
            for name in (APB_NAMES if protocol=="apb4" else AXI_NAMES):
                assert "ut_drv_"+name not in sv,(protocol,name)
            bench=work/"tb.sv";bench.write_text(harness(protocol))
            exe=work/"physical"
            run([iverilog,"-g2012","-s","p09_physical","-o",exe,rtl,agent,bench],work)
            cases=[([],True),(["+RESET_CANCEL"],True),(["+PIPELINED_DATA"],True),(["+EXTRA_RESPONSE"],False),(["+RESET_DATA_PENDING"],False),(["+BAD_EFFECT"],False),(["+BAD_STROBE"],False),(["+BAD_RO"],False),
                   (["+ERROR_WRITE"],False),(["+X_RESPONSE"],False),(["+EARLY_DATA"],False)]
            cases+=([(["+APB_WAIT=0"],True),(["+APB_WAIT=8"],True),(["+REPEAT_ACCESS"],False)]
                if protocol=="apb4" else [(["+BAD_B_HOLD"],False),(["+BAD_R_HOLD"],False)])
            # REPEAT_ACCESS has an observable repeated-write reserved-bit
            # side effect; invisible internal idempotence is not claimed.
            for options,ok in cases:
                out=run([vvp,exe,*options],work,success=None)
                log=work/("run"+("_"+options[0][1:].replace("=","_") if options else "")+".log")
                log.write_text(out.stdout+out.stderr)
                if options and options[0] in ["+EXTRA_RESPONSE","+RESET_DATA_PENDING"]:
                    assert out.returncode==0 and "P09_ACTUAL_DRAIN_NEGATIVE "+options[0][1:] in out.stdout,out.stdout
                audit=run([cli,"audit",log,"--json","--qualification","LIMITED","--smoke"],work,success=None)
                j=json.loads(audit.stdout)
                assert (j["verdict"]=="COMPLETE")==ok and not j["judgment"]["formal_pass"],(protocol,options,out.stdout,j)
                if options and options[0] in ["+ERROR_WRITE","+X_RESPONSE"]:
                    assert re.search(r"P09_ACTUAL_NEGATIVE DATA=\s*0",out.stdout),out.stdout
            # Remove the reset requirement only in the independent EARLY_PHASE
            # test project. Otherwise PHASE_ORDER can fail on missing reset,
            # accidentally concealing an outstanding-data drain defect.
            early=json.loads(json.dumps(d));early["phases"][1]["reset_before"]=False
            early_cfg=work/"early.json";early_cfg.write_text(json.dumps(early))
            early_project=work/"early_project"
            run([cli,"project-ir","create",rtl,early_project,"--elastic",elastic,"--csr",early_cfg],work)
            early_exe=work/"early"
            run([iverilog,"-g2012","-s","p09_physical","-o",early_exe,rtl,early_project/"tb/env/dut_csr_agent.sv",bench],work)
            out=run([vvp,early_exe,"+EARLY_PHASE"],work,success=None)
            assert out.returncode==0 and "P09_ACTUAL_DRAIN_NEGATIVE EARLY_PHASE" in out.stdout,out.stdout
            log=work/"run_EARLY_PHASE.log";log.write_text(out.stdout+out.stderr)
            j=json.loads(run([cli,"audit",log,"--json","--qualification","LIMITED","--smoke"],work,success=None).stdout)
            assert j["verdict"]!="COMPLETE" and not j["judgment"]["formal_pass"],j
            # Invalid explicit bindings/config must reject generation, never
            # leave a partially generated directory or old conventional TB.
            for kind in ["overlap","badwidth","duplicate_addr","badaccess","badphase"]:
                invalid=json.loads(json.dumps(d))
                if kind=="overlap":
                    invalid["ports"]["psel" if protocol=="apb4" else "awvalid"]="req_valid"
                if kind=="badwidth":
                    invalid["ports"]["pstrb" if protocol=="apb4" else "wstrb"]="req_data"
                if kind=="duplicate_addr":invalid["registers"].append(dict(invalid["registers"][0],name="other"))
                if kind=="badaccess":invalid["registers"][0]["fields"][0]["access"]="RC"
                if kind=="badphase":invalid["phases"][0]["commands"][0]["reg"]="absent"
                test=work/"bad.json";test.write_text(json.dumps(invalid))
                bad=work/kind
                run([cli,"project-ir","create",rtl,bad,"--elastic",elastic,"--csr",test],work,success=False)
                assert not bad.exists(),kind
            print("P09 physical",protocol,"normal and actual faults PASS",flush=True)
if __name__=="__main__":main()
