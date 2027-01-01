#include "core/project_ir.hpp"
#include "sim/table_check.hpp"
#include "core/impact.hpp"
#include "core/output_beats.hpp"
#include "core/project.hpp"
#include "core/project_ir_sources.hpp"
#include "core/bind.hpp"
#include "core/auxiliary_ir.hpp"
#include "core/csr_protocol.hpp"
#include "core/peripheral_responder.hpp"
#include "core/elastic_protocol.hpp"
#include "core/sva_rules.hpp"
#include "core/scenario_coverage.hpp"
#include "core/multiclock.hpp"
#include "core/dpi_model.hpp"
#include "core/burst_protocol.hpp"
#include "core/generator.hpp"
#include <sstream>
#include "core/regions.hpp"
#include "core/sv_text.hpp"
#include "core/workbench.hpp"
#include "core/workbench/graph.hpp"
#include "core/workbench/detail.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <iostream>
#include <random>
#include <regex>
#include <set>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace svut::ir {
namespace fs=std::filesystem;
using std::string;
using V=std::string_view;
using J=Json;
namespace {
constexpr std::array collections={"sources","parameter_sets","clock_domains","resets","ports","channels","instructions","scenarios","models","obligations","assertions","coverage","backends"};
constexpr std::array objects={"dut","parameters","ownership","extensions"};
[[noreturn]] void fail(V source,V path,V message) {
    throw std::runtime_error(string(source)+":"+string(path.empty()?"/":path)+": "+string(message));
}
string escape(V s) {string out; for(char c:s) {if(c=='~') out+="~0";else if(c=='/') out+="~1";else out+=c;}return out;}
string child(V path,V key) {return string(path)+"/"+escape(key);}
string string_at(const J& obj,V k,V src,V path) {
    auto it=obj.find(string(k));
    if(it==obj.end()||!it->is_string()||it->get_ref<const string&>().empty())
        fail(src,child(path,k),"expected nonempty string");
    return it->get<string>();
}
V str(const J& v) {return v.is_string()?V(v.get_ref<const string&>()):V{};}
bool one_of(V v,std::initializer_list<V> values){return std::find(values.begin(),values.end(),v)!=values.end();}
bool hex(V s,size_t n){return s.size()==n&&s.find_first_not_of("0123456789abcdef")==V::npos;}
string content(const fs::path& path){
    if(!fs::is_regular_file(path))fail(sv::utf8(path),"/","missing regular file");
    if(fs::file_size(path)>64*1024*1024) fail(sv::utf8(path),"/","IR exceeds size limit");
    std::ifstream f(path,std::ios::binary);
    if(!f) fail(sv::utf8(path),"/","cannot open file");
    string s((std::istreambuf_iterator<char>(f)),{});
    if(f.bad()||s.size()>64*1024*1024)fail(sv::utf8(path),"/","read failed or file exceeds size limit");
    sv::check_utf8(s,sv::utf8(path));
    return s;
}
string project_nonce(){
    std::random_device rng;string raw;for(int i=0;i<8;++i)raw+=std::to_string(rng())+":";
    return sha256(raw).substr(0,32);
}
string identity(V project,V role,V key){return string(role)+"-"+sha256(J::array({project,role,key}).dump()).substr(0,24);}
string relative_input(const fs::path& root,const fs::path& path) {
    auto rel=path.lexically_normal().lexically_relative(root.lexically_normal());
    const auto raw=rel.generic_u8string();
    if(!rel.empty()&&*rel.begin()!="..")return string(raw.begin(),raw.end());
    return sv::utf8(path);
}
string compile_identity(const J& doc){
    J source=J::array();
    for(const auto& item:doc.at("sources")){
        if(item.at("path")=="ut_gui_config.json")continue;
        source.push_back({item.at("id"),item.at("sha256")});
    }
    J material={{"sources",source},{"parameters",doc.at("parameter_sets")},
        {"clocks",doc.at("clock_domains")},{"resets",doc.at("resets")},
        {"models",doc.at("models")},{"defines",doc.at("dut").value("defines",J::array())}};
    if(elastic::enabled(doc))material["elastic_protocol"]=elastic::identity(doc);
    if(auto checks=sva::identity(doc);!checks.empty())material["assertion_rules"]=std::move(checks);
    if(auto control=csr::identity(doc);!control.empty()){control.erase("source_id");material["control_plane"]=std::move(control);}
    if(auto peripheral=responders::identity(doc);!peripheral.empty())material["peripheral_responders"]=std::move(peripheral);
    if(auto plan=coverage::identity(doc);!plan.empty())material["scenario_coverage"]=std::move(plan);
    if(auto plan=multiclock::identity(doc);!plan.empty())material["p07_multiclock"]=std::move(plan);
    if(dpi_model::enabled(doc))material["dpi_model"]=dpi_model::identity(doc);
    if(burst::enabled(doc))material["axi_write_burst"]=burst::identity(doc);
    return sha256(material.dump());
}
J initial(V project) {
    J j={{"schema","svut.project.v1"},{"schema_minor",0u},{"project_id",project}};
    for(auto x:collections)j[x]=J::array();
    for(auto x:objects)j[x]=J::object();
    return j;
}
struct Width{string state="UNRESOLVED";std::optional<std::uint64_t> bits;};
std::optional<long long> number(V s){
    s=sv::trim(s);long long v=0;const auto r=std::from_chars(s.data(),s.data()+s.size(),v);
    if(r.ec==std::errc()&&r.ptr==s.data()+s.size()&&v>=-1000000000&&v<=1000000000)return v;
    return {};
}
std::optional<long long> bound(V s,const std::map<string,long long>& p,bool& symbolic){
    s=sv::trim(s);if(auto n=number(s))return n;
    const auto plus=s.find_first_of("+-",1);
    // The native preprocessor has already expanded object-like macros. A
    // constant such as WIDTH-1 is now "9-1", not a parameter reference.
    // Resolve exactly one bounded decimal +/- decimal operation; do not
    // guess an arbitrary SV expression or quietly invent a one-bit width.
    const auto lhs=sv::trim(s.substr(0,plus));
    auto base=number(lhs);
    if(!base){
        const auto it=p.find(string(lhs));if(it==p.end())return {};
        symbolic=true;base=it->second;
    }
    if(plus==V::npos)return base;
    auto offset=number(s.substr(plus+1));if(!offset||*offset<0)return {};
    const auto result=*base+(s[plus]=='-'?-*offset:*offset);
    if(result < -1000000000LL || result > 1000000000LL)return {};
    return result;
}
Width width(V text,V name,V direction,const std::map<string,long long>& params) {
    auto tail=sv::trim(text);if(!tail.starts_with(direction))return {};
    tail=sv::trim(tail.substr(direction.size()));
    if(!tail.ends_with(name))return {"UNSUPPORTED",{}};
    tail=sv::trim(tail.substr(0,tail.size()-name.size()));auto dims=tail.find('[');
    auto base=sv::trim(tail.substr(0,dims));
    for(auto suff:{V(" signed"),V(" unsigned")})if(base.ends_with(suff))base=sv::trim(base.substr(0,base.size()-suff.size()));
    std::uint64_t bits=0;
    if(one_of(base,{"logic","reg","wire","bit","wire logic","tri","wand","wor"}))bits=1;
    else if(base=="byte")bits=8;else if(base=="shortint")bits=16;else if(base=="int"||base=="integer")bits=32;
    else if(base=="longint"||base=="time")bits=64;else return {"UNSUPPORTED",{}};
    auto ranges=dims==V::npos?V{}:sv::trim(tail.substr(dims));bool symbolic=false;
    while(!ranges.empty()){
        auto end=ranges.find(']'),colon=ranges.find(':');
        if(!ranges.starts_with('[')||end==V::npos||colon==V::npos||colon>=end)return {"UNSUPPORTED",{}};
        auto l=bound(ranges.substr(1,colon-1),params,symbolic),r=bound(ranges.substr(colon+1,end-colon-1),params,symbolic);
        if(!l||!r)return {"UNRESOLVED",{}};
        const auto size=std::uint64_t(std::max(*l,*r)-std::min(*l,*r)+1);
        if(bits>1000000000/size)return {"UNSUPPORTED",{}};
        bits*=size;ranges=sv::trim(ranges.substr(end+1));
    }
    return {symbolic?"SYMBOLIC":"RESOLVED",bits};
}
// Describe only the known built-in mechanisms of the base generator.
// Changed/manual checking, assertions and coverage remain source-owned.
void builtins(J& doc) {
    const auto aux=aux_ir::port_ids(doc);
    const auto id=doc.at("project_id").get<string>();
    const auto clock=doc.at("clock_domains").at(0).at("id");
    const auto reset=doc.at("resets").at(0).at("id");
    for(const auto& source:doc.at("sources")){
        const auto path=source.at("path").get<string>(),sid=source.at("id").get<string>();
        const bool managed=doc.at("ownership").at(sid).at("kind")=="managed";
        if(path=="tb/env/dut_scb.sv"){
            doc["obligations"].push_back({{"id",identity(id,"obligation",path)},{"source_id",sid},
                {"kind",managed?"legacy_model_field_checks":"opaque_user_field_and_output_obligations"},
                {"opaque",!managed},{"derived",managed},
                {"independent_obligations",managed?J(false):J(nullptr)}});
        }
        if(path=="tb/sva/dut_sva.sv"){
            if(!managed)doc["assertions"].push_back({{"id",identity(id,"assertion",path)},{"source_id",sid},
                {"kind","opaque_user_assertions"},{"opaque",true}});
            else for(const auto& port:doc.at("ports"))if(port.at("direction")=="output"&&!aux.contains(port.at("id").get<string>())){
                const auto pid=port.at("id").get<string>();
                doc["assertions"].push_back({{"id",identity(id,"assertion","known:"+pid)},{"source_id",sid},
                    {"port_id",pid},{"clock_id",clock},{"reset_id",reset},{"kind","output_known"},
                    {"activation","UT_ENABLE_SVA"},{"opaque",false},{"derived",true}});
            }
        }
        if(path=="tb/env/dut_cov.sv"){
            if(!managed)doc["coverage"].push_back({{"id",identity(id,"coverage",path)},{"source_id",sid},
                {"kind","opaque_user_coverage"},{"opaque",true}});
            else for(const auto& port:doc.at("ports")){
                const auto pid=port.at("id").get<string>();
                const auto dir=port.at("direction");
                const auto ctl=doc.at("clock_domains")[0].at("port_id")==pid||doc.at("resets")[0].at("port_id")==pid;
                if(!ctl&&!aux.contains(pid)&&(dir=="input"||dir=="output")&&port.at("width").at("state")!="UNSUPPORTED")
                    doc["coverage"].push_back({{"id",identity(id,"coverage",pid)},{"source_id",sid},{"port_id",pid},
                        {"kind","generated_signal_bins"},{"opaque",false},{"derived",true}});
            }
        }
    }
}
// A legacy Makefile consumes rtl.f from sim/. Preserve every concrete source
// and transitive include from that invocation, including F/f nesting. A
// missing legacy external file can remain an explicit opaque reference.
void legacy_inputs(J& doc,ProjectTree& tree,const J& dut,V project) {
    const auto root=tree.root();
    if(!tree.bytes("rtl/rtl.f"))return;
    try{
        ParseOptions opts;opts.top_module=dut.at("module").get<string>();
        auto input=discover(root/"rtl/rtl.f",opts,root/"sim");
        const auto topfile=fs::weakly_canonical(fs::absolute(sv::path_from_utf8(dut.at("dut_file").get<string>())));
        J order=J::array();
        auto capture=[&](const fs::path& path,V role){
            const auto key=relative_input(root,path);
            for(auto& old:doc["sources"]){
                const auto existing=fs::weakly_canonical(fs::absolute(root/sv::path_from_utf8(old.at("path").get<string>())));
                if(existing==path){
                    if(role=="rtl")old["kind"]="rtl";
                    return old.at("id").get<string>();
                }
            }
            auto id=identity(project,"external",key);
            doc["sources"].push_back({{"id",id},{"kind",role},{"path",key},{"sha256",input.fingerprints.at(path)}});
            doc["ownership"][id]={{"kind","external"},{"opaque",false},{"regions",J::array()}};
            return id;
        };
        for(const auto& path:input.sources){
            auto id=capture(path,"rtl");
            order.push_back(id);
            if(path==topfile)doc["dut"]["source_id"]=id;
        }
        for(const auto& path:input.lists)capture(path,"filelist");
        for(const auto& path:input.headers)capture(path,"header");
        if(std::find(input.sources.begin(),input.sources.end(),topfile)==input.sources.end())
            throw std::runtime_error("legacy selected DUT source not in expanded filelist");
        doc["dut"]["source_order"]=std::move(order);
        doc["dut"]["input_path"]="rtl/rtl.f";
        doc["dut"]["defines"]=input.options.defines;
        doc["dut"]["include_dirs"]=J::array();
        for(const auto& path:input.options.include_dirs)doc["dut"]["include_dirs"].push_back(sv::utf8(path));
        doc["dut"]["parameter_set_id"]=doc["parameter_sets"][0]["id"];
        input.verify();
    }catch(const std::exception& e){
        doc["dut"].erase("source_order");
        doc["dut"].erase("input_path");
        doc["extensions"]["legacy"]["unresolved_filelist"]=e.what();
    }
}
J create_document(ProjectTree& tree,V project) {
    const auto root=tree.root();auto statebytes=tree.bytes(state_file);
    if(!statebytes)fail(state_file,"/","legacy project missing DUT metadata");
    const auto state=parse(*statebytes,state_file);const auto& dut=state.at("dut");J out=initial(project);
    out["dut"]={{"module",dut.at("module")}};
    std::map<string,long long> params;
    for(const auto& p:dut.value("params",J::array())){
        auto name=p.at("name").get<string>();auto text=p.at("text").get<string>();
        out["parameters"][name]={{"kind",p.at("kind")},{"declaration",text}};
        auto eq=text.find('=');if(eq!=string::npos)if(auto n=number(V(text).substr(eq+1)))params[name]=*n;
    }
    out["parameter_sets"].push_back({{"id",identity(project,"parameters","default")},{"name","default"},{"values",J::object()}});
    for(const auto& p:dut.at("ports")){
        auto name=p.at("name").get<string>(),dir=p.at("direction").get<string>(),text=p.at("text").get<string>();
        auto w=width(text,name,dir,params);
        out["ports"].push_back({{"id",identity(project,"port",name)},{"name",name},{"direction",dir},
        {"declaration",text},{"width",{{"state",w.state},{"bits",w.bits?J(*w.bits):J(nullptr)},{"expression",text}}}});
    }
    auto input_id=[&](V name)->J{for(const auto& p:out["ports"])if(p.at("name")==J(string(name)))return p.at("id");return nullptr;};
    auto cfgbytes=tree.bytes("ut_gui_config.json");
    J cfg=cfgbytes?parse(*cfgbytes,"ut_gui_config.json"):J::object();
    const auto version=cfg.value("sync_version",0);
    if(version<0||version>5)fail("ut_gui_config.json","/sync_version","unsupported legacy version");
    string clk=dut.at("clk_name").get<string>(),edge;
    if(auto bytes=tree.text("tb/env/dut_if.sv")){
        const std::regex re(R"(clocking\s+mon_cb\s*@\s*\(\s*(posedge|negedge)\s+(\w+)\s*\))");
        std::smatch m;if(std::regex_search(*bytes,m,re)){edge=m[1];clk=m[2];}
    }
    out["clock_domains"].push_back({{"id",identity(project,"clock",clk)},{"name",clk},
        {"port_id",input_id(clk)},{"virtual",!dut.value("has_clk_port",false)},{"edge",edge.empty()?J(nullptr):J(edge)},{"source",edge.empty()?"opaque":"clocking_block"}});
    auto rst=dut.at("rst_name").get<string>();string polarity;
    if(auto bytes=tree.text("tb/sva/dut_sva.sv")){
        if(bytes->find("disable iff (!"+rst+")")!=string::npos)polarity="low";
        else if(bytes->find("disable iff ("+rst+")")!=string::npos)polarity="high";
    }
    out["resets"].push_back({{"id",identity(project,"reset",rst)},{"name",rst},{"port_id",input_id(rst)},{"virtual",!dut.value("has_rst_port",false)},
        {"polarity",polarity.empty()?J(nullptr):J(polarity)}});
    std::set<string> names;
    for(const auto& path:tree.track_sources())names.insert(path);
    for(auto it=state.at("files").begin();it!=state.at("files").end();++it)names.insert(it.key());
    for(auto path:{"rtl/rtl.f","sim/Makefile","tb/tb.f"})names.insert(path);
    if(cfgbytes)names.insert("ut_gui_config.json");
    for(const auto& key:names){
        auto raw=tree.bytes(key);if(!raw)continue;auto normalized=tree.text(key);
        const auto pristine=state.at("files").value(key,string{});
        bool managed=!pristine.empty()&&normalized&&sha256(*normalized)==pristine;J rj=J::array();
        if(key.ends_with(".sv")||key.ends_with(".svh"))
            for(auto& r:regions(key,*raw))rj.push_back({{"name",r.name},{"sha256",sha256(V(*raw).substr(r.begin,r.end-r.begin))},{"kind","user_owned"}});
        auto id=identity(project,"source",key);
        out["sources"].push_back({{"id",id},{"kind","project_file"},{"path",key},{"sha256",sha256(*raw)}});
        out["ownership"][id]={{"kind",managed?"managed":"user_owned"},{"opaque",!managed},{"regions",rj}};
    }
    if(dut.contains("dut_file")){
        auto path=sv::path_from_utf8(dut.at("dut_file").get<string>());auto key=relative_input(root,fs::absolute(path));
        auto id=identity(project,"source","dut");auto exists=fs::is_regular_file(path);
        out["sources"].push_back({{"id",id},{"kind","rtl"},{"path",key},{"sha256",exists?J(sha256_file(path)):J(nullptr)},{"available",exists}});
        out["ownership"][id]={{"kind","external"},{"opaque",!exists},{"regions",J::array()}};
        out["dut"]["source_id"]=id;
    }
    const auto graph=read_instruction_graph(root);std::map<string,string> ids,model_sources;
    for(const auto& item:graph.instructions){
        auto id=graph.schema==5?item.id:identity(project,"instruction",item.name);ids[item.id]=id;
        auto model=identity(project,"model",item.model_file+"|"+item.function+"|"+(item.model_file.empty()?item.name:string{}));
        if(!model_sources.contains(model)){
            model_sources[model]=item.name;
            out["models"].push_back({{"id",model},{"path",item.model_file},{"function",item.function},{"source",item.model_source},
                {"resolved",item.model_resolved},{"sha256",sha256(item.model_code)},{"ownership","user_owned"},{"opaque",!item.model_resolved}});
        }
        out["instructions"].push_back({{"id",id},{"name",item.name},{"model_id",model}});
    }
    for(const auto& item:graph.cases)
        out["scenarios"].push_back({{"id",graph.schema==5?item.id:identity(project,"scenario",item.registration)},
            {"name",item.name},{"registration",item.registration},{"path",item.file},
            {"instruction_id",item.instruction_id.empty()?J(nullptr):J(ids.at(item.instruction_id))},{"opaque",item.instruction_id.empty()}});
    out["extensions"]["legacy"]={{"state_sha256",sha256(*statebytes)},{"sync_version",version},{"draft_present",cfg.value("gui",J::object()).value("draft",false)}};
    if(cfgbytes)out["extensions"]["legacy"]["config_sha256"]=sha256(*cfgbytes);
    for(const auto& source:out["sources"]){
        auto path=source.at("path").get<string>();
        if(path=="tb/env/dut_protocol.sv")out["channels"].push_back({{"id",identity(project,"channel",path)},{"source_id",source.at("id")},{"opaque",true}});
    }
    {
        J actual;
        if(version<5){
            EditRequest req;req.discard_draft=true;req.include_case_identities=true;
            actual=parse(edit_project(root,req).document,"legacy projection");
        }else{
            // Grouped v5 legacy writes stay unavailable; read its actual
            // protocol and grouped case registrations without invoking them.
            Files files;
            for(const auto& path:tree.track_sources())if(auto bytes=tree.text(path))files[path]=*bytes;
            wb::Signals signals(dut);wb::Disk disk;wb::parse_protocol(disk,files,signals);
            wb::Index index(files);
            disk.gui["cases"]=wb::cases(index,signals,wb::models(disk.gui.at("instrs"),false),nullptr);
            actual={{"gui",disk.gui},{"sync_meta",disk.meta}};
        }
        const auto& gui=actual.at("gui");
        out["extensions"]["legacy"]["protocol_unparsed"]=actual.at("sync_meta").value("proto_unparsed",J::object());
        out["extensions"]["legacy"]["stim_unparsed"]=actual.at("sync_meta").value("stim_unparsed",false);
        if(actual.contains("_case_identities")) {
            for(const auto& info:actual.at("_case_identities")) {
                if(!info.value("managed_v4",false)||!info.value("rebuild_safe",false))continue;
                auto file=info.value("source_file",string{});
                for(const auto& source:out["sources"])if(source.at("path")==file){
                    auto& owner=out["ownership"][source.at("id").get<string>()];
                    owner["kind"]="managed";owner["opaque"]=false;
                }
            }
        }
        for(auto& instruction:out["instructions"])for(auto& row:gui.at("instrs"))
            if(row.at("name")==instruction.at("name"))instruction["configuration"]=row;
        for(auto& scenario:out["scenarios"]){
            if(version<5){
                for(auto& row:gui.at("cases"))if(row.at("name")==scenario.at("name")){
                    auto configuration=row;configuration.erase("rm_code");configuration.erase("meta");
                    scenario["configuration"]=std::move(configuration);
                }
                continue;
            }
            // Grouped cases are projected as external rows by the original
            // source resolver, so their displayed names contain the tc_ prefix.
            // Match the readback registration AND source file proved by the
            // grouped graph, rather than display names or config-only values.
            scenario["opaque"]=true;
            scenario["configuration_state"]="unresolved";
            for(const auto& source:out["sources"])if(source.at("path")==scenario.at("path"))scenario["source_id"]=source.at("id");
            if(!scenario.contains("source_id"))fail(filename,"/scenarios","grouped case source reference missing");
            for(const auto& row:gui.at("cases")){
                const auto meta=row.value("meta",J::object());
                if(meta.value("origin","")!="external"||meta.value("reg_name","")!=scenario.at("registration").get<string>()||
                   meta.value("source_file","")!=scenario.at("path").get<string>())continue;
                if(scenario.contains("configuration"))fail(filename,"/scenarios","duplicate grouped case registration readback");
                auto configuration=row;configuration.erase("rm_code");configuration.erase("meta");
                configuration["name"]=scenario.at("name");
                scenario["configuration"]=std::move(configuration);
                const bool opaque=scenario.at("instruction_id").is_null()||meta.value("complex_custom",true)||
                    meta.value("multi_kind",false)||meta.value("multi_rm",false);
                scenario["opaque"]=opaque;
                scenario["configuration_state"]=opaque?"partially_resolved":"resolved";
                scenario["configuration_provenance"]={{"kind","actual_grouped_case_readback"},
                    {"class",meta.value("class_name",string{})},{"custom_sources",meta.value("custom_sources",J::object())}};
            }
        }
        out["extensions"]["managed_sampling"]=gui.at("in_cond");out["extensions"]["managed_stimulus"]=gui.at("stim");
        for(auto& channel:out["channels"]){
            const auto parsed=actual.at("sync_meta").value("proto_unparsed",J::object());
            channel["mode"]="fixed_latency";
            channel["clock_id"]=out["clock_domains"][0]["id"];
            channel["reset_id"]=out["resets"][0]["id"];
            channel["input_condition"]=parsed.value("in_cond",false)?J(nullptr):gui.at("in_cond");
            channel["instruction_ids"]=J::array();
            for(const auto& node:out["instructions"])channel["instruction_ids"].push_back(node.at("id"));
            channel["opaque"]=parsed.value("instrs",false)||parsed.value("in_cond",false);
            // The separately authored output predicate remains a source reference.
            channel["output_predicate"]={{"source_id",channel.at("source_id")},{"opaque",true}};
        }
    }
    for(auto& channel:out["channels"]){
        const auto sid=channel.at("source_id").get<string>();
        const bool source_owned=out.at("ownership").at(sid).at("kind")!="managed";
        if(source_owned)channel["opaque"]=true;
        channel["declaration_state"]=channel.at("input_condition").is_null()?"unresolved":source_owned?"partially_resolved":"resolved";
    }
    output_beats::reflect(out);
    legacy_inputs(out,tree,dut,project);
    builtins(out);
    out["dut"]["compile_identity"]=compile_identity(out);
    tree.verify();validate(out,filename);return out;
}
// Formal-generation candidate was written and central source units compiled
// before the executor reset. It has NOT passed end-to-end generation tests.
J declare(const Inputs& in,const DutInfo& dut,V project,const fs::path& input,const std::map<string,string>& overrides){
    auto out=initial(project);
    out["dut"]={{"module",dut.module_name},{"defines",in.options.defines},{"include_dirs",J::array()},
        {"input_path",sv::utf8(fs::weakly_canonical(fs::absolute(input)))}};
    for(const auto& dir:in.options.include_dirs)out["dut"]["include_dirs"].push_back(sv::utf8(dir));
    auto external=[&](const fs::path& path,V role){
        const auto text=sv::utf8(path);auto id=identity(project,"external",text);
        if(!out["ownership"].contains(id)){
            out["sources"].push_back({{"id",id},{"kind",role},{"path",text},{"sha256",in.fingerprints.at(path)}});
            out["ownership"][id]={{"kind","external"},{"regions",J::array()},{"opaque",false}};
        }
        return id;
    };
    out["dut"]["source_order"]=J::array();
    for(const auto& file:in.sources){
        auto id=external(file,"rtl");out["dut"]["source_order"].push_back(id);
        if(file==dut.dut_file)out["dut"]["source_id"]=id;
    }
    for(const auto& file:in.lists)external(file,"filelist");
    for(const auto& file:in.headers)external(file,"header");
    std::map<string,long long> params;
    for(const auto& p:dut.params){
        out["parameters"][p.name]={{"kind",p.param_kind},{"declaration",p.decl_str(false)}};
        if(auto v=number(p.default_val))params[p.name]=*v;
    }
    out["parameter_sets"].push_back({{"id",identity(project,"parameters","default")},{"name","default"},{"values",overrides}});
    out["dut"]["parameter_set_id"]=out["parameter_sets"][0]["id"];
    for(const auto& p:dut.ports){
        auto w=width(p.declaration(),p.name,p.direction,params);
        out["ports"].push_back({{"id",identity(project,"port",p.name)},{"name",p.name},{"direction",p.direction},
            {"declaration",p.declaration()},{"width",{{"state",w.state},{"bits",w.bits?J(*w.bits):J(nullptr)},{"expression",p.declaration()}}}});
    }
    auto pin=[&](const string& name)->J{for(const auto& p:out["ports"])if(p.at("name")==name)return p.at("id");return nullptr;};
    out["clock_domains"].push_back({{"id",identity(project,"clock",dut.clk_name)},{"name",dut.clk_name},
        {"port_id",pin(dut.clk_name)},{"virtual",!dut.has_clk_port},{"edge",dut.clk_edge},{"source","explicit_or_detected"}});
    out["resets"].push_back({{"id",identity(project,"reset",dut.rst_name)},{"name",dut.rst_name},
        {"port_id",pin(dut.rst_name)},{"virtual",!dut.has_rst_port},{"polarity",dut.rst_pol}});
    out["dut"]["compile_identity"]=compile_identity(out);
    validate(out,filename);return out;
}
void supported_widths(const J& d){
    size_t i=0;for(const auto& p:d.at("ports")){
        auto status=p.at("width").at("state");
        if((status!="RESOLVED"&&status!="SYMBOLIC")||p.at("width").at("bits").is_null())fail(filename,"/ports/"+std::to_string(i)+"/width","cannot generate unresolved or unsupported width");
        ++i;
    }
}
std::string param_string(const J& j){
    if(j.is_string())return j.get<string>();
    if(j.is_number_integer())return j.dump();
    throw std::runtime_error("parameter value must be an integer or decimal string");
}
DutInfo from_definition(const J& d,Inputs& input){
    if(d.at("schema_minor")!=0)fail(filename,"/schema_minor","newer minor version is read-only");
    supported_widths(d);
    if((d.at("clock_domains").size()!=1||d.at("resets").size()!=1)&&!multiclock::enabled(d))fail(filename,"/clock_domains","only one primary clock/reset domain is supported without reviewed P07 observers");
    const auto& clock=d.at("clock_domains").at(0);const auto& reset=d.at("resets").at(0);const auto& dut=d.at("dut");
    input.options.top_module=dut.at("module").get<string>();
    input.options.clk_override=clock.at("port_id").is_null()?string{}:clock.at("name").get<string>();
    input.options.rst_override=reset.at("port_id").is_null()?string{}:reset.at("name").get<string>();
    input.options.rst_pol_override=reset.at("polarity").get<string>();
    std::map<string,string> params;const auto& setid=dut.at("parameter_set_id");bool found=false;
    for(const auto& set:d.at("parameter_sets"))if(set.at("id")==setid){
        found=true;for(const auto& [name,value]:set.at("values").items())params[name]=param_string(value);
    }
    if(!found)fail(filename,"/dut/parameter_set_id","dangling active parameter set");
    auto result=elaborate(input,clock.at("edge").get<string>(),params);
    if(clock.at("name")!=result.clk_name||reset.at("name")!=result.rst_name)fail(filename,"/clock_domains","clock or reset does not resolve to the declared binding");
    if(result.ports.size()!=d.at("ports").size())fail(filename,"/ports","DUT port inventory changed");
    std::map<string,long long> values;
    for(const auto& p:result.params)if(auto n=number(p.default_val))values[p.name]=*n;
    for(size_t i=0;i<result.ports.size();++i){
        const auto& p=result.ports[i];const auto& row=d.at("ports")[i];auto w=width(p.declaration(),p.name,p.direction,values);
        if(row.at("name")!=p.name||row.at("declaration")!=p.declaration()||!w.bits||row.at("width").at("bits")!=*w.bits)
            fail(filename,"/ports/"+std::to_string(i),"declared port/width differs from elaboration");
    }
    elastic::bind(result,d);
    sva::bind(result,d);
    csr::bind(result,d);
    responders::bind(result,d);
    multiclock::bind(result,d);
    dpi_model::bind(result,d);
    burst::bind(result,d);
    coverage::bind(result,d);
    validate_auxiliary_ownership(result);
    return result;
}
void inventory_render(J& doc,ProjectTree& tree){
    const auto project=doc.at("project_id").get<string>();
    for(const auto& [path,bytes]:tree.changes()){
        if(!bytes||path==state_file||path==filename)continue;
        auto id=identity(project,"source",path);J rs=J::array();
        if(path.ends_with(".sv")||path.ends_with(".svh"))
            for(auto& region:regions(path,*bytes))rs.push_back({{"name",region.name},{"kind","user_owned"},{"sha256",sha256(V(*bytes).substr(region.begin,region.end-region.begin))}});
        doc["sources"].push_back({{"id",id},{"kind","project_file"},{"path",path},{"sha256",sha256(*bytes)}});
        doc["ownership"][id]={{"kind","managed"},{"opaque",false},{"regions",rs}};
        if(aux_ir::protected_path(doc,path))
            doc["ownership"][id]["auxiliary_skeleton_sha256"]=aux_ir::skeleton(path,*bytes);
    }
}
J generate_definition(J doc,Inputs& input,const fs::path& output,
                      const std::function<void()>& recheck={}){
    auto dut=from_definition(doc,input);
    // Incomplete at reset: arbitrary migrated opaque declarations need a
    // reviewed in-place transaction rather than replacing handwritten SV.
    for(auto key:{"instructions","scenarios","models"})
        if(!doc.at(key).empty())fail(filename,child("",key),"nonempty project declarations require a reviewed in-place writeback");
    for(auto key:{"obligations","assertions","coverage"}){
        J keep=J::array();
        for(const auto& entry:doc.at(key)){
            if(V(key)=="assertions"&&sva::managed(entry)){keep.push_back(entry);continue;}
            if(!entry.value("derived",false)||entry.value("opaque",true))
                fail(filename,child("",key),"user-owned rules require a reviewed in-place writeback");
        }
        doc[key]=std::move(keep);
    }
    const bool elastic_mode=elastic::enabled(doc);
    for(const auto& channel:doc.at("channels"))
        if((channel.value("mode","")!="fixed_latency"&&!elastic_mode)||channel.value("opaque",true)||
           !channel.value("instruction_ids",J::array()).empty()||
           channel.value("input_condition",J(""))!=J(""))
            fail(filename,"/channels","configured or opaque protocol must be preserved by in-place writeback");
    if(!elastic_mode)doc["channels"]=J::array();
    ProjectTree tree(output);
    if(tree.exists())fail(sv::utf8(output),"/","project destination exists; generation is create-only");
    plan_generation(tree,dut,"IR v1",{},false);inventory_render(doc,tree);
    const auto project=doc.at("project_id").get<string>();
    for(const auto& source:doc.at("sources"))if(source.at("path")=="tb/env/dut_protocol.sv"){
        if(elastic_mode)doc["channels"][0]["source_id"]=source.at("id");
        else doc["channels"].push_back({{"id",identity(project,"channel","tb/env/dut_protocol.sv")},
            {"mode","fixed_latency"},{"source_id",source.at("id")},{"opaque",false},
            {"clock_id",doc.at("clock_domains")[0]["id"]},{"reset_id",doc.at("resets")[0]["id"]},
            {"input_condition",""},{"instruction_ids",J::array()},
            {"output_predicate",{{"kind","auto_output_window"},{"opaque",false}}}});
    }
    doc["extensions"]["managed_sampling"]="";
    builtins(doc);
    elastic::describe(doc);
    sva::describe(doc);
    csr::describe(doc);
    responders::describe(doc);
    coverage::describe(doc);
    multiclock::describe(doc);
    burst::describe(doc);
    for(const auto& p:dut.params)doc["parameters"][p.name]["declaration"]=p.decl_str(false);
    doc["dut"]["compile_identity"]=compile_identity(doc);
    validate(doc,filename);
    tree.set(filename,doc.dump(2)+"\n");input.verify();
    if(recheck) {
        recheck();
        tree.commit(true,[&](V phase,const string&){if(phase=="publish")recheck();});
    } else tree.commit();
    return doc;
}
struct ImportRequest {
    fs::path input,output;
    ParseOptions options;
    string edge="posedge",accepted;
    bool edge_explicit=false;
    std::map<string,string> parameters;
    std::map<string,fs::path> advanced;
};
constexpr auto import_usage="Usage: svut project-ir create|inspect-import SOURCE PROJECT [-m TOP] [--clk PORT --edge posedge|negedge --rst PORT --rst_pol low|high] [-P NAME=INTEGER] [--elastic CONFIG.json] [--assertions CONFIG.json] [--csr CONFIG.json] [--responders CONFIG.json] [--scenario-coverage CONFIG.json] [--multiclock CONFIG.json] [--dpi-model CONFIG.json] [--burst CONFIG.json] [--accept-inputs DIGEST (create only)]";
ImportRequest import_request(const std::vector<string>& args){
    if(args.size()<4||args[2].empty()||args[3].empty())throw std::invalid_argument(import_usage);
    ImportRequest req;
    req.input=sv::path_from_utf8(args[2]);req.output=sv::path_from_utf8(args[3]);
    auto& opts=req.options;
    for(size_t i=4;i<args.size();++i){
        const auto key=args[i];if(++i==args.size()||args[i].empty())throw std::invalid_argument("missing value for "+key);const auto v=args[i];
        if(key=="-m")opts.top_module=v;else if(key=="--clk")opts.clk_override=v;
        else if(key=="--edge"){req.edge=v;req.edge_explicit=true;}
        else if(key=="--rst")opts.rst_override=v;
        else if(key=="--rst_pol"){if(v!="low"&&v!="high")throw std::invalid_argument("invalid reset polarity");opts.rst_pol_override=v;}
        else if(key=="-I")opts.include_dirs.push_back(sv::path_from_utf8(v));else if(key=="-D")opts.defines.push_back(v);
        else if(key=="-P"){auto eq=v.find('=');if(eq==string::npos||!req.parameters.emplace(v.substr(0,eq),v.substr(eq+1)).second)throw std::invalid_argument("expected unique NAME=VALUE parameter override");}
        else if(one_of(key,{"--elastic","--assertions","--csr","--responders","--scenario-coverage","--multiclock","--dpi-model","--burst"})){
            if(!req.advanced.emplace(key,sv::path_from_utf8(v)).second)throw std::invalid_argument("duplicate "+key);
        } else if(key=="--accept-inputs"){
            if(args[1]!="create"||!req.accepted.empty()||!hex(v,64))throw std::invalid_argument("invalid --accept-inputs review digest");
            req.accepted=v;
        } else throw std::invalid_argument("unknown IR creation option "+key);
    }
    if(!one_of(req.edge,{"posedge","negedge"}))throw std::invalid_argument("Sampling edge must be posedge or negedge");
    return req;
}
// Snapshot configuration exactly once, so the declaration and proof consume
// the same bytes. Temporary GUI paths are not the identity, their bytes are.
struct AdvancedImport {J docs=J::object(),hashes=J::object();};
AdvancedImport read_advanced(const ImportRequest& req) {
    AdvancedImport a;
    for(const auto& [key,path]:req.advanced) {
        auto bytes=content(path);
        a.hashes[key]=sha256(bytes);
        a.docs[key]=parse(bytes,sv::utf8(path));
    }
    return a;
}
void configure_import(J& doc,const J& cfg){
    if(cfg.contains("--elastic"))doc["channels"].push_back(elastic::declaration(doc,cfg.at("--elastic")));
    if(cfg.contains("--assertions"))sva::configure(doc,cfg.at("--assertions"));
    if(cfg.contains("--csr"))csr::configure(doc,cfg.at("--csr"));
    if(cfg.contains("--responders"))responders::configure(doc,cfg.at("--responders"));
    if(cfg.contains("--scenario-coverage"))coverage::configure(doc,cfg.at("--scenario-coverage"));
    if(cfg.contains("--multiclock"))multiclock::configure(doc,cfg.at("--multiclock"));
    if(cfg.contains("--dpi-model"))doc["extensions"]["dpi_model"]=dpi_model::declaration(doc,cfg.at("--dpi-model"));
    if(cfg.contains("--burst"))burst::configure(doc,cfg.at("--burst"));
    (void)aux_ir::port_ids(doc);
}
// No probe write is necessary. Check the actual create-only path rules and
// the parent directory's ability to create a child directory; the transaction
// is still authoritative about permission changes when publishing.
J import_output(const fs::path& output) {
    J result={{"path",sv::utf8(fs::absolute(output).lexically_normal())},
              {"status","blocked"},{"reason",""}};
    try {
        ProjectTree tree(output);
        result["path"]=sv::utf8(tree.root());
        const auto& parent=tree.root().parent_path();
        if(tree.exists())throw std::runtime_error("Output directory already exists; choose a new destination");
        if(!fs::is_directory(parent))throw std::runtime_error("Output parent does not exist; choose an existing directory");
#ifdef _WIN32
        auto handle=CreateFileW(parent.c_str(),FILE_ADD_SUBDIRECTORY|FILE_TRAVERSE,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        if(handle==INVALID_HANDLE_VALUE)throw std::runtime_error("Output parent is not writable; choose another directory");
        CloseHandle(handle);
#else
        // access() alone is insufficient for a privileged installer: root
        // may bypass a directory's declared no-write/no-search mode. Keep
        // the actual access check for identity/ACL/mount restrictions, while
        // respecting explicitly absent permissions even with DAC override.
        using Perm=fs::perms;
        constexpr auto writeBits=Perm::owner_write|Perm::group_write|Perm::others_write;
        constexpr auto searchBits=Perm::owner_exec|Perm::group_exec|Perm::others_exec;
        const auto mode=fs::status(parent).permissions();
        if(mode==Perm::unknown||(mode&writeBits)==Perm::none||(mode&searchBits)==Perm::none||
           ::access(parent.c_str(),W_OK|X_OK)!=0)
            throw std::runtime_error("Output parent is not writable; choose another directory");
#endif
        result["status"]="available";
    } catch(const std::exception& e){result["reason"]=e.what();}
    return result;
}
struct ImportReview {
    Inputs input;
    J report,document;
};
ImportReview review_import(const ImportRequest& req) {
    ImportReview review;
    std::vector<string> warnings;
    auto options=req.options;
    options.warn=[&](const string& line){if(std::find(warnings.begin(),warnings.end(),line)==warnings.end())warnings.push_back(line);};
    auto& input=review.input;
    input=discover(req.input,options,{},false);
    auto& report=review.report;
    report={{"schema","svut.import.v1"},{"source_order",J::array()},{"inputs",J::array()},
        {"include_dirs",J::array()},{"defines",input.options.defines},{"binding",nullptr},
        {"ready",false},{"review_digest",nullptr},{"output",import_output(req.output)}};
    std::set<fs::path> recorded;
    auto record=[&](const fs::path& path,V kind){
        if(!recorded.insert(path).second)return;
        J origin=nullptr;
        if(auto found=input.origins.find(path);found!=input.origins.end())
            origin={{"file",sv::utf8(found->second.file)},{"line",found->second.line}};
        report["inputs"].push_back({{"path",sv::utf8(path)},{"kind",kind},{"sha256",input.fingerprints.at(path)},{"origin",origin}});
    };
    for(const auto& path:input.sources){report["source_order"].push_back(sv::utf8(path));record(path,"rtl");}
    for(const auto& path:input.lists)record(path,"filelist");
    for(const auto& path:input.headers)record(path,"header");
    for(const auto& path:input.options.include_dirs)report["include_dirs"].push_back(sv::utf8(path));
    auto candidate_options=input.options;
    candidate_options.dependency=[&](const fs::path& path){
        auto p=fs::weakly_canonical(fs::absolute(path));
        if(auto it=input.fingerprints.find(p);it==input.fingerprints.end()||sha256_file(p)!=it->second)
            throw std::runtime_error("Input changed during import review: "+sv::utf8(p));
    };
    auto modules=module_candidates(input.sources,candidate_options);
    J rows=J::array(),roots=J::array();
    bool explicit_module=false;
    for(const auto& module:modules){
        J row={{"module",module.name},{"path",sv::utf8(module.source)},
            {"referenced",module.referenced},{"reason",module.referenced?"Recognized instance reference in ordered RTL":"No recognized instance reference in ordered RTL"}};
        rows.push_back(row);
        if(!module.referenced)roots.push_back(row);
        explicit_module|=module.name==req.options.top_module;
    }
    if(roots.empty())roots=rows; // cyclic/unsupported relationship: must ask
    // Never let source filename override actual multiple possible roots.
    const auto selected=!req.options.top_module.empty()?req.options.top_module:
        roots.size()==1 && !roots.front().at("referenced").get<bool>()?roots.front().at("module").get<string>():string{};
    if(!req.options.top_module.empty()&&!explicit_module)throw std::invalid_argument("Requested top module not found: "+selected);
    const bool explicit_top=!req.options.top_module.empty();
    report["top"]={{"status",explicit_top?"confirmed":selected.empty()?"ambiguous":"suggested"},
                   {"selected",selected.empty()?J(nullptr):J(selected)},
                   {"requires_confirmation",selected.empty()},{"candidates",roots},{"modules",rows},
                   {"reason",explicit_top?"Explicit module selection":selected.empty()?"Choose the intended top module; static inventory is ambiguous":"Unique statically unreferenced module; not simulator elaboration"}};
    auto finish=[&]{
        input.verify();
        report["warnings"]=warnings;
        // The callback captures local warnings; do not return a dangling observer.
        input.options.warn={};
    };
    if(selected.empty()){finish();return review;}
    input.options.top_module=selected;
    const auto tentative=elaborate(input,req.edge,req.parameters);
    J choices=J::object();
    if(!req.options.clk_override.empty())choices["clock"]={{"port",req.options.clk_override},{"edge",req.edge}};
    if(!req.options.rst_override.empty()){
        choices["reset"]={{"port",req.options.rst_override}};
        if(!req.options.rst_pol_override.empty())choices["reset"]["polarity"]=req.options.rst_pol_override;
    }
    auto binding=inspect_bindings(tentative,choices);
    // Apply an explicit edge/polarity to the uniquely inferred signal only;
    // changing the edge alone must never choose an ambiguous signal.
    auto option=[&](V key,V field,const string& v,bool explicit_value){
        auto& entry=binding[string(key)];
        if(explicit_value&&!entry.at("selected").is_null()){
            auto& pin=entry["selected"];pin[string(field)]=v;pin[string(field)+"_source"]="user";
            for(auto& candidate:entry["candidates"])if(candidate["port"]==pin["port"])candidate=pin;
        }
    };
    option("clock","edge",req.edge,req.edge_explicit);
    option("reset","polarity",req.options.rst_pol_override,!req.options.rst_pol_override.empty());
    report["binding"]=binding;
    if(binding["clock"].at("requires_confirmation")==true||binding["reset"].at("requires_confirmation")==true){
        warnings.push_back("Choose an explicit clock/reset port before creation.");finish();return review;
    }
    // Match the displayed binding exactly, rather than the parser's legacy
    // first-match timing preference. Absent real candidates remain virtual
    // (and are explicitly not claimed to have physical timing verification).
    for(auto timing:{"clock","reset"}){
        const auto& pin=binding[timing]["selected"];
        auto& override_pin=V(timing)=="clock"?input.options.clk_override:input.options.rst_override;
        if(!pin.is_null()){
            override_pin=pin["port"].get<string>();
            if(V(timing)=="reset")input.options.rst_pol_override=pin["polarity"].get<string>();
        } else {
            warnings.push_back(string("No real ")+timing+" candidate; testbench-only timing, inspect the DUT before verification.");
        }
    }
    const auto dut=elaborate(input,req.edge,req.parameters);
    report["effective"]={{"module",dut.module_name},{"clock",dut.clk_name},{"clock_virtual",!dut.has_clk_port},
        {"edge",dut.clk_edge},{"reset",dut.rst_name},{"reset_virtual",!dut.has_rst_port},{"polarity",dut.rst_pol}};
    auto advanced=read_advanced(req);
    try {
        auto doc=declare(input,dut,project_nonce(),req.input,req.parameters);
        configure_import(doc,advanced.docs);
        supported_widths(doc);
        // Re-elaboration validates actual parameter widths and auxiliary
        // ownership before a token is issued. Keep the observed pins visible
        // even when canonical generation rejects an unsupported width.
        (void)from_definition(doc,input);
        review.document=std::move(doc);
    } catch(const std::exception& e) {
        report["blocked_reason"]=e.what();
        warnings.push_back(e.what());
        finish();
        return review;
    }
    finish();
    if(report["output"]["status"]!="available")return review;
    report["ready"]=true;
    J proof={{"report",report},{"requested",{{"top",req.options.top_module},{"clock",req.options.clk_override},
        {"reset",req.options.rst_override},{"polarity",req.options.rst_pol_override},{"edge",req.edge},
        {"edge_explicit",req.edge_explicit},{"parameters",req.parameters}}},{"auxiliary_sha256",advanced.hashes}};
    report["review_digest"]=sha256(proof.dump());
    return review;
}
J create_definition(const std::vector<string>& args){
    auto req=import_request(args);
    if(req.accepted.empty()){
        // Legacy CLI: explicit top for multiple sources and accepted historical
        // parser defaults; no inferred review token is silently manufactured.
        auto input=discover(req.input,req.options);
        auto dut=elaborate(input,req.edge,req.parameters);
        auto doc=declare(input,dut,project_nonce(),req.input,req.parameters);
        configure_import(doc,read_advanced(req).docs);
        return generate_definition(std::move(doc),input,req.output);
    }
    auto check=[&](const ImportReview& current){
        if(!current.report.at("ready").get<bool>()||current.report.at("review_digest")!=req.accepted) {
            string why=current.report.value("blocked_reason",current.report["output"].value("reason",""));
            if(!why.empty())why+="; ";
            throw std::runtime_error("Import review is stale or incomplete; "+why+"recheck inputs, timing choices and output before creating");
        }
    };
    auto reviewed=review_import(req);check(reviewed);
    return generate_definition(std::move(reviewed.document),reviewed.input,req.output,[&]{
        // Fresh expansion catches shadowed includes/filelist targets as well
        // as ordinary byte drift and destination permission/identity changes.
        check(review_import(req));
    });
}
int generate_from_file(const fs::path& source,const fs::path& output){
    auto doc=load_file(source);const auto& dut=doc.at("dut");
    if(!dut.contains("input_path")||!dut.contains("source_order"))fail(sv::utf8(source),"/dut","migrated legacy input lacks a complete generation declaration");
    Inputs input;input.options.defines=dut.at("defines").get<std::vector<string>>();
    for(const auto& dir:dut.at("include_dirs"))input.options.include_dirs.push_back(sv::path_from_utf8(dir.get<string>()));
    auto sources=J::array();auto owners=J::object();std::map<string,fs::path> paths;
    J pristine=J::object();
    if(fs::is_regular_file(source.parent_path()/state_file))
        pristine=parse(content(source.parent_path()/state_file),state_file).at("files");
    for(const auto& s:doc.at("sources")){
        const auto id=s.at("id").get<string>();const auto& owner=doc.at("ownership").at(id);
        if(owner.at("kind")!="external"){
            if(owner.at("kind")!="managed")fail(sv::utf8(source),"/ownership/"+id,"cannot discard user-owned content");
            auto file=source.parent_path()/sv::path_from_utf8(s.at("path").get<string>());
            if(!fs::is_regular_file(file)||sha256_file(file)!=s.at("sha256").get<string>())
                fail(sv::utf8(source),"/sources/"+id,"managed file changed; review instead of regeneration");
            // IR metadata alone cannot grant permission to discard user
            // regions or edits. Only exact pristine managed generation can
            // be reconstructed in a new project.
            if(!pristine.contains(s.at("path").get<string>())||pristine.at(s.at("path").get<string>())!=s.at("sha256"))
                fail(sv::utf8(source),"/sources/"+id,"source differs from pristine generation; preserve via in-place review");
            continue;
        }
        auto path=source.parent_path()/sv::path_from_utf8(s.at("path").get<string>());
        if(!s.at("sha256").is_string())fail(sv::utf8(source),"/sources/"+id,"unavailable external source");
        input.fingerprints[path]=s.at("sha256").get<string>();paths[id]=path;sources.push_back(s);owners[id]=owner;
    }
    for(const auto& id:dut.at("source_order"))input.sources.push_back(paths.at(id.get<string>()));
    input.verify();for(auto& row:doc["assertions"])if(sva::managed(row))row.erase("source_id");
    auto& ext=doc["extensions"];
    if(ext.contains("control_plane"))ext["control_plane"].erase("source_id");
    if(ext.contains("p10_responders"))for(auto& r:ext["p10_responders"]["responders"])r.erase("source_id");
    if(ext.contains("p07_multiclock"))ext["p07_multiclock"].erase("source_id");
    if(ext.contains("axi_write_burst"))ext["axi_write_burst"].erase("source_id");
    doc["sources"]=std::move(sources);doc["ownership"]=std::move(owners);std::cout<<generate_definition(std::move(doc),input,output).dump(2)<<"\n";return 0;
}

// Copy only named, protected regions. Every byte outside those regions must
// reconstruct the checked-in pristine render; no force/opaque overwrite.
string sva_overlay(const string& path,V body,V target){
    std::map<string,V> bodies;for(auto& r:regions(path,body))bodies.emplace(r.name,body.substr(r.begin,r.end-r.begin));
    const auto list=regions(path,target);if(list.size()!=bodies.size())fail(filename,path,"protected region inventory changed");
    string result;size_t at=0;
    for(auto& r:list){
        if(!bodies.contains(r.name))fail(filename,path,"missing protected region "+r.name);
        result+=target.substr(at,r.begin-at);result+=bodies.at(r.name);at=r.end;
    }
    result+=target.substr(at);return result;
}
string sva_endings(V pristine,V actual){
    if(actual.find("\r\n")==V::npos)return string(pristine);
    for(size_t i=0;i<actual.size();++i)
        if((actual[i]=='\n'&&(i==0||actual[i-1]!='\r'))||(actual[i]=='\r'&&(i+1==actual.size()||actual[i+1]!='\n')))
            fail(filename,"/sources","mixed line endings in assertion-managed files");
    string out;for(char c:pristine){if(c=='\n')out+='\r';out+=c;}return out;
}
ManagedChecksPlan plan_managed_checks_impl(ProjectTree& tree,V config_bytes,V provenance,bool scenario_coverage){
    auto raw=tree.bytes(filename),state_bytes=tree.bytes(state_file);
    if(!raw||!state_bytes)fail(filename,"/","managed project and pristine state required");
    auto old=parse(*raw,filename);validate(old,filename);validate_state(*state_bytes);
    auto state=parse(*state_bytes,state_file);
    const auto& definition=old.at("dut");
    if(!definition.contains("input_path")||!definition.contains("source_order"))
        fail(filename,"/dut","migrated opaque project must first obtain a complete IR generation declaration");
    Inputs input;input.options.defines=definition.at("defines").get<std::vector<string>>();
    for(const auto& d:definition.at("include_dirs"))input.options.include_dirs.push_back(sv::path_from_utf8(d.get<string>()));
    std::map<string,fs::path> paths;
    for(auto& row:old.at("sources")){
        const auto id=row.at("id").get<string>();
        if(old.at("ownership").at(id).at("kind")!="external")continue;
        if(!row.at("sha256").is_string())fail(filename,"/sources","unavailable external source");
        const auto p=tree.root()/sv::path_from_utf8(row.at("path").get<string>());
        input.fingerprints[p]=row.at("sha256").get<string>();paths[id]=p;
    }
    for(auto& id:definition.at("source_order"))input.sources.push_back(paths.at(id.get<string>()));
    input.verify();auto old_dut=from_definition(old,input);
    auto next=old;
    if(scenario_coverage){
        next["extensions"].erase("scenario_coverage");
        coverage::configure(next,parse(config_bytes,provenance));coverage::describe(next);
    }else{sva::configure(next,parse(config_bytes,provenance));sva::describe(next);}
    auto next_dut=from_definition(next,input);
    auto old_files=render_templates(old_dut,build_context(old_dut,state.at("created").get<string>()));
    auto next_files=render_templates(next_dut,build_context(next_dut,state.at("created").get<string>()));
    auto checked=old;
    J images=J::array();
    auto paths_to_review=scenario_coverage?std::vector<string>{"tb/env/dut_txn.sv","tb/env/dut_monitor.sv","tb/env/dut_scb.sv","tb/env/dut_stim_lib.sv"}:
        std::vector<string>{"tb/sva/dut_sva.sv","tb/env/dut_pkg.sv","tb/tb_top.sv"};
    if(scenario_coverage&&old_files.contains("tb/env/dut_scenario_events.svh"))
        paths_to_review.push_back("tb/env/dut_scenario_events.svh");
    for(const string& path:paths_to_review){
        const auto base=sha256(old_files.at(path));
        if(state.at("files").value(path,string{})!=base)
            fail(filename,"/sources","current generator cannot reconstruct pristine "+path+"; upgrade/review source first");
        auto it=std::find_if(next["sources"].begin(),next["sources"].end(),[&](auto& row){return row.at("path")==path;});
        if(it==next["sources"].end())fail(filename,"/sources","missing managed "+path);
        const auto id=it->at("id").get<string>();
        auto& owner=next["ownership"][id];
        if(owner.at("kind")!="managed")fail(filename,"/ownership/"+id,"explicit user-owned file cannot be replaced");
        auto actual=tree.bytes(path);if(!actual)fail(filename,"/sources","missing "+path);
        if(sva_overlay(path,*actual,sva_endings(old_files.at(path),*actual))!=*actual)
            fail(filename,"/sources","non-region edits conflict with managed regeneration: "+path);
        auto merged=sva_overlay(path,*actual,sva_endings(next_files.at(path),*actual));
        for(auto& row:checked["sources"])if(row.at("id")==id)row["sha256"]=sha256(*actual);
        (*it)["sha256"]=sha256(merged);owner["regions"]=J::array();
        for(auto& r:regions(path,merged))owner["regions"].push_back({{"name",r.name},{"kind","user_owned"},
            {"sha256",sha256(V(merged).substr(r.begin,r.end-r.begin))}});
        if(aux_ir::protected_path(next,path))owner["auxiliary_skeleton_sha256"]=aux_ir::skeleton(path,merged);
        state["files"][path]=sha256(next_files.at(path));
        if(merged!=*actual){
            images.push_back({{"path",path},{"before",sha256(*actual)},{"after",sha256(merged)}});
            tree.set(path,std::move(merged));
        }
    }
    // The narrowly reviewed protected regions above may change. Other
    // external/generated/user-owned bytes remain exact captured inputs.
    check_editor_sources(tree,checked,false);
    next["dut"]["compile_identity"]=compile_identity(next);validate(next,filename);
    const auto next_state=state.dump(2)+"\n",next_raw=next.dump(2)+"\n";
    if(state!=parse(*state_bytes,state_file))tree.set(state_file,next_state);
    if(next!=old)tree.set(filename,next_raw);
    const auto digest=sha256(J::array({sha256(*raw),sha256(*state_bytes),sha256(config_bytes),checked,next,images}).dump());
    input.verify();tree.verify();
    std::ostringstream diff;preview(tree,diff);
    return {std::move(next),std::move(images),digest,diff.str()};
}

int configure_managed_checks(const std::vector<string>& args,bool scenario_coverage=false){
    if(args.size()!=4&&(args.size()!=6||args[4]!="--accept"))
        throw std::invalid_argument(scenario_coverage?"Usage: svut project-ir scenario-coverage PROJECT PLAN.json [--accept DIGEST]":"Usage: svut project-ir assertions PROJECT CONFIG.json [--accept DIGEST]");
    auto root=sv::path_from_utf8(args[2]),config=sv::path_from_utf8(args[3]);
    const auto config_bytes=content(config);ProjectTree tree(root);
    auto review=plan_managed_checks_impl(tree,config_bytes,sv::utf8(config),scenario_coverage);
    if(args.size()==6){
        if(args[5]!=review.review_digest)fail(filename,"/","stale managed declaration preview fingerprint; review again");
        tree.verify();if(!tree.changes().empty())tree.commit();
    }
    std::cout<<J({{"review_digest",review.review_digest},{"committed",args.size()==6},{"document",review.document},{"files",review.files},{"diff",review.diff}}).dump(2)<<"\n";return 0;
}

// Review opt-in physical ownership and model changes without discarding
// any previously accepted user-owned region. Every old generated artifact
// is checked against its exact previous render; new files are create-only.
int configure_advanced(const std::vector<string>& args,bool multi){
    if(args.size()!=4&&(args.size()!=6||args[4]!="--accept"))
        throw std::invalid_argument("Usage: svut project-ir "+string(multi?"multiclock":"dpi-model")+" PROJECT CONFIG.json [--accept DIGEST]");
    auto root=sv::path_from_utf8(args[2]),config=sv::path_from_utf8(args[3]);
    const auto config_bytes=content(config);
    ProjectTree tree(root);auto raw=tree.bytes(filename),state_bytes=tree.bytes(state_file);
    if(!raw||!state_bytes)fail(filename,"/","managed project and pristine state required");
    auto old=parse(*raw,filename);validate(old,filename);validate_state(*state_bytes);
    auto state=parse(*state_bytes,state_file);
    const auto& definition=old.at("dut");
    if(!definition.contains("input_path")||!definition.contains("source_order"))
        fail(filename,"/dut","migrated opaque project must first obtain complete reviewed generation declaration");
    Inputs input;input.options.defines=definition.at("defines").get<std::vector<string>>();
    for(const auto& d:definition.at("include_dirs"))input.options.include_dirs.push_back(sv::path_from_utf8(d.get<string>()));
    std::map<string,fs::path> paths;
    for(const auto& row:old.at("sources")){
        auto id=row.at("id").get<string>();
        if(old.at("ownership").at(id).at("kind")!="external")continue;
        if(!row.at("sha256").is_string())fail(filename,"/sources","unavailable external source");
        auto p=tree.root()/sv::path_from_utf8(row.at("path").get<string>());
        input.fingerprints[p]=row.at("sha256").get<string>();paths[id]=p;
    }
    for(const auto& id:definition.at("source_order"))input.sources.push_back(paths.at(id.get<string>()));
    input.verify();
    auto old_dut=from_definition(old,input);
    auto next=old;
    if(multi)multiclock::configure(next,parse(config_bytes,sv::utf8(config)));
    else next["extensions"]["dpi_model"]=dpi_model::declaration(next,parse(config_bytes,sv::utf8(config)));
    auto next_dut=from_definition(next,input);
    auto old_files=render_templates(old_dut,build_context(old_dut,state.at("created").get<string>()));
    auto next_files=render_templates(next_dut,build_context(next_dut,state.at("created").get<string>()));
    auto checked=old;
    J images=J::array();
    // Verify exact pristine bytes outside declared regions. Reconstruct
    // user-region digests even on unchanged generated files; this permits
    // a reviewed configuration phase edit with a real customized RM.
    for(const auto& [path,original]:old_files){
        if(!next_files.contains(path))fail(filename,"/sources","advanced opt-in cannot delete an existing generated source: "+path);
        auto actual=tree.bytes(path);
        if(!actual)fail(filename,"/sources","missing "+path);
        auto it=std::find_if(next["sources"].begin(),next["sources"].end(),[&](const J& row){return row.at("path")==path;});
        if(it==next["sources"].end())fail(filename,"/sources","missing managed "+path);
        const auto id=it->at("id").get<string>();
        auto& owner=next["ownership"][id];
        if(owner.at("kind")!="managed"){
            if(next_files.at(path)!=original||J(sha256(*actual))!=it->at("sha256"))
                fail(filename,"/ownership/"+id,"explicit user source requires independent migration review");
            continue;
        }
        if(state.at("files").value(path,string{})!=sha256(original))
            fail(filename,"/sources","current generator cannot reconstruct pristine "+path+"; upgrade/review first");
        const auto pristine=sva_endings(original,*actual), desired=sva_endings(next_files.at(path),*actual);
        const bool sv=path.ends_with(".sv")||path.ends_with(".svh");
        string merged;
        if(sv){
            if(sva_overlay(path,*actual,pristine)!=*actual)
                fail(filename,"/sources","unreviewed non-region edit conflicts with advanced regeneration: "+path);
            std::map<string,string> body;
            for(const auto& region:regions(path,*actual))body.emplace(region.name,actual->substr(region.begin,region.end-region.begin));
            const auto slots=regions(path,desired);size_t at=0;
            for(const auto& slot:slots){
                merged+=desired.substr(at,slot.begin-at);
                if(auto found=body.find(slot.name);found!=body.end()){merged+=found->second;body.erase(found);}
                else merged+=desired.substr(slot.begin,slot.end-slot.begin);
                at=slot.end;
            }
            if(!body.empty())fail(filename,"/sources","regeneration would discard a named user region: "+path);
            merged+=desired.substr(at);
        }else{
            if(*actual!=pristine)fail(filename,"/sources","unreviewed generated edit conflicts: "+path);
            merged=desired;
        }
        for(auto& row:checked["sources"])if(row.at("id")==id)row["sha256"]=sha256(*actual);
        (*it)["sha256"]=sha256(merged);owner["regions"]=J::array();
        if(sv)for(const auto& r:regions(path,merged))owner["regions"].push_back({{"name",r.name},{"kind","user_owned"},{"sha256",sha256(V(merged).substr(r.begin,r.end-r.begin))}});
        if(aux_ir::protected_path(next,path))owner["auxiliary_skeleton_sha256"]=aux_ir::skeleton(path,merged);
        state["files"][path]=sha256(next_files.at(path));
        if(merged!=*actual){images.push_back({{"path",path},{"before",sha256(*actual)},{"after",sha256(merged)}});tree.set(path,merged);}
    }
    // All unchanged project/RTL sources are still bound to the exact
    // reviewed preimage; ProjectTree tracks before-images, not staged bytes.
    check_editor_sources(tree,checked,false);
    const auto project=next.at("project_id").get<string>();
    for(const auto& [path,bytes]:next_files)if(!old_files.contains(path)){
        if(tree.bytes(path))fail(filename,"/sources","new generated path already exists: "+path);
        const auto id=identity(project,"source",path);J rs=J::array();
        if(path.ends_with(".sv")||path.ends_with(".svh"))for(const auto& r:regions(path,bytes))
            rs.push_back({{"name",r.name},{"kind","user_owned"},{"sha256",sha256(V(bytes).substr(r.begin,r.end-r.begin))}});
        next["sources"].push_back({{"id",id},{"kind","project_file"},{"path",path},{"sha256",sha256(bytes)}});
        next["ownership"][id]={{"kind","managed"},{"opaque",false},{"regions",rs}};
        if(aux_ir::protected_path(next,path))next["ownership"][id]["auxiliary_skeleton_sha256"]=aux_ir::skeleton(path,bytes);
        state["files"][path]=sha256(bytes);images.push_back({{"path",path},{"before",nullptr},{"after",sha256(bytes)}});tree.set(path,bytes);
    }
    // New auxiliary port ownership changes only auto-derived builtins;
    // explicit SVA declarations and handwritten/opaque definitions survive.
    if(multi){
        J generated=next;
        for(auto key:{"obligations","assertions","coverage"})generated[key]=J::array();
        builtins(generated);
        elastic::describe(generated);
        // P07 changes only passive ownership/observations. The primary
        // physical ACCEPT obligation must remain byte-for-byte identical.
        if(generated.at("obligations")!=old.at("obligations"))
            fail(filename,"/obligations","passive observation cannot change the primary P08 obligation");
        for(auto key:{"assertions","coverage"}){
            J kept=J::array();
            for(const auto& entry:next.at(key))
                if(!entry.value("derived",false)||(V(key)=="assertions"&&sva::managed(entry)))kept.push_back(entry);
            for(const auto& entry:generated.at(key))if(entry.value("derived",false))kept.push_back(entry);
            next[key]=std::move(kept);
        }
        multiclock::describe(next);
    }
    next["dut"]["compile_identity"]=compile_identity(next);validate(next,filename);
    auto next_state=state.dump(2)+"\n",next_raw=next.dump(2)+"\n";
    if(state!=parse(*state_bytes,state_file))tree.set(state_file,next_state);
    if(next!=old)tree.set(filename,next_raw);
    const auto digest=sha256(J::array({sha256(*raw),sha256(*state_bytes),sha256(config_bytes),checked,next,images}).dump());
    input.verify();if(dpi_model::enabled(next))dpi_model::verify_files(next);tree.verify();
    if(args.size()==6){
        if(args[5]!=digest)fail(filename,"/","stale advanced declaration preview fingerprint; review again");
        if(!tree.changes().empty())tree.commit();
    }
    std::ostringstream diff;preview(tree,diff);
    std::cout<<J({{"review_digest",digest},{"committed",args.size()==6},{"document",next},{"files",images},{"diff",diff.str()}}).dump(2)<<"\n";return 0;
}

} // namespace

std::string compile_fingerprint(const J& doc){return compile_identity(doc);}

ManagedChecksPlan plan_managed_checks(ProjectTree& tree,V config_bytes,V provenance,bool scenario_coverage){
    return plan_managed_checks_impl(tree,config_bytes,provenance,scenario_coverage);
}

Json parse(V text,V src){
    struct Frame{string path,key;bool array;size_t next=0;std::set<string> keys;};
    std::vector<Frame> frames;
    auto take=[&](){if(frames.empty())return string{};auto& f=frames.back();return child(f.path,f.array?std::to_string(f.next++):f.key);};
    try{
        using E=J::parse_event_t;
        return J::parse(text.begin(),text.end(),[&](int depth,E event,J& value){
            if(depth>128)fail(src,take(),"excessive nesting");
            if(event==E::object_start||event==E::array_start){auto path=take();frames.push_back({path,{},event==E::array_start,0,{}});}
            else if(event==E::key){auto& f=frames.back();f.key=value.get<string>();if(!f.keys.insert(f.key).second)fail(src,child(f.path,f.key),"duplicate JSON key");}
            else if(event==E::object_end||event==E::array_end)frames.pop_back();
            else if(event==E::value)(void)take();
            return true;
        });
    }catch(const nlohmann::json::exception& e){fail(src,"/",e.what());}
}
void validate(const J& doc,V src){
    if(!doc.is_object())fail(src,"/","expected object");
    if(string_at(doc,"schema",src,"")!="svut.project.v1")fail(src,"/schema","unsupported major version");
    if(!doc.contains("schema_minor")||!doc.at("schema_minor").is_number_unsigned())fail(src,"/schema_minor","expected nonnegative integer");
    const auto project=string_at(doc,"project_id",src,"");if(!hex(project,32))fail(src,"/project_id","expected persisted 128-bit identity");
    for(auto name:objects)if(!doc.contains(name)||!doc.at(name).is_object())fail(src,child("",name),"expected object");
    (void)string_at(doc.at("dut"),"module",src,"/dut");std::map<string,string> ids;
    for(auto name:collections){
        auto path=child("",name);if(!doc.contains(name)||!doc.at(name).is_array())fail(src,path,"expected array");
        size_t i=0;std::set<string> names;
        for(const auto& row:doc.at(name)){
            auto at=child(path,std::to_string(i++));if(!row.is_object())fail(src,at,"expected object");
            auto id=string_at(row,"id",src,at);if(!ids.emplace(id,name).second)fail(src,at+"/id","duplicate object identity "+id);
            if(row.contains("name")){auto s=string_at(row,"name",src,at);if(!names.insert(s).second)fail(src,at+"/name","duplicate name");}
            if(name==V("ports")){
                (void)string_at(row,"declaration",src,at);auto dir=string_at(row,"direction",src,at);
                if(!one_of(dir,{"input","output","inout"}))fail(src,at+"/direction","invalid direction");
                if(!row.contains("width")||!row.at("width").is_object())fail(src,at+"/width","expected width descriptor");
                const auto& w=row.at("width");auto status=string_at(w,"state",src,at+"/width");
                if(!one_of(status,{"RESOLVED","SYMBOLIC","UNRESOLVED","UNSUPPORTED"}))fail(src,at+"/width/state","invalid width state");
                if(!w.contains("bits"))fail(src,at+"/width/bits","missing width");
                if(status=="RESOLVED"||status=="SYMBOLIC"){
                    if(status=="SYMBOLIC"&&w.at("bits").is_null())continue;
                    if(!w.at("bits").is_number_unsigned()||w.at("bits")==0||w.at("bits")>1000000000)fail(src,at+"/width/bits","expected positive supported width");
                }else if(!w.at("bits").is_null())fail(src,at+"/width/bits","unknown width cannot claim a size");
            }else if(name==V("clock_domains")){
                if(!row.contains("edge")||(!row.at("edge").is_null()&&!one_of(str(row.at("edge")),{"posedge","negedge"})))fail(src,at+"/edge","invalid sampling edge");
            }else if(name==V("resets")){
                if(!row.contains("polarity")||(!row.at("polarity").is_null()&&!one_of(str(row.at("polarity")),{"low","high"})))fail(src,at+"/polarity","invalid reset polarity");
            }else if(name==V("sources")){
                (void)string_at(row,"path",src,at);
                auto kind=string_at(row,"kind",src,at);
                if(!one_of(kind,{"project_file","rtl","filelist","header"}))fail(src,at+"/kind","unknown source kind");
                if(!row.contains("sha256")||(!row.at("sha256").is_null()&&!hex(str(row.at("sha256")),64)))fail(src,at+"/sha256","invalid digest");
            }
        }
    }
    auto ref=[&](const J& row,V field,V target,V path,bool required,bool nullable){
        auto it=row.find(string(field));auto at=child(path,field);
        if(it==row.end()){if(required)fail(src,at,"missing reference");return;}
        if(it->is_null()&&nullable)return;
        auto id=str(*it);auto found=ids.find(string(id));
        if(found==ids.end()||found->second!=target)fail(src,at,"dangling or wrong-kind reference "+string(id));
    };
    if(doc.at("clock_domains").empty())fail(src,"/clock_domains","missing clock domain");
    if(doc.at("resets").empty())fail(src,"/resets","missing reset declaration");
    ref(doc.at("dut"),"source_id","sources","/dut",true,false);
    ref(doc.at("dut"),"parameter_set_id","parameter_sets","/dut",false,false);
    if(doc.at("dut").contains("source_order")) {
        const auto& order=doc.at("dut").at("source_order");
        if(!order.is_array()||order.empty())fail(src,"/dut/source_order","expected ordered nonempty RTL sources");
        std::set<string> used;
        size_t n=0;
        for(const auto& entry:order) {
            const auto at="/dut/source_order/"+std::to_string(n++);
            auto id=string(str(entry));auto found=ids.find(id);
            if(found==ids.end()||found->second!="sources")fail(src,at,"dangling source reference");
            if(!used.insert(id).second)fail(src,at,"duplicate source in compilation order");
            for(const auto& source:doc.at("sources"))if(source.at("id")==entry&&source.at("kind")!="rtl")
                fail(src,at,"compilation order must contain RTL source entries");
        }
        if(!used.contains(doc.at("dut").at("source_id").get<string>()))fail(src,"/dut/source_order","selected top source missing");
    }
    for(auto name:collections){
        size_t i=0;for(const auto& row:doc.at(name)){
            auto at=child(child("",name),std::to_string(i++));
            ref(row,"source_id","sources",at,false,false);ref(row,"port_id","ports",at,false,true);
            ref(row,"clock_id","clock_domains",at,false,false);
            ref(row,"instruction_id","instructions",at,V(name)=="scenarios",row.value("opaque",false));
            ref(row,"model_id","models",at,V(name)=="instructions",false);
            ref(row,"parameter_set_id","parameter_sets",at,false,false);ref(row,"channel_id","channels",at,false,false);ref(row,"reset_id","resets",at,false,false);
            const J* port=nullptr;
            if(row.contains("port_id")&&row.at("port_id").is_string())
                for(const auto& p:doc.at("ports"))if(p.at("id")==row.at("port_id"))port=&p;
            if(V(name)=="clock_domains"||V(name)=="resets"){
                if(!row.contains("port_id")||(!port&&!row.value("virtual",false)))
                    fail(src,at+"/port_id","explicit binding required (null only for declared TB-only controls)");
                if(port&&row.value("virtual",false))
                    fail(src,at+"/port_id","virtual control cannot bind a physical input");
            }
            if((V(name)=="clock_domains"||V(name)=="resets")&&port) {
                if(port->at("direction")!="input"||port->at("width").at("bits")!=1||port->at("name")!=row.at("name"))
                    fail(src,at+"/port_id","clock/reset binding must name a scalar input");
            }
            for(const auto& [field,target]:std::map<string,string>{{"instruction_ids","instructions"},{"port_ids","ports"}}){
                if(!row.contains(field))continue;
                const auto& entries=row.at(field);
                if(!entries.is_array())fail(src,child(at,field),"expected reference list");
                std::set<string> found;
                size_t i=0;
                for(const auto& entry:entries){
                    auto id=string(str(entry));auto it=ids.find(id);
                    const auto p=child(child(at,field),std::to_string(i++));
                    if(it==ids.end()||it->second!=target)fail(src,p,"dangling or wrong-kind reference");
                    if(!found.insert(id).second)fail(src,p,"duplicate reference");
                }
            }
            if(row.contains("mask")) {
                const auto mask=str(row.at("mask"));
                if(!port||port->at("width").at("bits").is_null())fail(src,at+"/mask","mask is not tied to a resolved-width port");
                const auto bits=port->at("width").at("bits").get<std::uint64_t>();
                V digits=mask;
                if(!digits.starts_with("0b"))fail(src,at+"/mask","expected exact binary mask with 0b prefix");
                digits.remove_prefix(2);
                if(digits.empty()||digits.size()>bits||digits.find_first_not_of("01")!=V::npos)
                    fail(src,at+"/mask","invalid or out-of-width mask");
            }
            if(V(name)=="parameter_sets") {
                if(!row.contains("values")||!row.at("values").is_object())fail(src,at+"/values","expected parameter map");
                for(const auto& [key,value]:row.at("values").items()) {
                    const auto& params=doc.at("parameters");
                    const auto p=child(at+"/values",key);
                    if(!params.contains(key)||params.at(key).value("kind","")=="localparam")
                        fail(src,p,"unknown or local parameter override");
                    if(!value.is_string()&&!value.is_number_integer())fail(src,p,"invalid parameter value");
                }
            }
        }
    }
    for(const auto& [id,owner]:doc.at("ownership").items()){
        auto at=child("/ownership",id);auto found=ids.find(id);
        if(found==ids.end()||found->second!="sources")fail(src,at,"unknown owned source");
        auto kind=string_at(owner,"kind",src,at);if(!one_of(kind,{"managed","user_owned","external"}))fail(src,at+"/kind","invalid ownership");
        if(!owner.contains("regions")||!owner.at("regions").is_array())fail(src,at+"/regions","expected array");
        size_t i=0;std::set<string> names;
        for(const auto& region:owner.at("regions")){
            auto p=child(at+"/regions",std::to_string(i++));
            if(!names.insert(string_at(region,"name",src,p)).second)fail(src,p+"/name","duplicate region");
            if(string_at(region,"kind",src,p)!="user_owned"||!hex(string_at(region,"sha256",src,p),64))fail(src,p,"invalid protected user region");
        }
    }
    output_beats::validate(doc,src);
    elastic::validate(doc,src);
    sva::validate(doc,src);
    csr::validate(doc,src);
    responders::validate(doc,src);
    coverage::validate(doc,src);
    multiclock::validate(doc,src);
    dpi_model::validate(doc,src);
    burst::validate(doc,src);
    auto aux=aux_ir::port_ids(doc);
    for(const auto& row:doc.at("assertions"))
        if(row.contains("port_id")&&row.at("port_id").is_string()&&aux.contains(row.at("port_id").get<string>()))
            fail(src,"/assertions","primary assertion may not monitor auxiliary owned port");
    // Complete generated canonical declarations must reference their managed
    // adapter source. Config-only declarations remain private to create.
    const auto& ext=doc.at("extensions");
    auto owned_adapter=[&](const J& row,V path){
        auto id=string_at(row,"source_id",src,"/extensions");
        auto it=std::find_if(doc.at("sources").begin(),doc.at("sources").end(),[&](const J& s){return s.at("id")==id;});
        if(it==doc.at("sources").end()||it->at("path")!=J(string(path))||doc.at("ownership").at(id).at("kind")!="managed")
            fail(src,"/extensions","missing authoritative managed auxiliary source");
    };
    if(ext.contains("control_plane"))owned_adapter(ext.at("control_plane"),"tb/env/dut_csr_agent.sv");
    if(ext.contains("p07_multiclock"))owned_adapter(ext.at("p07_multiclock"),"tb/observation/svut_multiclock.sv");
    if(ext.contains("axi_write_burst"))owned_adapter(ext.at("axi_write_burst"),"tb/env/dut_monitor.sv");
    if(dpi_model::enabled(doc)){
        for(auto path:{"sim/svut_dpi_bridge.cpp","sim/svut_dpi_model_abi.h","sim/svut_dpi_sha256.h","sim/Makefile"}){
            auto it=std::find_if(doc.at("sources").begin(),doc.at("sources").end(),[&](const auto& s){return s.at("path")==path;});
            if(it==doc.at("sources").end()||doc.at("ownership").at(it->at("id").get<string>()).at("kind")!="managed")
                fail(src,"/extensions/dpi_model","missing authoritative managed F09 source");
        }
    }
    if(ext.contains("p10_responders"))for(const auto& r:ext.at("p10_responders").at("responders"))
        owned_adapter(r,"tb/peripheral/svut_responders.sv");
    // Generated binding sources are not ordinary opaque user files. A
    // canonical adapter project cannot shed protection by changing ownership.
    if(aux_ir::active(doc)){
        std::set<string> protected_seen;
        for(const auto& row:doc.at("sources")){
            const auto path=row.at("path").get<string>(),id=row.at("id").get<string>();
            if(!aux_ir::protected_path(doc,path))continue;
            const auto& owner=doc.at("ownership").at(id);
            if(owner.at("kind")!="managed"||owner.value("opaque",true)||
               !hex(owner.value("auxiliary_skeleton_sha256",string{}),64))
                fail(src,"/ownership/"+id,"auxiliary integration requires a protected managed skeleton");
            protected_seen.insert(path);
        }
        for(auto path:{"tb/tb.f","tb/tb_top.sv","tb/env/dut_if.sv","tb/env/dut_pkg.sv","tb/env/dut_driver.sv",
                       "tb/env/dut_txn.sv","tb/env/dut_monitor.sv","tb/env/dut_env.sv","tb/env/dut_protocol.sv",
                       "tb/env/dut_rm.sv","tb/env/dut_scb.sv","tb/tests/base_test.sv","tb/tests/dut_test_mgr.sv","tb/tests/tc_sanity.sv"})
            if(!protected_seen.contains(path))fail(src,"/sources","missing protected auxiliary integration source");
    }
    std::size_t source_index=0;
    std::set<string> declared_paths;
    for(const auto& row:doc.at("sources")) {
        const auto id=row.at("id").get<string>();
        const auto at="/sources/"+std::to_string(source_index++);
        if(!doc.at("ownership").contains(id))fail(src,"/ownership","unclassified source");
        const auto kind=doc.at("ownership").at(id).at("kind");
        auto canonical=sv::utf8(sv::path_from_utf8(row.at("path").get<string>()).lexically_normal());
#ifdef _WIN32
        for(char& c:canonical)if(c>='A'&&c<='Z')c+=32;
#endif
        if(!declared_paths.insert(canonical).second)
            fail(src,at+"/path","duplicate source path or conflicting ownership");
        if(kind!="external") {
            const auto path=sv::path_from_utf8(row.at("path").get<string>());
            if(path.is_absolute()||path.has_root_name()||path.empty())fail(src,at+"/path","owned source must be project-relative");
            for(const auto& part:path)if(part==".."||part==".")fail(src,at+"/path","noncanonical owned source");
            if(!row.at("sha256").is_string())fail(src,at+"/sha256","owned source requires byte digest");
        }
    }
}
J load_file(const fs::path& path){auto src=sv::utf8(path);auto j=parse(content(path),src);validate(j,src);return j;}
J load(const fs::path& root){return load_file(root/filename);}
Migration plan_migration(ProjectTree& tree,V accepted){
    auto raw=tree.bytes(filename);auto sep=accepted.find(':');
    auto project=raw?string{}:accepted.empty()?project_nonce():string(accepted.substr(0,sep));
    if(!raw&&!hex(project,32))fail(filename,"/project_id","invalid review identity");
    J doc;
    if(raw){doc=parse(*raw,filename);validate(doc,filename);project=doc.at("project_id").get<string>();}
    else doc=create_document(tree,project);
    const string digest=project+":"+sha256(doc.dump());
    if(!accepted.empty()&&accepted!=digest)fail(filename,"/","stale preview fingerprint; review source changes");
    if(!raw){
        check_editor_sources(tree,doc,false);
        tree.set(filename,doc.dump(2)+"\n");
    }
    tree.verify();
    return {std::move(doc),digest};
}
Json rebuild_variant(const fs::path& base,const fs::path& destination,
                     const std::map<string,string>& overrides,const string& variant_id){
    ProjectTree original(base);auto raw=original.bytes(filename),state=original.bytes(state_file);
    if(!raw||!state||!hex(variant_id,32))fail(filename,"/","reviewed project and private variant identity required");
    auto old=parse(*raw,filename);validate(old,filename);check_editor_sources(original,old,false);
    if(old.at("dut").at("compile_identity")!=compile_identity(old))fail(filename,"/dut","stale trusted compile identity");
    if(old.at("schema_minor")!=0||old.at("extensions").contains("legacy"))
        fail(filename,"/","opaque or migrated project requires explicit reviewed parameter migration");
    for(auto key:{"instructions","scenarios","models"})if(!old.at(key).empty())
        fail(filename,child("",key),"configured project requires a reviewed parameter-aware recipe; no declaration discarded");
    if(old.at("extensions").value("managed_sampling",J(""))!=J("")||
       !old.at("extensions").value("managed_stimulus",J::array()).empty())
        fail(filename,"/extensions","nonempty sampling/stimulus requires explicit reviewed parameter migration");
    // No force-rebuilding altered RM, assertions, protocol, Makefile or user
    // regions. Existing source remains untouched; such configurations are a
    // visible BLOCKED matrix group, not a silent replacement by defaults.
    const auto pristine=parse(*state,state_file).at("files");
    Inputs input;const auto& d=old.at("dut");
    if(!d.contains("input_path")||!d.contains("source_order"))
        fail(filename,"/dut","complete source graph required");
    input.options.top_module=d.at("module").get<string>();
    input.options.defines=d.at("defines").get<std::vector<string>>();
    for(const auto& dir:d.at("include_dirs"))input.options.include_dirs.push_back(sv::path_from_utf8(dir.get<string>()));
    const auto& clock=old.at("clock_domains").at(0);const auto& reset=old.at("resets").at(0);
    if(!clock.at("port_id").is_null())input.options.clk_override=clock.at("name").get<string>();
    if(!reset.at("port_id").is_null())input.options.rst_override=reset.at("name").get<string>();
    input.options.rst_pol_override=reset.at("polarity").get<string>();
    std::map<string,fs::path> paths;
    for(const auto& item:old.at("sources")){
        const auto id=item.at("id").get<string>(),path=item.at("path").get<string>();
        const auto& owner=old.at("ownership").at(id);
        if(owner.at("kind")!="external"){
            if(owner.at("kind")!="managed"||owner.value("opaque",true)||!pristine.contains(path)||pristine.at(path)!=item.at("sha256"))
                fail(filename,"/sources/"+id,"non-pristine managed/user source must be preserved by reviewed migration");
            continue;
        }
        if(owner.value("opaque",true)||!item.at("sha256").is_string())fail(filename,"/sources/"+id,"unresolved external source");
        auto file=fs::canonical(base/sv::path_from_utf8(path));paths[id]=file;
        input.fingerprints[file]=item.at("sha256").get<string>();
        if(item.at("kind")=="filelist")input.lists.push_back(file);
        if(item.at("kind")=="header")input.headers.push_back(file);
    }
    for(const auto& id:d.at("source_order"))input.sources.push_back(paths.at(id.get<string>()));
    input.verify();const auto selected=d.at("parameter_set_id");
    std::map<string,string> values;
    for(const auto& set:old.at("parameter_sets"))if(set.at("id")==selected)
        for(const auto& [name,value]:set.at("values").items())values[name]=param_string(value);
    for(const auto& [name,value]:overrides)values[name]=value;
    auto dut=elaborate(input,clock.at("edge").get<string>(),values);
    // Materialize all elaboration parameter values, including defaults.
    for(const auto& p:dut.params)if(!p.is_local()){
        auto n=number(p.default_val);if(!n)fail(filename,"/parameters/"+p.name,"only resolved bounded decimal parameters are supported in E07");
        values[p.name]=std::to_string(*n);
    }
    auto doc=declare(input,dut,variant_id,base/sv::path_from_utf8(d.at("input_path").get<string>()),values);
    if(elastic::enabled(old))doc["channels"].push_back(elastic::declaration(doc,elastic::presentation(old)));
    else for(const auto& c:old.at("channels"))if(c.value("mode","")!="fixed_latency"||c.value("opaque",true)||
        !c.value("instruction_ids",J::array()).empty()||c.value("input_condition",J(""))!=J(""))
        fail(filename,"/channels","nonpristine protocol cannot be discarded");
    // Rebuild typed F10 rules from the authoritative physical pin names;
    // never reuse an ID tied to the previous parameter/project identity.
    auto pin_name=[&](const J& id)->string{
        for(const auto& p:old.at("ports"))if(p.at("id")==id)return p.at("name").get<string>();
        fail(filename,"/ports","dangling typed configuration port");
    };
    J rules=J::array();for(const auto& r:old.at("assertions")){
        if(!sva::managed(r)){if(!r.value("derived",false)||r.value("opaque",true))
            fail(filename,"/assertions","opaque or custom assertion requires reviewed migration");continue;}
        J item={{"kind",r.at("kind")},{"enabled",r.at("enabled")}};
        if(r.contains("port_id"))item["port"]=pin_name(r.at("port_id"));
        for(auto key:{"value","min","max","max_cycles"})if(r.contains(key))item[key]=r.at(key);
        rules.push_back(std::move(item));
    }
    if(!rules.empty())sva::configure(doc,{{"schema","svut.sva.v1"},{"rules",rules}});
    for(auto key:{"obligations","coverage"})for(const auto& r:old.at(key))
        if(!r.value("derived",false)||r.value("opaque",true))
            fail(filename,child("",key),"custom declarative verification requires reviewed parameter migration");
    if(aux_ir::active(old))fail(filename,"/extensions","advanced physical owner requires an explicitly supported parameter-aware replay recipe; not silently dropped");
    if(coverage::enabled(old))fail(filename,"/extensions/scenario_coverage","coverage plan needs explicit parameter-version review; not silently dropped");
    (void)from_definition(doc,input);original.verify();
    if(destination.empty())return doc;
    return generate_definition(std::move(doc),input,destination);
}
namespace {
J tree_snapshot_digests(ProjectTree& tree,const J& doc){
    J snap=J::object();
    std::set<string> keys;
    for(const auto& p:tree.track_sources())keys.insert(p);
    for(const auto& k:{string(filename),string(state_file),string("ut_gui_config.json"),
                       string("svut.table.json"),string("tb/tb.f"),string("tb/tb_top.sv"),
                       string("tb/sva/dut_sva.sv"),string("tb/peripheral/svut_responders.sv"),
                       string("tb/env/dut_csr_agent.sv")})
        keys.insert(k);
    if(doc.contains("sources")&&doc.at("sources").is_array()){
        for(const auto& s:doc.at("sources")){
            if(!s.contains("path")||!s.at("path").is_string())continue;
            const auto p=s.at("path").get<string>();
            if(!p.empty()&&p[0]!='/'&&p.find("..")==string::npos)keys.insert(p);
        }
    }
    for(const auto& k:keys){
        const auto& b=tree.bytes(k);
        snap[k]=b?J(sha256(*b)):J(nullptr);
    }
    return snap;
}

void write_rollback_manifest(const fs::path& backup_dir,ProjectTree& tree,const J& doc){
    if(backup_dir.empty())return;
    J originals=J::object();
    for(const auto& [path,next]:tree.changes()){
        const auto& before=tree.bytes(path);
        originals[path]=before?J(sha256(*before)):J(nullptr);
    }
    J expected=tree_snapshot_digests(tree,doc);
    for(const auto& [path,next]:tree.changes()){
        expected[path]=next?J(sha256(*next)):J(nullptr);
    }
    J manifest={
        {"schema","svut.rollback.v1"},
        {"originals",originals},
        {"expected",expected}
    };
    const auto out_path=backup_dir/".svut_rollback.json";
    std::ofstream out(out_path,std::ios::binary|std::ios::trunc);
    if(!out)throw std::runtime_error("cannot write rollback manifest: "+sv::utf8(out_path));
    out<<manifest.dump(2)<<"\n";
}

string splice_user_regions(const string& path,const string& actual,const string& desired){
    const bool sv=path.ends_with(".sv")||path.ends_with(".svh");
    if(!sv)return desired;
    std::map<string,string> body;
    for(const auto& region:regions(path,actual))
        body.emplace(region.name,actual.substr(region.begin,region.end-region.begin));
    const auto slots=regions(path,desired);
    string merged;
    size_t at=0;
    for(const auto& slot:slots){
        merged+=desired.substr(at,slot.begin-at);
        if(auto found=body.find(slot.name);found!=body.end()){
            merged+=found->second;
            body.erase(found);
        } else {
            merged+=desired.substr(slot.begin,slot.end-slot.begin);
        }
        at=slot.end;
    }
    if(!body.empty())fail(filename,"/sources","regeneration would discard a named user region: "+path);
    merged+=desired.substr(at);
    return merged;
}

J port_id_to_name_map(const J& doc){
    J m=J::object();
    if(doc.contains("ports")&&doc.at("ports").is_array()){
        for(const auto& p:doc.at("ports"))
            if(p.contains("id")&&p.contains("name"))m[p.at("id").get<string>()]=p.at("name").get<string>();
    }
    return m;
}
} // namespace

Json auxiliary_presentation(const Json& doc){
    const auto names=port_id_to_name_map(doc);
    auto resolve=[&](const J& id)->J{
        if(id.is_string()&&names.contains(id.get<string>()))return names.at(id.get<string>());
        return id;
    };
    J out={{"control_plane",nullptr},{"p10_responders",nullptr}};
    const auto& ext=doc.value("extensions",J::object());
    if(ext.contains("control_plane")&&ext.at("control_plane").is_object()){
        J cp=ext.at("control_plane");
        cp.erase("id");cp.erase("clock_id");cp.erase("reset_id");cp.erase("source_id");
        if(cp.contains("ports")&&cp.at("ports").is_object()){
            for(auto& [k,v]:cp["ports"].items())v=resolve(v);
        }
        auto unmap_data=[&](J& arr){
            if(!arr.is_array())return;
            for(auto& row:arr){
                if(!row.is_object())continue;
                J renamed=J::object();
                for(const auto& [k,v]:row.items()){
                    const auto nk=names.contains(k)?names.at(k).get<string>():k;
                    renamed[nk]=v;
                }
                row=std::move(renamed);
            }
        };
        if(cp.contains("phases")&&cp.at("phases").is_array()){
            for(auto& ph:cp["phases"])if(ph.contains("data"))unmap_data(ph["data"]);
        }
        if(cp.contains("behavior_template")&&cp.at("behavior_template").is_object()&&
           cp["behavior_template"].contains("data")){
            unmap_data(cp["behavior_template"]["data"]);
        }
        if(cp.contains("models")&&cp.at("models").is_array()){
            for(auto& m:cp["models"]){
                if(m.contains("output"))m["output"]=resolve(m["output"]);
                if(m.contains("input"))m["input"]=resolve(m["input"]);
            }
        }
        out["control_plane"]=std::move(cp);
    }
    if(ext.contains("p10_responders")&&ext.at("p10_responders").is_object()){
        J resp=ext.at("p10_responders");
        if(resp.contains("responders")&&resp.at("responders").is_array()){
            for(auto& r:resp["responders"]){
                r.erase("id");r.erase("source_id");r.erase("clock_id");r.erase("reset_id");
                for(auto pin_key:{"req","ack","cancel","valid","ready"}){
                    if(r.contains(pin_key))r[pin_key]=resolve(r.at(pin_key));
                }
                if(r.contains("ports")&&r.at("ports").is_object()){
                    for(auto& [k,v]:r["ports"].items())v=resolve(v);
                } else if(r.contains("ports")&&r.at("ports").is_array()){
                    for(auto& sp:r["ports"])if(sp.is_object()){
                        for(auto& [k,v]:sp.items())v=resolve(v);
                    }
                }
                if(r.contains("sram_ports")&&r.at("sram_ports").is_array()){
                    for(auto& sp:r["sram_ports"])if(sp.is_object()){
                        for(auto& [k,v]:sp.items())v=resolve(v);
                    }
                }
                if(r.contains("payload")&&r.at("payload").is_array()){
                    for(auto& pv:r["payload"])pv=resolve(pv);
                }
            }
        }
        out["p10_responders"]=std::move(resp);
    }
    return out;
}

Json edit_auxiliary(const std::vector<string>& args,bool is_csr){
    const string op=is_csr?"csr":"responders";
    if(args.size()!=4&&(args.size()!=6||args[4]!="--accept"))
        throw std::invalid_argument("Usage: svut project-ir "+op+" PROJECT CONFIG.json [--accept DIGEST]");
    const auto root=sv::path_from_utf8(args[2]),config=sv::path_from_utf8(args[3]);
    const auto config_bytes=content(config);
    const auto cfg=parse(config_bytes,sv::utf8(config));
    ProjectTree tree(root);
    auto raw=tree.bytes(filename),state_bytes=tree.bytes(state_file);
    if(!raw||!state_bytes)fail(filename,"/","managed project and pristine state required");
    auto old=parse(*raw,filename);validate(old,filename);validate_state(*state_bytes);
    auto state=parse(*state_bytes,state_file);
    const auto& definition=old.at("dut");
    if(!definition.contains("input_path")||!definition.contains("source_order"))
        fail(filename,"/dut","migrated opaque project must first obtain complete reviewed generation declaration");
    Inputs input;input.options.defines=definition.at("defines").get<std::vector<string>>();
    for(const auto& d:definition.at("include_dirs"))input.options.include_dirs.push_back(sv::path_from_utf8(d.get<string>()));
    std::map<string,fs::path> paths;
    for(const auto& row:old.at("sources")){
        auto id=row.at("id").get<string>();
        if(old.at("ownership").at(id).at("kind")!="external")continue;
        if(!row.at("sha256").is_string())fail(filename,"/sources","unavailable external source");
        auto p=tree.root()/sv::path_from_utf8(row.at("path").get<string>());
        input.fingerprints[p]=row.at("sha256").get<string>();paths[id]=p;
    }
    for(const auto& id:definition.at("source_order"))input.sources.push_back(paths.at(id.get<string>()));
    input.verify();
    const auto snap_before=tree_snapshot_digests(tree,old);
    auto old_dut=from_definition(old,input);
    auto next=old;
    if(is_csr){
        next["extensions"].erase("control_plane");
        csr::configure(next,cfg);
        csr::describe(next);
    } else {
        next["extensions"].erase("p10_responders");
        responders::configure(next,cfg);
        responders::describe(next);
    }
    (void)aux_ir::port_ids(next);
    auto next_dut=from_definition(next,input);
    auto old_files=render_templates(old_dut,build_context(old_dut,state.at("created").get<string>()));
    auto next_files=render_templates(next_dut,build_context(next_dut,state.at("created").get<string>()));
    auto checked=old;
    J images=J::array();
    for(const auto& [path,original]:old_files){
        if(!next_files.contains(path))fail(filename,"/sources","auxiliary edit cannot delete an existing generated source: "+path);
        auto actual=tree.bytes(path);
        if(!actual)fail(filename,"/sources","missing "+path);
        auto it=std::find_if(next["sources"].begin(),next["sources"].end(),[&](const J& row){return row.at("path")==path;});
        if(it==next["sources"].end())fail(filename,"/sources","missing managed "+path);
        const auto id=it->at("id").get<string>();
        auto& owner=next["ownership"][id];
        if(owner.at("kind")!="managed"){
            if(J(sha256(*actual))!=it->at("sha256"))
                fail(filename,"/ownership/"+id,"explicit user source modified on disk; refresh before auxiliary edit");
            continue;
        }
        const auto pristine=sva_endings(original,*actual),desired=sva_endings(next_files.at(path),*actual);
        const bool sv=path.ends_with(".sv")||path.ends_with(".svh");
        string merged;
        if(sv){
            if(sva_overlay(path,*actual,pristine)!=*actual)
                fail(filename,"/sources","unreviewed non-region edit conflicts with auxiliary regeneration: "+path);
            merged=splice_user_regions(path,*actual,desired);
        } else {
            if(*actual!=pristine)fail(filename,"/sources","unreviewed generated edit conflicts: "+path);
            merged=desired;
        }
        for(auto& row:checked["sources"])if(row.at("id")==id)row["sha256"]=sha256(*actual);
        (*it)["sha256"]=sha256(merged);owner["regions"]=J::array();
        if(sv)for(const auto& r:regions(path,merged))owner["regions"].push_back({{"name",r.name},{"kind","user_owned"},{"sha256",sha256(V(merged).substr(r.begin,r.end-r.begin))}});
        if(aux_ir::protected_path(next,path))owner["auxiliary_skeleton_sha256"]=aux_ir::skeleton(path,merged);
        state["files"][path]=sha256(next_files.at(path));
        if(merged!=*actual){images.push_back({{"path",path},{"before",sha256(*actual)},{"after",sha256(merged)}});tree.set(path,merged);}
    }
    check_editor_sources(tree,checked,false);
    const auto project=next.at("project_id").get<string>();
    for(const auto& [path,bytes]:next_files)if(!old_files.contains(path)){
        if(tree.bytes(path))fail(filename,"/sources","new generated path already exists: "+path);
        const auto id=identity(project,"source",path);J rs=J::array();
        if(path.ends_with(".sv")||path.ends_with(".svh"))for(const auto& r:regions(path,bytes))
            rs.push_back({{"name",r.name},{"kind","user_owned"},{"sha256",sha256(V(bytes).substr(r.begin,r.end-r.begin))}});
        next["sources"].push_back({{"id",id},{"kind","project_file"},{"path",path},{"sha256",sha256(bytes)}});
        next["ownership"][id]={{"kind","managed"},{"opaque",false},{"regions",rs}};
        if(aux_ir::protected_path(next,path))next["ownership"][id]["auxiliary_skeleton_sha256"]=aux_ir::skeleton(path,bytes);
        state["files"][path]=sha256(bytes);images.push_back({{"path",path},{"before",nullptr},{"after",sha256(bytes)}});tree.set(path,bytes);
    }
    if(is_csr)csr::describe(next);else responders::describe(next);
    next["dut"]["compile_identity"]=compile_identity(next);validate(next,filename);
    auto next_state=state.dump(2)+"\n",next_raw=next.dump(2)+"\n";
    if(state!=parse(*state_bytes,state_file))tree.set(state_file,next_state);
    if(next!=old)tree.set(filename,next_raw);
    const auto digest=sha256(J::array({snap_before,sha256(config_bytes),next,images}).dump());
    input.verify();tree.verify();
    fs::path backup_dir;
    if(args.size()==6){
        if(args[5]!=digest)fail(filename,"/","conflict: project or config changed since preview; review again");
        if(!tree.changes().empty()){
            backup_dir=tree.commit(true);
            write_rollback_manifest(backup_dir,tree,next);
        }
    }
    std::ostringstream diff;preview(tree,diff);
    return J{{"schema","svut.auxiliary-edit.v1"},{"kind",op},{"review_digest",digest},
             {"committed",args.size()==6},{"backup_dir",backup_dir.empty()?J(nullptr):J(sv::utf8(backup_dir))},
             {"document",next},{"files",images},{"diff",diff.str()}};
}

Json evolve_project(const std::vector<string>& args){
    if(args.size()<3)
        throw std::invalid_argument("Usage: svut project-ir evolve PROJECT [--renames old=new,...] [--latency N] [--accept DIGEST]");
    const auto root=sv::path_from_utf8(args[2]);
    std::map<string,string> renames;
    std::optional<unsigned> latency_override;
    string accepted;
    for(size_t i=3;i<args.size();++i){
        const auto& a=args[i];
        if(a=="--renames"){
            if(++i>=args.size())throw std::invalid_argument("missing value for --renames");
            std::stringstream ss(args[i]);string pair;
            while(std::getline(ss,pair,',')){
                if(pair.empty())continue;
                auto eq=pair.find('=');
                if(eq==string::npos||eq==0||eq+1>=pair.size())throw std::invalid_argument("invalid --renames entry: "+pair);
                renames[pair.substr(0,eq)]=pair.substr(eq+1);
            }
        } else if(a=="--latency"){
            if(++i>=args.size())throw std::invalid_argument("missing value for --latency");
            unsigned v=0;
            const auto& s=args[i];
            auto [p,ec]=std::from_chars(s.data(),s.data()+s.size(),v);
            if(ec!=std::errc{}||p!=s.data()+s.size()||v>64)throw std::invalid_argument("invalid --latency: "+s);
            latency_override=v;
        } else if(a=="--accept"){
            if(++i>=args.size())throw std::invalid_argument("missing value for --accept");
            accepted=args[i];
        } else throw std::invalid_argument("unknown evolve option: "+a);
    }

    ProjectTree tree(root);
    auto raw=tree.bytes(filename),state_bytes=tree.bytes(state_file);
    if(!raw||!state_bytes)fail(filename,"/","managed project and pristine state required");
    auto old=parse(*raw,filename);validate(old,filename);validate_state(*state_bytes);
    auto state=parse(*state_bytes,state_file);
    const auto& d=old.at("dut");
    if(!d.contains("input_path")||!d.contains("source_order"))
        fail(filename,"/dut","project requires reviewed input_path and source_order for evolution");
    const auto snap_before=tree_snapshot_digests(tree,old);

    Inputs input;
    input.options.top_module=d.at("module").get<string>();
    input.options.defines=d.at("defines").get<std::vector<string>>();
    for(const auto& inc:d.at("include_dirs"))input.options.include_dirs.push_back(sv::path_from_utf8(inc.get<string>()));
    const auto& clock=old.at("clock_domains")[0];
    const auto& reset=old.at("resets")[0];
    if(!clock.value("virtual",false))input.options.clk_override=clock.at("name").get<string>();
    if(!reset.value("virtual",false)){
        input.options.rst_override=reset.at("name").get<string>();
        if(reset.at("polarity").is_string())input.options.rst_pol_override=reset.at("polarity").get<string>();
    }
    const auto input_path=tree.root()/sv::path_from_utf8(d.at("input_path").get<string>());
    input=discover(input_path,input.options,{},false);
    std::map<string,string> values;
    if(d.contains("parameter_set_id")&&d.at("parameter_set_id").is_string()){
        const auto pid=d.at("parameter_set_id").get<string>();
        for(const auto& ps:old.at("parameter_sets"))if(ps.at("id")==pid)
            for(const auto& [k,v]:ps.at("values").items())values[k]=param_string(v);
    }
    const auto edge=clock.at("edge").is_string()?clock.at("edge").get<string>():string("posedge");
    auto observed=elaborate(input,edge,values);
    auto impact=impact_current(root,observed);

    // Check rename candidates: manual confirmation required, never auto-replaced.
    J pending_renames=J::array();
    std::map<string,string> confirmed_renames;
    for(const auto& cand:impact.value("rename_candidates",J::array())){
        const auto old_n=cand.at("old_name").get<string>();
        const auto new_n=cand.at("new_name").get<string>();
        auto it=renames.find(old_n);
        if(it==renames.end()){
            pending_renames.push_back(cand);
        } else if(it->second==new_n){
            confirmed_renames[old_n]=new_n;
        }
    }

    // Collect newly added output ports as explicitly unconfigured.
    J unconfigured_outputs=J::array();
    for(const auto& ch:impact.value("changes",J::array())){
        if(ch.value("kind","")=="port"&&ch.value("change","")=="added"&&
           ch.at("new").value("direction","")=="output"){
            const auto name=ch.at("name").get<string>();
            bool is_renamed_target=false;
            for(const auto& [_,rn]:confirmed_renames)if(rn==name)is_renamed_target=true;
            if(!is_renamed_target){
                unconfigured_outputs.push_back({{"name",name},{"status","unconfigured"},
                    {"width",ch.at("new").value("width",J(nullptr))}});
            }
        }
    }

    // Build evolved canonical IR preserving project_id, extensions, user code, and history.
    const auto project=old.at("project_id").get<string>();
    auto next=declare(input,observed,project,input_path,values);
    if(elastic::enabled(old))next["channels"].push_back(elastic::declaration(next,elastic::presentation(old)));
    // Carry forward existing managed extensions (re-mapped by port name with confirmed renames)
    const auto aux_pres=auxiliary_presentation(old);
    if(!aux_pres.at("control_plane").is_null()){
        csr::configure(next,aux_pres.at("control_plane"));
    }
    if(!aux_pres.at("p10_responders").is_null()){
        responders::configure(next,aux_pres.at("p10_responders"));
    }
    if(old.at("extensions").contains("output_beats")&&old.at("extensions").at("output_beats").is_object()){
        J ob=old.at("extensions").at("output_beats");
        if(latency_override)ob["latency"]=*latency_override;
        next["extensions"]["output_beats"]=ob;
    } else if(latency_override){
        next["extensions"]["output_beats"]={{"latency",*latency_override}};
    }

    auto next_dut=from_definition(next,input);
    const auto created=state.at("created").get<string>();
    auto next_files=render_templates(next_dut,build_context(next_dut,created));

    // Preserve ownership & user regions for every existing managed/user file.
    J old_owner_by_path=J::object();
    for(const auto& row:old.at("sources")){
        const auto id=row.at("id").get<string>(),p=row.at("path").get<string>();
        if(old.at("ownership").contains(id))old_owner_by_path[p]=old.at("ownership").at(id);
    }

    J images=J::array();
    for(const auto& [path,desired_raw]:next_files){
        const auto actual=tree.bytes(path);
        const auto id=identity(project,"source",path);
        const bool is_user_owned=old_owner_by_path.contains(path)&&
            old_owner_by_path.at(path).value("kind","")=="user_owned";
        if(is_user_owned&&actual){
            // Never overwrite independent user-owned verification files!
            next["sources"].push_back({{"id",id},{"kind","project_file"},{"path",path},{"sha256",sha256(*actual)}});
            next["ownership"][id]=old_owner_by_path.at(path);
            state["files"][path]=sha256(desired_raw);
            continue;
        }
        const auto desired=actual?sva_endings(desired_raw,*actual):desired_raw;
        const bool sv=path.ends_with(".sv")||path.ends_with(".svh");
        const string merged=actual?splice_user_regions(path,*actual,desired):desired;
        J rs=J::array();
        if(sv)for(const auto& r:regions(path,merged))
            rs.push_back({{"name",r.name},{"kind","user_owned"},{"sha256",sha256(V(merged).substr(r.begin,r.end-r.begin))}});
        next["sources"].push_back({{"id",id},{"kind","project_file"},{"path",path},{"sha256",sha256(merged)}});
        next["ownership"][id]={{"kind","managed"},{"opaque",false},{"regions",rs}};
        if(aux_ir::protected_path(next,path))next["ownership"][id]["auxiliary_skeleton_sha256"]=aux_ir::skeleton(path,merged);
        state["files"][path]=sha256(desired_raw);
        if(!actual||merged!=*actual){
            images.push_back({{"path",path},{"before",actual?J(sha256(*actual)):J(nullptr)},{"after",sha256(merged)}});
            tree.set(path,merged);
        }
    }
    if(csr::enabled(next))csr::describe(next);
    responders::describe(next);
    if(!elastic::enabled(next)){
        for(const auto& source:next.at("sources"))if(source.at("path")=="tb/env/dut_protocol.sv"){
            next["channels"].push_back({{"id",identity(project,"channel","tb/env/dut_protocol.sv")},
                {"mode","fixed_latency"},{"source_id",source.at("id")},{"opaque",false},
                {"clock_id",next.at("clock_domains")[0]["id"]},{"reset_id",next.at("resets")[0]["id"]},
                {"input_condition",""},{"instruction_ids",J::array()},
                {"output_predicate",{{"kind","auto_output_window"},{"opaque",false}}}});
            break;
        }
    }
    builtins(next);

    // Update .ut-state.json DUT summary & files SHA-256 hashes while keeping created timestamp.
    std::map<string,string> next_hashes;
    for(const auto& [p,b]:next_files)next_hashes[p]=sha256(b);
    auto next_state_doc=parse(state_json(next_dut,created,next_hashes),state_file);
    next["dut"]["compile_identity"]=compile_identity(next);
    validate(next,filename);

    // Optionally update svut.table.json latency & confirmed port renames if present
    if(auto tbl_raw=tree.bytes("svut.table.json");tbl_raw){
        auto tbl=parse(*tbl_raw,"svut.table.json");
        bool changed_tbl=false;
        if(latency_override&&tbl.contains("latency")&&tbl.at("latency")!=*latency_override){
            tbl["latency"]=*latency_override;changed_tbl=true;
        }
        if(tbl.value("schema","")=="svut.table.v1" && pending_renames.empty()){
            // A previously stale table cannot be blessed by a new digest.
            // Map simultaneously, then revalidate every value, mask and
            // obligation against the proposed document *before* publication.
            const auto before=table_check::compile(old,parse(*tbl_raw,"svut.table.json"));
            auto mapped=[&](const string& key){
                const auto it=confirmed_renames.find(key);
                return it==confirmed_renames.end()?key:it->second;
            };
            auto remap=[&](J& object){
                J result=J::object();
                for(const auto& [k,v]:object.items()){
                    auto name=mapped(k);
                    if(result.contains(name))fail("svut.table.json","/rows","duplicate binding: "+name);
                    result[name]=v;
                }
                object=std::move(result);
            };
            for(auto key:{"input_valid","output_valid"})tbl[key]=mapped(tbl.at(key).get<string>());
            for(auto& row:tbl.at("rows"))remap(row);
            remap(tbl.at("masks"));
            auto proposed=parse(next.dump(),filename);
            auto layout=table_check::layout(proposed);
            auto original=table_check::layout(old);
            for(const auto& col:original.columns){
                const auto it=std::find_if(layout.columns.begin(),layout.columns.end(),
                    [&](const auto& c){return c.name==mapped(col.name);});
                if(it==layout.columns.end() || it->input!=col.input || it->is_signed!=col.is_signed)
                    fail("svut.table.json","/rows","review changed direction, sign or removed column: "+col.name);
                if(!col.input && it->bits>col.bits)
                    fail("svut.table.json","/masks","wider output requires explicit new expected values and mask: "+col.name);
            }
            tbl["binding"]=layout.binding;
            const auto after=table_check::compile(proposed,tbl);
            if(before.required!=after.required)fail("svut.table.json","/rows","changed obligation count");
            changed_tbl=tbl!=parse(*tbl_raw,"svut.table.json");
        } else if(!confirmed_renames.empty()){
            auto rename_arr=[&](J& arr){
                if(!arr.is_array())return;
                for(auto& item:arr){
                    if(item.is_string()){
                        auto it=confirmed_renames.find(item.get<string>());
                        if(it!=confirmed_renames.end()){item=it->second;changed_tbl=true;}
                    } else if(item.is_object()&&item.contains("name")&&item.at("name").is_string()){
                        auto it=confirmed_renames.find(item.at("name").get<string>());
                        if(it!=confirmed_renames.end()){item["name"]=it->second;changed_tbl=true;}
                    }
                }
            };
            if(tbl.contains("inputs"))rename_arr(tbl["inputs"]);
            if(tbl.contains("outputs"))rename_arr(tbl["outputs"]);
            if(tbl.contains("rows")&&tbl.at("rows").is_array()){
                for(auto& r:tbl["rows"]){
                    for(auto sec:{"inputs","expected"}){
                        if(r.contains(sec)&&r.at(sec).is_object()){
                            J obj=J::object();
                            for(const auto& [k,v]:r.at(sec).items()){
                                auto it=confirmed_renames.find(k);
                                obj[it!=confirmed_renames.end()?it->second:k]=v;
                                if(it!=confirmed_renames.end())changed_tbl=true;
                            }
                            r[sec]=std::move(obj);
                        }
                    }
                }
            }
        }
        if(changed_tbl){
            const auto tbl_out=tbl.dump(2)+"\n";
            images.push_back({{"path","svut.table.json"},{"before",sha256(*tbl_raw)},{"after",sha256(tbl_out)}});
            tree.set("svut.table.json",tbl_out);
        }
    }

    auto next_state_str=next_state_doc.dump(2)+"\n",next_raw_str=next.dump(2)+"\n";
    if(next_state_doc!=state)tree.set(state_file,next_state_str);
    if(next!=old)tree.set(filename,next_raw_str);

    const auto digest=sha256(J::array({snap_before,impact,confirmed_renames,latency_override?J(*latency_override):J(nullptr),next,images}).dump());
    input.verify();tree.verify();

    fs::path backup_dir;
    bool committed=false;
    if(!accepted.empty()){
        if(!pending_renames.empty())
            fail(filename,"/ports","rename confirmation required; renames are never auto-replaced");
        if(accepted!=digest)
            fail(filename,"/","conflict: project files changed externally since preview; review again");
        if(!tree.changes().empty()){
            backup_dir=tree.commit(true);
            write_rollback_manifest(backup_dir,tree,next);
        }
        committed=true;
    }

    std::ostringstream diff;preview(tree,diff);
    return J{
        {"schema","svut.evolve.v1"},
        {"review_digest",digest},
        {"committed",committed},
        {"backup_dir",backup_dir.empty()?J(nullptr):J(sv::utf8(backup_dir))},
        {"impact",impact},
        {"pending_rename_confirmations",pending_renames},
        {"confirmed_renames",confirmed_renames},
        {"unconfigured_outputs",unconfigured_outputs},
        {"latency_override",latency_override?J(*latency_override):J(nullptr)},
        {"files",images},
        {"diff",diff.str()},
        {"document",next}
    };
}

Json rollback_project(const std::vector<string>& args){
    if(args.size()!=4&&(args.size()!=6||args[4]!="--accept"))
        throw std::invalid_argument("Usage: svut project-ir rollback PROJECT BACKUP_DIR [--accept DIGEST]");
    const auto root=sv::path_from_utf8(args[2]),backup_dir=sv::path_from_utf8(args[3]);
    const auto manifest_path=backup_dir/".svut_rollback.json";
    if(!fs::is_regular_file(manifest_path))
        fail(filename,"/","missing rollback manifest in "+sv::utf8(backup_dir));
    const auto manifest=parse(content(manifest_path),sv::utf8(manifest_path));
    if(manifest.value("schema","")!="svut.rollback.v1")
        fail(filename,"/","invalid rollback manifest schema");
    ProjectTree tree(root);
    auto cur_doc=tree.bytes(filename)?parse(*tree.bytes(filename),filename):J::object();
    const auto current_snap=tree_snapshot_digests(tree,cur_doc);
    const auto& expected=manifest.at("expected");
    for(const auto& [k,exp_hash]:expected.items()){
        const auto cur_val=current_snap.contains(k)?current_snap.at(k):J(nullptr);
        if(cur_val!=exp_hash)
            fail(filename,"/","conflict: project changed after commit ("+k+"); refusing stale rollback");
    }
    ProjectTree saved(backup_dir);
    J images=J::array();
    for(const auto& [k,orig_hash]:manifest.at("originals").items()){
        const auto cur_b=tree.bytes(k);
        if(orig_hash.is_null()){
            tree.set(k,std::nullopt);
            images.push_back({{"path",k},{"before",cur_b?J(sha256(*cur_b)):J(nullptr)},{"after",nullptr}});
        } else {
            const auto orig_b=saved.bytes(k);
            if(!orig_b||sha256(*orig_b)!=orig_hash.get<string>())
                fail(filename,"/","backup file missing or tampered: "+k);
            tree.set(k,*orig_b);
            images.push_back({{"path",k},{"before",cur_b?J(sha256(*cur_b)):J(nullptr)},{"after",orig_hash}});
        }
    }
    const auto digest=sha256(J::array({current_snap,manifest,images}).dump());
    tree.verify();
    bool committed=false;
    if(args.size()==6){
        if(args[5]!=digest)fail(filename,"/","stale rollback preview digest; review again");
        if(!tree.changes().empty())tree.commit(false);
        committed=true;
    }
    std::ostringstream diff;preview(tree,diff);
    return J{{"schema","svut.rollback.v1"},{"review_digest",digest},{"committed",committed},
             {"files",images},{"diff",diff.str()}};
}

Json create_project(const std::vector<string>& args){return create_definition(args);}
Json inspect_import(const std::vector<string>& args){
    if(args.size()<2||args[0]!="project-ir"||args[1]!="inspect-import")throw std::invalid_argument(import_usage);
    return review_import(import_request(args)).report;
}
int cli(const std::vector<string>& args){
    if(args.size()<3)throw std::invalid_argument("Usage: svut project-ir validate FILE | inspect PROJECT | preview PROJECT | migrate PROJECT --accept DIGEST");
    auto path=sv::path_from_utf8(args[2]);
    if(args[1]=="patch") return patch_cli(args);
    if(args[1]=="create"){std::cout<<create_project(args).dump(2)<<"\n";return 0;}
    if(args[1]=="inspect-import"){std::cout<<inspect_import(args).dump(2)<<"\n";return 0;}
    if(args[1]=="evolve"){std::cout<<evolve_project(args).dump(2)<<"\n";return 0;}
    if(args[1]=="csr"){std::cout<<edit_auxiliary(args,true).dump(2)<<"\n";return 0;}
    if(args[1]=="responders"){std::cout<<edit_auxiliary(args,false).dump(2)<<"\n";return 0;}
    if(args[1]=="rollback"){std::cout<<rollback_project(args).dump(2)<<"\n";return 0;}
    if(args[1]=="assertions") return configure_managed_checks(args);
    if(args[1]=="scenario-coverage") return configure_managed_checks(args,true);
    if(args[1]=="multiclock")return configure_advanced(args,true);
    if(args[1]=="dpi-model")return configure_advanced(args,false);
    if(args[1]=="generate"&&args.size()==4) return generate_from_file(path,sv::path_from_utf8(args[3]));
    if(args[1]=="validate"&&args.size()==3)std::cout<<load_file(path).dump(2)<<"\n";
    else if(args[1]=="inspect"&&args.size()==3)std::cout<<load(path).dump(2)<<"\n";
    else if(args[1]=="preview"&&args.size()==3){ProjectTree tree(path);auto review=plan_migration(tree);std::cout<<J({{"document",review.document},{"review_digest",review.review_digest}}).dump(2)<<"\n";}
    else if(args[1]=="migrate"&&args.size()==5&&args[3]=="--accept"){ProjectTree tree(path);auto review=plan_migration(tree,args[4]);if(!tree.changes().empty())tree.commit();std::cout<<review.document.dump(2)<<"\n";}
    else throw std::invalid_argument("project-ir: invalid operation");
    return 0;
}
} // namespace svut::ir
