#include "sim/blueprint_profiles.hpp"
#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/elastic_protocol.hpp"
#include "core/csr_protocol.hpp"
#include "core/peripheral_responder.hpp"
#include "core/auxiliary_ir.hpp"
#include "core/sv_text.hpp"
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <set>

namespace svut::blueprint_profiles {
namespace {
using J=Json;using std::string;namespace fs=std::filesystem;
[[noreturn]] void bad(const string& why){throw std::invalid_argument("U05: "+why);}
J p08(J req,J rsp){
    return {{"mode","ordered_untagged"},{"request_valid","req_valid"},{"request_ready","req_ready"},
        {"response_valid","rsp_valid"},{"response_ready","rsp_ready"},{"request_payload",std::move(req)},
        {"response_payload",std::move(rsp)},{"capacity",1},{"wait_ready",32},{"wait_available",64},{"wait_consume",16}};
}
J command(const string& op,const string& data="",const string& strb=""){
    J j={{"op",op},{"reg","mode"},{"aw_delay",0},{"w_delay",0},{"response_stall",0}};
    if(op=="write"){j["data"]=data;j["strobe"]=strb;}return j;
}
J csr_config(){
    J ports=J::object();
    for(const auto* name:{"psel","penable","pwrite","paddr","pwdata","pstrb","pready","pslverr","prdata"})ports[name]=name;
    J first=J::array({command("write","0xabcd1234","0x1"),command("read"),command("write","0x00ff0f00","0x6"),
        command("read"),command("write","0x00000000","0x2"),command("read")});
    J second=J::array({command("write","0x00000009","0x1"),command("read")});
    return {{"schema","svut.csr.v1"},{"protocol","apb4"},{"ports",ports},{"timeout",64},{"effect_delay",2},
        {"registers",J::array({J{{"name","mode"},{"address","0x0"},{"fields",J::array({
            J{{"name","bias"},{"lsb",0},{"width",8},{"access","RW"},{"reset","0x1"}},
            J{{"name","status"},{"lsb",8},{"width",8},{"access","W1C"},{"reset","0xff"}},
            J{{"name","ro"},{"lsb",16},{"width",8},{"access","RO"},{"reset","0x5a"}}})}}})},
        {"phases",J::array({J{{"reset_before",false},{"commands",first},{"data",J::array({J{{"req_data","0x3"}},J{{"req_data","0x8"}}})}},
            J{{"reset_before",true},{"commands",second},{"data",J::array({J{{"req_data","0x2"}}})}}})},
        {"models",J::array({J{{"output","rsp_data"},{"input","req_data"},{"register","mode"},{"op","add"}}})}};
}
J sram_config(){
    return {{"schema","svut.responders.v1"},{"responders",J::array({
        J{{"name","external_mem"},{"kind","sram"},{"depth",5},{"address_unit","word"},{"read_latency",1},{"collision","read_first"},
          {"dual_write","error"},{"mask_mode","byte"},{"init",{{"mode","fixed"},{"bits","0001001000110100"}}},
          {"reset",{{"memory","retain"},{"output_bits","0000000000000000"}}},{"trace",true},
          {"ports",J::array({J{{"address","ram_addr"},{"read","ram_read"},{"write","ram_write"},{"wdata","ram_wdata"},{"rdata","ram_rdata"},{"mask","ram_mask"}}})}}})}};
}
J txn(unsigned address,unsigned data,unsigned mask){return {{"address",address},{"data",data},{"mask",mask}};}
J required(const string& name,unsigned n,const string& mask){return {{"field",name},{"count",n},{"mask",mask}};}
string csr_rtl(){return R"SV(module blueprint_csr_datapath (
    input logic clk,rst_n,req_valid,rsp_ready,
    input logic [7:0] req_data,
    output logic req_ready,rsp_valid,
    output logic [7:0] rsp_data,
    input logic psel,penable,pwrite,
    input logic [31:0] paddr,pwdata,
    input logic [3:0] pstrb,
    output logic pready,pslverr,
    output logic [31:0] prdata
);
    logic [31:0] reg_value;
    logic [7:0] effective_bias;
    integer wait_count;
    assign pready=psel&&penable&&(wait_count==2);
    assign pslverr=psel&&penable&&(paddr!=0);
    assign prdata=reg_value;
    assign req_ready=rst_n&&(!rsp_valid||rsp_ready);
    always_ff @(posedge clk or negedge rst_n) begin
        if(!rst_n)begin
            reg_value<=32'h005aff01; effective_bias<=8'h01; wait_count<=0;
            rsp_valid<=0; rsp_data<=0;
        end else begin
            if(psel&&penable)begin
                if(pready)begin
                    wait_count<=0;
                    if(!pslverr&&pwrite)begin
                        if(pstrb[0])begin reg_value[7:0]<=pwdata[7:0];effective_bias<=pwdata[7:0];end
                        if(pstrb[1])reg_value[15:8]<=reg_value[15:8]&~pwdata[15:8];
                        // [23:16] read-only and [31:24] reserved.
                    end
                end else wait_count<=wait_count+1;
            end else wait_count<=0;
            if(rsp_valid&&rsp_ready)rsp_valid<=0;
            if(req_valid&&req_ready)begin rsp_valid<=1;rsp_data<=req_data+effective_bias;end
        end
    end
endmodule
)SV";}
string arbiter_rtl(){return R"SV(module blueprint_round_robin_arbiter(
    input logic clk,rst_n,req0,req1,
    input logic[7:0] data0,data1,
    output logic[1:0] grant,
    output logic[7:0] data_o
);
    logic prefer1;
    always_comb begin
        grant='0;data_o='0;
        if(rst_n)begin
            if(req0&&(!req1||!prefer1))begin grant=2'b01;data_o=data0;end
            else if(req1)begin grant=2'b10;data_o=data1;end
        end
    end
    always_ff @(posedge clk or negedge rst_n)begin
        if(!rst_n)prefer1<=0;
        else if(grant[0])prefer1<=1;
        else if(grant[1])prefer1<=0;
    end
endmodule
)SV";}
const std::vector<std::pair<unsigned,unsigned>>& arb_requests(){
    static const std::vector<std::pair<unsigned,unsigned>> pattern={{0,0},{1,0},{0,1},{1,1},{1,1},{1,1},
        {1,1},{0,0},{0,1},{1,1},{1,0},{1,1},{1,1},{1,1},{0,0},{1,0}};
    return pattern;
}
string arb_scene(){
    std::ostringstream s;s<<"# Ordered collision, fairness, single requests and idle.\n";
    unsigned i=0;
    for(auto [a,b]:arb_requests()){
        s<<"pin.req0="<<a<<" pin.req1="<<b<<" pin.data0="<<(10+i)<<" pin.data1="<<(170+i)<<"\n";
        ++i;
    }
    return s.str();
}
string sram_rtl(){return R"SV(module blueprint_external_sram(
    input logic clk,rst_n,req_valid,rsp_ready,
    input logic[2:0] req_addr,
    input logic[15:0] req_wdata,
    input logic[1:0] req_mask,
    output logic req_ready,rsp_valid,
    output logic[15:0] rsp_data,
    output logic[2:0] ram_addr,
    output logic ram_read,ram_write,
    output logic[15:0] ram_wdata,
    output logic[1:0] ram_mask,
    input logic[15:0] ram_rdata
);
    typedef enum logic[2:0]{IDLE,WRITE_MEM,READ_MEM,CAPTURE,RSP} state_t;
    state_t state;
    logic[2:0] addr;
    logic[15:0] data;
    logic[1:0] mask;
    assign req_ready=rst_n&&state==IDLE;
    assign rsp_valid=rst_n&&state==RSP;
    assign ram_addr=addr;
    assign ram_wdata=data;
    assign ram_mask=mask;
    assign ram_write=rst_n&&state==WRITE_MEM;
    assign ram_read=rst_n&&state==READ_MEM;
    always_ff @(posedge clk or negedge rst_n)begin
        if(!rst_n)begin state<=IDLE;addr<=0;data<=0;mask<=0;rsp_data<=0;end
        else case(state)
            IDLE:if(req_valid&&req_ready)begin addr<=req_addr;data<=req_wdata;mask<=req_mask;state<=WRITE_MEM;end
            WRITE_MEM:state<=READ_MEM;
            READ_MEM:state<=CAPTURE;
            CAPTURE:begin rsp_data<=ram_rdata;state<=RSP;end
            RSP:if(rsp_valid&&rsp_ready)state<=IDLE;
            default:state<=IDLE;
        endcase
    end
endmodule
)SV";}
}
bool known(std::string_view id){return id=="csr-datapath"||id=="round-robin-arbiter"||id=="external-sram";}
Definition definition(const string& id) {
    Definition d;d.id=id;
    if(id=="csr-datapath"){
        d.title="CSR + Datapath · APB4 配置先行";d.top="blueprint_csr_datapath";d.rtl=csr_rtl();
        d.csr=csr_config();d.elastic=p08(J::array({"req_data"}),J::array({"rsp_data"}));
        d.plan={{"schema","svut.blueprint.csr-plan.v1"},{"seed","00042"},{"phases",d.csr.at("phases")}};
        d.assertions=R"SV(// Formal handoff companion, not executed by the Icarus light bench.
module blueprint_csr_assertions(input logic clk,rst_n,psel,penable,pready,pwrite,
 input logic[31:0] paddr,pwdata,input logic[3:0] pstrb,input logic rsp_valid,rsp_ready,input logic[7:0] rsp_data);
 a_apb_hold:assert property(@(posedge clk) disable iff(!rst_n)
     psel&&penable&&!pready |=> psel&&penable&&$stable({paddr,pwrite,pwdata,pstrb}));
 a_response_hold:assert property(@(posedge clk) disable iff(!rst_n)
     rsp_valid&&!rsp_ready |=> rsp_valid&&$stable(rsp_data));
endmodule
)SV";
        d.mutation="datapath ignores the committed CSR bias while APB readback remains correct";
        d.before="rsp_data<=req_data+effective_bias;";d.after="rsp_data<=req_data;";
        d.obligations={{"required",J::array({required("rsp_data",3,"ff")})},
            {"assertions",{"actual generated APB agent exercises setup/access wait, partial strobes, RO/W1C readback, reset/effect delay",
                "independent committed-register arithmetic from reviewed phase plan, never DUT readback as golden",
                "physical request acceptance and response stability under backpressure, actual P09 receipts"}}};
    }else if(id=="round-robin-arbiter"){
        d.title="双请求仲裁 · Round Robin";d.top="blueprint_round_robin_arbiter";d.rtl=arbiter_rtl();d.scene=arb_scene();
        d.assertions=R"SV(// Formal handoff companion, not executed by the Icarus light bench.
module blueprint_arbiter_assertions(input logic clk,rst_n,req0,req1,input logic[1:0] grant);
 a_onehot:assert property(@(posedge clk) disable iff(!rst_n) $onehot0(grant));
 a_req0:assert property(@(posedge clk) disable iff(!rst_n) grant[0] |-> req0);
 a_req1:assert property(@(posedge clk) disable iff(!rst_n) grant[1] |-> req1);
 a_fair:assert property(@(posedge clk) disable iff(!rst_n)
   req0&&req1&&grant[0] |=> !(req0&&req1&&grant[0]));
endmodule
)SV";
        d.mutation="round robin grant 0 fails to hand priority to competing request 1";
        d.before="else if(grant[0])prefer1<=1;";d.after="else if(grant[0])prefer1<=0;";
        unsigned active=0;for(auto [a,b]:arb_requests())active+=bool(a||b);
        d.obligations={{"required",J::array({required("grant",unsigned(arb_requests().size()),"3"),required("data_o",active,"ff")})},
            {"assertions",{"independent priority model across collisions", "onehot and no grant without request",
                "fair alternation, exact mux data, idle behavior", "all actual S13 input rows consumed"}}};
    }else if(id=="external-sram"){
        d.title="外部 SRAM · 字节掩码写回";d.top="blueprint_external_sram";d.rtl=sram_rtl();
        d.elastic=p08(J::array({"req_addr","req_wdata","req_mask"}),J::array({"rsp_data"}));
        d.responders=sram_config();
        d.plan={{"schema","svut.blueprint.sram-plan.v1"},{"seed","00042"},
            {"transactions",J::array({txn(0,0xa1b2,1),txn(0,0xc3d4,2),txn(4,0x7788,1),txn(2,0x89ab,3),txn(4,0x55ff,0)})}};
        d.assertions=R"SV(// Formal handoff companion, not executed by the Icarus light bench.
module blueprint_sram_assertions(input logic clk,rst_n,ram_write,ram_read,input logic[2:0] ram_addr,
 input logic rsp_valid,rsp_ready,input logic[15:0] rsp_data);
 a_legal:assert property(@(posedge clk) disable iff(!rst_n) (ram_write||ram_read) |-> ram_addr<5);
 a_exclusive:assert property(@(posedge clk) disable iff(!rst_n) !(ram_write&&ram_read));
 a_hold:assert property(@(posedge clk) disable iff(!rst_n)
     rsp_valid&&!rsp_ready |=> rsp_valid&&$stable(rsp_data));
endmodule
)SV";
        d.mutation="DUT drives all SRAM byte enables despite requested partial/zero byte mask";
        d.before="assign ram_mask=mask;";d.after="assign ram_mask=2'b11;";
        d.obligations={{"required",J::array({required("rsp_data",unsigned(d.plan.at("transactions").size()),"ffff")})},
            {"assertions",{"actual generated P10 single-port depth-5 SRAM responder", "independent byte-masked memory model from authored requests",
                "actual writes and reads, same-address updates, last legal address, zero-mask preservation", "physical response stability, typed P10 receipts"}}};
    }else bad("unknown extended blueprint");
    // Configs enter production create through JSON bytes. Reparse the same
    // bytes before strict in-memory rederivation too: C++ integer literals
    // otherwise carry signed JSON types while canonical nonnegative fields
    // are required to be unsigned exactly as the JSON parser represents them.
    for(auto* document:{&d.elastic,&d.csr,&d.responders,&d.plan,&d.obligations})
        if(!document->empty())*document=J::parse(document->dump());
    return d;
}
std::vector<string> adapters(const Definition& d){
    if(!d.csr.empty())return {"tb/env/dut_csr_agent.sv"};
    if(!d.responders.empty())return {"tb/peripheral/svut_responders.sv"};
    return {};
}
void verify_ir(const Definition& d,const J& doc){
    if(doc.at("dut").at("module")!=d.top||doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1||
       doc.at("clock_domains")[0].at("name")!="clk"||doc.at("clock_domains")[0].at("edge")!="posedge"||
       doc.at("resets")[0].at("name")!="rst_n"||doc.at("resets")[0].at("polarity")!="low"||doc.at("schema_minor")!=0)
        bad("wrong frozen extended Blueprint domain or DUT");
    // Independent frozen interface shape, not something a modified IR plus
    // recomputed manifest can redefine under a fixed light-profile oracle.
    std::map<string,std::pair<string,unsigned>> pins={{"clk",{"input",1}},{"rst_n",{"input",1}}};
    auto add=[&](const string& direction,unsigned bits,std::initializer_list<const char*> names){
        for(auto name:names)pins.emplace(name,std::pair{direction,bits});
    };
    if(d.id=="round-robin-arbiter"){
        add("input",1,{"req0","req1"});add("input",8,{"data0","data1"});
        add("output",2,{"grant"});add("output",8,{"data_o"});
    }else{
        add("input",1,{"req_valid","rsp_ready"});add("output",1,{"req_ready","rsp_valid"});
        if(d.id=="csr-datapath"){
            add("input",8,{"req_data"});add("output",8,{"rsp_data"});
            add("input",1,{"psel","penable","pwrite"});add("input",32,{"paddr","pwdata"});
            add("input",4,{"pstrb"});add("output",1,{"pready","pslverr"});add("output",32,{"prdata"});
        }else{
            add("input",3,{"req_addr"});add("input",16,{"req_wdata","ram_rdata"});add("input",2,{"req_mask"});
            add("output",3,{"ram_addr"});add("output",16,{"rsp_data","ram_wdata"});
            add("output",1,{"ram_read","ram_write"});add("output",2,{"ram_mask"});
        }
    }
    if(doc.at("ports").size()!=pins.size())bad("frozen Blueprint port inventory changed");
    for(const auto& port:doc.at("ports")){
        const auto name=port.at("name").get<string>();
        const auto found=pins.find(name);
        if(found==pins.end()||port.at("direction")!=found->second.first||port.at("width").at("bits")!=found->second.second)
            bad("frozen Blueprint physical port shape mismatch: "+name);
        pins.erase(found);
    }
    if(!pins.empty()||!doc.at("parameters").empty()||!doc.at("dut").at("defines").empty()||
       !doc.at("dut").at("include_dirs").empty())bad("frozen Blueprint interface requires no added parameter/macro/source override");
    if(d.elastic.empty()){
        if(elastic::enabled(doc))bad("arbiter must remain fixed-latency");
    }else if(!elastic::enabled(doc)||doc.at("channels").size()!=1||
       doc.at("channels")[0].at("protocol")!=elastic::declaration(doc,d.elastic).at("protocol"))
        bad("frozen Blueprint primary protocol does not match canonical declaration");
    const auto& ext=doc.at("extensions");
    if(ext.contains("control_plane")!=!d.csr.empty()||ext.contains("p10_responders")!=!d.responders.empty())
        bad("frozen Blueprint auxiliary inventory mismatch");
    auto expected=doc;
    if(!d.csr.empty()){
        expected["extensions"].erase("control_plane");csr::configure(expected,d.csr);csr::describe(expected);
        if(expected.at("extensions").at("control_plane")!=ext.at("control_plane"))bad("CSR plan or binding differs");
    }
    if(!d.responders.empty()){
        expected["extensions"].erase("p10_responders");responders::configure(expected,d.responders);
        if(expected.at("extensions").at("p10_responders")!=ext.at("p10_responders"))bad("SRAM library declaration or binding differs");
    }
    // Every actual generated adapter is managed and exact source-identified.
    for(const auto& path:adapters(d)){
        unsigned matched=0;for(const auto& source:doc.at("sources"))if(source.at("path")==path){
            ++matched;const auto id=source.at("id").get<string>();
            if(doc.at("ownership").at(id).at("kind")!="managed"||source.at("kind")!="project_file")
                bad("actual auxiliary HDL is not the canonical managed source");
        }
        if(matched!=1)bad("actual generated adapter asset missing");
    }
}
namespace {
string read(const fs::path& p){
    if(!fs::is_regular_file(fs::symlink_status(p))||fs::canonical(p)!=p||fs::file_size(p)>4*1024*1024)
        bad("auxiliary scene asset missing or changed path");
    std::ifstream f(p,std::ios::binary);return string(std::istreambuf_iterator<char>(f),{});
}
void write(const fs::path& p,const string& bytes){
    if(fs::exists(p)||fs::is_symlink(fs::symlink_status(p)))bad("auxiliary scene asset already exists");
    std::ofstream f(p,std::ios::binary|std::ios::trunc);f.write(bytes.data(),bytes.size());f.close();
    if(!f)bad("failed to write auxiliary scene");
}
J layout(const Definition& d,const fs::path& project,const string& source){
    auto doc=ir::load(project);verify_ir(d,doc);
    const auto& ext=doc.at("extensions");J scope=J::array();unsigned rows=0;
    if(!d.csr.empty()){
        scope.push_back(ext.at("control_plane").at("id"));
        for(const auto& phase:d.plan.at("phases"))rows+=phase.at("data").size();
    }else{
        for(const auto& r:ext.at("p10_responders").at("responders"))scope.push_back(r.at("id"));
        rows=d.plan.at("transactions").size();
    }
    J j={{"schema","svut.blueprint.aux.layout.v1"},{"profile",d.id},{"owner","reviewed_blueprint_primary_and_adapter_plan"},
        {"project_id",doc.at("project_id")},{"ir_sha256",sha256_file(project/ir::filename)},
        {"compile_identity",doc.at("dut").at("compile_identity")},{"seed",d.plan.at("seed")},
        {"source_sha256",sha256(source)},{"rows",rows},{"adapter_ids",scope},
        {"drive","explicit known Blueprint phase/request plan; not generic S13 auxiliary replay"}};
    j["layout_sha256"]=sha256(j.dump());return j;
}
}
void publish_auxiliary_scene(const Definition& d,const fs::path& project,const fs::path& scene){
    if(!d.auxiliary()||!fs::create_directory(scene))bad("auxiliary scene requires a new directory");
    const auto bytes=d.plan.dump(2)+"\n";
    auto j=layout(d,project,bytes);write(scene/"plan.json",bytes);write(scene/"scenario.layout.json",j.dump(2)+"\n");
}
J verify_auxiliary_scene(const Definition& d,const fs::path& project,const fs::path& scene){
    if(!d.auxiliary()||fs::canonical(scene)!=scene)bad("not an exact auxiliary Blueprint scene");
    const auto source=read(scene/"plan.json");
    if(source!=d.plan.dump(2)+"\n")bad("reviewed auxiliary source plan differs from built-in definition");
    const auto expected=layout(d,project,source);
    if(J::parse(read(scene/"scenario.layout.json"))!=expected)bad("reviewed auxiliary layout/identity differs");
    return expected;
}

namespace {
unsigned number(const J& x){
    if(x.is_number_unsigned())return x.get<unsigned>();
    if(x.is_number_integer()&&x.get<int>()>=0)return x.get<unsigned>();
    const auto text=x.get<string>();std::size_t end=0;
    const auto v=std::stoull(text,&end,0);
    if(end!=text.size()||v>0xffffffffu)bad("bad known plan number");
    return unsigned(v);
}
void obligation(std::ostringstream& s,const char* channel,const char* field,unsigned required,const char* mask,
                const char* checked,const char* unknown,const char* diff){
    s<<"$display(\"[SVUT_OBLIGATION_V1] CH="<<channel<<" BEAT=0 FIELD="<<field
     <<" REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK="<<mask
     <<" REASON=-\", "<<required<<","<<checked<<","<<required<<"-"<<checked<<","<<unknown<<","<<diff<<");\n";
}
string begin(){
    return R"SV(`timescale 1ns/1ps
module svut_quick_top;
    logic clk=0,rst_n=1;
    always #5 clk=~clk;
    longint unsigned tick=0,epoch=1;
    always @(posedge clk)tick<=tick+1;
    logic[3:0] four_state_probe=4'b10xz;
    integer errors=0;
    task automatic issue(input string kind);
        errors=errors+1;
        $display("[FLOW_ISSUE] KIND=%s CYCLE=%0d",kind,tick);
    endtask
    task automatic start_test();
        $display("[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
        if(four_state_probe!==4'b10xz||^four_state_probe!==1'bx)$fatal(1,"four state unavailable");
        $dumpfile("quick.vcd");$dumpvars(0,svut_quick_top);
        #1 rst_n=0;repeat(3)@(negedge clk);#1 rst_n=1;
        @(negedge clk);
    endtask
    task automatic stop_test(input bit ok);
        $display("[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
        if(ok)$display("[TB_TOP] SIMULATION PASS");
        else $display("[TB_TOP] SIMULATION FAIL");
        $finish;
    endtask
    initial begin #100000ns;$fatal(1,"Blueprint watchdog");end
)SV";
}
// Actual primary physical sampler, procedural Icarus L1 only. The observer
// is not a synthesized formal monitor and never counts requested rows as
// accepted. The producer emits E03 and P08 receipts from sampled DUT pins.
string primary_observer(unsigned width){
    std::ostringstream s;
    s<<"localparam integer W="<<width<<";\n";
    s<<R"SV(
    logic req_valid=0,rsp_ready=0;
    wire req_ready,rsp_valid;
    wire[W-1:0] rsp_data;
    longint unsigned sequence_count=0,offered=0,accepted=0,available=0,completed=0;
    integer checked=0,unknown_data=0,diffs=0,wait_ready=0,wait_available=0;
    bit transfer_active=0;
    string event_run,event_task;
    // No response may appear outside an actual physical pending request.
    always @(posedge clk) if(rst_n===1'b1) begin
        if(!transfer_active&&rsp_valid!==1'b0)issue("EXTRA");
        if((req_ready!==1'b0&&req_ready!==1'b1)||(rsp_valid!==1'b0&&rsp_valid!==1'b1))
            issue("CONTROL_X");
    end
    function automatic string maybe_number(input longint signed n);
        if(n<0)return "null";
        return $sformatf("%0d",n);
    endfunction
    task automatic evt(input string kind,input longint signed origin,input bit beat_known);
        string beat_text;
        if(beat_known)beat_text="0";else beat_text="null";
        sequence_count=sequence_count+1;
        $display("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"%s\",\"task_id\":\"%s\",\"event_seq\":%0d,\"domain\":\"clk\",\"epoch\":%0d,\"tick\":%0d,\"sim_time_fs\":\"%0d\",\"sample_region\":\"pre_nba_edge\",\"channel\":\"default\",\"input_seq\":%s,\"beat\":%s,\"event\":\"%s\",\"field\":null,\"width\":null,\"expected\":null,\"actual\":null,\"compare_mask\":null,\"result\":\"OK\"}",
            event_run,event_task,sequence_count,epoch,tick,longint'($time)*1000000,maybe_number(origin),beat_text,kind);
    endtask
    task automatic compare_data(input longint unsigned origin,input logic[W-1:0] expected,input logic[W-1:0] actual);
        string result;
        checked=checked+1;
        if(^actual===1'bx)begin unknown_data=unknown_data+1;result="UNKNOWN";end
        else if(actual!==expected)begin diffs=diffs+1;result="DIFF";end
        else result="MATCH";
        sequence_count=sequence_count+1;
        $display("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"%s\",\"task_id\":\"%s\",\"event_seq\":%0d,\"domain\":\"clk\",\"epoch\":%0d,\"tick\":%0d,\"sim_time_fs\":\"%0d\",\"sample_region\":\"pre_nba_edge\",\"channel\":\"default\",\"input_seq\":%0d,\"beat\":0,\"event\":\"COMPARE\",\"field\":\"rsp_data\",\"width\":%0d,\"expected\":\"%b\",\"actual\":\"%b\",\"compare_mask\":\"%b\",\"result\":\"%s\"}",
            event_run,event_task,sequence_count,epoch,tick,longint'($time)*1000000,origin,W,expected,actual,{W{1'b1}},result);
    endtask
    // Caller puts independently chosen payload on the opposite edge.
    // Every acceptance, first availability and response consumption is
    // witnessed on the *actual* pin sample; stable response is tested while
    // ready is held low for two sampled cycles.
    task automatic transfer(input logic[W-1:0] expected);
        longint unsigned source_tick;
        integer waited;
        bit found;
        logic[W-1:0] held;
        begin : work
            transfer_active=1;req_valid=1;rsp_ready=0;
            waited=0;found=0;
            while(!found&&waited<=32)begin
                @(posedge clk);
                if(waited==0)begin offered=offered+1;evt("OFFER",-1,0);end
                if(req_valid===1'b1&&req_ready===1'b1)begin
                    source_tick=tick;accepted=accepted+1;evt("ACCEPT",source_tick,0);found=1;
                end
                waited=waited+1;
            end
            @(negedge clk);req_valid=0;
            if(!found)begin wait_ready=wait_ready+1;issue("WAIT_READY");transfer_active=0;disable work;end
            waited=0;found=0;
            while(!found&&waited<=64)begin
                @(posedge clk);
                if(rsp_valid===1'b1)begin held=rsp_data;available=available+1;evt("AVAILABLE",source_tick,1);found=1;end
                waited=waited+1;
            end
            if(!found)begin wait_available=wait_available+1;issue("WAIT_AVAILABLE");@(negedge clk);transfer_active=0;disable work;end
            @(negedge clk);
            @(posedge clk);
            if(rsp_valid!==1'b1||rsp_data!==held)issue("RSP_UNSTABLE");
            @(negedge clk);rsp_ready=1;
            @(posedge clk);
            if(rsp_valid===1'b1&&rsp_ready===1'b1)begin
                if(rsp_data!==held)issue("RSP_UNSTABLE");
                completed=completed+1;evt("COMPLETE",source_tick,1);compare_data(source_tick,expected,rsp_data);
            end else issue("MISSING");
            @(negedge clk);rsp_ready=0;transfer_active=0;
        end
    endtask
    task automatic begin_primary();
        if(!$value$plusargs("SVUT_BLUEPRINT_RUN=%s",event_run)||
           !$value$plusargs("SVUT_BLUEPRINT_TASK=%s",event_task))$fatal(1,"known Blueprint run/task identity required");
        $display("[P08_MODE] ordered_untagged; one request/one response; Blueprint known light profile");
        $display("[SVUT_EVENTS_BEGIN_V2]");
    endtask
    task automatic end_primary();
        $display("[SVUT_EVENTS_END_V2] COUNT=%0d",sequence_count);
        $display("[P08_SUMMARY] MODE=ordered_untagged OFFERED=%0d ACCEPTED=%0d AVAILABLE=%0d COMPLETE=%0d CANCELLED=0 PENDING=%0d WAIT_READY=%0d WAIT_AVAILABLE=%0d WAIT_CONSUME=0 ERRORS=%0d",
            offered,accepted,available,completed,accepted-completed,wait_ready,wait_available,errors);
    endtask
)SV";
    return s.str();
}
string csr_harness(const Definition& d){
    std::ostringstream s;s<<begin()<<primary_observer(8)<<R"SV(
    logic[7:0] req_data=0;
    wire psel,penable,pwrite,pready,pslverr;
    wire[31:0] paddr,pwdata,prdata;
    wire[3:0] pstrb;
    logic phase_start=0;
    integer unsigned phase_index=0;
    wire phase_ready,phase_done,failed,receipt_ok;
    wire[31:0] snapshot;
    wire[63:0] snapshot_epoch,version,control_started,control_completed,control_cancelled,control_errors,data_accepted;
    blueprint_csr_datapath dut(.clk(clk),.rst_n(rst_n),
        .req_valid(req_valid),.rsp_ready(rsp_ready),.req_data(req_data),
        .req_ready(req_ready),.rsp_valid(rsp_valid),.rsp_data(rsp_data),
        .psel(psel),.penable(penable),.pwrite(pwrite),.paddr(paddr),.pwdata(pwdata),.pstrb(pstrb),
        .pready(pready),.pslverr(pslverr),.prdata(prdata));
    dut_csr_agent agent(.clock(clk),.reset_active(!rst_n),.epoch(epoch),.phase_start(phase_start),
        .phase_epoch(epoch),.phase_index(phase_index),.data_accept(req_valid&&req_ready),
        .data_complete(rsp_valid&&rsp_ready),.phase_ready(phase_ready),.phase_done(phase_done),
        .failed(failed),.snapshot(snapshot),.snapshot_epoch(snapshot_epoch),.version(version),
        .receipt_ok(receipt_ok),.control_started(control_started),.control_completed(control_completed),
        .control_cancelled(control_cancelled),.control_errors(control_errors),.data_accepted(data_accepted),
        .psel(psel),.penable(penable),.pwrite(pwrite),.paddr(paddr),.pwdata(pwdata),.pstrb(pstrb),
        .pready(pready),.pslverr(pslverr),.prdata(prdata));
    integer i;
    bit control_ok=1;
    task automatic start_phase(input integer index,input logic[31:0] expected);
        phase_index=index;phase_start=1;
        @(negedge clk);phase_start=0;
        i=0;while(!phase_ready&&!failed&&i<800)begin @(negedge clk);i=i+1;end
        if(!phase_ready||failed||snapshot_epoch!==epoch||snapshot!==expected)begin
            issue("CSR_EFFECT");control_ok=0;
        end
    endtask
    initial begin
        start_test();begin_primary();
)SV";
    // Independent host-authored oracle computes architectural image from the
    // same frozen declarative commands -- never reads agent.snapshot or DUT
    // prdata to calculate an expected data result.
    unsigned image=0x005aff01u,phase=0,n=0,commands=0;
    for(const auto& p:d.plan.at("phases")){
        if(p.at("reset_before")){
            image=0x005aff01u;
            s<<"if(control_ok)begin rst_n=0;epoch=epoch+1;repeat(3)@(negedge clk);rst_n=1;@(negedge clk);end\n";
        }
        for(const auto& cmd:p.at("commands")){
            ++commands;
            if(cmd.at("op")=="write"){
                const auto value=number(cmd.at("data")),strobe=number(cmd.at("strobe"));
                if(strobe&1)image=(image&0xffffff00u)|(value&0xffu);
                if(strobe&2)image&=~(value&0xff00u); // W1C; RO byte unaffected
            }
        }
        s<<"if(control_ok)begin start_phase("<<phase++<<",32'd"<<image<<");\n";
        for(const auto& row:p.at("data")){
            const auto value=number(row.at("req_data"));
            ++n;s<<"if(control_ok)begin req_data=8'd"<<value<<";transfer(8'd"<<((value+(image&255))&255)<<");end\n";
        }
        s<<"if(control_ok&&!phase_done)begin issue(\"CSR_DRAIN\");control_ok=0;end end\n";
    }
    s<<"repeat(4)@(negedge clk);agent.report_receipt();\n";
    s<<"if(!receipt_ok||control_started!="<<commands<<"||control_completed!="<<commands
     <<"||control_cancelled!=0||control_errors!=0||data_accepted!="<<n<<")issue(\"CSR_RECEIPT\");\n";
    s<<"$display(\"CSR_BLUEPRINT_TRACE accepted=%0d complete=%0d commands=%0d\",accepted,completed,control_completed);\n";
    s<<"end_primary();\n";
    obligation(s,"default","rsp_data",n,"ff","checked","unknown_data","diffs");
    s<<"$display(\"[SVUT_OBLIGATIONS_END_V1] COUNT=1\");\n"
     <<"stop_test(errors==0&&control_ok&&accepted=="<<n<<"&&completed=="<<n
     <<"&&checked=="<<n<<"&&unknown_data==0&&diffs==0);\nend\nendmodule\n";
    return s.str();
}
string sram_harness(const Definition& d,const J& doc){
    std::ostringstream s;s<<begin()<<primary_observer(16)<<R"SV(
    logic[2:0] req_addr=0;
    logic[15:0] req_wdata=0;
    logic[1:0] req_mask=0;
    wire[2:0] ram_addr;
    wire ram_read,ram_write;
    wire[15:0] ram_wdata,ram_rdata;
    wire[1:0] ram_mask;
    blueprint_external_sram dut(.clk(clk),.rst_n(rst_n),.req_valid(req_valid),.rsp_ready(rsp_ready),
        .req_addr(req_addr),.req_wdata(req_wdata),.req_mask(req_mask),.req_ready(req_ready),
        .rsp_valid(rsp_valid),.rsp_data(rsp_data),.ram_addr(ram_addr),.ram_read(ram_read),.ram_write(ram_write),
        .ram_wdata(ram_wdata),.ram_mask(ram_mask),.ram_rdata(ram_rdata));
)SV";
    const auto id=doc.at("extensions").at("p10_responders").at("responders")[0].at("id").get<string>();
    s<<"svut_p10_sram #(.ID(\""<<id<<"\"),.NEG_EDGE(0),.ACTIVE_LOW(1),.TRACE(1),"
     <<".DW(16),.AW(3),.MW(2),.DEPTH(5),.PORTS(1),.READ_LATENCY(1),.BYTE_ADDR(0),.MASK_BITS(8),"
     <<".RD_COLLISION(0),.WR_COLLISION(0),.INIT_MODE(2),.INIT_VALUE(16'h1234),.RESET_MEM(0),.RESET_VALUE(16'h0000)) mem(\n";
    s<<R"SV(
        .clk(clk),.rst(rst_n),.a_address(ram_addr),.a_read(ram_read),.a_write(ram_write),.a_wdata(ram_wdata),
        .a_mask(ram_mask),.a_rdata(ram_rdata),.b_address(3'b0),.b_read(1'b0),.b_write(1'b0),
        .b_wdata(16'b0),.b_mask(2'b0),.b_rdata());
    integer physical_reads=0,physical_writes=0;
    bit auxiliary_ok=0;
    always @(posedge clk)if(rst_n===1'b1)begin
        if(ram_write===1'b1)physical_writes=physical_writes+1;
        if(ram_read===1'b1)physical_reads=physical_reads+1;
        if((ram_write===1'b1||ram_read===1'b1)&&(ram_addr>=5||^ram_addr===1'bx))issue("SRAM_ADDRESS");
        if(ram_write===1'b1&&ram_read===1'b1)issue("SRAM_COLLISION");
    end
    initial begin
        start_test();begin_primary();
)SV";
    // Completely independent architectural memory model. It uses requested
    // byte enables and data in the reviewed plan, never the DUT's physical
    // ram_mask or the responder's memory/observed return as its expected value.
    unsigned image[5]={0x1234,0x1234,0x1234,0x1234,0x1234};
    unsigned n=0;for(const auto& row:d.plan.at("transactions")){
        const auto addr=number(row.at("address")),value=number(row.at("data")),mask=number(row.at("mask"));
        if(addr>=5||value>65535||mask>3)bad("bad built-in SRAM plan");
        if(mask&1)image[addr]=(image[addr]&0xff00)|(value&0xff);
        if(mask&2)image[addr]=(image[addr]&0xff)|(value&0xff00);
        s<<"req_addr=3'd"<<addr<<";req_wdata=16'd"<<value<<";req_mask=2'd"<<mask
         <<";transfer(16'd"<<image[addr]<<");\n";++n;
    }
    s<<"repeat(4)@(negedge clk);auxiliary_ok=mem.finish();\n"
     <<"if(!auxiliary_ok||physical_reads!="<<n<<"||physical_writes!="<<n<<")issue(\"SRAM_RECEIPT\");\n"
     <<"$display(\"SRAM_BLUEPRINT_TRACE accepted=%0d complete=%0d writes=%0d reads=%0d\",accepted,completed,physical_writes,physical_reads);\n"
     <<"end_primary();\n";
    obligation(s,"default","rsp_data",n,"ffff","checked","unknown_data","diffs");
    s<<"$display(\"[SVUT_OBLIGATIONS_END_V1] COUNT=1\");\n"
     <<"stop_test(errors==0&&auxiliary_ok&&accepted=="<<n<<"&&completed=="<<n
     <<"&&checked=="<<n<<"&&unknown_data==0&&diffs==0);\nend\nendmodule\n";
    return s.str();
}
string arb_harness(const Definition& d,const Rows& rows){
    if(rows.size()!=arb_requests().size())bad("arbiter S13 actual row count changed");
    std::ostringstream s;s<<begin()<<R"SV(
    logic req0=0,req1=0;
    logic[7:0] data0=0,data1=0;
    wire[1:0] grant;
    wire[7:0] data_o;
    blueprint_round_robin_arbiter dut(.clk(clk),.rst_n(rst_n),.req0(req0),.req1(req1),.data0(data0),.data1(data1),.grant(grant),.data_o(data_o));
    bit next_priority=0;
    logic[1:0] expect_grant;
    logic[7:0] expect_data;
    integer ck_grant=0,unk_grant=0,diff_grant=0,ck_data=0,unk_data=0,diff_data=0,collisions=0;
    task automatic sample(input bit a,b,input logic[7:0] da,db);
        req0=a;req1=b;data0=da;data1=db;
        // Independent reference, state advances from independently predicted
        // grant, never from buggy actual physical grant.
        expect_grant=0;expect_data=0;
        if(a&&b)begin collisions=collisions+1;expect_grant=next_priority?2'b10:2'b01;end
        else if(a)expect_grant=2'b01;
        else if(b)expect_grant=2'b10;
        if(expect_grant==2'b01)begin expect_data=da;next_priority=1;end
        else if(expect_grant==2'b10)begin expect_data=db;next_priority=0;end
        @(posedge clk);
        ck_grant=ck_grant+1;
        if(^grant===1'bx)unk_grant=unk_grant+1;
        else if(grant!==expect_grant)diff_grant=diff_grant+1;
        if(expect_grant!=0)begin
            ck_data=ck_data+1;if(^data_o===1'bx)unk_data=unk_data+1;
            else if(data_o!==expect_data)diff_data=diff_data+1;
        end else if(data_o!==0)issue("IDLE_DATA");
        if(grant===2'b11||(grant[0]===1'b1&&!a)||(grant[1]===1'b1&&!b))issue("ARB_GRANT");
        @(negedge clk);
    endtask
    initial begin
        start_test();
)SV";
    unsigned active=0,collisions=0;for(const auto& row:rows){
        if(row.size()!=4)bad("arbiter scenario must exactly own four inputs");
        const auto a=row.at("req0"),b=row.at("req1"),da=row.at("data0"),db=row.at("data1");
        if(a>1||b>1||da>255||db>255)bad("bad arbiter scene value");
        active+=bool(a||b);collisions+=bool(a&&b);
        s<<"sample(1'd"<<a<<",1'd"<<b<<",8'd"<<da<<",8'd"<<db<<");\n";
    }
    const auto count=unsigned(rows.size());
    if(d.obligations.at("required")[0].at("count")!=count||d.obligations.at("required")[1].at("count")!=active)
        bad("arbiter independent smoke denominator changed");
    s<<"req0=0;req1=0;\n$display(\"ARB_BLUEPRINT_TRACE sampled=%0d collisions=%0d granted=%0d\",ck_grant,collisions,ck_data);\n";
    obligation(s,"quick","grant",count,"3","ck_grant","unk_grant","diff_grant");
    obligation(s,"quick","data_o",active,"ff","ck_data","unk_data","diff_data");
    s<<"$display(\"[SVUT_OBLIGATIONS_END_V1] COUNT=2\");\n"
     <<"stop_test(errors==0&&ck_grant=="<<count<<"&&ck_data=="<<active<<"&&collisions=="<<collisions
     <<"&&unk_grant==0&&diff_grant==0&&unk_data==0&&diff_data==0);\nend\nendmodule\n";
    return s.str();
}
}
std::string harness(const Definition& d,const J& doc,const Rows& rows){
    verify_ir(d,doc);
    if(d.id=="csr-datapath")return csr_harness(d);
    if(d.id=="external-sram")return sram_harness(d,doc);
    if(d.id=="round-robin-arbiter")return arb_harness(d,rows);
    bad("unknown extended light harness");
}
}
