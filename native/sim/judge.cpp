#include "sim/judge.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/csr_protocol.hpp"
#include "sim/id_order_evidence.hpp"
#include "sim/csr_behavior_evidence.hpp"
#include "sim/multiclock.hpp"
#include "core/dpi_model.hpp"
#include "core/burst_protocol.hpp"
#include "sim/burst_evidence.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace svut::judge {
namespace fs=std::filesystem;
using std::string;
using J=nlohmann::json;
Execution execution_from(std::string_view s) {
    for (const auto e:{Execution::NotStarted,Execution::Running,Execution::Success,Execution::Failed,
                       Execution::Timeout,Execution::Cancelled,Execution::ToolError})
        if (execution_key(e)==s) return e;
    throw std::invalid_argument("Invalid execution");
}
string execution_key(Execution e) {
    switch(e) {
    case Execution::NotStarted:return "NOT_STARTED";
    case Execution::Running:return "RUNNING";
    case Execution::Success:return "SUCCESS";
    case Execution::Failed:return "FAILED";
    case Execution::Timeout:return "TIMEOUT";
    case Execution::Cancelled:return "CANCELLED";
    case Execution::ToolError:return "TOOL_ERROR";
    }
    throw std::invalid_argument("Invalid execution");
}
void validate(const Context& c) {
    if (c.qualification!="FULL" && c.qualification!="LIMITED" && c.qualification!="UNSUPPORTED")
        throw std::invalid_argument("Invalid qualification");
    if(c.expected_auxiliaries.size()>1024)throw std::invalid_argument("Too many auxiliary requirements");
    for(const auto& [id,kind]:c.expected_auxiliaries){
        const bool p09=id.starts_with("p09_"),p10=id.starts_with("p10_");
        if(id.size()!=28||id.find_first_not_of("0123456789abcdef",4)!=string::npos||
           (!p09&&!p10)||(p09&&kind!="APB4"&&kind!="AXI4_LITE")||
           (p10&&kind!="SRAM"&&kind!="REQ_ACK"&&kind!="SINK"))
            throw std::invalid_argument("Invalid auxiliary identity");
    }
    for(const auto& [id,counts]:c.expected_csr_counts)
        if(!id.starts_with("p09_")||!c.expected_auxiliaries.contains(id)||!counts.first||!counts.second)
            throw std::invalid_argument("Invalid CSR plan denominator");
    for(const auto& [id,kind]:c.expected_auxiliaries){
        (void)kind;if(id.starts_with("p09_")&&!c.expected_csr_counts.contains(id))
            throw std::invalid_argument("Missing frozen CSR plan denominator");
    }
    if(!c.expected_extension_evidence.is_object() || c.expected_extension_evidence.size()>5 ||
       c.expected_extension_evidence.dump().size()>2*1024*1024)
        throw std::invalid_argument("Invalid extension evidence scope");
    for(const auto& [name,contract]:c.expected_extension_evidence.items()){
        if((name!="P06"&&name!="P07"&&name!="S11"&&name!="S12"&&name!="F09")||!contract.is_object()||contract.empty())
            throw std::invalid_argument("Invalid frozen extension contract");
    }
    if (c.reasons.size()>100) throw std::invalid_argument("Too many stale reasons");
    for(const auto& reason:c.reasons)
        if(reason.empty() || reason.size()>4096) throw std::invalid_argument("Invalid stale reason");
}
Context environment() {
    Context ctx;
    if (auto* v=std::getenv("SVUT_QUALIFICATION");v && *v) ctx.qualification=v;
    if (auto* v=std::getenv("SVUT_SMOKE");v && *v) {
        if (string(v)!="0" && string(v)!="1") throw std::invalid_argument("Invalid SVUT_SMOKE");
        ctx.smoke=string(v)=="1";
    }
    if (auto* v=std::getenv("SVUT_STALE_REASON");v && *v) ctx.reasons.push_back(v);
    validate(ctx);
    return ctx;
}
void bind_project(Context& ctx,const fs::path& project) {
    const auto canonical=project/ir::filename;
    if(!fs::exists(canonical))return; // Legacy projects have no declared adapter inventory.
    const auto doc=ir::load(project);
    const auto& ext=doc.at("extensions");
    auto upper=[](string s){for(char& c:s)if(c>='a'&&c<='z')c=char(c-'a'+'A');return s;};
    auto claim=[&](const J& row,const char* key){
        if(!ctx.expected_auxiliaries.emplace(row.at("id").get<string>(),upper(row.at(key).get<string>())).second)
            throw std::invalid_argument("Duplicate auxiliary identity");
    };
    if(ext.contains("control_plane")){
        const auto& control=ext.at("control_plane");
        claim(control,"protocol");
        std::uint64_t commands=0,data=0;
        for(const auto& phase:control.at("phases")){
            commands+=phase.at("commands").size();data+=phase.at("data").size();
        }
        ctx.expected_csr_counts.emplace(control.at("id").get<string>(),std::pair{commands,data});
    }
    if(ext.contains("p10_responders"))
        for(const auto& row:ext.at("p10_responders").at("responders"))claim(row,"kind");
    if(auto scope=id_order_evidence::expected_scope(doc);!scope.is_null())ctx.expected_extension_evidence["P06"]=std::move(scope);
    if(auto scope=csr::behavior_manifest(doc);!scope.empty())ctx.expected_extension_evidence["S11"]=std::move(scope);
    if(auto scope=multiclock::expected_scope(doc);!scope.empty())ctx.expected_extension_evidence["P07"]=std::move(scope);
    if(dpi_model::enabled(doc))ctx.expected_extension_evidence["F09"]=dpi_model::identity(doc);
    if(auto scope=burst::expected_scope(doc);!scope.is_null())ctx.expected_extension_evidence["S12"]=std::move(scope);
    validate(ctx);
}
J auxiliary_scope(const Context& ctx){
    J out=J::object();
    if(!ctx.expected_auxiliaries.empty())out["expected_auxiliaries"]=ctx.expected_auxiliaries;
    if(!ctx.expected_csr_counts.empty())out["expected_csr_counts"]=ctx.expected_csr_counts;
    if(!ctx.expected_extension_evidence.empty())out["expected_extension_evidence"]=ctx.expected_extension_evidence;
    return out;
}
void read_auxiliary_scope(Context& ctx,const J& j){
    ctx.expected_auxiliaries=j.value("expected_auxiliaries",std::map<string,string>{});
    ctx.expected_csr_counts=j.value("expected_csr_counts",std::map<string,std::pair<std::uint64_t,std::uint64_t>>{});
    ctx.expected_extension_evidence=j.value("expected_extension_evidence",J::object());
    validate(ctx);
}
bool same_auxiliary_scope(const Context& a,const Context& b){
    return a.expected_auxiliaries==b.expected_auxiliaries&&a.expected_csr_counts==b.expected_csr_counts&&a.expected_extension_evidence==b.expected_extension_evidence;
}
bool Outcome::formal_pass() const {
    return context.execution==Execution::Success && audit=="COMPLETE" &&
           context.qualification=="FULL" && !context.smoke && context.reasons.empty();
}
bool Outcome::smoke_pass() const {
    return context.smoke && context.execution==Execution::Success && audit=="COMPLETE" &&
           context.qualification!="UNSUPPORTED" && context.reasons.empty();
}
string Outcome::status() const {
    if (context.execution==Execution::Timeout) return "TIMEOUT";
    if (audit=="INVALID") return "ERROR";
    if (audit=="FAIL") return "FAIL";
    if (context.execution==Execution::Failed || context.execution==Execution::ToolError) return "ERROR";
    if (formal_pass()) return "PASS";
    if (audit=="UNVERIFIED" && reason=="missing terminal result" && context.execution==Execution::Success)
        return "ERROR";
    if (smoke_pass()) return "SMOKE_PASS";
    return "UNCHECKED";
}
string Outcome::json() const {
    J src=J::array();
    for (const auto& x:sources)
        src.push_back({{"source",x.source},{"kind",x.kind},{"line",x.line},{"count",x.count}});
    J out={{"execution",execution_key(context.execution)},{"audit",audit},{"qualification",context.qualification},
       {"reason",reason},{"failure_sources",src},{"first_cause",src.empty()?J(nullptr):src.front()},
       {"staleness",{{"state",context.reasons.empty()?"CURRENT":"STALE"},{"reasons",context.reasons}}},
       {"formal_pass",formal_pass()},{"smoke_pass",smoke_pass()},{"status",status()}};
    out.update(auxiliary_scope(context));
    return out.dump();
}
Outcome evaluate(const audit::Result& r,Context ctx) {
    validate(ctx);
    // Evidence may restrict requested eligibility, never increase it.
    if(r.lightweight_backend) {
        if(ctx.qualification=="FULL")ctx.qualification="LIMITED";
        ctx.smoke=true;
    }
    // A detached dynamic scenario's raw log can demonstrate physical
    // P08/F06 evidence, but cannot certify the bound program and per-tick
    // original execution or upgrade the unauthenticated backend. Even a
    // caller requesting FULL may only obtain LIMITED scope.
    if(r.scenario_event&&ctx.qualification=="FULL")ctx.qualification="LIMITED";
    if(((r.p06.is_object()&&r.p06.value("present",false)&&!ctx.expected_extension_evidence.contains("P06"))||
        (r.s11.seen&&!ctx.expected_extension_evidence.contains("S11"))||
        (r.p07&&r.p07->verify(J::object()).value("available",false)&&!ctx.expected_extension_evidence.contains("P07"))||
        (r.f09.seen&&!ctx.expected_extension_evidence.contains("F09"))||
        (r.s12.is_object()&&r.s12.value("present",false)&&!ctx.expected_extension_evidence.contains("S12")))&&ctx.qualification=="FULL")ctx.qualification="LIMITED";
    if(r.f09.tool_error&&(ctx.execution==Execution::Success||ctx.execution==Execution::Failed))
        ctx.execution=Execution::ToolError;
    if (r.timeout && (ctx.execution==Execution::Success || ctx.execution==Execution::Failed))
        ctx.execution=Execution::Timeout;
    Outcome out{ctx,r.verdict,r.reason,r.sources};
    if (r.events.began && ((!ctx.expected_event_run.empty() && r.events.run!=ctx.expected_event_run) ||
                           (!ctx.expected_event_task.empty() && r.events.task!=ctx.expected_event_task))) {
        out.audit="INVALID"; out.reason="event run/task identity does not match launched task";
        out.sources.push_back({"EVENT","IDENTITY_MISMATCH",0,1});
    }
    if(!ctx.expected_auxiliaries.empty()){
        std::map<string,string> actual;
        bool duplicate=false;
        for(const auto& a:r.auxiliary_receipts)duplicate|=!actual.emplace(a.id,a.kind).second;
        if(duplicate||actual!=ctx.expected_auxiliaries){
            out.audit="INVALID";out.reason="auxiliary receipt inventory does not match frozen project";
            if(std::none_of(out.sources.begin(),out.sources.end(),[](const auto& cause){
                return cause.source=="AUX"&&cause.kind=="AUX_IDENTITY_MISMATCH";
            }))out.sources.push_back({"AUX","AUX_IDENTITY_MISMATCH",0,1});
        }
    }
    if(out.audit=="COMPLETE")for(const auto& [id,expected]:ctx.expected_csr_counts){
        auto witness=std::find_if(r.auxiliary_receipts.begin(),r.auxiliary_receipts.end(),[&](const auto& row){return row.id==id;});
        if(witness==r.auxiliary_receipts.end()||witness->completed<expected.first||witness->data!=expected.second||
           !r.elastic||r.elastic->accepted!=expected.second||r.elastic->completed!=expected.second||
           r.elastic->pending||r.elastic->cancelled||!r.events.complete()){
            out.audit="INVALID";out.reason="CSR execution evidence does not match frozen command and data plan";
            out.sources.push_back({"P09","CSR_PLAN_PROOF_MISMATCH",0,1});break;
        }
    }
    // Fail closed until each declared typed extension is independently
    // verified; a self-consistent lower-level PASS is not that proof.
    for(const auto& [name,contract]:ctx.expected_extension_evidence.items()){
        bool verified=false;string why;
        if(name=="P06"){
            verified=r.p06.is_object()&&r.p06.value("present",false)&&r.p06.value("valid",false)&&
                r.p06.value("closed",false)&&r.p06.at("scope")==contract&&r.elastic&&r.elastic->mode=="id_ordered"&&r.events.complete()&&
                r.p06.value("run_id",string{})==r.events.run&&r.p06.value("task_id",string{})==r.events.task;
            if(!verified)why="P06 actual ID ledger differs from frozen physical protocol";
        }else if(name=="S11")verified=csr_behavior::verify(r.s11,contract,why);
        else if(name=="P07"){
            if(r.p07){auto result=r.p07->verify(contract,false);verified=result.value("complete",false);why=result.value("reason",string{});}
            else why="configured passive observation has no original E03 receipt";
        }else if(name=="S12"){
            verified=r.events.complete()&&r.elastic&&r.elastic->mode=="id_ordered"&&
                r.p06.is_object()&&r.p06.value("valid",false)&&burst_evidence::verify(r.s12,contract,why);
            if(!verified&&why.empty())why="S12 original physical AW/W/B proof does not match frozen scope";
        }else if(name=="F09"){
            verified=r.events.complete()&&r.elastic&&dpi_model::matches(r.f09,contract.at("binding_sha256").get<string>(),r.events.run,r.events.task)&&
                r.f09.accepted==r.elastic->accepted&&r.f09.cancelled==r.elastic->cancelled&&r.f09.steps<=r.f09.accepted&&
                r.f09.steps>=r.elastic->completed;
            if(!verified)why="configured DPI reference model lifecycle does not prove actual accepted requests";
        }
        if(!verified){
            out.audit="INVALID";out.reason=why.empty()?"required extension evidence not independently verified":why;
            out.sources.push_back({name,"EXTENSION_PROOF_MISSING_OR_MISMATCH",0,1});
        }
    }
    if (ctx.custom_failure) {
        if (out.audit!="INVALID") {out.audit="FAIL";out.reason="simulation or check failure";}
        out.sources.push_back({"CUSTOM","FAIL_PATTERN",0,1});
    }
    return out;
}
Outcome outcome_from_json(const J& j) {
    Outcome out;
    out.context.execution=execution_from(j.at("execution").get<string>());
    out.context.qualification=j.at("qualification").get<string>();
    out.context.reasons=j.at("staleness").at("reasons").get<std::vector<string>>();
    // A previously successful smoke is explicit. For an unsuccessful smoke, the
    // context flag is supplied by the persisted outer context when reevaluated.
    out.context.smoke=j.at("smoke_pass").get<bool>();
    read_auxiliary_scope(out.context,j);
    out.audit=j.at("audit").get<string>(); out.reason=j.at("reason").get<string>();
    if (out.audit!="COMPLETE" && out.audit!="INCOMPLETE" && out.audit!="FAIL" && out.audit!="UNVERIFIED" && out.audit!="INVALID")
        throw std::invalid_argument("Invalid audit verdict");
    const auto& src=j.at("failure_sources");
    if (!src.is_array() || src.size()>65536) throw std::invalid_argument("Invalid source list");
    for(const auto& x:src)
        out.sources.push_back({x.at("source").get<string>(),x.at("kind").get<string>(),
                               x.at("line").get<std::uint64_t>(),x.at("count").get<std::uint64_t>()});
    validate(out.context);
    if(J::parse(out.json())!=j) throw std::invalid_argument("Inconsistent judgment");
    return out;
}
namespace {
bool regular(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(path,ec)) && !ec;
}
bool identity(const string& tc,const string& seed) {
    if(tc.empty() || seed.empty() || !(sv::alpha(tc.front()))) return false;
    return std::all_of(tc.begin(),tc.end(),sv::word) &&
           seed.find_first_not_of("0123456789")==string::npos;
}
Outcome invalid(string reason) {
    return {Context{Execution::NotStarted,"FULL",{"invalid or conflicting judgment context"},false,false},"INVALID",std::move(reason),{}};
}
void write_new(const fs::path& file,const string& bytes) {
#ifdef _WIN32
    HANDLE handle=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(handle==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot exclusively stage judgment");
    std::size_t pos=0;
    while(pos<bytes.size()) {
        DWORD n=0;
        if(!WriteFile(handle,bytes.data()+pos,static_cast<DWORD>(std::min<size_t>(bytes.size()-pos,1<<20)),&n,nullptr) || !n) break;
        pos+=n;
    }
    if(!CloseHandle(handle) || pos!=bytes.size()) throw std::runtime_error("Cannot write judgment");
#else
    auto* filep=std::fopen(file.c_str(),"wbx");
    if(!filep) throw std::runtime_error("Cannot exclusively stage judgment");
    auto wrote=std::fwrite(bytes.data(),1,bytes.size(),filep);
    if(std::fclose(filep) || wrote!=bytes.size()) throw std::runtime_error("Cannot write judgment");
#endif
}
void install(const fs::path& stage,const fs::path& dest) {
#ifdef _WIN32
    if(!MoveFileW(stage.c_str(),dest.c_str())) throw std::runtime_error("Cannot atomically install judgment");
#else
    fs::create_hard_link(stage,dest);
    fs::remove(stage);
#endif
}
}
Snapshot read_log(const fs::path& path) {
    Snapshot snap;
    snap.audit.verdict="UNVERIFIED";snap.audit.reason="cannot read simulation log";
    try {
        if(!regular(path)) return snap;
        const auto before=sha256_file(path);
        std::ifstream in(path,std::ios::binary);
        if(!in) return snap;
        string exact;
        auto r=audit::read(in,&exact);
        if(!regular(path) || exact!=before || sha256_file(path)!=before) return snap;
        snap.digest=before;snap.audit=std::move(r);
    } catch(const std::exception&) { }
    return snap;
}
Outcome capture_task(const fs::path& dir,const string& tc,const string& seed,Context ctx,const string& expected_digest) {
    if(!identity(tc,seed)) throw std::invalid_argument("Invalid task identity");
    const auto tag=tc+"_"+seed;
    const auto raw=dir/("sim_"+tag+".log"), proof=dir/("judgment_"+tag+".json");
    auto snapshot=read_log(raw);
    if(expected_digest!=snapshot.digest)
        ctx.reasons.push_back("simulation log changed during custom failure scan");
    if(tc=="all" && snapshot.audit.verdict=="COMPLETE") {
        snapshot.audit.verdict="UNVERIFIED";snapshot.audit.reason="unattributed multi-testcase evidence";
    }
    // Task IDs use the exact testcase and raw seed spelling; bind even for a
    // caller that cannot provide a run ID. Do not infer V2 run IDs from V1.
    ctx.expected_event_task=tag;
    auto out=evaluate(snapshot.audit,ctx);
    // New E04 restriction is carried into the immutable captured context as
    // well as its judgment. Existing no-marker E01 sidecars stay unchanged.
    if(snapshot.audit.lightweight_backend||snapshot.audit.scenario_event||snapshot.audit.p06.is_object()||snapshot.audit.s11.seen||snapshot.audit.p07||snapshot.audit.f09.seen||(snapshot.audit.s12.is_object()&&snapshot.audit.s12.value("present",false))){ctx.qualification=out.context.qualification;ctx.smoke=out.context.smoke;if(snapshot.audit.f09.tool_error)ctx.execution=out.context.execution;}
    auto payload=J{{"schema",1},{"testcase",tc},{"seed",seed},{"raw_sha256",snapshot.digest},
       {"execution",execution_key(ctx.execution)},{"qualification",ctx.qualification},
       {"stale_reasons",ctx.reasons},{"smoke",ctx.smoke},{"custom_failure",ctx.custom_failure},
       {"original_result",J::parse(out.json())}};
    payload.update(auxiliary_scope(ctx));
    if (!ctx.expected_event_run.empty()) payload["expected_event_run"]=ctx.expected_event_run;
    if (!ctx.run_manifest_digest.empty()) payload["run_manifest_sha256"]=ctx.run_manifest_digest;
    if (snapshot.audit.events.began) payload["expected_event_task"]=ctx.expected_event_task;
    auto stage=proof;stage+=".tmp";
    write_new(stage,payload.dump()+"\n"); // refuse existing file/link, never follow it
    try {install(stage,proof);} catch (...) {std::error_code ec;fs::remove(stage,ec);throw;}
    return out;
}
static Outcome read_task_snapshot_impl(const fs::path& dir,const string& tc,const string& seed,const string& expected_event_run,Snapshot snap,string* verified_digest,const ParentManifestSnapshot* cached_parent=nullptr,audit::Result* audited_out=nullptr) {
    if(!identity(tc,seed)) return invalid("invalid task identity");
    const auto tag=tc+"_"+seed;
    const auto proof=dir/("judgment_"+tag+".json");
    if(tc=="all" && snap.audit.verdict=="COMPLETE") {
        snap.audit.verdict="UNVERIFIED";snap.audit.reason="unattributed multi-testcase evidence";
    }
    Context ctx;ctx.execution=Execution::NotStarted;
    ctx.expected_event_run=expected_event_run;
    ctx.expected_event_task=tag;
    if(!regular(proof)) return evaluate(snap.audit,ctx);
    try {
        if(fs::file_size(proof)>8*1024*1024) return invalid("oversized judgment context");
        std::ifstream in(proof);J payload;in>>payload;
        if(payload.at("schema")!=1 || payload.at("testcase")!=tc || payload.at("seed")!=seed)
            throw std::invalid_argument("inconsistent identity");
        ctx.execution=execution_from(payload.at("execution").get<string>());
        ctx.qualification=payload.at("qualification").get<string>();
        ctx.reasons=payload.at("stale_reasons").get<std::vector<string>>();
        ctx.smoke=payload.at("smoke").get<bool>();ctx.custom_failure=payload.at("custom_failure").get<bool>();
        read_auxiliary_scope(ctx,payload);
        if(cached_parent){
            if(cached_parent->has_auxiliary_scope||!auxiliary_scope(ctx).empty()){
                if(payload.value("run_manifest_sha256",string{})!=cached_parent->digest||
                   payload.value("expected_event_run",string{})!=cached_parent->run_id||
                   !same_auxiliary_scope(cached_parent->required_auxiliary,ctx))
                    return invalid("worker auxiliary context differs from frozen run manifest");
            }
        } else {
            const auto manifest=dir/"triage_run.json";
            if(regular(manifest)){
                if(fs::file_size(manifest)>16*1024*1024)return invalid("oversized captured auxiliary manifest");
                const auto digest=sha256_file(manifest);std::ifstream mf(manifest);J frozen;mf>>frozen;
                const auto& context=frozen.at("context");
                if(context.contains("auxiliary_scope")||!auxiliary_scope(ctx).empty()){
                    Context required;read_auxiliary_scope(required,context.value("auxiliary_scope",J::object()));
                    if(frozen.at("schema")!="svut.triage.run.v1"||payload.value("run_manifest_sha256",string{})!=digest||
                       payload.value("expected_event_run",string{})!=frozen.at("run_id").get<string>()||
                       sha256_file(manifest)!=digest||!same_auxiliary_scope(required,ctx))
                        return invalid("worker auxiliary context differs from frozen run manifest");
                }
            }
        }
        const auto capturedRun=payload.value("expected_event_run",string{});
        const auto capturedTask=payload.value("expected_event_task",string{});
        if (!expected_event_run.empty() && !capturedRun.empty() && capturedRun!=expected_event_run)
            return invalid("captured run identity differs from requested task");
        if (!capturedRun.empty()) ctx.expected_event_run=capturedRun;
        auto original=outcome_from_json(payload.at("original_result"));
        validate(ctx);
        // Even if raw evidence changed, compare its outer immutable context.
        auto outer=ctx;
        if(original.context.execution==Execution::Timeout &&
           (outer.execution==Execution::Success || outer.execution==Execution::Failed)) outer.execution=Execution::Timeout;
        if(outer.execution!=original.context.execution || ctx.qualification!=original.context.qualification ||
           ctx.reasons!=original.context.reasons||!same_auxiliary_scope(ctx,original.context))
            return invalid("task execution context failed integrity verification");
        if(payload.at("raw_sha256")!=snap.digest || snap.digest.empty()) {
            if(snap.digest.empty() && payload.at("raw_sha256")=="" && J::parse(evaluate(snap.audit,ctx).json())==payload.at("original_result"))
                return evaluate(snap.audit,ctx);
            original.context.reasons.push_back("simulation log does not match captured execution");
            return original;
        }
        if (snap.audit.events.began && (capturedTask!=tag ||
             (!expected_event_run.empty() && capturedRun!=expected_event_run)))
            return invalid("captured V2 run/task identity differs from requested task");
        const auto checked=evaluate(snap.audit,ctx);
        if(J::parse(checked.json())!=payload.at("original_result"))
            return invalid("task execution context failed integrity verification");
        if (verified_digest) *verified_digest=snap.digest;
        if (audited_out) *audited_out=std::move(snap.audit);
        return checked;
    }catch(const std::exception&){return invalid("invalid judgment context");}
}
Outcome read_task(const fs::path& dir,const string& tc,const string& seed,const string& expected_event_run,string* verified_digest,const ParentManifestSnapshot* cached_parent,audit::Result* audited_out){
    if(!identity(tc,seed))return invalid("invalid task identity");
    return read_task_snapshot_impl(dir,tc,seed,expected_event_run,read_log(dir/("sim_"+tc+"_"+seed+".log")),verified_digest,cached_parent,audited_out);
}
Outcome read_task_from_verified_snapshot(const fs::path& dir,const string& tc,const string& seed,const string& expected_event_run,
    const fs::path& verified_raw,const Snapshot& snapshot,string* verified_digest){
    // Internal bounded stream consumer only: caller proves SHA of every consumed
    // original byte and file identity before/after. Reuse the exact original
    // judgment check, rather than performing an unbounded second raw-log scan.
    if(verified_digest)verified_digest->clear();
    if(!identity(tc,seed)||expected_event_run.empty()||snapshot.digest.size()!=64||
       snapshot.digest.find_first_not_of("0123456789abcdef")!=string::npos||!snapshot.audit.events.complete()||
       snapshot.audit.events.run!=expected_event_run||snapshot.audit.events.task!=tc+"_"+seed)
        return invalid("bounded original E03 snapshot identity incomplete");
    const auto raw=dir/("sim_"+tc+"_"+seed+".log");std::error_code ec;
    if(!regular(raw)||fs::canonical(raw,ec)!=verified_raw||ec)return invalid("bounded original raw log does not match exact task path");
    return read_task_snapshot_impl(dir,tc,seed,expected_event_run,snapshot,verified_digest);
}
}
