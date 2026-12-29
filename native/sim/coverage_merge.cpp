#include "sim/coverage_merge.hpp"
#include "sim/coverage_capture.hpp"
#include "sim/trust_identity.hpp"
#include "sim/triage.hpp"
#include "sim/judge.hpp"
#include "sim/parameter_sweep.hpp"
#include "core/scenario_coverage.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

namespace svut::coverage_merge {
namespace {
using J=Json;using S=std::string;using V=std::string_view;using U=std::uint64_t;namespace fs=std::filesystem;
constexpr U mib=1024*1024,max_json=64*mib,max_log=512*mib,max_capsule=1024*mib;
constexpr U max_import_bytes=4*max_capsule,max_derived=128*mib;
constexpr std::size_t max_files=100000,max_tasks=10000,max_inputs=128;
[[noreturn]] void bad(V why){throw std::invalid_argument("C04: "+S(why));}
bool hex(V s,std::size_t n=64){return s.size()==n&&s.find_first_not_of("0123456789abcdef")==V::npos;}
S digest(const J& j){return sha256(j.dump());}
bool physical(const fs::path& p){std::error_code ec;return fs::is_regular_file(fs::symlink_status(p,ec))&&!ec;}
bool directory(const fs::path& p){std::error_code ec;return fs::is_directory(fs::symlink_status(p,ec))&&!ec;}
S text(const J& j,const char* key,std::size_t max=4096){
    auto s=j.at(key).get<S>();if(s.empty()||s.size()>max||s.find('\0')!=S::npos||s.find_first_of("\r\n")!=S::npos)
        bad(S("invalid ")+key);
    sv::check_utf8(s,key);return s;
}
S hash(const J& j,const char* key){auto s=text(j,key,64);if(!hex(s))bad(S("invalid digest: ")+key);return s;}
S token(V s,std::size_t cap=1024){
    if(s.empty()||s.size()>cap||s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-")!=V::npos)bad("invalid identity token");
    return S(s);
}
S relname(const fs::path& p,const fs::path& dir){
    auto r=p.lexically_relative(dir);if(r.empty()||r.is_absolute()||r.has_root_name())bad("artifact is outside reviewed directory");
    for(const auto& part:r)if(part=="."||part==".."||part.empty())bad("noncanonical artifact relative path");
    return sv::utf8(r);
}
S basename(V name){
    auto p=sv::path_from_utf8(S(name));
    if(p.empty()||p.is_absolute()||p.has_root_name()||p.has_parent_path()||p=="."||p==".."||
       name.find_first_of("/\\")!=V::npos||name.find('\0')!=V::npos)bad("unsafe retained artifact basename");
    return S(name);
}
S read(const fs::path& p,U cap=max_json){
    if(!physical(p)||fs::file_size(p)>cap)bad("missing or oversized evidence: "+sv::utf8(p.filename()));
    auto before=sha256_file(p);std::ifstream in(p,std::ios::binary);
    if(!in)bad("cannot read evidence");
    S bytes((std::istreambuf_iterator<char>(in)),{});
    if(in.bad()||bytes.size()>cap||sha256(bytes)!=before||sha256_file(p)!=before)bad("evidence changed while reading");
    return bytes;
}
J json(const fs::path& p,U cap=max_json){return ir::parse(read(p,cap),sv::utf8(p.filename()));}
void write_new(const fs::path& p,V bytes){
#ifdef _WIN32
    auto* f=_wfopen(p.c_str(),L"wbx");
#else
    auto* f=std::fopen(p.c_str(),"wbx");
#endif
    if(!f)bad("cannot exclusively create retained artifact");
    auto n=std::fwrite(bytes.data(),1,bytes.size(),f);auto rc=std::fclose(f);
    if(n!=bytes.size()||rc)bad("incomplete retained artifact");
}
void write_json(const fs::path& p,const J& j){
    auto bytes=j.dump(2)+"\n";if(bytes.size()>max_json)bad("summary evidence JSON budget exceeded");write_new(p,bytes);
}
void copy_evidence(const fs::path& source,const fs::path& dest,U cap=max_log){
    if(!physical(source)||fs::file_size(source)>cap||fs::exists(fs::symlink_status(dest)))bad("missing or oversized original evidence");
    auto before=sha256_file(source);
    if(!fs::copy_file(source,dest)||!physical(dest)||sha256_file(dest)!=before||sha256_file(source)!=before||fs::file_size(dest)>cap)
        bad("original evidence changed during freeze");
}
J inventory(const fs::path& folder){
    if(!directory(folder))bad("capsule must be a physical directory");
    J out=J::object();U total=0;
    for(const auto& e:fs::recursive_directory_iterator(folder)){
        if(e.is_symlink()||(!e.is_regular_file()&&!e.is_directory()))bad("nonphysical capsule artifact");
        if(e.is_directory())continue;
        auto name=relname(e.path(),folder);if(name=="manifest.json")continue;
        const auto n=e.file_size();
        if(out.size()>=max_files||n>max_log||total>max_capsule-n)bad("capsule storage budget exceeded");
        total+=n;auto sha=sha256_file(e.path());
        if(!physical(e.path())||e.file_size()!=n)bad("capsule inventory changed while reading");
        out[name]=sha;
    }
    return out;
}
void seal(J& j,const char* k){j.erase(k);j[k]=digest(j);}
J verified(J j,const char* k){
    auto advertised=hash(j,k);j.erase(k);if(digest(j)!=advertised)bad("original receipt or capsule digest mismatch");j[k]=advertised;return j;
}
struct Publication{
    fs::path out;bool committed=false;
    explicit Publication(const fs::path& requested){
        out=fs::absolute(requested).lexically_normal();
        if(!directory(out.parent_path())||fs::exists(fs::symlink_status(out))||!fs::create_directory(out))
            bad("new physical capture directory required");
    }
    ~Publication(){if(!committed){std::error_code ec;fs::remove_all(out,ec);}}
    J publish(J header){
        header["schema"]="svut.coverage.capsule.v1";header["formal_signoff"]=false;
        header["files"]=inventory(out);seal(header,"capsule_sha256");
        write_json(out/"manifest.json",header);committed=true;return header;
    }
};
J seed(V raw,V domain,U max,const J& requested=nullptr,const J& observed=nullptr){
    if(raw.empty()||raw.size()>128||raw.find_first_not_of("0123456789")!=V::npos)bad("invalid original seed spelling");
    U n=0;auto r=std::from_chars(raw.data(),raw.data()+raw.size(),n);
    if(r.ec!=std::errc{}||r.ptr!=raw.data()+raw.size()||n>max)bad("seed exceeds declared numeric domain");
    // Exact original and canonical decimal strings; backend-observed seed
    // is never guessed or silently truncated to a different domain.
    for(auto* backend:{&requested,&observed})if(!backend->is_null()&&!backend->is_string())bad("backend seed must preserve raw string or null");
    return {{"raw",raw},{"decimal",std::to_string(n)},{"domain",domain},
            {"backend_requested",requested},{"backend_observed",observed}};
}
J plan_of(const J& doc){return coverage::enabled(doc)?coverage::load_plan(doc).canonical:J(nullptr);}
J identity(const J& group,V run,V task,const J& parent){
    return {{"project",group.at("project")},{"revision",group.at("revision")},{"build",group.at("build")},
            {"run",run},{"task",task},{"parent_run",parent},{"parameter_set",group.at("parameter_set")},
            {"model",group.at("model")},{"rule_set",group.at("rule_set")}};
}
J config(const J& doc,const J& origin,const J& build,const J& backend,const J& plan){
    const auto& cat=origin.at("categories");
    for(auto k:{"rtl","header","defines","ir","template","rm","parameters","tool"})hash(cat,k);
    auto rev=digest(J::array({cat.at("rtl"),cat.at("header"),cat.at("ir"),cat.at("defines")}));
    auto parameter=J{{"id",doc.at("dut").at("parameter_set_id")},{"material_sha256",cat.at("parameters")}};
    // Use actual source/run-proven categories, not the editable display name
    // or a current configuration substituted into a historical receipt.
    J rules={{"template_sha256",cat.at("template")},{"ir_sha256",cat.at("ir")},{"defines_sha256",cat.at("defines")}};
    return {{"project",doc.at("project_id")},{"dut",doc.at("dut").at("module")},
            {"revision",rev},{"build",build},{"parameter_set",parameter},
            {"model",cat.at("rm")},{"rule_set",digest(rules)},
            {"coverage_definition",plan.is_null()?J(nullptr):J(digest(plan))},
            {"backend",backend},{"source_identity",J{{"rtl",cat.at("rtl")},{"header",cat.at("header")},{"ir",cat.at("ir")}}},
            {"qualification","observed limited evidence; never formal signoff"}};
}
J scene_receipt(const fs::path& project,const fs::path& receipt,const S& ir_sha){
    auto doc=ir::load(project);auto r=json(receipt);auto schema=text(r,"schema");
    auto run=token(text(r,"run_id")),task=token(text(r,"task_id"));
    auto rawSeed=text(r,"scenario_seed",128);
    auto originalSeed=seed(rawSeed,"scenario_u64",UINT64_MAX,r.value("backend_seed_requested",J(nullptr)),r.value("backend_seed_observed",J(nullptr)));
    if((schema!="svut.scenario.run.v1"&&schema!="svut.scenario.run.v2")||!task.ends_with("_"+rawSeed)||
       r.at("project_id")!=doc.at("project_id")||r.at("compile_identity")!=doc.at("dut").at("compile_identity")||
       r.at("raw_log_verified")!=true||r.at("formal_signoff")!=false)bad("original scenario receipt identity mismatch");
    const auto& proof=r.at("trustIdentity");
    if(!trust::valid_run(proof,run)||!proof.at("finish_reasons").empty()||proof.at("finish_version")!=proof.at("origin").at("version"))
        bad("original source/build/run identity not stable");
    const auto& origin=proof.at("origin");
    if(origin.at("project_id")!=doc.at("project_id")||origin.at("parameter_id")!=doc.at("dut").at("parameter_set_id")||
       origin.at("categories").at("ir")!=J(digest(J{{"document",ir_sha}})))bad("current/frozen canonical IR differs from original source/run receipt");
    auto plan=plan_of(doc);if(plan.is_null())bad("original C02 definition is unavailable");
    auto raw=receipt.parent_path()/sv::path_from_utf8(basename(text(r,"capture_file")));
    auto rawSha=hash(r,"capture_sha256");
    if(!physical(raw)||fs::file_size(raw)>max_log)bad("original raw log missing or oversized");
    if(sha256_file(raw)!=rawSha)bad("original raw log changed");
    coverage::Request q;q.project=project;q.receipt=receipt;q.log=raw;q.run=run;q.task=task;q.expected_digest=rawSha;
    auto report=coverage::analyze(q);
    if(report.at("evidence").at("state")!="complete"||report.at("evidence").at("qualification")!="scenario_receipt_limited"||
       report.at("evidence").at("plan_sha256")!=J(digest(plan)))bad("original C02 physical evidence not verifiable: "+report.at("evidence").value("reason",S{}));
    auto simHash=hash(r,"simulator_sha256");
    J build={{"compile_identity",doc.at("dut").at("compile_identity")},{"binary_sha256",simHash},
             {"graph_sha256",r.at("build_graph_sha256")},{"tool_material_sha256",origin.at("categories").at("tool")}};
    // External harness identity is real binary+source/run evidence, not a
    // declared Verilator/UVS version or a formal supported capability matrix.
    // Keep it separate from stamped canonical or differently qualified runs.
    J backend={{"profile",r.at("build_profile")},{"mode",origin.at("backend")},
               {"identity",origin.at("backend_identity")},{"capabilities",{{"functional_capture","OBSERVED"},
                 {"four_state","UNVERIFIED"},{"assertions","UNVERIFIED"},{"code_coverage","UNVERIFIED"}}},
               {"level","LIMITED"},{"qualification",r.at("qualification")}};
    auto group=config(doc,origin,build,backend,plan);
    const bool success=r.at("execution")=="completed"&&r.at("process_exit")==0&&report.at("evidence").at("original_audit")=="COMPLETE"&&
        (schema!="svut.scenario.run.v2"||r.at("schedule").at("status")=="COMPLETE");
    J taskrow={{"identity",identity(group,run,task,nullptr)},{"seed",originalSeed},{"case",task.substr(0,task.size()-rawSeed.size()-1)},
               {"status",success?"COMPLETE":"FAILED"},{"raw_sha256",rawSha},{"raw_file","original/"+sv::utf8(raw.filename())},
               {"coverage",report}};
    return {{"kind","scenario"},{"project_id",doc.at("project_id")},{"run_id",run},{"parent_run",nullptr},
            {"group",group},{"plan",plan},{"tasks",J::array({taskrow})}};
}
struct CopySet{
    std::vector<std::pair<fs::path,fs::path>> files;U size=0;
    void take(const fs::path& source,const fs::path& relative,U cap=max_log){
        if(!physical(source)||fs::file_size(source)>cap)bad("original evidence missing or exceeds its file bound");
        auto n=fs::file_size(source);if(files.size()>=max_files||n>max_capsule||size>max_capsule-n)bad("capture storage budget exceeded");
        size+=n;files.emplace_back(source,relative);
    }
    void install(const fs::path& target)const{
        for(const auto& [source,relative]:files){
            auto dest=target/relative;fs::create_directories(dest.parent_path());copy_evidence(source,dest);
        }
    }
};
bool stable_trust(const J& h,V run){
    if(!h.contains("trustIdentity"))return false;
    const auto& p=h.at("trustIdentity");
    return trust::valid_run(p,S(run))&&p.at("finish_reasons").empty()&&p.at("finish_version")==p.at("origin").at("version");
}
bool exact_history_ir(const fs::path& project,const J& h,V run){
    try{
        if(!stable_trust(h,run)||!h.at("trustIdentity").at("verified").get<bool>())return false;
        auto doc=ir::load(project);auto sha=sha256_file(project/ir::filename);
        const auto& origin=h.at("trustIdentity").at("origin");
        if(origin.at("project_id")!=doc.at("project_id")||origin.at("parameter_id")!=doc.at("dut").at("parameter_set_id")||
            origin.at("categories").at("ir")!=J(digest(J{{"document",sha}}))||
            doc.at("dut").at("compile_identity")!=J(ir::compile_fingerprint(doc)))return false;
        ProjectTree tree(project);ir::check_editor_sources(tree,doc,false);tree.verify();return true;
    }catch(...){return false;}
}
J history_run(const fs::path& project,const fs::path& history,bool use_ir){
    auto h=json(history);auto run=token(text(h,"runId"));auto originalProject=hash(h,"projectKey");
    if(h.at("version")!=2||h.at("kind")!="regression"||h.at("target")!="regress"||h.at("collected")!=true||
       h.value("sourceProblem",S{})!=""||h.at("logSubdirectory")!=J("run-"+run))bad("original D07 run manifest is not collected/scoped");
    auto logDir=project/"sim"/"log"/sv::path_from_utf8("run-"+run);
    if(!directory(logDir))bad("original D07 log folder unavailable");
    auto manifestPath=logDir/"triage_run.json";auto m=json(manifestPath);auto manifestSha=sha256_file(manifestPath);
    if(m.at("schema")!="svut.triage.run.v1"||m.at("run_id")!=run)bad("D07 native manifest run identity mismatch");
    const auto& context=m.at("context");
    for(auto [a,b]:{std::pair{"project","projectKey"},{"revision","sourceRevision"},{"build_inputs","sourceFingerprint"},
             {"rules_and_make","sourceMake"},{"model_and_options","sourceOptions"},{"profile","sourceProfile"},{"transactions","transactions"}})
        if(context.at(a)!=h.at(b))bad("D07 history differs from actual native launch context");
    for(auto d:{"project","revision","build_inputs","rules_and_make","model_and_options","effective_options"})hash(context,d);
    auto pairs=h.at("pairs");if(!pairs.is_array()||pairs.empty()||pairs.size()>max_tasks||h.at("total")!=pairs.size())
        bad("D07 history task inventory mismatch");
    J nativePairs=J::array();std::set<std::pair<S,S>> ids;
    for(const auto& p:pairs){
        auto tc=token(text(p,"testcase")),s=text(p,"seed",128);(void)seed(s,"manifest_u32",UINT32_MAX);
        if(!ids.emplace(tc,s).second)bad("duplicate D07 task/seed");
        nativePairs.push_back({{"case",tc},{"seed",s}});
    }
    if(m.at("pairs")!=nativePairs)bad("D07 expected task inventory changed");
    // The D07 production manifest has a real combined build/rules/options
    // identity, but not the independent canonical model/parameter/bin
    // declarations unless an original U04 proof supplies them. Unknown
    // identity is kept separate per run, rather than using today's project.
    J group={{"project",originalProject},{"dut",nullptr},{"revision",context.at("revision")},
      {"build",{{"build_inputs",context.at("build_inputs")},{"profile",context.at("profile")}}},
      {"parameter_set",nullptr},{"model",nullptr},{"rule_set",context.at("rules_and_make")},{"coverage_definition",nullptr},
      {"backend",{{"profile",context.at("profile")},{"effective_options",context.at("effective_options")},
                   {"capabilities",nullptr},{"level","UNVERIFIED"}}},
      {"source_identity",nullptr},{"unverified_scope",manifestSha},
      {"qualification","D07 actual launch/task receipt; canonical coverage identity unavailable"}};
    J plan=nullptr;
    if(use_ir){
        auto doc=ir::load(project);auto irSha=sha256_file(project/ir::filename);
        if(!stable_trust(h,run)||!h.at("trustIdentity").at("verified").get<bool>())bad("D07 original U04 proof not fully verified");
        const auto& t=h.at("trustIdentity");const auto& origin=t.at("origin");
        if(origin.at("project_id")!=doc.at("project_id")||origin.at("parameter_id")!=doc.at("dut").at("parameter_set_id")||
           origin.at("categories").at("ir")!=J(digest(J{{"document",irSha}})))bad("D07 frozen canonical source mismatch");
        plan=plan_of(doc);
        J build={{"native",t.at("build")},{"compile_identity",doc.at("dut").at("compile_identity")},{"launch_inputs",context.at("build_inputs")}};
        J backend={{"profile",context.at("profile")},{"identity",origin.at("backend_identity")},
          {"effective_options",context.at("effective_options")},{"level","UNVERIFIED"},
          {"capabilities",{{"functional_capture","PROOF_REQUIRED"},{"commercial_matrix","UNVERIFIED"}}}};
        group=config(doc,origin,build,backend,plan);
    }
    J parent=nullptr;
    if(h.contains("parentRun")&&!h.at("parentRun").is_null()&&h.at("parentRun")!=J("")){
        auto id=token(text(h,"parentRun"));if(id==run)bad("D07 parent run self-reference");parent=id;
    }
    J tasks=J::array();U derivedBytes=0;
    for(const auto& row:pairs){
        auto tc=text(row,"testcase"),rawSeed=text(row,"seed"),tag=tc+"_"+rawSeed;
        auto logName="sim_"+tag+".log",judgmentName="judgment_"+tag+".json";
        auto log=logDir/sv::path_from_utf8(logName),side=logDir/sv::path_from_utf8(judgmentName);
        J task={{"identity",identity(group,run,tag,parent)},{"seed",seed(rawSeed,"manifest_u32",UINT32_MAX)},
                {"case",tc},{"status","UNVERIFIED"},{"original_status",row.at("status")},
                {"raw_sha256",nullptr},{"raw_file",nullptr},{"coverage",nullptr}};
        try{
            if(!physical(log)||!physical(side)||fs::file_size(log)>max_log||fs::file_size(side)>max_json)
                bad("original D07 task log or judgment missing/oversized");
            auto sc=json(side);const auto ref="run-"+run+"/"+logName;
            auto actualSha=sha256_file(log);
            if(sc.at("run_manifest_sha256")!=manifestSha||sc.at("expected_event_run")!=run||
               sc.at("testcase")!=tc||sc.at("seed")!=rawSeed||sc.at("raw_sha256")!=actualSha||
               h.at("logFingerprints").at(ref)!=actualSha)bad("D07 task proof does not match original manifest/log/seed");
            S checked;auto outcome=judge::read_task(logDir,tc,rawSeed,run,&checked);
            auto actual=J::parse(outcome.json());
            if(checked!=actualSha||actual!=row.at("judgment")||actual!=sc.at("original_result")||
               outcome.status()!=row.at("status").get<S>()||!outcome.context.reasons.empty())bad("D07 original task judgment differs");
            task["raw_sha256"]=actualSha;task["raw_file"]="project/sim/log/run-"+run+"/"+logName;
            const bool pass=outcome.formal_pass()&&row.at("status")=="PASS";
            const bool failed=outcome.audit=="FAIL"||(outcome.audit=="COMPLETE"&&outcome.context.execution==judge::Execution::Failed);
            task["status"]=pass?"COMPLETE":failed?"FAILED":"UNVERIFIED";
            if(use_ir&&!plan.is_null()&&(pass||failed)){
                coverage::Request req;req.project=project;req.log=log;req.proof_dir=logDir;
                req.run=run;req.task=tag;req.case_name=tc;req.seed=rawSeed;req.expected_digest=actualSha;
                auto report=coverage::analyze(req);
                if(report.at("evidence").at("state")=="complete"&&report.at("evidence").at("qualification")=="original_task_digest_verified"&&
                   report.at("evidence").at("plan_sha256")==J(digest(plan)))task["coverage"]=std::move(report);
                else task["coverage_reason"]=report.at("evidence").at("reason");
            }else task["coverage_reason"]="canonical original C02/backend identity or task evidence unavailable";
        }catch(const std::exception& e){task["coverage_reason"]=e.what();}
        const U bytes=task.dump().size();
        if(bytes>max_derived||derivedBytes>max_derived-bytes)bad("derived D07 evidence exceeds 128 MiB summary budget; split run capture");
        derivedBytes+=bytes;tasks.push_back(std::move(task));
    }
    return {{"kind","history"},{"project_id",group.at("project")},{"run_id",run},{"parent_run",parent},
            {"group",group},{"plan",plan},{"tasks",tasks},{"native_manifest_sha256",manifestSha}};
}
J matrix_run(const fs::path& matrix,const J& observed);
U preflight_capsule(const fs::path& path){
    if(!directory(path))bad("capsule must be a physical directory");
    U bytes=0;std::size_t files=0;
    for(const auto& e:fs::recursive_directory_iterator(path)){
        if(e.is_symlink()||(!e.is_directory()&&!e.is_regular_file()))bad("nonphysical capsule artifact");
        if(e.is_directory())continue;
        auto n=e.file_size();
        if(++files>max_files||n>max_log||n>max_capsule||bytes>max_capsule-n)bad("oversized capsule file or storage budget exceeded");
        bytes+=n;
    }
    return bytes;
}
J load_capsule(const fs::path& path){
    if(!directory(path))bad("capsule must be a physical directory");
    auto m=verified(json(path/"manifest.json"),"capsule_sha256");
    if(m.at("schema")!="svut.coverage.capsule.v1"||m.at("formal_signoff")!=false||m.at("files")!=inventory(path))
        bad("capsule companion inventory missing or changed");
    auto irFile=path/"project"/ir::filename;
    J run;
    if(m.at("kind")=="scenario"){
        run=scene_receipt(path/"project",path/"original"/"receipt.json",sha256_file(irFile));
    }else if(m.at("kind")=="history"){
        run=history_run(path/"project",path/"original"/"history.json",m.at("canonical_ir").get<bool>());
    }else if(m.at("kind")=="matrix"){
        run=matrix_run(path/"matrix",sweep::inspect_archive(path/"matrix"));
        if(run.at("session_id")!=m.at("session_id"))bad("capsule E07 session identity differs");
    }else bad("unsupported capsule adapter");
    if(run.at("project_id")!=m.at("project_id")||
       (run.at("kind")!="matrix"&&run.at("run_id")!=m.at("run_id"))||
       m.at("files")!=inventory(path))bad("capsule original source/run evidence changed during inspection");
    run["capsule_sha256"]=m.at("capsule_sha256");return run;
}
U count(const J& n){if(!n.is_number_unsigned())bad("nonnegative integral measured count required");return n.get<U>();}
void add(U& into,U n){if(into>UINT64_MAX-n)bad("merged count overflow");into+=n;}
struct Sum{
    U known=0,missing=0;
    void take(const J& value,bool eligible=true){
        if(!eligible||value.is_null())++missing;else add(known,count(value));
    }
    J exact()const{return missing?J(nullptr):J(known);}
    J project(V unit)const{return {{"count",exact()},{"known_count",known},{"missing_tasks",missing},
        {"unit",unit},{"reason",missing?J("missing/unavailable measurement; known lower bound only"):J(nullptr)}};}
};
J rate(const J& n,const J& d,V unit,bool blocked){
    J r={{"numerator",n},{"denominator",d},{"unit",unit},{"value",nullptr}};
    if(blocked||n.is_null()||d.is_null()){r["state"]="unavailable";r["reason"]="failed, missing or unavailable evidence";}
    else if(!count(d)){r["state"]="not_reached";r["reason"]="zero denominator";}
    else{if(count(n)>count(d))bad("merged numerator exceeds same-unit denominator");
        r["state"]="available";r["reason"]=nullptr;r["value"]=static_cast<double>(count(n))/static_cast<double>(count(d));}
    return r;
}
constexpr std::array<const char*,16> fields={"generated","driven","accepted","offer_aborted","accepted_cancelled",
   "compared_transactions","matched_transactions","planned_outputs","completed_outputs","required","checked","missed","unknown","diff","waived","unreached"};
V unit(std::size_t i){return i<7?"input_transaction":i<9?"output_beat":"field_obligation";}
J first_choice(const J& old,const J& proposed){
    if(proposed.is_null())return old;if(old.is_null())return proposed;
    auto key=[](const J& p){return std::make_tuple(text(p,"run_id"),text(p,"task_id"),count(p.at("event_seq")));};
    return key(proposed)<key(old)?proposed:old;
}
struct Hit{
    Sum hits;U unknown=0;J first=nullptr;
    void take(const J& h,bool eligible,const J& task,const J& run){
        hits.take(h.at("hits"),eligible);if(!eligible)return;
        if(h.at("covered").is_null())++unknown;
        auto f=h.at("first");
        if(!f.is_null()){
            if(f.at("run_id")!=task.at("identity").at("run")||f.at("task_id")!=task.at("identity").at("task")||
               f.at("raw_sha256")!=task.at("raw_sha256"))bad("first hit locator not bound to original task");
            f["capsule_sha256"]=run.at("capsule_sha256");f["raw_file"]=task.at("raw_file");first=first_choice(first,f);
        }
    }
    bool incomplete()const{return hits.missing||unknown;}
    J project(U minimum,bool denominator)const{
        // A measured lower bound can be sufficient to prove a hit, but a
        // partial run cannot manufacture a complete aggregate percentage.
        return {{"hits",hits.exact()},{"known_hits",hits.known},{"missing_tasks",hits.missing},{"unknown_tasks",unknown},
            {"covered",!denominator?J(nullptr):hits.known>=minimum?J(true):incomplete()?J(nullptr):J(false)},
            {"first",first},{"reason",incomplete()?J("known lower bound; incomplete task/sample evidence"):J(nullptr)}};
    }
};
J group_summary(const J& group,const std::vector<J>& runs,bool blocked){
    std::array<Sum,fields.size()> counts;J runRows=J::array();bool tasksComplete=!blocked;
    auto plan=runs.front().at("plan");J points=J::array();
    std::vector<std::pair<Hit,Hit>> bins;std::map<S,std::size_t> index;
    if(!plan.is_null())for(const auto& p:plan.at("points")){
        index.emplace(text(p,"id"),bins.size());bins.emplace_back();points.push_back(p);
    }
    for(const auto& run:runs){
        if(run.at("group")!=group||run.at("plan")!=plan)bad("incompatible coverage configuration");
        J taskRows=J::array();
        for(const auto& task:run.at("tasks")){
            bool success=task.at("status")=="COMPLETE";
            tasksComplete=tasksComplete&&success;
            const auto& c=task.at("coverage");
            if(c.is_null()){tasksComplete=false;for(auto& sum:counts)sum.take(nullptr);for(auto& b:bins){b.first.hits.take(nullptr);b.second.hits.take(nullptr);}}
            else{
                auto& measured=c.at("funnel").at("counts");
                for(std::size_t i=0;i<fields.size();++i){const auto& item=measured.at(fields[i]);if(item.at("unit")!=J(S(unit(i))))bad("merged count unit mismatch");counts[i].take(item.at("count"));}
                if(c.at("points").size()!=index.size())bad("original coverage definitions incomplete");
                std::set<S> seen;
                for(const auto& p:c.at("points")){
                    auto id=text(p,"id");auto it=index.find(id);
                    if(it==index.end()||!seen.insert(id).second)bad("unknown/duplicate coverage bin");
                    auto i=it->second;const auto& declared=points.at(i);
                    if(p.at("phase")!=declared.at("phase")||p.at("min_hits")!=declared.at("min_hits")||p.at("disposition")!=declared.at("disposition"))
                        bad("original bin schema mismatch");
                    bins[i].first.take(p.at("stimulated"),true,task,run);
                    bins[i].second.take(p.at("verified"),success,task,run);
                }
            }
            J row=task;row.erase("coverage");taskRows.push_back(std::move(row));
        }
        runRows.push_back({{"run_id",run.at("run_id")},{"parent_run",run.at("parent_run")},{"capsule_sha256",run.at("capsule_sha256")},{"tasks",taskRows}});
    }
    J aggregated=J::object(),unavailableMetrics=J::array();bool funnelComplete=tasksComplete;
    for(std::size_t i=0;i<fields.size();++i){
        aggregated[fields[i]]=counts[i].project(unit(i));
        if(counts[i].missing){funnelComplete=false;unavailableMetrics.push_back(fields[i]);}
    }
    J rates=J::object();
    for(auto [name,n,d]:std::array<std::tuple<const char*,std::size_t,std::size_t>,4>{{
        {"accepted_per_driven",2,1},{"compared_per_accepted",5,2},{"completed_per_planned",8,7},{"checked_per_required",10,9}}})
        rates[name]=rate(aggregated.at(fields[n]).at("count"),aggregated.at(fields[d]).at("count"),unit(n),!tasksComplete);
    bool stimulatedComplete=tasksComplete&&!plan.is_null(),verifiedComplete=stimulatedComplete;U denom=0,stim=0,ver=0,illegal=0;
    for(std::size_t i=0;i<bins.size();++i){
        auto& p=points.at(i);auto min=count(p.at("min_hits"));bool normal=p.at("disposition")=="normal";
        p["in_denominator"]=normal;p["stimulated"]=bins[i].first.project(min,normal);p["verified"]=bins[i].second.project(min,normal);
        if(normal){
            ++denom;stimulatedComplete&=!bins[i].first.incomplete();verifiedComplete&=!bins[i].second.incomplete();
            if(p.at("stimulated").at("covered")==true)++stim;if(p.at("verified").at("covered")==true)++ver;
        }else if(p.at("disposition")=="illegal"){p["illegal_hits"]=bins[i].first.hits.known;add(illegal,bins[i].first.hits.known);}
    }
    if(illegal){stimulatedComplete=false;verifiedComplete=false;}
    auto sr=rate(J(stim),J(denom),"coverage_bin",!stimulatedComplete);
    auto vr=rate(J(ver),J(denom),"coverage_bin",!verifiedComplete);
    // Known hit/denominator counts survive a partial aggregate. Do not
    // render them as a complete percentage while unobserved tasks remain.
    const bool functionalComplete=stimulatedComplete&&verifiedComplete;
    return {{"group_id",digest(group)},{"identity",group},{"runs",runRows},{"complete",functionalComplete&&funnelComplete},
        {"functional_complete",functionalComplete},{"funnel_complete",funnelComplete},{"unavailable_metrics",unavailableMetrics},
        {"formal_signoff",false},{"funnel",{{"counts",aggregated},{"rates",rates}}},{"points",points},
        {"point_coverage",{{"stimulated",sr},{"verified",vr}}},{"illegal_hits",illegal}};
}
J matrix_run(const fs::path& matrix,const J& observed){
    auto p=json(matrix/"plan.json");const auto planSha=hash(p,"plan_sha256");
    if(observed.at("schema")!="svut.parameter-sweep.status.v1"||observed.at("plan_sha256")!=planSha||observed.at("run_active")!=false)
        bad("E07 matrix is not a frozen inactive session");
    // W41 historical producer before project_id was added had a real plan
    // IR digest/attempt inventory, but no persisted base-project identity.
    // Preserve null explicitly; use a private session scope only for
    // deduplication, never substitute the current project or variant id.
    const auto projectId=p.value("project_id",J(nullptr));
    if(!projectId.is_null()&&!hex(projectId.get<S>(),32))bad("invalid E07 captured project id");
    J views=J::array();std::set<S> allRuns;U derivedBytes=0;
    for(const auto& g:observed.at("groups")){
        J group={{"project",projectId},{"dut",nullptr},{"revision",p.at("project_ir_sha256")},
          {"build",{{"native_cache_key",g.at("native_cache_key")},{"declaration_sha256",g.value("declaration_sha256",J(nullptr))}}},
          {"parameter_set",{{"id",g.at("group_id")},{"name",g.at("name")},{"values",g.value("values",g.at("requested"))}}},
          {"model",nullptr},{"rule_set",nullptr},{"coverage_definition",nullptr},
          {"backend",{{"tools",p.at("tools")},{"capabilities",nullptr},{"level","LIMITED"}}},
          {"qualification","actual E07 matrix task evidence; no original C02 coverage bins or formal signoff"},
          {"source_identity",p.at("project_ir_sha256")}};
        if(projectId.is_null())group["unverified_scope"]=planSha;
        std::map<S,J> byRun;J expected=J::array();
        for(const auto& t:observed.at("tasks"))if(t.at("group_id")==g.at("group_id")){
            auto value=text(t,"seed",128);auto s=seed(value,"matrix_u64",UINT64_MAX);
            if(t.contains("seed_raw")){
                auto original=seed(text(t,"seed_raw",128),"matrix_u64",UINT64_MAX);
                if(original.at("decimal")!=s.at("decimal"))bad("E07 original/normalized seed mismatch");
                s=std::move(original);
            }else{s["raw"]=nullptr;s["reason"]="original spelling not collected by historical E07 producer";}
            auto id=hash(t,"task_id");auto tc=text(t,"case");
            J expectedTask={{"task_id",id},{"case",tc},{"seed",s},{"status",t.at("state")},{"attempts",J::array()}};
            if(t.contains("attempts")){
                J parent=nullptr;std::size_t attemptNo=0;
                for(const auto& a:t.at("attempts")){
                    auto num=std::to_string(++attemptNo);auto directoryName="attempt-"+S(7-num.size(),'0')+num;
                    auto rel=fs::path("tasks")/sv::path_from_utf8(id)/sv::path_from_utf8(directoryName);
                    auto expectedRelative=sv::utf8(rel);
                    if(a.at("attempt")!=expectedRelative)bad("E07 attempt directory identity differs");
                    auto folder=matrix/rel;J originalRun=nullptr,result=nullptr;
                    if(a.contains("result")){
                        auto r=verified(json(folder/"result.json"),"result_sha256");
                        if(r.at("result_sha256")!=a.at("result").at("result_sha256")||
                           r.at("task_id")!=id||r.at("plan_sha256")!=planSha||r.at("seed")!=value||
                           r.at("group_id")!=t.at("group_id"))bad("E07 actual task result differs from validated artifact inventory");
                        originalRun=text(r,"run_id",32);result=a.at("result");
                    }else if(physical(folder/"start.json")){
                        auto start=json(folder/"start.json");
                        if(start.at("task_id")==id&&start.at("plan_sha256")==planSha)originalRun=text(start,"run_id",32);
                    }
                    J row={{"attempt",directoryName},{"status",a.at("state")},{"run_id",originalRun},{"result",result},
                           {"seed",s},{"case",tc},{"task_id",id},{"coverage",nullptr}};
                    if(originalRun.is_string()){
                        auto rid=originalRun.get<S>();if(!hex(rid,32))bad("E07 native execution run id invalid");
                        if(physical(matrix/sv::path_from_utf8("run-"+rid+".json"))){
                            auto end=json(matrix/sv::path_from_utf8("run-"+rid+".json"));
                            if(end.at("run_id")!=rid||end.at("plan_sha256")!=planSha)bad("E07 native finish identity differs");
                        }else if(!result.is_null()&&a.at("state")=="SMOKE_PASS"){
                            // A missing session finish cannot be promoted to
                            // a complete execution even if a child terminated.
                            row["status"]="UNVERIFIED_SESSION_END";
                        }
                        allRuns.insert(rid);row["identity"]=identity(group,rid,id,parent);
                        auto [it,created]=byRun.try_emplace(rid,J::array());(void)created;
                        it->second.push_back(row);parent=rid;
                    }
                    expectedTask["attempts"].push_back(row);
                }
            }
            expected.push_back(std::move(expectedTask));
        }
        J runs=J::array();for(auto& [rid,tasks]:byRun)runs.push_back({{"run_id",rid},{"tasks",tasks}});
        J counts=J::object();
        for(std::size_t i=0;i<fields.size();++i)counts[fields[i]]=J{{"count",nullptr},{"known_count",0},{"unit",unit(i)},
            {"reason","E07 task results have no original C02 physical coverage capture"}};
        J unavailable={{"value",nullptr},{"state","unavailable"},{"reason","no original C02 coverage definition/capture"}};
        views.push_back({{"group_id",digest(group)},{"identity",group},{"runs",runs},{"expected_tasks",expected},
            {"complete",false},{"functional_complete",false},{"funnel_complete",false},
            {"formal_signoff",false},{"funnel",{{"counts",counts},{"rates",J::object()}}},{"points",J::array()},
            {"point_coverage",{{"stimulated",unavailable},{"verified",unavailable}}},{"illegal_hits",nullptr},{"adapter","E07"}});
        const U bytes=views.back().dump().size();
        if(bytes>max_derived||derivedBytes>max_derived-bytes)bad("derived matrix evidence exceeds 128 MiB summary budget");
        derivedBytes+=bytes;
    }
    return {{"kind","matrix"},{"project_id",projectId},{"session_id",planSha},
            {"run_ids",allRuns},{"groups",views},{"summary",observed.at("summary")}};
}
} // namespace

Json capture_scene(const fs::path& requested,const fs::path& requestReceipt,const fs::path& out){
    const auto project=fs::canonical(requested),receipt=fs::canonical(requestReceipt);
    if(!physical(requestReceipt))bad("original receipt must be a physical file");
    auto irPath=project/ir::filename;auto irSha=sha256_file(irPath);auto doc=ir::load(project);
    ProjectTree tree(project);ir::check_editor_sources(tree,doc,false);tree.verify();
    if(doc.at("dut").at("compile_identity")!=J(ir::compile_fingerprint(doc)))bad("canonical compile identity changed");
    auto result=scene_receipt(project,receipt,irSha);
    Publication pub(out);
    fs::create_directory(pub.out/"project");fs::create_directory(pub.out/"original");
    auto r=json(receipt);auto rawName=basename(text(r,"capture_file"));
    if(rawName=="receipt.json")bad("original raw and receipt name conflict");
    const auto raw=receipt.parent_path()/sv::path_from_utf8(rawName);
    copy_evidence(irPath,pub.out/"project"/ir::filename,max_json);
    copy_evidence(receipt,pub.out/"original"/"receipt.json",max_json);
    copy_evidence(raw,pub.out/"original"/sv::path_from_utf8(rawName));
    auto frozen=scene_receipt(pub.out/"project",pub.out/"original"/"receipt.json",sha256_file(pub.out/"project"/ir::filename));
    if(frozen!=result||sha256_file(irPath)!=irSha)bad("original scene changed while freezing");
    ir::check_editor_sources(tree,doc,false);tree.verify();
    return pub.publish({{"kind","scenario"},{"project_id",result.at("project_id")},{"run_id",result.at("run_id")}});
}

Json capture_history(const fs::path& requested,const fs::path& requestHistory,const fs::path& out){
    if(!physical(requestHistory))bad("original D07 history must be a physical file");
    auto project=fs::canonical(requested),history=fs::canonical(requestHistory);
    auto h=json(history);auto native=triage::load_history(project,history);
    if(!native.verified_context)bad("original D07 production context could not be verified");
    const auto useIr=exact_history_ir(project,h,native.run);
    auto result=history_run(project,history,useIr);
    CopySet files;files.take(history,"original/history.json",max_json);
    if(useIr)files.take(project/ir::filename,fs::path("project")/ir::filename,max_json);
    auto relative=fs::path("sim")/"log"/sv::path_from_utf8("run-"+native.run);auto logs=project/relative;
    files.take(logs/"triage_run.json",fs::path("project")/relative/"triage_run.json",max_json);
    for(const auto& [key,task]:native.tasks){
        (void)task;auto tag=key.testcase+"_"+key.seed;
        for(auto file:{"sim_"+tag+".log","judgment_"+tag+".json"}){
            auto src=logs/sv::path_from_utf8(file);
            if(physical(src))files.take(src,fs::path("project")/relative/sv::path_from_utf8(file));
        }
    }
    Publication pub(out);files.install(pub.out);
    auto frozen=history_run(pub.out/"project",pub.out/"original"/"history.json",useIr);
    if(frozen!=result||history_run(project,history,useIr)!=result)bad("original D07 task inventory changed while freezing");
    return pub.publish({{"kind","history"},{"project_id",result.at("project_id")},{"run_id",result.at("run_id")},{"canonical_ir",useIr}});
}

Json capture_matrix(const fs::path& requested,const fs::path& out){
    if(!directory(requested))bad("original E07 matrix session must be a physical directory");
    auto session=fs::canonical(requested);auto before=sweep::status(session);
    if(before.at("run_active")!=false)bad("wait until the actual E07 session is no longer active");
    auto result=matrix_run(session,before);
    CopySet files;files.take(session/"plan.json","matrix/plan.json",max_json);
    if(physical(session/"active.json"))files.take(session/"active.json","matrix/active.json",max_json);
    for(const auto& e:fs::directory_iterator(session)){
        auto n=sv::utf8(e.path().filename());
        if(n.starts_with("run-")&&n.ends_with(".json")){
            if(n.size()!=41||!hex(V(n).substr(4,32),32))bad("unexpected E07 finish receipt path");
            files.take(e.path(),fs::path("matrix")/e.path().filename(),max_json);
        }
    }
    auto tasks=session/"tasks";
    if(fs::exists(fs::symlink_status(tasks))){
        if(!directory(tasks))bad("E07 task inventory must be physical");
        for(const auto& e:fs::recursive_directory_iterator(tasks)){
            if(e.is_symlink()||(!e.is_regular_file()&&!e.is_directory()))bad("nonphysical original E07 task artifact");
            if(e.is_directory())continue;
            files.take(e.path(),fs::path("matrix")/sv::path_from_utf8(relname(e.path(),session)));
        }
    }
    Publication pub(out);files.install(pub.out);
    auto frozen=sweep::inspect_archive(pub.out/"matrix");
    if(frozen!=before||sweep::status(session)!=before||matrix_run(pub.out/"matrix",frozen)!=result)
        bad("original E07 attempt inventory changed while freezing");
    return pub.publish({{"kind","matrix"},{"project_id",result.at("project_id")},{"session_id",result.at("session_id")}});
}

Json summarize(const std::vector<fs::path>& inputs){
    if(inputs.empty()||inputs.size()>max_inputs)bad("one to 128 explicit capsules required");
    std::map<std::pair<S,S>,J> unique,matrices;std::set<std::pair<S,S>> conflicted,matrixConflicts;
    J conflicts=J::array(),diagnostics=J::array();U duplicates=0,importedBytes=0,derivedBytes=0;bool invalid=false;
    auto budget=[&](const J& run){
        U bytes=run.dump().size();
        if(bytes>max_derived||derivedBytes>max_derived-bytes)bad("derived coverage exceeds 128 MiB summary budget; split input capsules");
        derivedBytes+=bytes;
    };
    for(const auto& path:inputs){
        try{
            const auto size=preflight_capsule(path);
            if(size>max_import_bytes||importedBytes>max_import_bytes-size)bad("combined capsule import exceeds 4 GiB budget; split inputs");
            importedBytes+=size;
            auto run=load_capsule(path);
            if(run.at("kind")=="matrix"){
                auto id=text(run,"session_id");
                auto scope=run.at("project_id").is_null()?"unbound-session:"+id:text(run,"project_id");
                auto key=std::make_pair(scope,id);
                auto it=matrices.find(key);
                if(it!=matrices.end()){
                    if(it->second==run){add(duplicates,run.at("run_ids").size());continue;}
                    matrixConflicts.insert(key);invalid=true;
                    conflicts.push_back({{"project",key.first},{"session",key.second},{"reason","different E07 session snapshots; do not combine potentially overlapping attempts"}});
                }else{budget(run);matrices.emplace(key,std::move(run));}
                continue;
            }
            auto key=std::make_pair(text(run,"project_id"),text(run,"run_id"));
            auto it=unique.find(key);
            if(it!=unique.end()){
                if(it->second==run){++duplicates;continue;}
                conflicted.insert(key);invalid=true;conflicts.push_back({{"project",key.first},{"run",key.second},{"reason","same run ID has different retained proof/inventory"}});
            }else{budget(run);unique.emplace(key,std::move(run));}
        }catch(const std::exception& e){invalid=true;diagnostics.push_back({{"capsule",sv::utf8(path)},{"reason",e.what()}});}
    }
    std::map<S,std::vector<J>> groups;
    std::size_t totalTasks=0;
    for(const auto& [key,run]:unique)if(!conflicted.contains(key)){
        totalTasks+=run.at("tasks").size();if(totalTasks>max_tasks)bad("merged task count bound exceeded");
        groups[digest(run.at("group"))].push_back(run);
    }
    std::set<std::pair<S,S>> actualRuns;
    for(const auto& [key,run]:unique)if(!conflicted.contains(key))actualRuns.insert(key);
    J views=J::array(),matrixViews=J::array(),matrixSessions=J::array();
    for(const auto& [key,m]:matrices)if(!matrixConflicts.contains(key)){
        bool collision=false;
        for(const auto& id:m.at("run_ids"))if(actualRuns.contains({key.first,id.get<S>()}))collision=true;
        if(collision){invalid=true;conflicts.push_back({{"project",key.first},{"session",key.second},{"reason","overlapping actual E07 run identity"}});continue;}
        for(const auto& id:m.at("run_ids"))actualRuns.emplace(key.first,id.get<S>());
        matrixSessions.push_back({{"session_id",key.second},{"project_id",m.at("project_id")},{"summary",m.at("summary")},{"run_ids",m.at("run_ids")}});
        for(auto g:m.at("groups")){g["capsule_sha256"]=m.at("capsule_sha256");matrixViews.push_back(std::move(g));}
    }
    bool complete=!invalid&&!groups.empty()&&matrices.empty();
    for(const auto& [id,runs]:groups){
        auto v=group_summary(runs.front().at("group"),runs,invalid);complete=complete&&v.at("complete").get<bool>();
        views.push_back(std::move(v));
    }
    for(auto& v:matrixViews)views.push_back(std::move(v));
    return {{"schema","svut.coverage.merge.v1"},{"formal_signoff",false},{"complete",complete},{"accepted",!invalid},
        {"unique_runs",actualRuns.size()},{"duplicate_runs",duplicates},{"conflicts",conflicts},
        {"diagnostics",diagnostics},{"groups",views},{"matrix_sessions",matrixSessions},
        {"first_hit_order","deterministic run/task/event identity, not chronology across runs"}};
}
Json locate(const fs::path& capsule,const J& supplied){
    auto run=load_capsule(capsule);
    if(run.at("kind")=="matrix"||supplied.at("capsule_sha256")!=run.at("capsule_sha256"))bad("first-hit capsule identity differs");
    auto locator=supplied;locator.erase("capsule_sha256");locator.erase("raw_file");
    for(const auto& task:run.at("tasks")){
        if(task.at("identity").at("run")!=locator.at("run_id")||task.at("identity").at("task")!=locator.at("task_id")||
           task.at("raw_sha256")!=locator.at("raw_sha256")||task.at("raw_file")!=supplied.at("raw_file")||
           task.at("coverage").is_null())continue;
        bool exact=false;
        for(const auto& p:task.at("coverage").at("points"))
            for(auto column:{"stimulated","verified"})
                if(p.at(column).at("first")==locator)exact=true;
        if(!exact)bad("requested first hit is not an original C02 locator");
        auto raw=capsule/sv::path_from_utf8(task.at("raw_file").get<S>());
        if(!physical(raw)||J(sha256_file(raw))!=locator.at("raw_sha256"))bad("original raw event data missing or changed");
        auto out=supplied;out["raw_path"]=sv::utf8(fs::canonical(raw));return out;
    }
    bad("requested original task absent from capsule");
}
int cli(const std::vector<S>& args){
    if(args.size()==7&&args[1]=="capture"&&args[3]=="--receipt"&&args[5]=="--out"){
        std::cout<<capture_scene(sv::path_from_utf8(args[2]),sv::path_from_utf8(args[4]),sv::path_from_utf8(args[6])).dump(2)<<'\n';return 0;
    }
    if(args.size()==7&&args[1]=="capture"&&args[3]=="--history"&&args[5]=="--out"){
        std::cout<<capture_history(sv::path_from_utf8(args[2]),sv::path_from_utf8(args[4]),sv::path_from_utf8(args[6])).dump(2)<<'\n';return 0;
    }
    if(args.size()==5&&args[1]=="capture-matrix"&&args[3]=="--out"){
        std::cout<<capture_matrix(sv::path_from_utf8(args[2]),sv::path_from_utf8(args[4])).dump(2)<<'\n';return 0;
    }
    if(args.size()==5&&args[1]=="locate"&&args[3]=="--locator"){
        if(args[4].size()>65536)bad("first hit locator exceeds bound");
        std::cout<<locate(sv::path_from_utf8(args[2]),ir::parse(args[4],"C04 first hit")).dump(2)<<'\n';return 0;
    }
    if(args.size()>=3&&args[1]=="summarize"){
        std::vector<fs::path> paths;for(std::size_t i=2;i<args.size();++i)paths.push_back(sv::path_from_utf8(args[i]));
        auto result=summarize(paths);auto rendered=result.dump(2);
        if(rendered.size()>max_json)bad("merged summary output exceeds 64 MiB; split input capsules");
        std::cout<<rendered<<'\n';return result.at("accepted")==true?0:1;
    }
    bad("Usage: svut coverage-merge capture PROJECT (--receipt RECEIPT | --history HISTORY) --out NEW_DIR | capture-matrix SESSION --out NEW_DIR | summarize CAPSULE [CAPSULE ...]");
}
}
