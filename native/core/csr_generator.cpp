#include "core/csr_generator.hpp"
#include "core/csr_protocol.hpp"
#include <sstream>
#include <algorithm>
#include <set>
namespace svut::csr {
namespace {
using std::string;
void add(string& block,const string& line){if(!block.empty())block+="\n";block+=line;}
string u(unsigned width,std::uint64_t n){
    std::ostringstream s;s<<width<<"'h"<<std::hex<<n;return s.str();
}
bool input_role(const string& role){
    // All listed pins are driven by the testbench master, never the data
    // driver or DUT. Optional protection fields are held at known zero.
    static const std::set<string> driven={"psel","penable","pwrite","paddr","pwdata","pstrb","pprot",
        "awvalid","awaddr","awprot","wvalid","wdata","wstrb","bready","arvalid","araddr","arprot","rready"};
    return driven.contains(role);
}
}
void context(Context& c,const DutInfo& dut){
    if(!dut.csr_control)return;
    const auto& p=*dut.csr_control;
    c["P09_ENABLED"]="1";c["P09_ID"]=p.id;c["P09_KIND"]=p.apb()?"APB4":"AXI4_LITE";
    if(p.apb())c["P09_APB"]="1";else c["P09_AXI"]="1";
    if(p.behavior_template)c["S11_ENABLED"]="1";
    for(const auto& protect:{"pprot","awprot","arprot"})if(p.pins.contains(protect)){
        string k="P09_";for(char ch:string(protect))k+=char(ch-'a'+'A');c[k]="1";
    }
    c["P09_ADDR_W"]=std::to_string(p.address_width);c["P09_DATA_W"]=std::to_string(p.data_width);
    c["P09_REGS"]=std::to_string(p.registers.size());c["P09_PHASES"]=std::to_string(p.phases.size());
    c["P09_SNAPSHOT_W"]=std::to_string(p.registers.size()*p.data_width);
    c["P09_TIMEOUT"]=std::to_string(p.timeout);c["P09_DELAY"]=std::to_string(p.effect_delay);
    unsigned totalData=0,totalCmd=0;for(const auto& phase:p.phases){totalData+=unsigned(phase.data.size());totalCmd+=unsigned(phase.commands.size());}
    c["P09_EXPECTED_DATA"]=std::to_string(totalData);c["P09_EXPECTED_CMD"]=std::to_string(totalCmd);
    string connections,ports;
    for(const auto& [role,pin]:p.pins){
        if(!ports.empty())ports+=",\n";
        ports+="    "+string(input_role(role)?"output wire ":"input wire ")+
            "["+std::to_string(p.widths.at(role)-1)+":0] "+role;
        if(!connections.empty())connections+=",\n";
        connections+="        ."+role+"(dut_if_inst."+pin+")";
    }
    c["P09_BUS_PORTS"]=ports;
    auto rom=[&](const string& type,const string& name,const string& fallback,const auto& get){
        string s="    function automatic "+type+" "+name+"(input int unsigned p, i);\n        case (p*256+i)";
        for(unsigned phase=0;phase<p.phases.size();++phase)
            for(unsigned i=0;i<p.phases[phase].commands.size();++i)
                s+="\n            "+std::to_string(phase*256+i)+": "+name+"="+get(p.phases[phase].commands[i])+";";
        return s+"\n            default: "+name+"="+fallback+";\n        endcase\n    endfunction";
    };
    auto& tables=c["P09_ROM"];
    add(tables,rom("bit","cmd_write","0",[](const Command& x){return string(x.write?"1":"0");}));
    add(tables,rom("int unsigned","cmd_reg","0",[](const Command& x){return std::to_string(x.reg);}));
    add(tables,rom("logic [DATA_W-1:0]","cmd_data","'0",[&](const Command& x){return u(p.data_width,x.data);}));
    add(tables,rom("logic [DATA_W/8-1:0]","cmd_strobe","'0",[&](const Command& x){return u(p.data_width/8,x.strobe);}));
    add(tables,rom("int unsigned","cmd_aw_delay","0",[](const Command& x){return std::to_string(x.aw_delay);}));
    add(tables,rom("int unsigned","cmd_w_delay","0",[](const Command& x){return std::to_string(x.w_delay);}));
    add(tables,rom("int unsigned","cmd_stall","0",[](const Command& x){return std::to_string(x.response_stall);}));
    if(p.behavior_template){
        add(tables,rom("logic [ADDR_W-1:0]","cmd_address","'0",[&](const Command& x){return u(p.address_width,x.address);}));
        add(tables,rom("bit","cmd_illegal","0",[](const Command& x){return string(x.illegal?"1":"0");}));
        add(tables,rom("logic [1:0]","cmd_response","'0",[](const Command& x){return u(2,x.expected_response);}));
    }
    auto phaseTable=[&](const string& name,const auto& get){
        string s="    function automatic int unsigned "+name+"(input int unsigned p);\n        case(p)";
        for(unsigned i=0;i<p.phases.size();++i)s+="\n            "+std::to_string(i)+": "+name+"="+std::to_string(get(p.phases[i]))+";";
        return s+"\n            default: "+name+"=0;\n        endcase\n    endfunction";
    };
    add(tables,phaseTable("phase_commands",[](const Phase& x){return x.commands.size();}));
    add(tables,phaseTable("phase_data",[](const Phase& x){return x.data.size();}));
    add(tables,phaseTable("phase_needs_reset",[](const Phase& x){return unsigned(x.reset_before);}));
    auto regTable=[&](const string& type,const string& name,unsigned width,const auto& get){
        string s="    function automatic "+type+" "+name+"(input int unsigned i);\n        case(i)";
        for(unsigned i=0;i<p.registers.size();++i)s+="\n            "+std::to_string(i)+": "+name+"="+u(width,get(p.registers[i]))+";";
        return s+"\n            default: "+name+"='0;\n        endcase\n    endfunction";
    };
    add(tables,regTable("logic [ADDR_W-1:0]","reg_addr",p.address_width,[](const Register& r){return r.address;}));
    add(tables,regTable("logic [DATA_W-1:0]","reg_reset",p.data_width,[](const Register& r){return r.reset;}));
    add(tables,regTable("logic [DATA_W-1:0]","reg_rw",p.data_width,[](const Register& r){return r.rw_mask;}));
    add(tables,regTable("logic [DATA_W-1:0]","reg_w1c",p.data_width,[](const Register& r){return r.w1c_mask;}));
    if(p.behavior_template)
        add(tables,regTable("logic [DATA_W-1:0]","reg_rc",p.data_width,[](const Register& r){return r.rc_mask;}));
    const auto& elastic=dut.elastic;
    auto& wire=c["P09_AGENT_WIRING"];
    wire="    // P09 physical module is instantiated in tb_top, not inside an interface.\n"
        "    logic p09_phase_start=0;\n    logic [63:0] p09_phase_epoch=0;\n    int unsigned p09_phase_index=0;\n"
        "    wire p09_phase_ready,p09_phase_done,p09_failed,p09_receipt_ok;\n"
        "    wire ["+c["P09_SNAPSHOT_W"]+"-1:0] p09_snapshot;\n"
        "    wire [63:0] p09_epoch,p09_version,p09_control_started,p09_control_completed,p09_control_cancelled,p09_control_errors,p09_data_accepted,p09_ticks;\n"
        "    bit p09_reported=0;\n"
        "    task automatic p09_start_phase(input int unsigned phase);\n"
        "        @( "+dut.clk_edge+" "+dut.clk_name+");\n"
        "        @( "+c["CLK_OPPOSITE_EDGE"]+" "+dut.clk_name+");\n"
        "        p09_phase_index=phase; p09_phase_epoch=ut_epoch; p09_phase_start=1;\n"
        "        @( "+c["CLK_OPPOSITE_EDGE"]+" "+dut.clk_name+"); p09_phase_start=0;\n"
        "        // Bounded physical completion and commit, no async stale result.\n"
        "        for(int unsigned n=0; !p09_phase_ready && !p09_failed; n++) begin\n"
        "            if (n>"+std::to_string((p.timeout+p.effect_delay+8)*257)+" || is_reset_active()) return;\n"
        "            @( "+c["CLK_OPPOSITE_EDGE"]+" "+dut.clk_name+");\n"
        "        end\n    endtask\n"
        "    function automatic bit p09_report_ok(); return p09_receipt_ok===1'b1; endfunction\n"
        "    function automatic void p09_report();\n"
        "        longint unsigned count_errors,remaining;\n"
        "        if (!p09_reported) begin\n"
        "            p09_reported=1;count_errors=p09_control_errors;\n"
        "            if(!p09_report_ok() && count_errors==0) begin\n"
        "                $display(\"[SVUT_P09_ISSUE_V1] ID="+p.id+" KIND=INCOMPLETE_PLAN TICK=%0d\",p09_ticks); count_errors++;\n"
        "            end\n"
        "            remaining=p09_control_started-p09_control_completed-p09_control_cancelled;\n"
        "            $display(\"[SVUT_P09_SUMMARY_V1] ID="+p.id+" KIND="+c["P09_KIND"]+" TICKS=%0d STARTED=%0d COMPLETED=%0d CANCELLED=%0d PENDING=%0d ERRORS=%0d DATA=%0d\",p09_ticks,p09_control_started,p09_control_completed,p09_control_cancelled,remaining,count_errors,p09_data_accepted);\n"
        "        end\n    endfunction\n";
    auto& top=c["P09_TOP_WIRING"];
    top="    // SVUT_P09_AGENT_BEGIN\n    dut_csr_agent p09_agent (\n"
        "        .clock(dut_if_inst."+dut.clk_name+"), .reset_active(dut_if_inst."+dut.rst_name+" === "+c["RST_ACTIVE_VAL"]+"), .epoch(dut_if_inst.ut_epoch),\n"
        "        .phase_start(dut_if_inst.p09_phase_start), .phase_epoch(dut_if_inst.p09_phase_epoch), .phase_index(dut_if_inst.p09_phase_index),\n"
        "        .data_accept(dut_if_inst."+elastic.ports.at("request_valid")+" && dut_if_inst."+elastic.ports.at("request_ready")+"),\n"
        "        .data_complete(dut_if_inst."+elastic.ports.at("response_valid")+" && dut_if_inst."+elastic.ports.at("response_ready")+"),\n"
        "        .phase_ready(dut_if_inst.p09_phase_ready), .phase_done(dut_if_inst.p09_phase_done), .failed(dut_if_inst.p09_failed),\n"
        "        .snapshot(dut_if_inst.p09_snapshot), .snapshot_epoch(dut_if_inst.p09_epoch), .version(dut_if_inst.p09_version),\n"
        "        .control_started(dut_if_inst.p09_control_started), .control_completed(dut_if_inst.p09_control_completed),\n"
        "        .control_cancelled(dut_if_inst.p09_control_cancelled), .control_errors(dut_if_inst.p09_control_errors), .data_accepted(dut_if_inst.p09_data_accepted),\n"
        "        .tick(dut_if_inst.p09_ticks), .receipt_ok(dut_if_inst.p09_receipt_ok),\n"+
        connections+"\n    );\n    // SVUT_P09_AGENT_END";
    c["P09_MON_CB"]="        input p09_phase_ready,p09_snapshot,p09_epoch,p09_version;";
    c["P09_TXN_FIELDS"]="    bit p09_valid=0;\n    logic ["+c["P09_SNAPSHOT_W"]+"-1:0] p09_snapshot;\n    longint unsigned p09_epoch,p09_version;";
    c["P09_TXN_COPY"]="        this.p09_valid=rhs.p09_valid; this.p09_snapshot=rhs.p09_snapshot; this.p09_epoch=rhs.p09_epoch; this.p09_version=rhs.p09_version;";
    c["P09_ACCEPT_SNAPSHOT"]="                sample.p09_valid=(vif.mon_cb.p09_phase_ready === 1'b1 && vif.mon_cb.p09_epoch===sample.svut_epoch);\n"
        "                sample.p09_snapshot=vif.mon_cb.p09_snapshot; sample.p09_epoch=vif.mon_cb.p09_epoch; sample.p09_version=vif.mon_cb.p09_version;\n"
        "                if(!sample.p09_valid) p08_issue(\"CSR_NOT_COMMITTED\",sample,sample);";
    auto& model=c["P09_MODEL_CALC"];
    model="        if (!in_txn.p09_valid || in_txn.p09_epoch!=in_txn.svut_epoch) begin exp_txn=null; return; end";
    for(const auto& m:p.models){
        const auto reg="in_txn.p09_snapshot["+std::to_string(m.reg*p.data_width)+" +: "+std::to_string(p.data_width)+"]";
        add(model,"        exp_txn."+m.output+" = "+std::to_string(m.width)+"'(in_txn."+m.input+
            (m.op=="add"?" + ":" ^ ")+std::to_string(m.width)+"'("+reg+"));");
        add(model,"        exp_txn.check_"+m.output+" = 1'b1;");
    }
    auto& phase=c["P09_PHASE_RUN"];
    phase="        dut_txn item;\n        longint unsigned previous;\n";
    std::map<string,unsigned> widths;
    for(const auto& pin:dut.ports)for(const auto& m:p.models)
        if(pin.name==m.input)widths[pin.name]=m.width;
    // Every declared phase row sets all request payloads. Their canonical
    // widths were validated; use unsized raw hex only for non-model inputs
    // (assignment is already width-checked, explicit 64-bit literal).
    for(unsigned i=0;i<p.phases.size();++i){
        const auto& ph=p.phases[i];
        if(ph.reset_before)add(phase,"        vif.apply_async_reset(); vif.wait_reset_release();");
        add(phase,"        if (!env.drained()) wait_drain();");
        add(phase,"        vif.p09_start_phase("+std::to_string(i)+"); if (!vif.p09_phase_ready || vif.p09_failed) return;");
        for(const auto& row:ph.data){
            add(phase,"        if (!vif.p09_phase_ready || vif.p09_failed) return;\n        item=new(); dut_protocol::apply_ctrl_defaults(item);");
            for(const auto& [name,raw]:row)add(phase,"        item."+name+" = "+u(widths.contains(name)?widths.at(name):64,raw)+";");
            add(phase,"        previous=env.drv.p08_returned_cnt; env.drv_req_mbx.put(item);");
            add(phase,"        for(int unsigned n=0;env.drv.p08_returned_cnt==previous;n++) begin\n"
                "            if(n>"+std::to_string(elastic.wait_ready+16)+" || vif.p09_failed || vif.is_reset_active()) return;\n"
                "            @("+c["CLK_OPPOSITE_EDGE"]+" vif."+dut.clk_name+");\n        end");
        }
        add(phase,"        wait_drain(); if(!vif.p09_phase_done || vif.p09_failed) return;");
    }
}
}
