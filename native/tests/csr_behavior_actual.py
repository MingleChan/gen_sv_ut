"""S11 tests-first: real generated P09 physical ROM, independent APB/AXI DUT.

Icarus: real four-state bus, independently checked request/response transcript.
Verilator: generated P09 + P08/F06/RM/monitor/driver through established class
adapter, with immutable physical input sample and project-bound E01 audit.
No manufactured positive producer receipt; tampering is negative-only.
"""
import argparse
import copy
import json
from pathlib import Path
import re
import subprocess
import tempfile

from csr_control_contract import APB_PORTS, AXI_PORTS, APB_NAMES, AXI_NAMES, P08, run
from csr_control_classes import static

RESET = 0xAC34BF12
AFTER_RC = 0xAC340F12
FINAL = 0xACFF00FF

def declaration(protocol):
    apb = protocol == "apb4"
    first = dict(op="write", reg="mode", data="0x00000009", strobe="0x1",
                 aw_delay=0, w_delay=0 if apb else 3,
                 response_stall=0 if apb else 3)
    return dict(schema="svut.csr.v1", protocol=protocol,
        ports={name:name for name in (APB_NAMES if apb else AXI_NAMES)},
        timeout=64, effect_delay=2,
        registers=[dict(name="mode", address="0x0", fields=[
            dict(name="bias",lsb=0,width=8,access="RW",reset="0x12"),
            dict(name="status",lsb=8,width=4,access="W1C",reset="0xf"),
            dict(name="events",lsb=12,width=4,access="RC",reset="0xb"),
            dict(name="other",lsb=16,width=8,access="RW",reset="0x34"),
            dict(name="revision",lsb=24,width=4,access="RO",reset="0xc"),
            dict(name="reserved",lsb=28,width=4,access="RESERVED",reset="0xa")])],
        phases=[dict(reset_before=False,commands=[first],data=[{"req_data":"0x02"}])],
        models=[dict(output="rsp_data",input="req_data",register="mode",op="add")],
        behavior_template=dict(schema="svut.csr.behavior.v1",registers=["mode"],
            illegal=[dict(op="read",address="0x20",response="0x1" if apb else "0x3"),
                     dict(op="write",address="0x24",response="0x1" if apb else "0x2",
                          data="0x11223344",strobe="0xf")],
            data=[{"req_data":"0x07"}]))

# Handwritten oracle for the explicitly declared example, independent of
# generated ROM, canonical phase or observed DUT data. Rows are op/address/
# actual strobe/write data/actual response/read value.
def wire_oracle(protocol,error_read_data_x=False):
    apb=protocol=="apb4"
    ok=0
    def wr(data,stb,addr=0,resp=ok):
        return ("W",addr,stb,data,resp,0)
    def rd(value,addr=0,resp=ok):
        return ("R",addr,0,0,resp,value)
    return [
        wr(0x00000009,0x1),             # old explicit P09 control phase
        rd(RESET),rd(AFTER_RC),         # first physical preclear, second zero
        wr(0x00340012,0xf),rd(AFTER_RC),# W1C=0, RO/RESERVED unchanged
        wr(0xFFFFF0FF,0x1),rd(0xAC340FFF), # low byte only
        wr(0xFFFFF0FF,0x2),rd(0xAC340FFF), # W1C zero again
        wr(0xFFFFF0FF,0x4),rd(0xACFF0FFF), # other byte only
        wr(0xFFFFF0FF,0x8),rd(0xACFF0FFF), # RO/reserved write ignored
        wr(0,0),rd(0xACFF0FFF),        # zero strobe is no-op
        wr(0x00FF0FFF,0xf),rd(FINAL), # W1C ones clear status
        rd("xxxxxxxx" if error_read_data_x else 0,0x20,1 if apb else 3),rd(FINAL), # actual illegal read + alias probe
        wr(0x11223344,0xf,0x24,1 if apb else 2),rd(FINAL)
    ]

COMMON=r"""
logic [31:0] reg_value;
logic [7:0] effective_bias;
task automatic commit_write(input logic [31:0] data,input logic [3:0] sel);
    if((sel[0]===1'b1)||$test$plusargs("BAD_STROBE")||
        ($test$plusargs("BAD_ZERO_STROBE")&&sel==0))begin
        reg_value[7:0]<=data[7:0];
        if(!$test$plusargs("BAD_EFFECT"))effective_bias<=data[7:0];
        else $display("S11_FIXTURE_MUTATION BAD_EFFECT");
    end
    if((sel[2]===1'b1)||$test$plusargs("BAD_STROBE")||
        ($test$plusargs("BAD_ZERO_STROBE")&&sel==0))reg_value[23:16]<=data[23:16];
    if($test$plusargs("BAD_STROBE")&&sel!=4'hf)$display("S11_FIXTURE_MUTATION BAD_STROBE");
    if($test$plusargs("BAD_ZERO_STROBE")&&sel==0)$display("S11_FIXTURE_MUTATION BAD_ZERO_STROBE");
    if(sel[1]===1'b1)begin
        if($test$plusargs("BAD_W1C_ZERO")&&data[11:8]==0)begin
            reg_value[11:8]<=0;$display("S11_FIXTURE_MUTATION BAD_W1C_ZERO");
        end else if($test$plusargs("BAD_W1C_ONE")&&data[11:8]!=0)
            $display("S11_FIXTURE_MUTATION BAD_W1C_ONE");
        else reg_value[11:8]<=reg_value[11:8]&~data[11:8];
    end
    if(sel[3]===1'b1&&$test$plusargs("BAD_RO"))begin
        reg_value[27:24]<=data[27:24];$display("S11_FIXTURE_MUTATION BAD_RO");
    end
    if(sel[3]===1'b1&&$test$plusargs("BAD_RESERVED"))begin
        reg_value[31:28]<=data[31:28];$display("S11_FIXTURE_MUTATION BAD_RESERVED");
    end
endtask
task automatic clear_read();
    if($test$plusargs("BAD_RC"))
        $display("S11_FIXTURE_MUTATION BAD_RC");
    else reg_value[15:12]<=0;
endtask
task automatic trace_bus(input logic wr,input logic [31:0] address,
                        input logic [3:0] strb,input logic [31:0] data,
                        input logic [1:0] response,input logic [31:0] value);
    $display("S11_FIXTURE_WIRE OP=%s ADDR=%h STRB=%h DATA=%h RESP=%b READ=%h",
        wr?"W":"R",address,wr?strb:4'h0,wr?data:32'h0,response,wr?32'h0:value);
endtask
assign req_ready=!rsp_valid||rsp_ready;
always @(posedge clk or negedge rst_n)begin
    if(!rst_n)begin rsp_valid<=0;rsp_data<=0;end
    else begin
        if(rsp_valid&&rsp_ready)rsp_valid<=0;
        if(req_valid&&req_ready)begin rsp_valid<=1;rsp_data<=req_data+effective_bias;end
    end
end
"""
APB=r"""
integer wait_count, wait_cfg;
initial begin wait_cfg=3; if($value$plusargs("APB_WAIT=%d",wait_cfg))begin end end
assign pready=psel&&penable&&(wait_count>=wait_cfg);
wire illegal=(paddr!=0);
assign pslverr=illegal?($test$plusargs("ILLEGAL_X")?1'bx:
                         $test$plusargs("ILLEGAL_OK")?1'b0:1'b1):1'b0;
assign prdata=illegal?($test$plusargs("ERR_READ_DATA_X")?32'hxxxxxxxx:32'h0):
    ($test$plusargs("BAD_SUCCESS_READ_X")&&!pwrite?32'hxxxxxxxx:reg_value);
always @(posedge clk or negedge rst_n)begin
    if(!rst_n)begin reg_value<=32'hAC34BF12;effective_bias<=8'h12;wait_count<=0;end
    else if(psel&&penable)begin
        if(pready)begin
            wait_count<=0;
            trace_bus(pwrite,paddr,pstrb,pwdata,{1'b0,pslverr},prdata);
            if(illegal)begin
                if($test$plusargs("ILLEGAL_X"))$display("S11_FIXTURE_MUTATION ILLEGAL_X");
                if($test$plusargs("ILLEGAL_OK"))$display("S11_FIXTURE_MUTATION ILLEGAL_OK");
                if(pwrite&&$test$plusargs("ILLEGAL_ALIAS"))begin
                    commit_write(pwdata,pstrb);$display("S11_FIXTURE_MUTATION ILLEGAL_ALIAS");
                end
            end else if(pwrite)commit_write(pwdata,pstrb);
            else begin
                if($test$plusargs("BAD_SUCCESS_READ_X"))$display("S11_FIXTURE_MUTATION BAD_SUCCESS_READ_X");
                clear_read();
            end
        end else begin
            wait_count<=wait_count+1;
            if(!illegal&&!pwrite&&$test$plusargs("BAD_RC_EARLY"))begin
                reg_value[15:12]<=0;$display("S11_FIXTURE_MUTATION BAD_RC_EARLY");
            end
        end
    end else wait_count<=0;
end
"""
AXI=r"""
logic have_aw,have_w;
logic [31:0] captured_addr,captured_data,read_addr;
logic [3:0] captured_strb;
logic [31:0] b_addr,b_data;
logic [3:0] b_strb;
integer ticks,aw_tick,w_tick,aw_first,w_first,same_edge,b_stalls,r_stalls;
assign awready=!have_aw&&!bvalid;
assign wready=!have_w&&!bvalid;
assign arready=!rvalid;
always @(posedge clk or negedge rst_n)begin
    if(!rst_n)begin
        reg_value<=32'hAC34BF12;effective_bias<=8'h12;
        have_aw<=0;have_w<=0;bvalid<=0;rvalid<=0;rdata<=0;bresp<=0;rresp<=0;
        ticks<=0;aw_first<=0;w_first<=0;same_edge<=0;b_stalls<=0;r_stalls<=0;
    end else begin
        ticks<=ticks+1;
        if(awvalid&&awready)begin have_aw<=1;captured_addr<=awaddr;aw_tick<=ticks;end
        if(wvalid&&wready)begin have_w<=1;captured_data<=wdata;captured_strb<=wstrb;w_tick<=ticks;end
        if(!bvalid&&(have_aw||(awvalid&&awready))&&(have_w||(wvalid&&wready)))begin
            have_aw<=0;have_w<=0;bvalid<=1;
            b_addr<=have_aw?captured_addr:awaddr;
            b_data<=have_w?captured_data:wdata;
            b_strb<=have_w?captured_strb:wstrb;
            if((have_aw?aw_tick:ticks)<(have_w?w_tick:ticks))aw_first<=aw_first+1;
            else if((have_aw?aw_tick:ticks)>(have_w?w_tick:ticks))w_first<=w_first+1;
            else same_edge<=same_edge+1;
            if((have_aw?captured_addr:awaddr)==0)begin
                bresp<=2'b00;commit_write(have_w?captured_data:wdata,have_w?captured_strb:wstrb);
            end else begin
                bresp<=$test$plusargs("ILLEGAL_X")?2'bxx:$test$plusargs("ILLEGAL_OK")?2'b00:
                       $test$plusargs("ILLEGAL_WRONG_CODE")?2'b11:2'b10;
                if($test$plusargs("ILLEGAL_ALIAS"))begin
                    commit_write(have_w?captured_data:wdata,have_w?captured_strb:wstrb);
                    $display("S11_FIXTURE_MUTATION ILLEGAL_ALIAS");
                end
                if($test$plusargs("ILLEGAL_WRONG_CODE"))$display("S11_FIXTURE_MUTATION ILLEGAL_WRONG_CODE");
                if($test$plusargs("ILLEGAL_X"))$display("S11_FIXTURE_MUTATION ILLEGAL_X");
                if($test$plusargs("ILLEGAL_OK"))$display("S11_FIXTURE_MUTATION ILLEGAL_OK");
            end
        end
        if(bvalid&&!bready)b_stalls<=b_stalls+1;
        if(bvalid&&bready)begin
            bvalid<=0;trace_bus(1,b_addr,b_strb,b_data,bresp,0);
        end
        if(arvalid&&arready)begin
            rvalid<=1;read_addr<=araddr;
            rdata<=araddr==0?($test$plusargs("BAD_SUCCESS_READ_X")?32'hxxxxxxxx:reg_value):
                    ($test$plusargs("ERR_READ_DATA_X")?32'hxxxxxxxx:32'h0);
            if(araddr==0&&$test$plusargs("BAD_SUCCESS_READ_X"))$display("S11_FIXTURE_MUTATION BAD_SUCCESS_READ_X");
            rresp<=araddr==0?2'b00:$test$plusargs("ILLEGAL_X")?2'bxx:
                   $test$plusargs("ILLEGAL_OK")?2'b00:$test$plusargs("ILLEGAL_WRONG_READ_CODE")?2'b10:2'b11;
            if(araddr!=0&&$test$plusargs("ILLEGAL_WRONG_READ_CODE"))$display("S11_FIXTURE_MUTATION ILLEGAL_WRONG_READ_CODE");
            if(araddr!=0&&$test$plusargs("ILLEGAL_X"))$display("S11_FIXTURE_MUTATION ILLEGAL_X");
            if(araddr!=0&&$test$plusargs("ILLEGAL_OK"))$display("S11_FIXTURE_MUTATION ILLEGAL_OK");
            // Deliberately visible bad early clear: held value itself loses
            // pre-clear RC bits before R acceptance. Correct DUT latches data
            // at AR and clears the register only on actual R handshake.
            if(araddr==0&&$test$plusargs("BAD_RC_EARLY"))begin
                reg_value[15:12]<=0;rdata[15:12]<=0;
                $display("S11_FIXTURE_MUTATION BAD_RC_EARLY");
            end
        end
        if(rvalid&&!rready)r_stalls<=r_stalls+1;
        if(rvalid&&rready)begin
            rvalid<=0;trace_bus(0,read_addr,0,0,rresp,rdata);
            if(read_addr==0)clear_read();
        end
    end
end
"""

def dut_source(protocol):
    return """module s11_dut(input logic clk,rst_n,req_valid,rsp_ready,
input logic [7:0] req_data,output logic req_ready,rsp_valid,output logic [7:0] rsp_data,
"""+(APB_PORTS if protocol=="apb4" else AXI_PORTS)+");\n"+COMMON+(APB if protocol=="apb4" else AXI)+"endmodule\n"

def physical_bench(protocol):
    names=APB_NAMES if protocol=="apb4" else AXI_NAMES
    wires=[]
    for name in names:
        width=32 if name in ["paddr","pwdata","prdata","awaddr","wdata","araddr","rdata"] else 4 if name in ["pstrb","wstrb"] else 2 if name in ["bresp","rresp"] else 1
        wires.append(f"logic [{width-1}:0] {name};")
    connections=",".join(f".{name}({name})" for name in names)
    axi_check="""if(dut.aw_first<1||dut.w_first<1||dut.same_edge<1||dut.b_stalls<1||dut.r_stalls<1)
          $fatal(1,"independent AXI fixture did not exercise write order/stalls");""" if protocol!="apb4" else ""
    return f"""
module s11_physical;
timeunit 1ns;timeprecision 1ps;
logic clk=0,rst_n=0,req_valid=0,rsp_ready=1,req_ready,rsp_valid;
logic [7:0] req_data=0,rsp_data;
logic phase_start=0,phase_ready,phase_done,failed,receipt_ok;
int unsigned phase_index=0;
logic [63:0] epoch=1,version,snapshot_epoch,tick;
logic [31:0] snapshot;
logic [63:0] control_started,control_completed,control_cancelled,control_errors,data_accepted;
{chr(10).join(wires)}
always #5 clk=~clk;
s11_dut dut(.clk(clk),.rst_n(rst_n),.req_valid(req_valid),.req_ready(req_ready),.req_data(req_data),
    .rsp_ready(rsp_ready),.rsp_valid(rsp_valid),.rsp_data(rsp_data),{connections});
dut_csr_agent agent(.clock(clk),.reset_active(!rst_n),.epoch(epoch),.phase_start(phase_start),
    .phase_epoch(epoch),.phase_index(phase_index),.data_accept(req_valid&&req_ready),.data_complete(rsp_valid&&rsp_ready),
    .phase_ready(phase_ready),.phase_done(phase_done),.failed(failed),.snapshot(snapshot),.snapshot_epoch(snapshot_epoch),
    .version(version),.tick(tick),.receipt_ok(receipt_ok),.control_started(control_started),.control_completed(control_completed),
    .control_cancelled(control_cancelled),.control_errors(control_errors),.data_accepted(data_accepted),{connections});
int checked=0,diffs=0;
task automatic send_data(input logic [7:0] stimulus,input logic [7:0] expected);
    req_data=stimulus;req_valid=1;
    do @(posedge clk);while(!req_ready);
    @(negedge clk);req_valid=0;
    while(!rsp_valid)@(negedge clk);
    checked++;
    if(rsp_data!==expected)diffs++;
    @(negedge clk);
endtask
task automatic finish_run();
    $display("[SVUT_FIELD_V1] CH=default FIELD=rsp_data REQUIRED=2 CHECKED=%0d MISSED=%0d UNKNOWN=0 DIFF=%0d",checked,2-checked,diffs);
    $display("[SVUT_FIELDS_END_V1] COUNT=1");
    agent.report_receipt();
    $display("S11_FIXTURE_END CHECKED=%0d DIFF=%0d ACCEPT=%0d COMPLETE=%0d CTRL=%0d ERR=%0d",checked,diffs,data_accepted,agent.data_completed,control_completed,control_errors);
    $display("[TB_TOP] SIMULATION %s",(receipt_ok&&!failed&&checked==2&&diffs==0)?"PASS":"FAIL");
    $finish;
endtask
initial begin
    repeat(3)@(negedge clk);rst_n=1;
    for(int p=0;p<2;p++)begin
        if(p==1)begin rst_n=0;epoch++;repeat(3)@(negedge clk);rst_n=1;end
        @(negedge clk);phase_index=p;phase_start=1;
        @(negedge clk);phase_start=0;
        for(int i=0;!(phase_ready||failed)&&i<2500;i++)@(negedge clk);
        if(failed)begin
            if(phase_ready||data_accepted!=p)$fatal(1,"failed control phase leaked physical data");
            finish_run();
        end
        if(!phase_ready||snapshot_epoch!==epoch)$fatal(1,"S11 phase not really committed");
        if(p==0)begin
            if(snapshot!==32'hAC34BF09)$fatal(1,"original P09 phase shadow incorrect");
            send_data(8'h02,8'h0b);
        end else begin
            if(snapshot!==32'hACFF00FF)$fatal(1,"S11 final shadow not expected");
            {axi_check}
            send_data(8'h07,8'h06);
        end
        repeat(4)@(negedge clk);
    end
    if(control_completed!={len(wire_oracle(protocol))}||data_accepted!=2||agent.data_completed!=2)
        $fatal(1,"physical independent S11/P08 denominator incomplete");
    finish_run();
end
initial begin #100000ns;$fatal(1,"S11 physical watchdog");end
endmodule
"""

def write_json(path,doc):
    path.write_text(json.dumps(doc,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")

def canonical_test(ir,cfg,protocol):
    control=ir["extensions"]["control_plane"]
    b=control["behavior_template"]
    assert b["schema"]=="svut.csr.behavior.v1" and b["base_phase_count"]==1,b
    assert len(control["phases"])==2 and control["phases"][1]["reset_before"] is True,control
    assert sum(len(p["commands"]) for p in control["phases"])==len(wire_oracle(protocol))
    ids={p["name"]:p["id"] for p in ir["ports"]}
    assert b["data"]==[{ids["req_data"]:"0x07"}],b
    assert control["phases"][1]["data"]==b["data"]
    assert control["phases"][0]["commands"]==cfg["phases"][0]["commands"],control
    for reg in control["registers"]:
        assert reg["fields"]==cfg["registers"][0]["fields"]
    # No second conflicting declarations; the same P09 fields govern ROM.
    assert {f["access"] for f in control["registers"][0]["fields"]}=={"RW","RO","W1C","RC","RESERVED"}

WIRE=re.compile(r"^S11_FIXTURE_WIRE OP=([WR]) ADDR=([0-9a-fA-FxXzZ]+) STRB=([0-9a-fA-FxXzZ]+) DATA=([0-9a-fA-FxXzZ]+) RESP=([01xXzZ]+) READ=([0-9a-fA-FxXzZ]+)$")
OP=re.compile(r"^\[SVUT_S11_OP_V1\] ID=(\S+) EPOCH=(\d+) PHASE=(\d+) ORD=(\d+) TICK=(\d+) OP=(READ|WRITE) ADDR=([0-9a-fA-FxXzZ]+) STROBE=([0-9a-fA-FxXzZ]+) DATA=([0-9a-fA-FxXzZ]+) RESP=([01xXzZ]+) READ=([0-9a-fA-FxXzZ]+)$")
def read_value(raw):
    return raw.lower() if any(c in raw.lower() for c in "xz") else int(raw,16)

def wire_rows(text):
    ans=[]
    for line in text.splitlines():
        if not line.startswith("S11_FIXTURE_WIRE"):continue
        m=WIRE.fullmatch(line);assert m,line
        op,a,s,d,r,v=m.groups();ans.append((op,int(a,16),int(s,16),int(d,16),int(r,2),read_value(v)))
    return ans
def production_rows(text,identity,protocol):
    ans=[];ticks=[];epochs={}
    for line in text.splitlines():
        if not line.startswith("[SVUT_S11_OP_V1]"):continue
        m=OP.fullmatch(line);assert m,line
        i,epoch,p,o,t,op,a,s,d,r,v=m.groups()
        assert i==identity and len(r)==(1 if protocol=="apb4" else 2),line
        p,o,t,epoch=int(p),int(o),int(t),int(epoch)
        assert (p,o)==((0,0) if not ans else (1,len(ans)-1)),line
        if p in epochs:assert epochs[p]==epoch,line
        else:epochs[p]=epoch
        assert not ticks or t>ticks[-1],line;ticks.append(t)
        ans.append(("W" if op=="WRITE" else "R",int(a,16),int(s,16),int(d,16),int(r,2),read_value(v)))
    assert epochs.keys()=={0,1} and epochs[0]!=epochs[1],epochs
    return ans

def check_positive(text,ir,protocol,error_read_data_x=False):
    expected=wire_oracle(protocol,error_read_data_x)
    # Compare both independently observed physical bus and generated trace
    # against handwritten expected, not against each other alone.
    assert wire_rows(text)==expected,(protocol,wire_rows(text),expected)
    assert production_rows(text,ir["extensions"]["control_plane"]["id"],protocol)==expected,(protocol,text)
    assert "[TB_TOP] SIMULATION PASS" in text and "S11_FIXTURE_MUTATION" not in text,text

def negative_declarations(cli,folder,rtl,elastic,cfg):
    invalid=[]
    def case(name,mutate):
        d=copy.deepcopy(cfg);mutate(d);invalid.append((name,d))
    case("unsupported-schema",lambda d:d["behavior_template"].update(schema="svut.csr.behavior.v999"))
    case("undeclared-register",lambda d:d["behavior_template"].update(registers=["absent"]))
    case("duplicate-register",lambda d:d["behavior_template"].update(registers=["mode","mode"]))
    case("duplicate-illegal",lambda d:d["behavior_template"]["illegal"].append(copy.deepcopy(d["behavior_template"]["illegal"][0])))
    case("legal-address",lambda d:d["behavior_template"]["illegal"][0].update(address="0x0"))
    case("unexpected-ok",lambda d:d["behavior_template"]["illegal"][0].update(response="0x0"))
    case("response-width",lambda d:d["behavior_template"]["illegal"][0].update(response="0x4"))
    case("missing-write-strb",lambda d:d["behavior_template"]["illegal"][1].pop("strobe"))
    case("write-payload-on-read",lambda d:d["behavior_template"]["illegal"][0].update(data="0x0"))
    case("wrong-payload",lambda d:d["behavior_template"].update(data=[{"rsp_data":"0x7"}]))
    case("legacy-no-behavior",lambda d:d.pop("behavior_template"))
    case("zero-rc-reset-unprovable",lambda d:d["registers"][0]["fields"][2].update(reset="0x0"))
    # More than 256 commands must reject rather than truncate generated tail.
    case("command-budget",lambda d:d["phases"][0].update(commands=d["phases"][0]["commands"]*250))
    for name,d in invalid:
        src=folder/("invalid-"+name+".json");write_json(src,d);out=folder/("invalid-"+name)
        res=run([cli,"project-ir","create",rtl,out,"--elastic",elastic,"--csr",src],folder,success=False)
        assert not out.exists() and ("P09" in res.stderr+res.stdout or "S11" in res.stderr+res.stdout),(name,res.stderr)
        assert not out.exists(),name

def standalone_audit(cli,folder,log,ok):
    a=run([cli,"audit",log,"--json","--qualification","LIMITED","--smoke"],folder,success=None)
    j=json.loads(a.stdout)
    assert (j["verdict"]=="COMPLETE")==ok and not j["judgment"]["formal_pass"],(log,j)

def physical(cli,iverilog,vvp,folder,rtl,project,ir,protocol,proof_tool=None):
    agent=project/"tb/env/dut_csr_agent.sv";bench=folder/"physical.sv";bench.write_text(physical_bench(protocol))
    binary=folder/"physical"
    build=run([iverilog,"-g2012","-s","s11_physical","-o",binary,rtl,agent,bench],folder,success=None,timeout=60)
    (folder/"physical-build.log").write_text(build.stdout+build.stderr)
    assert build.returncode==0,build.stderr
    mutants=["BAD_STROBE","BAD_ZERO_STROBE","BAD_W1C_ZERO","BAD_W1C_ONE","BAD_RC","BAD_RC_EARLY",
             "BAD_RO","BAD_RESERVED","ILLEGAL_OK","ILLEGAL_X","ILLEGAL_ALIAS","BAD_EFFECT","BAD_SUCCESS_READ_X"]
    if protocol!="apb4":mutants += ["ILLEGAL_WRONG_CODE","ILLEGAL_WRONG_READ_CODE"]
    cases=[("normal",[],True),("error_read_data_x",["+ERR_READ_DATA_X"],True)]+[(m,["+"+m],False) for m in mutants]
    if protocol=="apb4":cases += [("wait8",["+APB_WAIT=8"],True)]
    for name,args,ok in cases:
        out=run([vvp,binary,*args],folder,success=None,timeout=30);log=folder/("physical-"+name+".log")
        log.write_text(out.stdout+out.stderr)
        assert out.returncode==0 and "S11_FIXTURE_END" in out.stdout,(name,out.stdout,out.stderr)
        standalone_audit(cli,folder,log,ok)
        if proof_tool:
            # The physical control trace can be definitive even when the
            # independent datapath fails, but not when a control row is
            # missing, changed or an architectural successful read is X.
            proves_control=ok or name=="BAD_EFFECT"
            receipt=run([proof_tool,project,log],folder,success=None)
            assert receipt.returncode==(0 if proves_control else 1),(name,receipt.stdout,receipt.stderr)
            witness=json.loads(receipt.stdout)
            (folder/("physical-proof-"+name+".json")).write_text(receipt.stdout,encoding="utf-8")
            assert witness["schema"]=="svut.s11.independent-proof.v1" and witness["verified"]==proves_control and not witness["formal_signoff"],(name,witness)
            if proves_control:assert witness["operation_count"]==len(wire_oracle(protocol)),witness
            if name=="BAD_SUCCESS_READ_X":assert "read/preclear" in witness["reason"],witness
        if ok:
            check_positive(out.stdout,ir,protocol,name=="error_read_data_x")
            assert f"S11_FIXTURE_END CHECKED=2 DIFF=0 ACCEPT=2 COMPLETE=2 CTRL={len(wire_oracle(protocol))} ERR=0" in out.stdout
        else:
            assert ("S11_FIXTURE_MUTATION "+name) in out.stdout and "[TB_TOP] SIMULATION FAIL" in out.stdout,(name,out.stdout)
            if name!="BAD_EFFECT":
                assert "[SVUT_P09_ISSUE_V1]" in out.stdout,(name,out.stdout)
                assert "S11_FIXTURE_END CHECKED=1 DIFF=0 ACCEPT=1 COMPLETE=1" in out.stdout,(name,out.stdout)
            else:
                assert "S11_FIXTURE_END CHECKED=2 DIFF=2 ACCEPT=2 COMPLETE=2" in out.stdout,out.stdout
    print("S11 actual generated physical",protocol,len(cases),"PASS",flush=True)

def class_bench(protocol,wiring):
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
module s11_classes;
    timeunit 1ns;timeprecision 1ps;
    bit clk=0;always #5 clk=~clk;
    dut_if pins(clk);
{wiring}
    s11_dut dut(.clk(clk),.rst_n(pins.rst_n),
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
        item.req_data=raw;dut_protocol::apply_ctrl_defaults(item);drv_box.put(item);
        for(int i=0;drv.p08_returned_cnt==old;i++)begin
            if(i>256)$fatal(1,"actual data driver timeout");@(negedge clk);
        end
    endtask
    task automatic drain();
        repeat(80)@(negedge clk);
        if(mon.has_pending_out_windows()||!scb.is_idle()||rm.busy())$fatal(1,"actual data pipeline did not drain");
    endtask
    initial begin
        dut_txn sample,clone,expected;
        bit observer_ok,scb_ok,control_ok,guard_ok;
        in_box=new();exp_box=new();act_box=new();drv_box=new(1);cov_in=new();cov_out=new();logger=new();
        mon=new("mon",pins,act_box,cov_in,cov_out,logger);
        scb=new("scb",exp_box,act_box,logger);
        rm=new("s11_p09_model");drv=new("drv",pins,drv_box,logger);
        mon.connect_obligations(scb);mon.add_rm_in_mbx(in_box);rm.bind_channels(pins,in_box,exp_box,logger);
        dut_scb::begin_events();
        fork
            mon.monitor_main_loop();scb.collect_exp_loop();scb.collect_act_loop();rm.run();drv.run();
        join_none
        repeat(3)@(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
        pins.p09_start_phase(0);
        if(pins.p09_phase_ready&&!pins.p09_failed)begin
            send_data(8'h02);drain();
            if(!cov_in.try_get(sample)||!sample.p09_valid||sample.p09_snapshot!==32'hAC34BF09)
                $fatal(1,"immutable old physical ACCEPT snapshot missing or invented");
            clone=sample.clone();
            pins.rst_n=0;drv.on_reset();mon.on_reset();scb.on_reset();rm.on_reset();
            repeat(3)@(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
            pins.p09_start_phase(1);
            if(pins.p09_phase_ready&&!pins.p09_failed)begin
                send_data(8'h07);drain();
                if(pins.p09_snapshot!==32'hACFF00FF||pins.p09_epoch==clone.p09_epoch)
                    $fatal(1,"actual S11 committed snapshot/epoch incorrect");
                rm.calc_expected(clone,expected);
                if(expected==null||expected.rsp_data!==8'h0b||!expected.check_rsp_data)
                    $fatal(1,"old actual sample predicted from the new S11 shadow");
                $display("S11_ACTUAL_SNAPSHOT OLD=%h NEW=%h REPLAY=%h",clone.p09_snapshot,pins.p09_snapshot,expected.rsp_data);
            end
        end
        guard_ok=mon.p08_check_driver_count(drv.p08_accepted_cnt);
        observer_ok=mon.observer_ok();scb_ok=scb.check_and_report();
        control_ok=pins.p09_report_ok();pins.p09_report();
        dut_scb::end_events();
        $display("S11_CLASS_END ACCEPT=%0d COMPLETE=%0d CSR=%0d",mon.p08_accepted,mon.p08_completed,control_ok);
        $display("[TB_TOP] SIMULATION %s",(guard_ok&&observer_ok&&scb_ok&&control_ok&&!logger.error_cnt)?"PASS":"FAIL");
        $finish;
    end
    initial begin #100000ns;$fatal(1,"S11 actual class watchdog");end
endmodule
"""

def replace_once(path,old,new):
    s=path.read_text();assert s.count(old)==1,(path,old,s.count(old));path.write_text(s.replace(old,new))

def project_audit(cli,project,folder,log,ok):
    out=run([cli,"audit",log,"--json","--project",project,"--qualification","LIMITED","--smoke"],folder,success=None)
    j=json.loads(out.stdout)
    assert (j["verdict"]=="COMPLETE")==ok and not j["judgment"]["formal_pass"],(log,j)
    return j

def corrupt_proof(cli,project,folder,text,identity):
    # Every mutant is derived by changing ONLY the S11 rows of one genuine
    # positive Verilator run; all P09 aggregates, E03, P08, F06 still look fine.
    lines=text.splitlines()
    indices=[i for i,line in enumerate(lines) if line.startswith("[SVUT_S11_OP_V1]")]
    assert len(indices)>10
    first,second,last=indices[1],indices[2],indices[-1]
    a,b,c=lines[first],lines[second],lines[last]
    assert "PHASE=1" in a and "ORD=0" in a and "read=ac34bf12" in a.lower()
    def alter(line,k,v):
        out,n=re.subn(r"(?<= )"+k+r"=\S+",k+"="+v,line)
        assert n==1 and out!=line,(line,k,v)
        return out
    edits={
        "missing-row":lines[:second]+lines[second+1:],
        "duplicate-row":lines[:second]+[a]+lines[second:],
        "reordered":lines[:first]+[b]+lines[first+1:second]+[a]+lines[second+1:],
        "wrong-id":[alter(c,"ID","p09_"+"f"*24) if i==last else l for i,l in enumerate(lines)],
        "wrong-epoch":[alter(b,"EPOCH","999999") if i==second else l for i,l in enumerate(lines)],
        "wrong-read":[alter(a,"READ","ac340f12") if i==first else l for i,l in enumerate(lines)],
        "wrong-address":[alter(c,"ADDR","00000028") if i==last else l for i,l in enumerate(lines)],
        "wrong-strobe":[alter(lines[indices[3]],"STROBE","0") if i==indices[3] else l for i,l in enumerate(lines)],
        "unknown-response":[alter(c,"RESP","x"*len(re.search(r"RESP=(\S+)",c)[1])) if i==last else l for i,l in enumerate(lines)],
        "no-s11-proof":[l for l in lines if not l.startswith("[SVUT_S11_OP_V1]")],
        "operation-overflow":lines[:second]+[a]*257+lines[second:]
    }
    for name,rows in edits.items():
        log=folder/("tampered-"+name+".log");log.write_text("\n".join(rows)+"\n")
        assert text!=log.read_text()
        j=project_audit(cli,project,folder,log,False)
        assert j["elastic"]["accepted"]==2 and j["elastic"]["completed"]==2,(name,j)

def classes(cli,verilator,folder,rtl,project,ir,protocol):
    static(project) # full untouched generation elaborated L0 before adapter.
    env=project/"tb/env";top=(project/"tb/tb_top.sv").read_text()
    begin=top.index("// SVUT_P09_AGENT_BEGIN");end=top.index("// SVUT_P09_AGENT_END",begin)
    wiring=top[begin:end].replace("dut_if_inst.","pins.")
    # Work in separate copied generated source folder; approved E03/P08
    # Verilator-only compatibility adapter, not production compiled files or
    # rewritten oracle. Actual P09, S11, F06 logic preserved byte-for-byte.
    import shutil
    copy_env=folder/"adapter_env";shutil.copytree(env,copy_env)
    replace_once(copy_env/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;")
    rm=copy_env/"dut_rm.sv";src=rm.read_text();assert src.count("@(vif.mon_step_ev)")==2
    rm.write_text(src.replace("@(vif.mon_step_ev)","@(mon_step_ev)"))
    replace_once(rm,"const ref dut_txn win","input dut_txn win")
    replace_once(copy_env/"dut_driver.sv","            #0;","            #1ps;")
    bench=folder/"classes.sv";bench.write_text(class_bench(protocol,wiring))
    obj=folder/"obj"
    result=run([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-j","1",
        "-CFLAGS","-std=c++20","--top-module","s11_classes","--Mdir",obj,"-I"+str(copy_env),rtl,copy_env/"dut_csr_agent.sv",bench],
        folder,success=None,timeout=420)
    (folder/"classes-build.log").write_text(result.stdout+result.stderr,encoding="utf-8")
    assert result.returncode==0,result.stderr[-12000:]
    for label,options,ok in [("normal",[],True),("bad_effect",["+BAD_EFFECT"],False),
        ("bad_rc",["+BAD_RC"],False),("illegal_alias",["+ILLEGAL_ALIAS"],False),
        ("illegal_ok",["+ILLEGAL_OK"],False)]:
        sim=run([obj/"Vs11_classes","+SVUT_EVENT_RUN=s11_"+label,"+SVUT_EVENT_TASK=tc_sanity_1",*options],
                folder,success=None,timeout=50)
        log=folder/("classes-"+label+".log");log.write_text(sim.stdout+sim.stderr,encoding="utf-8")
        assert sim.returncode==0 and "S11_CLASS_END" in sim.stdout,(label,sim.stdout,sim.stderr)
        j=project_audit(cli,project,folder,log,ok)
        if ok:
            check_positive(sim.stdout,ir,protocol)
            assert "s11_actual_snapshot old=ac34bf09 new=acff00ff replay=0b" in sim.stdout.lower()
            assert j["elastic"]["accepted"]==j["elastic"]["completed"]==2,j
            rule=next(o for o in j["obligations"] if o["field"]=="rsp_data")
            assert rule["required"]==rule["checked"]==2 and rule["missed"]==rule["diff"]==0,j
            corrupt_proof(cli,project,folder,sim.stdout,ir["extensions"]["control_plane"]["id"])
        elif label=="bad_effect":
            assert j["elastic"]["accepted"]==2 and "KIND=DIFF" in sim.stdout,(label,j,sim.stdout)
        else:
            assert j["elastic"]["accepted"]==j["elastic"]["completed"]==1 and "[SVUT_P09_ISSUE_V1]" in sim.stdout,(label,j,sim.stdout)
            assert "S11_FIXTURE_MUTATION "+options[0][1:] in sim.stdout,(label,sim.stdout)
    print("S11 generated actual class + project trust",protocol,"PASS",flush=True)

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("cli",type=Path);ap.add_argument("iverilog",type=Path);ap.add_argument("vvp",type=Path)
    ap.add_argument("--verilator",type=Path);ap.add_argument("--proof-tool",type=Path)
    ap.add_argument("--evidence",type=Path,required=True)
    ap.add_argument("--protocol",choices=("apb4","axi4_lite"),action="append")
    ap.add_argument("--classes-only",action="store_true")
    a=ap.parse_args()
    cli,iverilog,vvp=[p.resolve() for p in (a.cli,a.iverilog,a.vvp)]
    verilator=a.verilator.resolve() if a.verilator else None
    proof_tool=a.proof_tool.resolve() if a.proof_tool else None
    assert not a.classes_only or verilator
    a.evidence.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="s11-actual-",dir=a.evidence)).resolve()
    for protocol in a.protocol or ("apb4","axi4_lite"):
        folder=work/protocol;folder.mkdir();rtl=folder/"dut.sv";rtl.write_text(dut_source(protocol))
        config=folder/"csr.json";cfg=declaration(protocol);write_json(config,cfg)
        elastic=folder/"elastic.json";write_json(elastic,P08);project=folder/"project"
        # On accepted W4.x baseline this should fail at real generation with
        # missing S11 declaration support, not a mocked old CLI.
        result=run([cli,"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--elastic",elastic,"--csr",config],folder,success=None)
        (folder/"generation.log").write_text(result.stdout+result.stderr,encoding="utf-8")
        assert result.returncode==0,(protocol,result.returncode,result.stderr)
        ir=json.loads(result.stdout);canonical_test(ir,cfg,protocol)
        # Canonical declaration is authority, generated operation tail cannot
        # be patched independently into a smaller/forged command denominator.
        run([cli,"project-ir","validate",project/"svut.project.json"],folder)
        for name,mutate in [
            ("removed-command",lambda b:b["phases"][1]["commands"].pop()),
            ("changed-generated-data",lambda b:b["phases"][1]["commands"][2].update(data="0xdeadbeef")),
            ("wrong-base-phase-count",lambda b:b["behavior_template"].update(base_phase_count=0))
        ]:
            changed=copy.deepcopy(ir);mutate(changed["extensions"]["control_plane"])
            target=folder/("canonical-"+name+".json");write_json(target,changed)
            run([cli,"project-ir","validate",target],folder,success=False)
        negative_declarations(cli,folder,rtl,elastic,cfg)
        if not a.classes_only:physical(cli,iverilog,vvp,folder,rtl,project,ir,protocol,proof_tool)
        if verilator:classes(cli,verilator,folder,rtl,project,ir,protocol)
    print("S11 actual evidence",work,flush=True)

if __name__=="__main__":
    main()
