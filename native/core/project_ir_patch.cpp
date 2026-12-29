#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/workbench.hpp"
#include "core/sv_text.hpp"
#include <iostream>

namespace svut::ir {
namespace {
using J=Json;
using std::string;
using V=std::string_view;
[[noreturn]] void invalid(V path,V why){
    throw std::runtime_error("requested IR:"+string(path)+": "+string(why));
}
J declarations(const J& rows) {
    J result=J::object();
    for(const auto& row:rows)
        if(row.contains("configuration"))result[row.at("name").get<string>()]=row.at("configuration");
    return result;
}
J by_id(const J& rows,V id){
    for(const auto& row:rows)if(row.at("id")==J(string(id)))return row;
    return nullptr;
}
}
void validate_editable_declaration(const J& before,const J& after){
    if(after.at("schema_minor")!=0)invalid("/schema_minor","future minor version is read-only");
    // E06 supports the existing fixed-latency editor, not future protocols or
    // ownership/schema changes smuggled through a timing update.
    for(auto key:{"schema","schema_minor","project_id","dut","sources","parameters","parameter_sets",
        "clock_domains","resets","ports","channels","obligations","assertions","coverage","backends","ownership"})
        if(before.at(key)!=after.at(key))invalid("/"+string(key),"field is not writable in a fixed-latency declaration patch");
    for(auto key:{"control_plane","p10_responders","scenario_coverage"})
        if(before.at("extensions").value(key,J(nullptr))!=after.at("extensions").value(key,J(nullptr)))
            invalid("/extensions/"+string(key),"auxiliary ownership must be created using reviewed adapter configuration");
    auto old_legacy=before.at("extensions").value("legacy",J::object());
    if(after.at("extensions").value("legacy",J::object())!=old_legacy)
        invalid("/extensions/legacy","opaque migration references cannot be edited");
    for(const auto& model:after.at("models")){
        auto id=model.at("id").get<string>();auto old=by_id(before.at("models"),id);
        if(!old.is_null()){
            if(old!=model)invalid("/models/"+id,"user-owned shared model must be edited in its reviewed source");
        }else if(model.value("ownership","")!="user_owned"||!model.value("opaque",false)||
            model.value("resolved",false)||model.contains("path")||model.contains("sha256"))
            invalid("/models/"+id,"new model must be an unresolved placeholder; no model bytes owned by IR");
    }
    // Do not delete opaque instructions/scenarios or unowned user code.
    for(auto key:{"instructions","scenarios"})
        for(const auto& old:before.at(key)){
            auto id=old.at("id").get<string>();auto next=by_id(after.at(key),id);
            if((old.value("opaque",false)||!old.contains("configuration"))&&old!=next)
                invalid("/"+string(key)+"/"+id,"opaque source declaration is read-only");
        }
}
int patch_cli(const std::vector<string>& args){
    if(args.size()!=4&&(args.size()!=6||args[4]!="--accept"))
        throw std::invalid_argument("Usage: svut project-ir patch PROJECT DECLARATION.json [--accept DIGEST]");
    const auto root=sv::path_from_utf8(args[2]),file=sv::path_from_utf8(args[3]);
    ProjectTree tree(root);
    auto raw=tree.bytes(filename);
    if(!raw)invalid("/","project must be migrated first");
    auto before=parse(*raw,filename);validate(before,filename);check_editor_sources(tree,before,false);
    auto desired=load_file(file);validate_editable_declaration(before,desired);
    // Saved drafts cannot be silently folded into a canonical edit. The
    // caller must first apply or discard its separate legacy draft.
    auto editable=parse(edit_project(root,{}).document,"workbench projection");
    auto& gui=editable.at("gui");
    if(gui.value("draft",false))invalid("/","review or discard existing saved editor draft");
    const auto old_cases=gui.at("cases");
    J instructions=J::array(),scenarios=J::array();
    std::map<string,string> kinds;
    for(const auto& node:desired.at("instructions")){
        auto name=node.at("name").get<string>(),id=node.at("id").get<string>();
        kinds[id]=name;
        if(!node.contains("configuration")){
            // Existing opaque instruction predicates remain in source; this
            // renderer cannot mix an unparsed table with a replacement.
            invalid("/instructions/"+id,"instruction table is opaque");
        }
        auto row=node.at("configuration");
        if(row.at("name")!=name)invalid("/instructions/"+id+"/configuration/name","identity and declaration disagree");
        instructions.push_back(row);
    }
    for(const auto& node:desired.at("scenarios")){
        const auto name=node.at("name").get<string>(),id=node.at("id").get<string>();
        J old=J::object();
        for(const auto& row:old_cases)if(row.at("name")==name){old=row;break;}
        if(!node.contains("configuration")||node.value("opaque",false)){
            if(old.empty())invalid("/scenarios/"+id,"opaque testcase is unavailable");
            scenarios.push_back(old);continue;
        }
        auto row=node.at("configuration");
        if(row.contains("rm_code")||row.contains("meta"))invalid("/scenarios/"+id,"RM source/identity metadata is read-only");
        if(row.at("name")!=name)invalid("/scenarios/"+id+"/configuration/name","identity and declaration disagree");
        auto kind=kinds.at(node.at("instruction_id").get<string>());
        if(row.value("kind",string{})!=kind)invalid("/scenarios/"+id+"/configuration/kind","instruction name and stable binding disagree");
        row["kind"]=kind;
        row["rm_code"]=old.value("rm_code",string{});
        if(old.contains("meta"))row["meta"]=old.at("meta");
        scenarios.push_back(row);
    }
    gui["instrs"]=std::move(instructions);
    gui["cases"]=std::move(scenarios);
    if(desired.at("extensions").contains("managed_sampling"))gui["in_cond"]=desired.at("extensions").at("managed_sampling");
    if(desired.at("extensions").contains("managed_stimulus"))gui["stim"]=desired.at("extensions").at("managed_stimulus");
    EditRequest request;
    request.action=EditAction::patch;request.document=editable.dump();request.ir_document=desired.dump();
    request.keep_external_stimulus=true;
    auto reviewed=plan_edit(tree,request);
    auto staged=tree.changes().find(filename);
    const auto proposed=staged!=tree.changes().end()?parse(*staged->second,filename):before;
    // Readback must match desired declarations, not merely compile. Metadata
    // and model digests are renewed by the actual generator.
    if(declarations(proposed.at("instructions"))!=declarations(desired.at("instructions")))
        invalid("/instructions","formal SV readback differs from requested declaration");
    if(declarations(proposed.at("scenarios"))!=declarations(desired.at("scenarios")))
        invalid("/scenarios","formal SV readback differs from requested testcase declaration");
    for(auto key:{"managed_sampling","managed_stimulus"})
        if(desired.at("extensions").contains(key)&&
           desired.at("extensions").at(key)!=proposed.at("extensions").value(key,J(nullptr)))
            invalid("/extensions/"+string(key),"formal SV readback differs from requested declaration");
    J files=J::array();
    for(const auto& [name,bytes]:tree.changes()){
        auto old=tree.bytes(name);
        files.push_back({{"path",name},{"before",old?J(sha256(*old)):J(nullptr)},
            {"after",bytes?J(sha256(*bytes)):J(nullptr)}});
    }
    auto digest=sha256(J({{"base",sha256(*raw)},{"requested",desired},{"files",files},{"shared",reviewed.shared}}).dump());
    if(args.size()==6&&args[5]!=digest)invalid("/","stale or mismatched review fingerprint");
    tree.verify();
    if(args.size()==6&&!tree.changes().empty())tree.commit();
    std::cout<<J({{"review_digest",digest},{"document",proposed},{"files",files},{"shared",reviewed.shared}}).dump(2)<<'\n';
    return 0;
}
}
