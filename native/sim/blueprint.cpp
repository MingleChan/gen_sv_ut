#include "sim/blueprint.hpp"
#include "sim/blueprint_profiles.hpp"
#include "sim/backend.hpp"
#include "core/project_ir.hpp"
#include "core/generic_scenario.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
namespace svut::blueprint {
namespace {
namespace fs=std::filesystem;
using std::string;using J=Json;using sim::Args;
constexpr char manifest_name[]="blueprint.json";
constexpr char project_rel[]="project";
constexpr char rtl_rel[]="source/dut.sv";
constexpr char scene_rel[]="scenario";
constexpr char golden_rel[]="reference/golden-light.sv";
constexpr char obligations_rel[]="reference/obligations.json";
constexpr char assertions_rel[]="reference/formal-assertions.sv";
constexpr char handoff_rel[]="HANDOFF.md";
constexpr char protocol_rel[]="source/elastic.json";
constexpr char csr_rel[]="source/csr.json";
constexpr char responders_rel[]="source/responders.json";
[[noreturn]] void bad(const string& why){throw std::invalid_argument(why);}
const char* limits="E04 Icarus 12.0 L1 actual procedural golden and assertion checks; not full formal class TB, formal RM/SVA/coverage or commercial signoff.";
struct Definition{
    string id,title,top,profile,rtl,scene,assertions,mutation;
    J obligations;
    std::optional<J> elastic;
    std::optional<blueprint_profiles::Definition> extended={};
};
string alu_rtl(){return R"SV(module blueprint_pipeline_alu #(parameter W = 13) (
  input logic clk, rst_n,
  input logic valid_i, opcode_i,
  input logic [W-1:0] data_a_i, data_b_i,
  output logic valid_o, carry_o,
  output logic [W-1:0] result_o
);
  logic valid_q;
  logic [W:0] value_q;
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      valid_q <= 0; value_q <= '0;
      valid_o <= 0; {carry_o, result_o} <= '0;
    end else begin
      valid_q <= valid_i;
      value_q <= opcode_i ? {1'b0, data_a_i ^ data_b_i} : {1'b0, data_a_i} + {1'b0, data_b_i};
      valid_o <= valid_q;
      {carry_o, result_o} <= value_q;
    end
  end
endmodule
)SV";}
string fifo_rtl(){return R"SV(module blueprint_rv_fifo (
  input logic clk, rst_n,
  input logic req_valid,
  output logic req_ready,
  input logic [7:0] req_data,
  output logic rsp_valid,
  input logic rsp_ready,
  output logic [7:0] rsp_data
);
  logic [7:0] mem [0:2];
  logic [1:0] rd_ptr, wr_ptr, occupied;
  assign rsp_valid = rst_n && occupied != 0;
  assign rsp_data = mem[rd_ptr];
  assign req_ready = rst_n && (occupied != 3 || (rsp_valid && rsp_ready));
  wire push = req_valid && req_ready;
  wire pop = rsp_valid && rsp_ready;
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      rd_ptr <= 0; wr_ptr <= 0; occupied <= 0;
      mem[0] <= 0; mem[1] <= 0; mem[2] <= 0;
    end else begin
      if (push) begin
        mem[wr_ptr] <= req_data;
        wr_ptr <= (wr_ptr == 2'd2) ? 2'd0 : wr_ptr + 1'b1;
      end
      if (pop) rd_ptr <= (rd_ptr == 2'd2) ? 2'd0 : rd_ptr + 1'b1;
      case ({push,pop})
        2'b10: occupied <= occupied + 1'b1;
        2'b01: occupied <= occupied - 1'b1;
        default: occupied <= occupied;
      endcase
    end
  end
endmodule
)SV";}
string alu_scene(){
    std::ostringstream scene;scene<<"# Actual reset applied by qualified L1 bench, then 12 ADD/XOR operations and bubbles.\n";
    auto row=[&](unsigned v,unsigned op,unsigned a,unsigned b){
        scene<<"pin.valid_i="<<v<<" pin.opcode_i="<<op<<" pin.data_a_i="<<a<<" pin.data_b_i="<<b<<"\n";
    };
    for(unsigned i=0;i<12;++i){
        switch(i%4){
          case 0:row(1,i%2,8191,1);break;
          case 1:row(1,i%2,8191,0);break;
          case 2:row(1,i%2,i+3,i+7);break;
          default:row(1,i%2,i+1,i+9);break;
        }
        row(0,0,0,0);
    }
    row(0,0,0,0);row(0,0,0,0);row(0,0,0,0);return scene.str();
}
string fifo_scene(){
    std::ostringstream scene;scene<<"# Actual reset, fill 3, blocked held request, full simultaneous pop/push, drain to empty.\n";
    auto row=[&](unsigned v,unsigned ready,unsigned payload){
        scene<<"pin.req_valid="<<v<<" pin.rsp_ready="<<ready<<" pin.req_data="<<payload<<"\n";
    };
    auto data=[](unsigned i){return (i*37+3)%256;};
    for(unsigned i=0;i<3;++i)row(1,0,data(i));
    row(1,0,data(3)); // Must be blocked at the genuinely full FIFO.
    for(unsigned i=3;i<12;++i)row(1,1,data(i));
    for(unsigned i=0;i<5;++i)row(0,1,0);
    return scene.str();
}
Definition definition(const string& id){
    if(id=="alu-pipeline"){
        return {id,"流水 ALU · 两级 ADD/XOR","blueprint_pipeline_alu","alu",alu_rtl(),alu_scene(),
R"SV(// Explicit formal counterpart; NOT executed by the Icarus L1 run.
module blueprint_alu_assertions #(parameter W = 13) (
  input logic clk,rst_n,valid_i,opcode_i,valid_o,carry_o,
  input logic [W-1:0] data_a_i,data_b_i,result_o
);
  function automatic logic [W:0] reference(input logic op,input logic [W-1:0] a,b);
    return op ? {1'b0,a^b} : {1'b0,a}+{1'b0,b};
  endfunction
  a_latency: assert property (@(posedge clk) disable iff(!rst_n)
      ($past(rst_n,2) && $past(rst_n,1)) |-> (valid_o === $past(valid_i,2)));
  a_result: assert property (@(posedge clk) disable iff(!rst_n)
      ($past(rst_n,2) && $past(rst_n,1) && $past(valid_i,2)) |->
      ({carry_o,result_o} === reference($past(opcode_i,2),$past(data_a_i,2),$past(data_b_i,2))));
endmodule
)SV",
        "corrupt registered result bit 0 independently of operands",J{{"required",J::array({J{{"field","result_o"},{"count",12},{"mask","1fff"}},J{{"field","carry_o"},{"count",12},{"mask","1"}}})},
            {"assertions",{"valid_o follows prior accepted operation including bubbles","two-stage arithmetic result and carry","four-state unknown rejected","12 independent output obligations"}}},{}};
    }
    if(id=="rv-fifo"){
        return {id,"RV FIFO · 深度3有序队列","blueprint_rv_fifo","rv-echo",fifo_rtl(),fifo_scene(),
R"SV(// Explicit formal counterpart; NOT executed by the Icarus L1 run.
module blueprint_fifo_assertions (
  input logic clk,rst_n,req_valid,req_ready,rsp_valid,rsp_ready,
  input logic [7:0] rsp_data
);
  a_stable: assert property (@(posedge clk) disable iff(!rst_n)
      rsp_valid && !rsp_ready |=> rsp_valid && $stable(rsp_data));
  a_known: assert property (@(posedge clk) disable iff(!rst_n)
      !$isunknown({req_valid,req_ready,rsp_valid,rsp_ready}));
endmodule
)SV",
        "advance read data address before the accepted pop (wrong queue order)",J{{"required",J::array({J{{"field","rsp_data"},{"count",12},{"mask","ff"}}})},
            {"assertions",{"independent depth-3 FIFO model predicts ready and valid","full request blocked","physical stalled response stable","full simultaneous push/pop and final empty","12 independently expected ordered responses"}}},
        J{{"mode","ordered_untagged"},{"request_valid","req_valid"},{"request_ready","req_ready"},
            {"response_valid","rsp_valid"},{"response_ready","rsp_ready"},{"request_payload",{"req_data"}},
            {"response_payload",{"rsp_data"}},{"capacity",3},{"wait_ready",12},{"wait_available",20},{"wait_consume",12}}};
    }
    if(blueprint_profiles::known(id)){
        auto e=blueprint_profiles::definition(id);
        const auto elastic=e.elastic.empty()?std::optional<J>{}:std::optional<J>{e.elastic};
        return {id,e.title,e.top,id,e.rtl,e.scene,e.assertions,e.mutation,e.obligations,elastic,std::move(e)};
    }
    bad("unknown Blueprint; choose one of the five catalog entries");
}
string rtl_for(const Definition& def,const string& variant){
    if(variant!="normal"&&variant!="fault")bad("blueprint variant must be normal or fault");
    auto rtl=def.rtl;if(variant=="normal")return rtl;
    const string before=def.extended?def.extended->before:def.id=="alu-pipeline"?"{carry_o, result_o} <= value_q;":"assign rsp_data = mem[rd_ptr];";
    const string after=def.extended?def.extended->after:def.id=="alu-pipeline"?"{carry_o, result_o} <= value_q ^ 1;":
        "assign rsp_data = mem[(rd_ptr == 2'd2) ? 2'd0 : rd_ptr + 1'b1];";
    auto pos=rtl.find(before);if(pos==rtl.npos||rtl.find(before,pos+1)!=rtl.npos)bad("blueprint fault source token not unique");
    rtl.replace(pos,string(before).size(),after);return rtl;
}
string handoff(const Definition& d,const string& variant){
    if(d.extended){
        const string scene=d.extended->auxiliary()?
            "scenario/plan.json and scenario/scenario.layout.json bind the reviewed known auxiliary Blueprint phase/primary plan to canonical IR, project, seed and exact adapter IDs. The light harness uses the actual generated managed adapter HDL plus a physical primary observer. Generic S13 and ordinary E04 quick still reject auxiliary ownership.":"scenario/ contains the actual S13 source, verified MEMH and layout; the light harness drives those decoded rows.";
        return "# "+d.title+" / "+variant+"\n\n"
            "This is a complete U05 Blueprint entry. Source, canonical IR, reviewed scenario, independent golden, obligations, assertions and genuine normal/fault RTL variants are included.\n\n"
            "Three steps: 1) svut blueprint generate "+d.id+" NEW_DIR --variant "+variant+
            "\n2) svut blueprint preview NEW_DIR\n3) svut blueprint run NEW_DIR [--iverilog PATH --vvp PATH]\n\n"+
            scene+"\n"+limits+
            "\nActual procedural assertions and independent data checks are in reference/golden-light.sv. reference/formal-assertions.sv supplies explicit property handoff; connect named ports of that module in a qualified formal testbench. It is not executed or inserted by L1.\n"
            "The canonical UT project remains in project/ with its included real source under source/. To relocate, regenerate this Blueprint in a new directory; never reuse a stale absolute source path.\n"
            "Fault reproduction: generate a new fault directory; the planned source-only RTL mutation is "+d.mutation+
            ". A detected fault is a failed verification, never a passing design. Reports append under reports/run-N, including actual waveform, source oracle and raw log.\n";
    }
    return "# "+d.title+" / "+variant+"\n\n"
        "This is an early W2.4 Blueprint, not all five U05 examples. Source, canonical IR, actual S13 scene, independent golden light bench, obligations and optional formal assertions are included.\n\n"
        "Three steps: 1) svut blueprint generate "+d.id+" NEW_DIR --variant "+variant+
        "\n2) svut blueprint preview NEW_DIR\n3) svut blueprint run NEW_DIR [--iverilog PATH --vvp PATH]\n\n"
        +limits+"\nActual L1 procedural assertions are in reference/golden-light.sv. reference/formal-assertions.sv is a separate review/handoff asset only, not executed or inserted into the formal TB.\n"
        "The canonical UT project is in project/; its explicit source path is generated for this location (the source is included in source/). To relocate, regenerate this Blueprint at the new location, never reuse a stale absolute source path.\n"
        "Fault reproduction: generate a fresh directory with --variant fault; the only planned RTL mutation is "+d.mutation+".\n"
        "A reproduced fault is a failed verification, never a passing design. Inspect reports/run-N/result.json, simulation.log, golden-light.sv and quick.vcd if generated by the actual backend.\n";
}
string read(const fs::path& p,std::size_t cap=16*1024*1024){
    if(!fs::is_regular_file(fs::symlink_status(p))||fs::canonical(p)!=p||fs::file_size(p)>cap)bad("blueprint asset missing, changed path or oversized: "+sv::utf8(p));
    std::ifstream in(p,std::ios::binary);if(!in)bad("cannot read blueprint asset");
    string data((std::istreambuf_iterator<char>(in)),{});if(in.bad()||data.size()>cap)bad("blueprint asset read failed");return data;
}
void write(const fs::path& p,const string& data){
    fs::create_directories(p.parent_path());
    if(fs::exists(p)||fs::is_symlink(fs::symlink_status(p)))bad("blueprint never overwrites a file: "+sv::utf8(p));
    std::ofstream out(p,std::ios::binary|std::ios::trunc);if(!out)bad("cannot write blueprint asset");
    out.write(data.data(),static_cast<std::streamsize>(data.size()));out.close();if(!out)bad("blueprint asset write failed");
}
fs::path root_for(const fs::path& path){
    auto p=fs::absolute(path).lexically_normal();
    if(!fs::is_directory(fs::symlink_status(p))||fs::canonical(p)!=p)bad("blueprint root must be an existing canonical directory");
    return p;
}
Args backend_args(const fs::path& root,const Definition& d){
    return {"backend","quick",sv::utf8(root/project_rel),"--profile",d.profile,"--scenario",sv::utf8(root/scene_rel),"--require","L1"};
}
J obligation_doc(const Definition& d){
    auto doc=d.obligations;doc["schema"]="svut.blueprint.obligations.v1";doc["qualification"]="L1";
    doc["formal_signoff"]=false;return doc;
}
std::map<string,string> fixed_assets(const Definition& d,const string& variant){
    std::map<string,string> files={{rtl_rel,rtl_for(d,variant)},{assertions_rel,d.assertions},{obligations_rel,obligation_doc(d).dump(2)+"\n"},
        {handoff_rel,handoff(d,variant)}};
    if(d.elastic)files.emplace(protocol_rel,d.elastic->dump(2)+"\n");
    if(d.extended&&!d.extended->csr.empty())files.emplace(csr_rel,d.extended->csr.dump(2)+"\n");
    if(d.extended&&!d.extended->responders.empty())files.emplace(responders_rel,d.extended->responders.dump(2)+"\n");
    return files;
}
std::vector<string> inventory(const Definition& d){
    std::vector<string> paths={rtl_rel,assertions_rel,obligations_rel,handoff_rel,golden_rel,"scenario/scenario.layout.json","project/svut.project.json"};
    if(d.extended&&d.extended->auxiliary())paths.push_back("scenario/plan.json");
    else {paths.push_back("scenario/scenario.stim");paths.push_back("scenario/scenario.memh");}
    if(d.elastic)paths.push_back(protocol_rel);
    if(d.extended){
        if(!d.extended->csr.empty())paths.push_back(csr_rel);
        if(!d.extended->responders.empty())paths.push_back(responders_rel);
        for(const auto& a:blueprint_profiles::adapters(*d.extended))paths.push_back("project/"+a);
    }
    return paths;
}
J manifest(const fs::path& root,const Definition& d,const string& variant){
    J files=J::object();
    for(const auto& rel:inventory(d))files[rel]=sha256(read(root/sv::path_from_utf8(rel)));
    J result={{"schema","svut.blueprint.v1"},{"early_only",!d.extended},{"id",d.id},{"variant",variant},{"project",project_rel},{"rtl",rtl_rel},
        {"scenario",scene_rel},{"golden",golden_rel},{"obligations",obligations_rel},{"assertions",assertions_rel},{"handoff",handoff_rel},
        {"qualification","L1"},{"formal_signoff",false},{"files",files},{"fault_mutation",d.mutation}};
    if(d.extended)result["scene_kind"]=d.extended->auxiliary()?"reviewed_auxiliary_blueprint":"s13_absolute";
    return result;
}
struct Review {Definition def;J meta,view;};
Review inspect(const fs::path& root){
    auto doc=J::parse(read(root/manifest_name));
    const auto d=definition(doc.at("id").get<string>());const auto variant=doc.at("variant").get<string>();
    if(doc!=manifest(root,d,variant))bad("Blueprint manifest/assets changed; regenerate a clean example");
    for(const auto& [rel,expected]:fixed_assets(d,variant))if(read(root/rel)!=expected)bad("Blueprint frozen actual asset differs: "+rel);
    auto canonical=ir::load(root/project_rel);
    if(canonical.at("dut").at("module").get<string>()!=d.top)bad("Blueprint canonical DUT identity mismatch");
    if(canonical.at("dut").at("source_order").size()!=1)bad("Blueprint canonical DUT source inventory changed");
    bool bound=false;for(const auto& source:canonical.at("sources"))
        if(source.at("id")==canonical.at("dut").at("source_order")[0]&&
           fs::canonical(root/project_rel/sv::path_from_utf8(source.at("path").get<string>()))==root/rtl_rel&&
           source.at("sha256").get<string>()==sha256(rtl_for(d,variant)))bound=true;
    if(!bound)bad("Blueprint DUT source no longer bound to included physical RTL");
    if(d.extended)blueprint_profiles::verify_ir(*d.extended,canonical);
    J scene_layout;
    if(d.extended&&d.extended->auxiliary())scene_layout=blueprint_profiles::verify_auxiliary_scene(*d.extended,root/project_rel,root/scene_rel);
    else{
        auto scene=scenarios::verify(root/project_rel,root/scene_rel);
        if(scene.source!=d.scene)bad("Blueprint actual compiled source scenario differs");
        scene_layout=scene.layout;
    }
    auto actual=d.extended?backend::blueprint_preview(root/project_rel,root/scene_rel,d.id):
        backend::quick_preview(backend_args(root,d));
    if(actual.at("generated_harness").get<string>()!=read(root/golden_rel)||
       actual.at("generated_harness_sha256")!=doc.at("files").at(golden_rel)||
       actual.at("scenario").at("layout_sha256")!=scene_layout.at("layout_sha256"))
        bad("Blueprint golden/scene actual generated bench digest differs");
    J view={{"schema","svut.blueprint.preview.v1"},{"id",d.id},{"variant",variant},{"qualification","L1"},{"formal_signoff",false},
        {"project",project_rel},{"canonical_ir",canonical},{"scenario",actual.at("scenario")},
        {"generated_harness_sha256",actual.at("generated_harness_sha256")},{"obligations",obligation_doc(d)},
        {"fault_mutation",d.mutation},{"limitations",limits},{"files",doc.at("files")}};
    return {d,std::move(doc),std::move(view)};
}
fs::path next_report(const fs::path& root){
    auto reports=root/"reports";
    if(fs::exists(reports)){
        if(!fs::is_directory(fs::symlink_status(reports))||fs::canonical(reports)!=reports)bad("invalid evidence reports directory");
    }else fs::create_directory(reports);
    for(unsigned n=1;n<=10000;++n){
        auto path=reports/("run-"+std::to_string(n));
        if(fs::create_directory(path))return path;
        if(!fs::is_directory(fs::symlink_status(path)))bad("unsafe existing evidence path");
    }bad("blueprint report limit reached");
}
}
Json catalog(){
    J out=J::array();
    for(const auto* id:{"alu-pipeline","rv-fifo","csr-datapath","round-robin-arbiter","external-sram"}){
        auto def=definition(id);out.push_back({{"id",def.id},{"title",def.title},{"qualification","L1"},
            {"variants",{"normal","fault"}},{"fault_mutation",def.mutation}});
    }
    return {{"schema","svut.blueprint.catalog.v1"},{"early_only",false},{"blueprints",out},
        {"remaining",J::array()},{"formal_signoff",false}};
}
Json generate(const string& id,const fs::path& destination,const string& variant){
    const auto def=definition(id);auto assets=fixed_assets(def,variant);
    auto dest=fs::absolute(destination).lexically_normal();
    if(dest.filename().empty()||!fs::is_directory(dest.parent_path())||fs::canonical(dest.parent_path())!=dest.parent_path())
        bad("choose a new Blueprint directory with an existing canonical parent");
    if(!fs::create_directory(dest))bad("Blueprint destination already exists; choose a new directory");
    // Only the newly-created directory belongs to this transaction. No
    // current/open project is touched on failure or success.
    try{
        for(const auto& [rel,data]:assets)write(dest/rel,data);
        Args create={"project-ir","create",sv::utf8(dest/rtl_rel),sv::utf8(dest/project_rel),"-m",def.top,
            "--clk","clk","--rst","rst_n","--rst_pol","low","--edge","posedge"};
        if(def.id=="alu-pipeline"){create.push_back("-P");create.push_back("W=13");}
        if(def.elastic){create.push_back("--elastic");create.push_back(sv::utf8(dest/protocol_rel));}
        if(def.extended&&!def.extended->csr.empty())create.insert(create.end(),{"--csr",sv::utf8(dest/csr_rel)});
        if(def.extended&&!def.extended->responders.empty())create.insert(create.end(),{"--responders",sv::utf8(dest/responders_rel)});
        (void)ir::create_project(create);
        if(def.extended&&def.extended->auxiliary())blueprint_profiles::publish_auxiliary_scene(*def.extended,dest/project_rel,dest/scene_rel);
        else {
            auto scenario=scenarios::compile(dest/project_rel,def.scene,"00042");
            scenarios::publish(dest/scene_rel,scenario);
        }
        auto oracle=def.extended?backend::blueprint_preview(dest/project_rel,dest/scene_rel,def.id):
            backend::quick_preview(backend_args(dest,def));
        write(dest/golden_rel,oracle.at("generated_harness").get<string>());
        auto result=manifest(dest,def,variant);
        write(dest/manifest_name,result.dump(2)+"\n");
        (void)inspect(dest);
        return result;
    }catch(...){std::error_code ignored;fs::remove_all(dest,ignored);throw;}
}
Json preview(const fs::path& destination){return inspect(root_for(destination)).view;}
Json run(const fs::path& destination,const string& compiler,const string& runtime){
    auto root=root_for(destination);
    const auto before=inspect(root);auto report=next_report(root);
    auto args=backend_args(root,before.def);
    args.insert(args.end(),{"--iverilog",compiler,"--vvp",runtime,"--evidence",sv::utf8(report)});
    auto result=before.def.extended?backend::blueprint_run(root/project_rel,root/scene_rel,before.def.id,compiler,runtime,report):backend::quick_json(args);
    const auto after=inspect(root);
    bool provenance=before.meta==after.meta&&before.view==after.view&&
        result.value("generated_harness_sha256",string{})==before.view.at("generated_harness_sha256").get<string>()&&
        result.contains("scenario")&&result.at("scenario")==before.view.at("scenario");
    const auto& judgment=result.at("judgment");const auto& audit=result.at("audit");
    bool exported=false;
    if(result.contains("exported_evidence")){
        const auto& files=result.at("exported_evidence");
        exported=files.is_object()&&files.size()==4;
        for(const auto* file:{"simulation.log","simulation.log.provenance.json","golden-light.sv","quick.vcd"}){
            if(!files.contains(file)||!fs::is_regular_file(report/file))exported=false;
            else if(sha256(read(report/file,32*1024*1024))!=files.at(file).get<string>())exported=false;
        }
    }
    bool actual=provenance&&exported&&result.at("actual_level")=="L1"&&result.at("backend").at("verified_executable")==true&&
        result.at("waveform_observed")==true&&judgment.at("formal_pass")==false;
    bool bad_data=false;
    if(audit.is_object()&&audit.contains("obligations"))for(const auto& rule:audit.at("obligations"))
        if(rule.value("diff",0u)||rule.value("unknown",0u))bad_data=true;
    const bool normal=before.meta.at("variant")=="normal";
    const bool pass=actual&&normal&&judgment.at("smoke_pass")==true;
    const bool detected=actual&&!normal&&judgment.at("smoke_pass")==false&&judgment.at("audit")=="FAIL"&&bad_data;
    const string status=pass?"smoke_pass":detected?"fault_reproduced":"error";
    auto reportRel=report.lexically_relative(root);
    J output={{"schema","svut.blueprint.run.v1"},{"id",before.def.id},{"variant",before.meta.at("variant")},
        {"status",status},{"verification_pass",pass},{"formal_signoff",false},{"qualification","L1"},
        {"source_verified",provenance},{"report",sv::utf8(reportRel/"result.json")},
        {"run_handoff",sv::utf8(reportRel/"HANDOFF.md")},{"backend_result",result}};
    write(report/"result.json",output.dump(2)+"\n");
    write(report/"HANDOFF.md","# "+before.def.title+"\n\nActual result: "+status+"\n\n"+limits+
        "\nA reproduced fault is a verification failure, not a pass. Original Blueprint unchanged. Re-run this directory via svut blueprint run to reproduce; generate the other variant in a new directory.\n");
    return output;
}
int cli(const std::vector<string>& args){
    if(args.size()==2&&args[1]=="list"){std::cout<<catalog().dump(2)<<"\n";return 0;}
    if(args.size()>=4&&args[1]=="generate"){
        string variant="normal";
        if(args.size()==6&&args[4]=="--variant")variant=args[5];else if(args.size()!=4)bad("invalid blueprint generate arguments");
        std::cout<<generate(args[2],sv::path_from_utf8(args[3]),variant).dump(2)<<"\n";return 0;
    }
    if(args.size()==3&&args[1]=="preview"){std::cout<<preview(sv::path_from_utf8(args[2])).dump(2)<<"\n";return 0;}
    if(args.size()>=3&&args[1]=="run"){
        string cc="iverilog",vvp="vvp";std::set<string> seen;
        for(std::size_t i=3;i<args.size();i++){
            auto opt=args[i];if(!seen.insert(opt).second||++i==args.size())bad("missing/duplicate Blueprint backend option");
            if(opt=="--iverilog")cc=args[i];else if(opt=="--vvp")vvp=args[i];else bad("unknown Blueprint backend option");
        }
        auto out=run(sv::path_from_utf8(args[2]),cc,vvp);std::cout<<out.dump(2,' ',false,J::error_handler_t::replace)<<"\n";
        return out.at("verification_pass").get<bool>()?0:1;
    }
    bad("Usage: svut blueprint list | generate ID NEW_DIR [--variant normal|fault] | preview DIR | run DIR [--iverilog FILE --vvp FILE]");
}
}
