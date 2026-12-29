#include "sim/judge.hpp"
#include "sim/events.hpp"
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
#include <mutex>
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
    auto rank=[](const string& q){return q=="FULL"?2:q=="LIMITED"?1:q=="UNSUPPORTED"?0:-1;};
    if(rank(c.qualification)<0||(!c.qualification_request.empty()&&rank(c.qualification_request)<rank(c.qualification))||
       c.qualification_basis.size()>4096||c.bound_project.size()>16384)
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
    std::error_code projectError;
    const auto physical=fs::canonical(project,projectError);
    if(!projectError&&fs::is_directory(physical))ctx.bound_project=sv::utf8(physical);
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
namespace {
// A classification of a *claim* is required to check historical JSON.
// It is not a current authority decision and is never exposed by itself.
bool declared_formal(const Outcome& o) {
    return o.context.execution==Execution::Success&&o.audit=="COMPLETE"&&
        o.context.qualification=="FULL"&&!o.context.smoke&&o.context.reasons.empty();
}
bool declared_smoke(const Outcome& o){
    return o.context.smoke&&o.context.execution==Execution::Success&&o.audit=="COMPLETE"&&
        o.context.qualification!="UNSUPPORTED"&&o.context.reasons.empty();
}
constexpr auto missing_authority="FULL requires independently verified protected site authority";
constexpr auto missing_smoke="SMOKE requires actual complete lightweight backend and obligation receipts";
constexpr auto restricted_evidence="Captured evidence restricts the requested FULL qualification";
string request_of(const Context& ctx){return ctx.qualification_request.empty()?ctx.qualification:ctx.qualification_request;}
void cap_unapproved(Outcome& o,const string& requested,const string& basis=missing_authority){
    if(o.context.qualification=="FULL"){
        o.context.qualification="LIMITED";
        o.context.qualification_request=requested;
        o.context.qualification_basis=basis;
    }else if(requested=="FULL"&&o.context.qualification_basis.empty()){
        o.context.qualification_request=requested;
        o.context.qualification_basis=restricted_evidence;
    }
}
// A writable original may include an invented qualification explanation.
// Never repeat it as a current protected-site assertion. Keep it only in
// archived_claim, even when the effective rank remains LIMITED.
void normalize_archived_basis(Outcome& o){
    if(!o.context.qualification_basis.empty()&&o.context.qualification_basis!=missing_authority&&
       o.context.qualification_basis!=restricted_evidence&&o.context.qualification_basis!=missing_smoke){
        o.context.qualification_basis="Archived qualification explanation is not independently authorized";
    }
}
}
bool Outcome::formal_pass() const {
    return site_authority_verified_&&declared_formal(*this);
}
bool Outcome::smoke_pass() const{return observed_smoke_&&declared_smoke(*this);}
static string status_of(const Outcome& o,bool formal,bool smoke){
    const auto& context=o.context;const auto& audit=o.audit;const auto& reason=o.reason;
    if (context.execution==Execution::Timeout) return "TIMEOUT";
    if (audit=="INVALID") return "ERROR";
    if (audit=="FAIL") return "FAIL";
    if (context.execution==Execution::Failed || context.execution==Execution::ToolError) return "ERROR";
    if (formal) return "PASS";
    if (audit=="UNVERIFIED" && reason=="missing terminal result" && context.execution==Execution::Success)
        return "ERROR";
    if (smoke) return "SMOKE_PASS";
    return "UNCHECKED";
}
string Outcome::status() const{return status_of(*this,formal_pass(),smoke_pass());}
static J serialize_outcome(const Outcome& o,bool formal,bool smoke){
    const auto& context=o.context;const auto& audit=o.audit;const auto& reason=o.reason;
    J src=J::array();
    for (const auto& x:o.sources)
        src.push_back({{"source",x.source},{"kind",x.kind},{"line",x.line},{"count",x.count}});
    J out={{"execution",execution_key(context.execution)},{"audit",audit},{"qualification",context.qualification},
       {"reason",reason},{"failure_sources",src},{"first_cause",src.empty()?J(nullptr):src.front()},
       {"staleness",{{"state",context.reasons.empty()?"CURRENT":"STALE"},{"reasons",context.reasons}}},
       {"formal_pass",formal},{"smoke_pass",smoke},{"status",status_of(o,formal,smoke)}};
    out.update(auxiliary_scope(context));
    if(!context.qualification_request.empty())out["qualification_request"]=context.qualification_request;
    if(!context.qualification_basis.empty())out["qualification_basis"]=context.qualification_basis;
    return out;
}
string Outcome::json() const{return serialize_outcome(*this,formal_pass(),smoke_pass()).dump();}
// The audit semantics remain the frozen E01 engine. The public ingress
// below separately authorizes any effective FULL result.
static Outcome evaluate_claim(const audit::Result& r,Context ctx) {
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
static bool observed_light(const audit::Result& r){
    return r.lightweight_backend&&r.verdict=="COMPLETE"&&!r.obligations.empty();
}
static void current_smoke(Outcome& out,const audit::Result& r,const string& requested){
    if(out.context.smoke&&!r.lightweight_backend){
        out.context.smoke=false;
        out.context.qualification_request=requested;
        out.context.qualification_basis=missing_smoke;
    }
}
Outcome evaluate(const audit::Result& r,Context ctx){
    auto requested=request_of(ctx);
    auto out=evaluate_claim(r,std::move(ctx));
    const bool manual_smoke=out.context.smoke&&!r.lightweight_backend;
    cap_unapproved(out,requested,manual_smoke?missing_smoke:missing_authority);
    current_smoke(out,r,requested);
    out.observed_smoke_=observed_light(r);
    return out;
}
static Outcome decode_claim(const J& j) {
    Outcome out;
    out.context.execution=execution_from(j.at("execution").get<string>());
    out.context.qualification=j.at("qualification").get<string>();
    out.context.qualification_request=j.value("qualification_request",string{});
    out.context.qualification_basis=j.value("qualification_basis",string{});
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
    if(serialize_outcome(out,declared_formal(out),declared_smoke(out))!=j)throw std::invalid_argument("Inconsistent judgment");
    return out;
}
Outcome outcome_from_json(const J& j){
    auto out=decode_claim(j);
    // Even a self-consistent, previously approved-looking JSON is just a
    // claim until the original bound raw evidence and protected registry
    // have been independently checked. Preserve the bytes' content.
    if(out.context.qualification=="FULL")cap_unapproved(out,request_of(out.context));
    else normalize_archived_basis(out);
    if(declared_smoke(out)){
        out.context.smoke=false;
        out.context.qualification_request=request_of(out.context);
        out.context.qualification_basis=missing_smoke;
    }
    if(J::parse(out.json())!=j)out.archived_claim=j;
    return out;
}
namespace {
bool regular(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(path,ec)) && !ec;
}
// Read exact bounded bytes rather than hashing a separately parsed file
// or accepting an unbounded growing/trailing payload.
string bounded_bytes(const fs::path& file,std::uintmax_t maximum) {
    const auto size=fs::file_size(file);
    if(size>maximum)throw std::runtime_error("oversized evidence file");
    std::ifstream in(file,std::ios::binary);
    if(!in)throw std::runtime_error("cannot read evidence file");
    string bytes(static_cast<size_t>(size),'\0');
    if(!bytes.empty()){
        in.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));
        if(in.gcount()!=static_cast<std::streamsize>(bytes.size()))
            throw std::runtime_error("evidence file changed during read");
    }
    if(in.peek()!=std::char_traits<char>::eof()||in.bad())
        throw std::runtime_error("evidence file changed during read");
    return bytes;
}
bool identity(const string& tc,const string& seed) {
    if(tc.empty() || seed.empty() || !(sv::alpha(tc.front()))) return false;
    return std::all_of(tc.begin(),tc.end(),sv::word) &&
           seed.find_first_not_of("0123456789")==string::npos;
}
Outcome invalid(string reason) {
    return {Context{Execution::NotStarted,"LIMITED",{"invalid or conflicting judgment context"},false,false},"INVALID",std::move(reason),{}};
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
        snap.actual_path=fs::canonical(path);
        snap.digest=before;snap.audit=std::move(r);
    } catch(const std::exception&) { }
    return snap;
}
namespace {
bool exact_binding(const Snapshot& snap,const Context& ctx,const fs::path& raw,const formal_authority::Binding& b)try {
    if(snap.digest.empty()||snap.actual_path.empty()||!regular(raw)||ctx.bound_project.empty()||
       ctx.expected_event_run.empty()||ctx.expected_event_task.empty()||!identity(b.testcase,b.seed))return false;
    const auto canonical=fs::canonical(raw);
    if(canonical!=snap.actual_path||sv::utf8(canonical)!=b.log||b.raw_sha256!=snap.digest||
       b.project!=ctx.bound_project||sv::utf8(fs::canonical(sv::path_from_utf8(b.project)))!=b.project||
       b.run_id!=ctx.expected_event_run||b.testcase+"_"+b.seed!=ctx.expected_event_task||
       b.execution!=execution_key(ctx.execution))return false;
    if(snap.audit.events.began&&(snap.audit.events.run!=b.run_id||snap.audit.events.task!=ctx.expected_event_task))return false;
    // Validate every binding field before recording even an unapproved
    // candidate. Actual tool/input material is measured by launch callers;
    // its authorization is solely a protected, exact matching site row.
    (void)formal_authority::parse_binding(formal_authority::binding_json(b));
    return true;
}catch(const std::exception&){return false;}
}
Outcome evaluate_verified(const Snapshot& snap,Context ctx,const fs::path& actual_log,
    const formal_authority::Binding& binding,const formal_authority::SiteSnapshot* site){
    const auto requested=request_of(ctx);
    auto out=evaluate_claim(snap.audit,ctx);
    out.observed_smoke_=observed_light(snap.audit);
    if(requested=="FULL"&&out.context.qualification=="FULL"&&!out.context.smoke&&out.context.reasons.empty()&&
       exact_binding(snap,out.context,actual_log,binding)){
        // A group may pass one immutable protected policy snapshot. Such
        // callers MUST recheck still_current before publishing aggregate
        // final results. Direct calls always consult the current provider.
        std::optional<formal_authority::SiteSnapshot> direct;
        if(!site)direct=formal_authority::load_site();
        const auto& policy=site?*site:*direct;
        const auto decision=formal_authority::authorize(binding,policy);
        if(decision.approved){
            // A rare approved site row must still refer to the same stable
            // original bytes, not a replacement made after our first read.
            // This extra recheck is not on the normal unqualified D08 path.
            bool unchanged=false;
            try{unchanged=regular(actual_log)&&fs::canonical(actual_log)==snap.actual_path&&
                sha256_file(actual_log)==snap.digest&&regular(actual_log)&&fs::canonical(actual_log)==snap.actual_path;}
            catch(const std::exception&){}
            if(!unchanged){
                out.context.reasons.push_back("simulation log changed during protected authority verification");
                cap_unapproved(out,requested,"Protected site authority no longer matches the observed raw bytes");
                return out;
            }
            // For a direct result the protected policy must still match
            // after the final raw-file rehash. A grouped caller checks the
            // same immutable snapshot once more immediately before publish.
            if(direct&&!formal_authority::still_current(*direct)){
                cap_unapproved(out,requested,"Protected site authority changed during raw binding verification");
                return out;
            }
            out.site_authority_verified_=true;
            out.context.qualification_request=requested;
            out.context.qualification_basis="Protected site authority record "+decision.record_id+" (registry SHA-256 "+decision.registry_sha256+")";
            return out;
        }
        // Preserve a useful provider reason without calling this staleness.
        cap_unapproved(out,requested,decision.reason.empty()?missing_authority:decision.reason);
        return out;
    }
    const bool manual_smoke=out.context.smoke&&!snap.audit.lightweight_backend;
    cap_unapproved(out,requested,manual_smoke?missing_smoke:missing_authority);
    current_smoke(out,snap.audit,requested);
    return out;
}
Outcome capture_task(const fs::path& dir,const string& tc,const string& seed,Context ctx,const string& expected_digest,
    const std::optional<formal_authority::Binding>& binding,const formal_authority::SiteSnapshot* site){
    if(!identity(tc,seed)) throw std::invalid_argument("Invalid task identity");
    const auto tag=tc+"_"+seed;
    const auto raw=dir/("sim_"+tag+".log"), proof=dir/("judgment_"+tag+".json");
    auto snapshot=read_log(raw);
    if(expected_digest!=snapshot.digest)
        ctx.reasons.push_back("simulation log changed during custom failure scan");
    if(tc=="all" && snapshot.audit.verdict=="COMPLETE") {
        snapshot.audit.verdict="UNVERIFIED";snapshot.audit.reason="unattributed multi-testcase evidence";
    }
    // Task IDs use the exact testcase and raw seed spelling; distinguish
    // a caller's requested cap from independently authorized evidence.
    ctx.expected_event_task=tag;
    const bool candidate=binding&&binding->testcase==tc&&binding->seed==seed&&exact_binding(snapshot,ctx,raw,*binding);
    auto out=candidate?evaluate_verified(snapshot,ctx,raw,*binding,site):evaluate(snapshot.audit,ctx);
    // Persist only the actual effective cap. The human request and a
    // measured binding candidate are informative, not credential grants.
    ctx=out.context;
    auto payload=J{{"schema",1},{"testcase",tc},{"seed",seed},{"raw_sha256",snapshot.digest},
       {"execution",execution_key(ctx.execution)},{"qualification",ctx.qualification},
       {"stale_reasons",ctx.reasons},{"smoke",ctx.smoke},{"custom_failure",ctx.custom_failure},
       {"original_result",J::parse(out.json())}};
    payload.update(auxiliary_scope(ctx));
    if(!ctx.qualification_request.empty())payload["qualification_request"]=ctx.qualification_request;
    if(!ctx.qualification_basis.empty())payload["qualification_basis"]=ctx.qualification_basis;
    if(candidate){payload["authority_binding"]=formal_authority::binding_json(*binding);payload["bound_project"]=ctx.bound_project;}
    if (!ctx.expected_event_run.empty()) payload["expected_event_run"]=ctx.expected_event_run;
    if (!ctx.run_manifest_digest.empty()) payload["run_manifest_sha256"]=ctx.run_manifest_digest;
    if (snapshot.audit.events.began) payload["expected_event_task"]=ctx.expected_event_task;
    auto stage=proof;stage+=".tmp";
    write_new(stage,payload.dump()+"\n"); // refuse existing file/link, never follow it
    try {install(stage,proof);} catch (...) {std::error_code ec;fs::remove(stage,ec);throw;}
    return out;
}
static Outcome read_task_snapshot_impl(const fs::path& dir,const string& tc,const string& seed,const string& expected_event_run,Snapshot snap,string* verified_digest,const ParentManifestSnapshot* cached_parent=nullptr,audit::Result* audited_out=nullptr,const formal_authority::SiteSnapshot* site=nullptr,string* sidecar_digest=nullptr) {
    if(sidecar_digest)sidecar_digest->clear();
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
    std::optional<J> claim;
    const auto conflict=[&](string reason){auto result=invalid(std::move(reason));result.archived_claim=claim;return result;};
    try {
        if(fs::file_size(proof)>8*1024*1024) return invalid("oversized judgment context");
        const auto proofIdentity=events::file_identity(sv::utf8(proof));
        const auto proofBytes=bounded_bytes(proof,8*1024*1024);
        if(!regular(proof)||events::file_identity(sv::utf8(proof))!=proofIdentity||
           fs::canonical(proof)!=fs::canonical(dir)/proof.filename())
            return conflict("task sidecar changed or moved during verification");
        const auto proofDigest=sha256(proofBytes);
        if(sidecar_digest)*sidecar_digest=proofDigest;
        J payload=J::parse(proofBytes);
        if(payload.at("schema")!=1 || payload.at("testcase")!=tc || payload.at("seed")!=seed)
            throw std::invalid_argument("inconsistent identity");
        const auto& archived=payload.at("original_result");
        auto original=decode_claim(archived);claim=archived;
        ctx.execution=execution_from(payload.at("execution").get<string>());
        ctx.qualification=payload.at("qualification").get<string>();
        ctx.qualification_request=payload.value("qualification_request",string{});
        ctx.qualification_basis=payload.value("qualification_basis",string{});
        ctx.bound_project=payload.value("bound_project",string{});
        ctx.reasons=payload.at("stale_reasons").get<std::vector<string>>();
        ctx.smoke=payload.at("smoke").get<bool>();ctx.custom_failure=payload.at("custom_failure").get<bool>();
        read_auxiliary_scope(ctx,payload);
        bool missing_bound_parent=false;
        const auto directManifest=dir/"triage_run.json";
        string directParentIdentity,directParentDigest;
        bool directParentAbsent=false;
        if(cached_parent){
            if(!cached_parent->problem.empty())return conflict(cached_parent->problem);
            if(cached_parent->absent){
                // A legitimate interrupted run can have a captured digest
                // before the parent is installed. Keep raw audit and prior
                // claim, but cannot establish current bound eligibility.
                missing_bound_parent=!payload.value("run_manifest_sha256",string{}).empty();
            }else if(cached_parent->require_identity||cached_parent->has_auxiliary_scope||!auxiliary_scope(ctx).empty()){
                if(payload.value("run_manifest_sha256",string{})!=cached_parent->digest||
                   payload.value("expected_event_run",string{})!=cached_parent->run_id||
                   !same_auxiliary_scope(cached_parent->required_auxiliary,ctx))
                    return conflict("worker context differs from frozen run manifest");
            }
        } else {
            // Direct history/AI/report readers must observe the same parent
            // binding as batched finalization, including ordinary non-aux
            // tasks. An interrupted bound execution may have no installed
            // parent: retain its original claim but revoke current trust.
            std::error_code ec;
            const auto status=fs::symlink_status(directManifest,ec);
            directParentAbsent=status.type()==fs::file_type::not_found&&(!ec||ec==std::errc::no_such_file_or_directory);
            if(directParentAbsent){
                missing_bound_parent=!payload.value("run_manifest_sha256",string{}).empty();
            }else{
                if(ec||!fs::is_regular_file(status)||fs::canonical(directManifest)!=fs::canonical(dir)/directManifest.filename())
                    return conflict("unsafe or unavailable parent run manifest");
                directParentIdentity=events::file_identity(sv::utf8(directManifest));
                const auto bytes=bounded_bytes(directManifest,16*1024*1024);
                directParentDigest=sha256(bytes);
                const auto frozen=J::parse(bytes);
                const auto run=frozen.at("run_id").get<string>();
                const auto& context=frozen.at("context");
                if(frozen.at("schema")!="svut.triage.run.v1"||run.empty()||!context.is_object()||
                   (!expected_event_run.empty()&&run!=expected_event_run)||
                   payload.value("run_manifest_sha256",string{})!=directParentDigest||
                   payload.value("expected_event_run",string{})!=run||
                   !regular(directManifest)||events::file_identity(sv::utf8(directManifest))!=directParentIdentity||
                   fs::canonical(directManifest)!=fs::canonical(dir)/directManifest.filename())
                    return conflict("worker context differs from frozen run manifest");
                Context required;read_auxiliary_scope(required,context.value("auxiliary_scope",J::object()));
                if(!same_auxiliary_scope(required,ctx))
                    return conflict("worker auxiliary context differs from frozen run manifest");
                const auto& pairs=frozen.at("pairs");
                if(!pairs.is_array()||pairs.empty()||pairs.size()>10000)
                    return conflict("invalid parent run task inventory");
                const auto matching=std::count_if(pairs.cbegin(),pairs.cend(),[&](const auto& row){
                    return row.at("case")==tc&&row.at("seed")==seed;});
                if(matching!=1)return conflict("task absent or duplicated in frozen run manifest");
            }
        }
        const auto capturedRun=payload.value("expected_event_run",string{});
        const auto capturedTask=payload.value("expected_event_task",string{});
        if (!expected_event_run.empty() && !capturedRun.empty() && capturedRun!=expected_event_run)
            return conflict("captured run identity differs from requested task");
        if (!capturedRun.empty()) ctx.expected_event_run=capturedRun;
        validate(ctx);
        // Even if raw evidence changed, compare its outer immutable context.
        auto outer=ctx;
        if(original.context.execution==Execution::Timeout &&
           (outer.execution==Execution::Success || outer.execution==Execution::Failed)) outer.execution=Execution::Timeout;
        if(outer.execution!=original.context.execution || ctx.qualification!=original.context.qualification ||
           ctx.reasons!=original.context.reasons||ctx.qualification_request!=original.context.qualification_request||
           ctx.qualification_basis!=original.context.qualification_basis||!same_auxiliary_scope(ctx,original.context))
            return conflict("task execution context failed integrity verification");
        if(payload.at("raw_sha256")!=snap.digest || snap.digest.empty()) {
            if(snap.digest.empty()&&payload.at("raw_sha256")==""){
                const auto check=evaluate_claim(snap.audit,ctx);
                if(serialize_outcome(check,declared_formal(check),declared_smoke(check))==archived)return evaluate(snap.audit,ctx);
            }
            // Keep the historical original audit/first cause; do not make
            // a replacement log authoritative or rewrite its declaration.
            original.archived_claim=archived;
            cap_unapproved(original,request_of(original.context));
            normalize_archived_basis(original);
            original.context.reasons.push_back("simulation log does not match captured execution");
            return original;
        }
        if (snap.audit.events.began && (capturedTask!=tag ||
             (!expected_event_run.empty() && capturedRun!=expected_event_run)))
            return conflict("captured V2 run/task identity differs from requested task");
        const auto declared=evaluate_claim(snap.audit,ctx);
        if(serialize_outcome(declared,declared_formal(declared),declared_smoke(declared))!=archived)
            return conflict("task execution context failed integrity verification");
        // A sidecar, regardless of internal consistency, is not permission.
        // Match an independently protected original binding against the
        // actual raw snapshot and exact archived run/task/path. Never
        // upgrade a captured LIMITED result even if a later policy exists.
        auto checked=evaluate(snap.audit,ctx);
        std::optional<formal_authority::SiteSnapshot> directSite;
        if(ctx.qualification=="FULL"&&payload.contains("authority_binding")){
            const auto binding=formal_authority::parse_binding(payload.at("authority_binding"));
            if(binding.testcase!=tc||binding.seed!=seed)return conflict("site authority task identity differs");
            // The direct reader also verifies its parent and sidecar after
            // the protected raw grant. Keep the same immutable policy until
            // the actual final publication decision, rather than reloading.
            if(!site){directSite=formal_authority::load_site();site=&*directSite;}
            checked=evaluate_verified(snap,ctx,dir/("sim_"+tag+".log"),binding,site);
        }else normalize_archived_basis(checked);
        if(J::parse(checked.json())!=archived)checked.archived_claim=archived;
        if(missing_bound_parent||((directParentAbsent||(cached_parent&&cached_parent->absent))&&checked.context.qualification=="FULL"))
            invalidate_batch(checked,"captured parent run manifest unavailable");
        if(!directParentIdentity.empty()){
            bool stable=false;
            try {stable=regular(directManifest)&&fs::canonical(directManifest)==fs::canonical(dir)/directManifest.filename()&&
                events::file_identity(sv::utf8(directManifest))==directParentIdentity&&
                sha256(bounded_bytes(directManifest,16*1024*1024))==directParentDigest&&events::file_identity(sv::utf8(directManifest))==directParentIdentity;}
            catch(const std::exception&){}
            if(!stable)invalidate_batch(checked,"parent run manifest changed during task verification");
        }
        if(!sidecar_digest){
            // The group reader performs this exact final check for all
            // tasks together. The direct history/AI reader must do it here.
            bool stable=false;
            try {stable=regular(proof)&&fs::canonical(proof)==fs::canonical(dir)/proof.filename()&&
                events::file_identity(sv::utf8(proof))==proofIdentity&&
                sha256(bounded_bytes(proof,8*1024*1024))==proofDigest&&
                events::file_identity(sv::utf8(proof))==proofIdentity;}
            catch(const std::exception&){}
            if(!stable)invalidate_batch(checked,"task sidecar changed during verification");
        }
        if(directSite&&checked.context.qualification=="FULL"&&!formal_authority::still_current(*directSite))
            invalidate_batch(checked,"protected site authority changed during task verification");
        // The rare protected approval recheck may have observed a new raw
        // replacement after the initial snapshot. Never expose its old SHA
        // as verified to triage/coverage/replay consumers in that case.
        if(checked.context.reasons==ctx.reasons){
            if(verified_digest)*verified_digest=snap.digest;
            if(audited_out)*audited_out=std::move(snap.audit);
        }
        return checked;
    }catch(const std::exception&){return conflict("invalid judgment context");}
}
Outcome read_task(const fs::path& dir,const string& tc,const string& seed,const string& expected_event_run,string* verified_digest,const ParentManifestSnapshot* cached_parent,audit::Result* audited_out,const formal_authority::SiteSnapshot* site){
    if(verified_digest)verified_digest->clear();
    if(!identity(tc,seed))return invalid("invalid task identity");
    return read_task_snapshot_impl(dir,tc,seed,expected_event_run,read_log(dir/("sim_"+tc+"_"+seed+".log")),verified_digest,cached_parent,audited_out,site);
}
void invalidate_batch(Outcome& out,const string& reason) {
    if(reason.empty())return;
    if(!out.archived_claim)out.archived_claim=J::parse(out.json());
    cap_unapproved(out,request_of(out.context),"Batch evidence is no longer current");
    if(std::find(out.context.reasons.begin(),out.context.reasons.end(),reason)==out.context.reasons.end()){
        // Context validation bounds the reason list. Retain the historical
        // complete list independently if an unusually large archive is stale.
        if(out.context.reasons.size()>=100)out.context.reasons.resize(99);
        out.context.reasons.push_back(reason);
    }
}
TaskBatchReader::FileStamp TaskBatchReader::stamp(const fs::path& path){
    FileStamp out;
    std::error_code ec;
    const auto status=fs::symlink_status(path,ec);
    if(status.type()==fs::file_type::not_found&&(!ec||ec==std::errc::no_such_file_or_directory))return out;
    if(ec||!fs::is_regular_file(status)||fs::canonical(path)!=path)
        throw std::runtime_error("batch evidence path unavailable or replaced");
    out.present=true;out.identity=events::file_identity(sv::utf8(path));
    return out;
}
bool TaskBatchReader::matches(const fs::path& path,const FileStamp& initial,bool exact)try {
    const auto current=stamp(path);
    if(current.present!=initial.present||current.identity!=initial.identity)return false;
    if(!current.present||!exact)return true;
    if(initial.digest.empty())return false;
    const auto name=sv::utf8(path.filename());
    const auto digest=name=="triage_run.json"?sha256(bounded_bytes(path,16*1024*1024)):
        name.starts_with("judgment_")?sha256(bounded_bytes(path,8*1024*1024)):sha256_file(path);
    if(digest!=initial.digest)return false;
    const auto after=stamp(path);
    return after.present&&after.identity==initial.identity;
}catch(const std::exception&){return false;}
TaskBatchReader::TaskBatchReader(const fs::path& dir,const string& expected_run)
    :run_(expected_run),site_(formal_authority::load_site()){
    try {
        dir_=fs::canonical(dir);
        if(!fs::is_directory(dir_))throw std::runtime_error("batch evidence directory unavailable");
        safe_directory_=true;
        const auto manifest=dir_/"triage_run.json";
        parent_stamp_=stamp(manifest);
        parent_.absent=!parent_stamp_.present;
        parent_.require_identity=true;
        if(!parent_.absent){
            const auto bytes=bounded_bytes(manifest,16*1024*1024);
            parent_.digest=parent_stamp_.digest=sha256(bytes);
            const auto frozen=J::parse(bytes);
            const auto actualRun=frozen.at("run_id").get<string>();
            // The GUI supplies its real launched UUID. A standalone HTML
            // report has no request UUID; derive it only from the exact
            // observed shared parent, then check every original task.
            if(frozen.at("schema")!="svut.triage.run.v1"||actualRun.empty()||
               (!run_.empty()&&actualRun!=run_))
                throw std::runtime_error("parent run manifest identity differs");
            run_=parent_.run_id=actualRun;
            const auto& context=frozen.at("context");
            if(!context.is_object())throw std::runtime_error("invalid parent run context");
            parent_.has_auxiliary_scope=context.contains("auxiliary_scope");
            if(parent_.has_auxiliary_scope)read_auxiliary_scope(parent_.required_auxiliary,context.at("auxiliary_scope"));
            const auto& pairs=frozen.at("pairs");
            if(!pairs.is_array()||pairs.empty()||pairs.size()>10000)
                throw std::runtime_error("invalid parent run task inventory");
            for(const auto& row:pairs){
                const auto tc=row.at("case").get<string>(),seed=row.at("seed").get<string>();
                if(!identity(tc,seed)||!parent_pairs_.emplace(tc,seed).second)
                    throw std::runtime_error("invalid or duplicate parent task identity");
            }
            if(!matches(manifest,parent_stamp_,false))
                throw std::runtime_error("parent run manifest changed during batch snapshot");
        }
    }catch(const std::exception& e){
        parent_.problem=string("cannot establish batch parent manifest: ")+e.what();
    }
}
namespace {
// Only bookkeeping is serialized across report workers. The immutable
// parent/site and all potentially large independent raw reads stay parallel.
// finish() is invoked only after all reads have joined.
std::mutex batch_observation_mutex;
}
Outcome TaskBatchReader::read(const string& tc,const string& seed,string* verified_digest){
    if(verified_digest)verified_digest->clear();
    if(!safe_directory_)return invalid(parent_.problem.empty()?"invalid batch evidence directory":parent_.problem);
    if(!identity(tc,seed))return invalid("invalid task identity");
    const auto pair=std::make_pair(tc,seed);
    {
        std::lock_guard<std::mutex> lock(batch_observation_mutex);
        if(observed_.contains(pair)||initial_problems_.contains(pair))
            return invalid("duplicate batch task read");
        observed_.emplace(pair,ObservedTask{}); // claim exactly once before parallel IO
    }
    const auto raw=dir_/("sim_"+tc+"_"+seed+".log");
    const auto proof=dir_/("judgment_"+tc+"_"+seed+".json");
    ObservedTask observed;
    string issue;
    try {
        observed.raw=stamp(raw);observed.proof=stamp(proof);
    }catch(const std::exception& e){
        // Do not knowingly dereference a symlink, nonregular object or a
        // path that moved outside the frozen canonical evidence directory.
        issue=string("cannot identify task evidence: ")+e.what();
        std::lock_guard<std::mutex> lock(batch_observation_mutex);
        observed_.erase(pair);initial_problems_.emplace(pair,issue);
        return invalid(issue);
    }
    auto snap=read_log(raw);
    observed.raw.digest=snap.digest;
    string checked;
    auto out=read_task_snapshot_impl(dir_,tc,seed,run_,std::move(snap),&checked,&parent_,nullptr,&site_,&observed.proof.digest);
    if(issue.empty()&&!parent_.absent&&parent_.problem.empty()&&!parent_pairs_.contains(pair))
        issue="task absent from captured parent run manifest";
    if(issue.empty()&&(!matches(raw,observed.raw,false)||!matches(proof,observed.proof,false)||
       (observed.raw.present&&observed.raw.digest.empty())||(observed.proof.present&&observed.proof.digest.empty())))
        issue="task raw or sidecar changed/unreadable during batch verification";
    if(!issue.empty()){invalidate_batch(out,issue);checked.clear();}
    {
        std::lock_guard<std::mutex> lock(batch_observation_mutex);
        if(!issue.empty()){observed_.erase(pair);initial_problems_.emplace(pair,issue);}
        else observed_.at(pair)=std::move(observed);
        observed_full_|=out.context.qualification=="FULL";
    }
    if(verified_digest)*verified_digest=std::move(checked);
    return out;
}
BatchIntegrity TaskBatchReader::finish() const {
    BatchIntegrity result;
    result.task_reasons=initial_problems_;
    if(!parent_.problem.empty())result.global_reason=parent_.problem;
    else {
        for(const auto& [pair,files]:observed_){
            const auto tag=pair.first+"_"+pair.second;
            if(!matches(dir_/("sim_"+tag+".log"),files.raw,true)||!matches(dir_/("judgment_"+tag+".json"),files.proof,true))
                result.task_reasons.emplace(pair,"raw or sidecar changed during batch verification");
        }
        if(!matches(dir_/"triage_run.json",parent_stamp_,true))
            result.global_reason="parent run manifest changed during batch verification";
        else if(observed_full_&&!formal_authority::still_current(site_))
            result.global_reason="protected site authority changed during batch verification";
    }
    return result;
}

Outcome read_task_from_verified_snapshot(const fs::path& dir,const string& tc,const string& seed,const string& expected_event_run,
    const fs::path& verified_raw,const Snapshot& snapshot,string* verified_digest,const formal_authority::SiteSnapshot* site){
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
    auto observed=snapshot;observed.actual_path=verified_raw;
    return read_task_snapshot_impl(dir,tc,seed,expected_event_run,std::move(observed),verified_digest,nullptr,nullptr,site);
}
}
