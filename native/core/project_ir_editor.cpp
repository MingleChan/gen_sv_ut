#include "core/project_ir.hpp"
#include "core/output_beats.hpp"
#include "core/auxiliary_ir.hpp"
#include "core/elastic_protocol.hpp"
#include "core/project.hpp"
#include "core/regions.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <set>

namespace svut::ir {
namespace fs=std::filesystem;
using std::string;
using V=std::string_view;
using J=Json;
namespace {
[[noreturn]] void drift(V detail) {
    throw std::runtime_error("Draft conflicts with disk: svut.project.json: "+string(detail));
}
string identity(V project,V role,V key) {
    return string(role)+"-"+sha256(J::array({project,role,key}).dump()).substr(0,24);
}
bool sv_file(V p){return p.ends_with(".sv")||p.ends_with(".svh");}
bool tracked(V p){return sv_file(p)&&(p.starts_with("tb/env/")||p.starts_with("tb/tests/"));}
J declared_case(J row) {
    row.erase("rm_code");
    row.erase("meta");
    return row;
}
J declared_rows(const J& rows,bool cases) {
    J result=J::object();
    for(auto row:rows) {
        auto name=row.at("name").get<string>();
        if(cases)row=declared_case(row);
        if(result.contains(name))drift("duplicate declaration name "+name);
        result[name]=std::move(row);
    }
    return result;
}
J projections(const J& rows) {
    J result=J::object();
    for(const auto& row:rows) {
        if(!row.contains("configuration")) continue;
        result[row.at("name").get<string>()]=row.at("configuration");
    }
    return result;
}
J region_inventory(V path,V bytes) {
    J out=J::array();
    if(sv_file(path))for(const auto& region:regions(string(path),bytes))
        out.push_back({{"name",region.name},{"kind","user_owned"},
            {"sha256",sha256(bytes.substr(region.begin,region.end-region.begin))}});
    return out;
}
string endings(V old,string next) {
    if(old.find('\r')==V::npos||next.find('\r')!=V::npos)return next;
    size_t crlf=0,lf=0;
    for(size_t i=0;i<old.size();++i) {
        if(old[i]=='\r'){
            if(i+1==old.size()||old[i+1]!='\n')drift("unsupported line endings; refusing to normalize user file");
            ++crlf;
        }else if(old[i]=='\n')++lf;
    }
    if(lf!=crlf)drift("mixed line endings; refusing to normalize user file");
    string converted;converted.reserve(next.size()+lf);
    for(char ch:next){if(ch=='\n')converted+='\r';converted+=ch;}
    return converted;
}
std::string registration(const J& row) {
    const auto& name=row.at("name").get_ref<const string&>();
    auto meta=row.value("meta",J::object());
    return meta.value("origin","")=="gui"?"tc_"+name:meta.value("reg_name",name);
}
J find_identity(const J& rows,V key,V value) {
    for(const auto& row:rows)if(row.value(string(key),string{})==value)return row;
    return J::object();
}
}
void check_editor_sources(ProjectTree& tree,const J& doc,bool accept_disk,
                          const std::map<string,string>& hot_sources) {
    std::set<string> observed;
    std::set<string> owned_tb;
    std::set<fs::path> physical_paths;
    for(const auto& source:doc.at("sources")){
        const auto id=source.at("id").get<string>(),path=source.at("path").get<string>();
        const auto& owner=doc.at("ownership").at(id);
        const auto& kind=owner.at("kind");
        auto physical=fs::weakly_canonical(fs::absolute(tree.root()/sv::path_from_utf8(path)));
        if(!physical_paths.insert(physical).second)drift("conflicting ownership of resolved path "+path);
        if(path=="ut_gui_config.json")continue;
        J digest=nullptr;
        if(kind=="external"){
            auto file=tree.root()/sv::path_from_utf8(path);
            if(fs::is_regular_file(file))digest=sha256_file(file);
        }else{
            if(tracked(path))owned_tb.insert(path);
            if(auto raw=tree.bytes(path))digest=sha256(*raw);
        }
        const auto hot=hot_sources.find(id);
        bool hotMatch=false;
        if(hot!=hot_sources.end()){
            // Only a concrete external compile input or declared RM/model
            // may drift for an E08 read-only replay. No managed declaration,
            // template, test registration, IR or unknown file gets a waiver.
            const bool external=kind=="external" &&
                (source.at("kind")=="rtl"||source.at("kind")=="header"||source.at("kind")=="filelist");
            const bool model=std::any_of(doc.at("models").begin(),doc.at("models").end(),[&](const auto& m){
                return m.value("path",string{})==path;
            }) || path=="tb/env/dut_rm.sv";
            hotMatch=(external||model||path=="rtl/rtl.f")&&digest.is_string()&&digest.get<string>()==hot->second;
            if(!hotMatch)drift("/sources/"+id+": E08 observed content or ownership changed");
            observed.insert(id);
        }
        if(aux_ir::protected_path(doc,path)){
            auto raw=tree.bytes(path);
            if(!raw||aux_ir::skeleton(path,*raw)!=owner.value("auxiliary_skeleton_sha256",string{}))
                drift("generated auxiliary integration changed outside a named user region; regenerate from reviewed declarations: "+path);
        }
        if(digest!=source.at("sha256")&&(!accept_disk||kind=="external")&&!hotMatch)
            drift("/sources/"+id+": fingerprint changed for "+path);
    }
    if(observed.size()!=hot_sources.size())drift("E08 observed source identity is no longer present");
    for(const auto& file:tree.track_sources())if(!owned_tb.contains(file)&&!accept_disk)
        drift("new unreviewed project SV: "+file);
}

void check_projection(const J& doc,const J& gui,const J& metadata,bool accept_disk) {
    if(accept_disk)return;
    const auto proto=metadata.value("proto_unparsed",J::object());
    const auto& extension=doc.at("extensions");
    if(!proto.value("instrs",false) &&
       projections(doc.at("instructions"))!=declared_rows(gui.at("instrs"),false))
        drift("managed instruction table differs from canonical IR; review before accepting disk");
    if(projections(doc.at("scenarios"))!=declared_rows(gui.at("cases"),true))
        drift("managed testcase table differs from canonical IR; review before accepting disk");
    if(extension.contains("managed_sampling")&&!proto.value("in_cond",false)&&
       extension.at("managed_sampling")!=gui.at("in_cond"))drift("sampling condition differs from canonical IR");
    if(extension.contains("managed_stimulus")&&!metadata.value("stim_unparsed",false)&&
       extension.at("managed_stimulus")!=gui.at("stim"))drift("stimulus differs from canonical IR");
}

void stage_editor_projection(ProjectTree& tree,J doc,const J& editor) {
    if(doc.at("schema_minor")!=0)drift("newer minor schema is read-only");
    const auto project=doc.at("project_id").get<string>();
    const auto& gui=editor.at("gui");
    const auto& meta=editor.at("sync_meta");
    if(gui.value("draft",false))return;
    if(elastic::enabled(doc) &&
       (gui.at("in_cond")!=doc.at("extensions").value("managed_sampling",J(""))||
        projections(doc.at("instructions"))!=declared_rows(gui.at("instrs"),false)))
        drift("fixed-latency instruction/sampling changes are unavailable for an elastic protocol; use its declared wire roles");
    auto previous_instr=doc.at("instructions"),previous_cases=doc.at("scenarios"),previous_models=doc.at("models");
    std::map<string,string> instruction;
    if(!meta.at("proto_unparsed").value("instrs",false)) {
        doc["instructions"]=J::array();
        for(const auto& row:gui.at("instrs")){
            const auto name=row.at("name").get<string>();
            auto node=find_identity(previous_instr,"name",name);
            const auto id=node.value("id",identity(project,"instruction",name));
            const auto model=node.value("model_id",identity(project,"model",name));
            node["id"]=id;node["name"]=name;node["model_id"]=model;node["configuration"]=row;
            doc["instructions"].push_back(node);
            instruction[name]=id;
        }
    } else for(const auto& row:previous_instr)instruction[row.at("name").get<string>()]=row.at("id").get<string>();
    doc["scenarios"]=J::array();
    for(const auto& row:gui.at("cases")){
        auto name=row.at("name").get<string>(),reg=registration(row);
        auto node=find_identity(previous_cases,"registration",reg);
        node["id"]=node.value("id",identity(project,"scenario",reg));
        node["name"]=name;node["registration"]=reg;
        auto it=instruction.find(row.value("kind",string{}));
        node["instruction_id"]=it==instruction.end()?J(nullptr):J(it->second);
        node["opaque"]=it==instruction.end();
        node["configuration"]=declared_case(row);
        doc["scenarios"].push_back(node);
    }
    doc["models"]=J::array();
    std::map<string,std::size_t> model_indices;
    std::map<string,std::set<string>> model_hashes,model_paths;
    for(const auto& node:doc.at("instructions")){
        auto id=node.at("model_id").get<string>();
        if(!model_indices.contains(id)){
            auto m=find_identity(previous_models,"id",id);
            if(m.empty())m={{"id",id},{"ownership","user_owned"},{"opaque",true},{"resolved",false}};
            model_indices[id]=doc["models"].size();
            doc["models"].push_back(m);
        }
        for(const auto& row:gui.at("cases"))if(row.at("kind")==node.at("name")){
            const auto code=row.value("rm_code",string{});
            const auto case_meta=row.value("meta",J::object());
            if(!code.empty())model_hashes[id].insert(sha256(code));
            if(auto path=case_meta.value("rm_file",string{});!path.empty())model_paths[id].insert(path);
        }
    }
    for(const auto& [id,i]:model_indices){
        auto& m=doc["models"][i];
        if(model_hashes[id].size()==1)m["sha256"]=*model_hashes[id].begin();
        if(model_paths[id].size()==1)m["path"]=*model_paths[id].begin();
        m["resolved"]=model_hashes[id].size()==1&&model_paths[id].size()==1;
        m["opaque"]=!m.at("resolved").get<bool>();
    }
    if(!meta.at("proto_unparsed").value("in_cond",false))
        doc["extensions"]["managed_sampling"]=gui.at("in_cond");
    if(!meta.value("stim_unparsed",false))doc["extensions"]["managed_stimulus"]=gui.at("stim");
    // Reflection of the actually generated fixed-latency declaration: no
    // stale channel IDs or independently maintained sampling fields.
    for(auto& channel:doc["channels"])if(channel.value("mode","")=="fixed_latency"){
        channel["instruction_ids"]=J::array();
        for(const auto& row:doc["instructions"])channel["instruction_ids"].push_back(row.at("id"));
        if(!meta.at("proto_unparsed").value("in_cond",false))channel["input_condition"]=gui.at("in_cond");
    }
    output_beats::reflect(doc);
    auto changes=tree.changes();
    for(auto& [path,next]:changes){
        if(!next||path==state_file||path==filename||path=="ut_gui_config.json")continue;
        if(auto old=tree.bytes(path)){
            auto restored=endings(*old,*next);
            if(restored!=*next){next=restored;tree.set(path,next);}
        }
    }
    auto originals=doc.at("sources");J sources=J::array();
    std::set<string> paths;
    for(auto row:originals){
        auto path=row.at("path").get<string>(),id=row.at("id").get<string>();
        auto& owner=doc["ownership"][id];
        if(owner.at("kind")!="external"&&path!="ut_gui_config.json"){
            auto it=changes.find(path);
            auto bytes=it!=changes.end()?it->second:tree.bytes(path);
            if(!bytes){
                if(owner.at("kind")=="user_owned")drift("cannot remove user-owned file "+path);
                doc["ownership"].erase(id);
                continue;
            }
            const auto digest=sha256(*bytes);
            if(aux_ir::protected_path(doc,path)){
                if(aux_ir::skeleton(path,*bytes)!=owner.value("auxiliary_skeleton_sha256",string{}))
                    drift("auxiliary integration skeleton changed: "+path);
            }else if(row.at("sha256")!=digest&&it==changes.end()){
                owner["kind"]="user_owned";owner["opaque"]=true;
            }
            row["sha256"]=digest;owner["regions"]=region_inventory(path,*bytes);
            changes.erase(path);
        }
        paths.insert(path);sources.push_back(std::move(row));
    }
    auto append=[&](const string& path,const string& bytes,bool managed){
        if(!paths.insert(path).second)return;
        const auto id=identity(project,"source",path);
        sources.push_back({{"id",id},{"kind","project_file"},{"path",path},{"sha256",sha256(bytes)}});
        doc["ownership"][id]={{"kind",managed?"managed":"user_owned"},{"opaque",!managed},{"regions",region_inventory(path,bytes)}};
    };
    for(const auto& [path,bytes]:changes)
        if(bytes&&path!=filename&&path!=state_file&&path!="ut_gui_config.json")append(path,*bytes,true);
    for(const auto& path:tree.track_sources())if(!paths.contains(path)){
        auto it=changes.find(path);
        if(it==changes.end())if(auto bytes=tree.bytes(path))append(path,*bytes,false);
    }
    doc["sources"]=std::move(sources);
    // An explicit accept-disk may change a built-in checking/coverage file.
    // Do not keep a pristine-derived rule claim once that implementation is
    // user-owned. Preserve the actual source and replace claims with an opaque
    // reference for review.
    for(auto key:{"obligations","assertions","coverage"}){
        J rules=J::array();std::set<string> opaque;
        for(auto rule:doc.at(key)){
            if(rule.value("derived",false)&&rule.contains("source_id")){
                auto sid=rule.at("source_id").get<string>();
                if(doc.at("ownership").at(sid).at("kind")!="managed"){
                    if(opaque.insert(sid).second)rules.push_back({{"id",identity(project,key,"opaque:"+sid)},
                        {"source_id",sid},{"kind","opaque_user_source"},{"opaque",true}});
                    continue;
                }
            }
            rules.push_back(std::move(rule));
        }
        doc[key]=std::move(rules);
    }
    doc["dut"]["compile_identity"]=compile_fingerprint(doc);
    validate(doc,filename);
    if(auto before=tree.bytes(filename);!before||parse(*before,filename)!=doc)
        tree.set(filename,doc.dump(2)+"\n");
}
} // namespace svut::ir
