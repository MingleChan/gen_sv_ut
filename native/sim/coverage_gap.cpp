#include "sim/coverage_gap.hpp"
#include "core/coverage_gap.hpp"
#include "core/scenario_coverage.hpp"
#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "sim/coverage_capture.hpp"
#include "sim/code_coverage.hpp"
#include "sim/scenario_event_receipt.hpp"
#include "sim/judge.hpp"
#include "sim/trust_identity.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <sstream>
#include <set>
#include <stdexcept>
namespace svut::coverage_gap {
namespace {
using J=Json;using S=std::string;using V=std::string_view;using U=std::uint64_t;namespace fs=std::filesystem;
constexpr char draft_file[]="gap.draft.json",applied_file[]="gap.applied.json",probe_file[]="gap.code_probe.sv";
[[noreturn]] void bad(V s){throw std::invalid_argument(S(s));}
bool real(const fs::path& p){std::error_code ec;return fs::is_regular_file(fs::symlink_status(p,ec))&&!ec;}
S pathstr(const fs::path& p){return sv::utf8(fs::weakly_canonical(fs::absolute(p)));}
fs::path path(const J& obj,V k){return sv::path_from_utf8(obj.at(S(k)).get<S>());}
S bytes(const fs::path& p,U max=64ULL*1024*1024){
    if(!real(p)||fs::file_size(p)>max)bad("missing or oversized original evidence: "+sv::utf8(p));
    auto before=sha256_file(p);
    std::ifstream f(p,std::ios::binary);S data{std::istreambuf_iterator<char>(f),{}};
    if(f.bad()||data.size()>max||sha256(data)!=before||sha256_file(p)!=before)bad("original evidence changed while reading");
    return data;
}
J file(const fs::path& p,U max=64ULL*1024*1024){auto raw=bytes(p,max);return ir::parse(raw,sv::utf8(p));}
std::pair<J,S> exact_file(const fs::path& p,U max=64ULL*1024*1024){
    auto raw=bytes(p,max);return {ir::parse(raw,sv::utf8(p)),sha256(raw)};
}
U decimal(V text){U n=0;auto r=std::from_chars(text.data(),text.data()+text.size(),n);
    if(text.empty()||r.ec!=std::errc{}||r.ptr!=text.data()+text.size())bad("invalid exact unsigned decimal");return n;}
S str(const J& j,V k){return j.at(S(k)).get<S>();}
bool hex(V s){return s.size()==64&&s.find_first_not_of("0123456789abcdef")==V::npos;}
S value(const std::map<S,S>& opts,V k){auto i=opts.find(S(k));if(i==opts.end()||i->second.empty())bad("missing option "+S(k));return i->second;}
std::map<S,S> options(const std::vector<S>& a,std::size_t start,std::initializer_list<V> allowed){
    std::set<S> known;for(auto k:allowed)known.emplace(k);
    std::map<S,S> out;for(auto i=start;i<a.size();i+=2)
      if(i+1>=a.size()||!known.contains(a[i])||!out.emplace(a[i],a[i+1]).second)bad("unexpected or duplicate gap option: "+a[i]);
    return out;
}
J invalid(bool draft,V reason){
    J j={{"schema",draft?"svut.coverage.gap.draft.v1":"svut.coverage.gap.result.v1"},{"status","INVALID"},
        {"gap_state","OPEN"},{"formal_signoff",false},{"reason",reason}};
    if(draft){j["conflicts"]=J::array({{{"kind","INVALID"},{"reason",reason}}});j["source"]="";j["layout"]=nullptr;}
    return j;
}
J base(const fs::path& p,const J& request,const J& doc){
    return {{"schema","svut.coverage.gap.draft.v1"},{"status","BLOCKED"},{"gap_state","OPEN"},{"formal_signoff",false},
       {"project",pathstr(p)},{"request",request},{"seed",request.at("seed")},
       {"project_id",doc.at("project_id")},{"ir_sha256",sha256_file(p/ir::filename)},
       {"compile_identity",doc.at("dut").at("compile_identity")},
       {"parameter_identity",sha256(doc.at("parameter_sets").dump())},
       {"source_ref",nullptr},{"source",""},{"layout",nullptr},{"assignments",J::array()},
       {"conflicts",J::array()},{"diff",""},{"code_probe",nullptr},{"code_probe_sha256",nullptr}};
}
void seal(J& j){j.erase("review_digest");j["review_digest"]=sha256(j.dump());}
J refuse(J j,V reason,V state="BLOCKED"){
    j["status"]=state;j["conflicts"].push_back({{"kind",state},{"reason",reason}});seal(j);return j;
}
J candidate(J j,Candidate c){
    j["status"]=c.status;j["conflicts"]=std::move(c.conflicts);j["assignments"]=std::move(c.assignments);
    if(c.bundle){
       j["source"]=c.bundle->source;j["layout"]=c.bundle->layout;
       std::ostringstream diff;unified_diff(diff,"",c.bundle->source,"/dev/null","scenario.stim");j["diff"]=diff.str();
       if(!c.code_probe.empty()){
           j["code_probe"]=c.code_probe;j["code_probe_sha256"]=sha256(c.code_probe);
           std::ostringstream extra;unified_diff(extra,"",c.code_probe,"/dev/null",probe_file);j["diff"]=str(j,"diff")+extra.str();
       }
    }
    seal(j);return j;
}
coverage::Request coverage_req(const fs::path& project,const J& request){
    coverage::Request q;q.project=project;q.log=path(request,"log");q.run=str(request,"run");q.task=str(request,"task");
    q.expected_digest=str(request,"log_sha256");
    if(request.contains("receipt"))q.receipt=path(request,"receipt");
    else if(request.contains("proof_dir")){
       q.proof_dir=path(request,"proof_dir");q.case_name=str(request,"case");q.seed=str(request,"original_seed");
    }
    return q;
}
const J& bin(const J& array,V id){
    const J* found=nullptr;for(auto& v:array)if(v.at("id")==S(id)){if(found)bad("duplicate point ID");found=&v;}
    if(!found)bad("unknown original coverage point");return *found;
}
// Attach only original selected run proof, not guessed historical context.
J functional_preview(const fs::path& project,const J& request){
    auto doc=ir::load(project);auto plan=coverage::load_plan(doc);
    J j=base(project,request,doc);
    auto q=coverage_req(project,request);
    if(!hex(q.expected_digest)||q.receipt.empty()&&q.proof_dir.empty())bad("actual original run proof and log digest required; diagnostic capture cannot authorize a gap draft");
    auto actual=coverage::analyze(q);
    auto& e=actual.at("evidence");
    const auto qualification=str(e,"qualification");
    if(e.at("state")!="complete"||(qualification!="scenario_receipt_limited"&&qualification!="original_task_digest_verified")||
       e.at("raw_sha256")!=q.expected_digest||e.at("run_id")!=q.run||e.at("task_id")!=q.task||e.at("plan_sha256")!=plan.digest)
        bad("original coverage attribution unavailable: "+e.value("reason",S{}));
    auto id=str(request,"bin"),column=str(request,"column");
    if(column!="stimulated"&&column!="verified")bad("target exactly one coverage column");
    auto& p=bin(actual.at("points"),id);auto& configured=bin(plan.canonical.at("points"),id);
    auto& hit=p.at(column);
    j["source_ref"]={{"kind","functional"},{"bin_id",id},{"phase",configured.at("phase")},{"column",column},
       {"project_id",plan.project_id},{"parameter_set_id",plan.parameter_set_id},{"parameter_version",plan.parameter_version},
       {"plan_sha256",plan.digest},{"run_id",q.run},{"task_id",q.task},{"raw_sha256",q.expected_digest},
       {"minimum_hits",configured.at("min_hits")},{"observed_hits",hit.at("hits")},{"qualification",qualification},
       {"original_audit",e.at("original_audit")},{"predicate",configured.at("predicate")}};
    if(!q.receipt.empty())j["source_ref"]["receipt_sha256"]=sha256_file(q.receipt);
    else{
       const auto proof=q.proof_dir/("judgment_"+q.task+".json");
       if(!real(proof))bad("original judgment sidecar missing");
       j["source_ref"]["receipt_sha256"]=sha256_file(proof);
       // C02 verified the original exact task digest, not current source
       // equivalence. Declare historical targeting; real rerun decides.
       j["source_ref"]["applicability"]="historical original task digest; new current-source rerun required";
    }
    j["gap_id"]=sha256(J::array({j.at("source_ref"),doc.at("dut").at("compile_identity")}).dump());
    if(p.at("in_denominator")!=true||configured.at("disposition")!="normal")
       return refuse(j,"ignore/illegal/waiver is excluded from normal gap targets");
    if(!hit.at("covered").is_boolean()||!hit.at("hits").is_number_unsigned())
       return refuse(j,"coverage not measured or uncertain; no established gap denominator");
    if(hit.at("covered")==true)return refuse(j,"selected column already meets minimum hits");
    J constraints=nullptr;
    if(request.contains("constraints")){
       auto [body,digest]=exact_file(path(request,"constraints"),1024*1024);
       constraints=std::move(body);j["constraints_sha256"]=digest;j["reviewed_constraints"]=constraints;
    }
    auto c=functional(project,configured,constraints,str(request,"seed"));
    return candidate(std::move(j),std::move(c));
}
struct CodePoint {J view,line,point,source;};
CodePoint code_point(const fs::path& project,const fs::path& snapshot,const J& request){
    auto view=code_coverage::inspect(project,{snapshot});
    if(view.at("snapshots").size()!=1)bad("exact one original code-coverage snapshot required");
    auto s=view.at("snapshots").at(0);
    auto line=request.at("line").get<unsigned>();J foundLine,found;
    for(const auto& l:s.at("lines")){
       if(l.at("source_id")!=request.at("source_id")||l.at("instance")!=request.at("instance")||
          l.at("metric")!=request.at("metric")||l.at("line")!=line)continue;
       for(const auto& p:l.at("points"))if(p.at("point_id")==request.at("point_id")&&p.at("anchor_line")==line){
          if(!found.is_null())bad("ambiguous code coverage point identity");foundLine=l;found=p;
       }
    }
    if(found.is_null()||found.at("availability")!="MEASURED")bad("exact measured source/instance/metric/anchor/point missing");
    if(s.at("native_evidence_state")=="UNVERIFIED"||foundLine.at("stale")!=0||foundLine.at("total")==0)
       bad("unavailable or stale code point cannot authorize current-source draft");
    auto physical=code_coverage::source(project,snapshot,str(request,"source_id"),line);
    if(physical.at("source_sha256")!=foundLine.at("source_sha256"))bad("source line evidence differs from coverage point");
    return {std::move(s),std::move(foundLine),std::move(found),std::move(physical)};
}
std::pair<S,S> hierarchy(const CodePoint& p,const fs::path& snapshot){
    if(p.view.at("native_evidence_state")!="VERIFIED")bad("native original code capture required for automatically bound companion");
    auto pl=file(snapshot.parent_path()/"plan.json");
    auto top=str(pl,"top"),inst=str(p.line,"instance");
    S prefix=top+".";
    if(inst.starts_with("TOP."))inst.erase(0,4);
    if(!inst.starts_with(prefix))bad("code point not in explicit captured top hierarchy");
    auto leaf=inst.substr(prefix.size());
    if(leaf.find('.')!=S::npos||leaf.empty()||leaf=="<combined>")bad("non-direct/combined hierarchy not an actionable code companion");
    return {top,leaf};
}
J code_preview(const fs::path& project,const J& request){
    auto doc=ir::load(project);J j=base(project,request,doc);
    auto original=path(request,"snapshot");auto p=code_point(project,original,request);
    auto count=decimal(str(p.point,"count")),threshold=decimal(str(p.point,"threshold"));
    j["source_ref"]={{"kind","code"},{"source_id",p.line.at("source_id")},{"source_sha256",p.line.at("source_sha256")},
       {"instance",p.line.at("instance")},{"point_id",p.point.at("point_id")},{"metric",p.line.at("metric")},
       {"line",p.point.at("anchor_line")},{"column",p.point.at("column")},{"run_id",p.view.at("run_id")},
       {"snapshot_sha256",p.view.at("snapshot_sha256")},{"snapshot_file_sha256",sha256_file(original)},
       {"context_sha256",p.view.at("manifest").at("context_sha256")},{"threshold",std::to_string(threshold)},
       {"observed_hits",std::to_string(count)},{"source_text",p.source.at("text")},{"native_evidence_state",p.view.at("native_evidence_state")}};
    j["gap_id"]=sha256(j.at("source_ref").dump());
    if(count>=threshold)return refuse(j,"selected exact code point already reached threshold");
    if(p.line.at("source_id")!=doc.at("dut").at("source_id"))return refuse(j,"companion requires direct canonical DUT source point; no hierarchy inference");
    if(!request.contains("hypothesis"))return refuse(j,"explicit reviewed physical input hypothesis required; source coordinate alone cannot prove reachability");
    if(p.view.at("native_evidence_state")!="VERIFIED")
       return refuse(j,"no verified native original point/harness identity; imported counts cannot authorize automatic companion closure");
    auto [hyp,dig]=exact_file(path(request,"hypothesis"),1024*1024);
    j["hypothesis_sha256"]=dig;j["reviewed_hypothesis"]=hyp;
    std::pair<S,S> loc;
    try{loc=hierarchy(p,original);}catch(const std::exception& e){return refuse(j,e.what());}
    j["source_ref"]["companion_top"]=loc.first;j["source_ref"]["companion_instance"]=loc.second;
    j["source_ref"]["tool_version"]=p.view.at("manifest").at("tool_version");
    auto c=code(project,hyp,str(request,"seed"),loc.first,loc.second);
    return candidate(std::move(j),std::move(c));
}
J preview(const fs::path& p,const J& request){
    auto seed=str(request,"seed");(void)decimal(seed);
    if(seed.size()>128)bad("seed spelling exceeds bounded receipt");
    return request.at("kind")=="functional"?functional_preview(p,request):request.at("kind")=="code"?code_preview(p,request):throw std::invalid_argument("unknown gap target kind");
}
J request(const std::vector<S>& a,bool codeTarget){
    auto m=codeTarget?options(a,4,{"--snapshot","--source","--instance","--metric","--point","--line","--hypothesis","--seed"}):
       options(a,4,{"--log","--run","--task","--log-sha256","--receipt","--proof-dir","--case","--original-seed","--bin","--column","--seed","--constraints"});
    J q={{"kind",codeTarget?"code":"functional"},{"seed",value(m,"--seed")}};
    if(codeTarget){
       auto line=decimal(value(m,"--line"));if(!line||line>100000000)bad("invalid exact source anchor");
       q["snapshot"]=pathstr(sv::path_from_utf8(value(m,"--snapshot")));q["source_id"]=value(m,"--source");
       q["instance"]=value(m,"--instance");q["metric"]=value(m,"--metric");q["point_id"]=value(m,"--point");q["line"]=line;
       if(m.contains("--hypothesis"))q["hypothesis"]=pathstr(sv::path_from_utf8(m.at("--hypothesis")));
    }else{
       q["log"]=pathstr(sv::path_from_utf8(value(m,"--log")));q["run"]=value(m,"--run");q["task"]=value(m,"--task");
       q["log_sha256"]=value(m,"--log-sha256");q["bin"]=value(m,"--bin");q["column"]=value(m,"--column");
       if(m.contains("--receipt")){
          if(m.contains("--proof-dir")||m.contains("--case")||m.contains("--original-seed"))bad("choose one actual original proof");
          q["receipt"]=pathstr(sv::path_from_utf8(m.at("--receipt")));
       }else if(m.contains("--proof-dir")){
          q["proof_dir"]=pathstr(sv::path_from_utf8(value(m,"--proof-dir")));q["case"]=value(m,"--case");
          q["original_seed"]=value(m,"--original-seed");
       }
       if(m.contains("--constraints"))q["constraints"]=pathstr(sv::path_from_utf8(m.at("--constraints")));
    }
    return q;
}
J recheck(const fs::path& project,const J& stored){
    if(stored.at("schema")!="svut.coverage.gap.draft.v1"||stored.at("status")!="READY"||stored.at("gap_state")!="OPEN"||
       stored.at("project")!=pathstr(project)||stored.at("formal_signoff")!=false)bad("ready reviewed draft required");
    auto check=preview(project,stored.at("request"));
    if(check!=stored||check.at("status")!="READY")bad("original gap evidence or candidate changed since preview; review again");
    return check;
}
bool outside(const fs::path& project,const fs::path& target){
    auto rel=target.lexically_relative(project);return !rel.empty()&&*rel.begin()=="..";
}
bool exists_entry(const fs::path& p){
    std::error_code ec;auto state=fs::symlink_status(p,ec);
    if(ec&&ec!=std::errc::no_such_file_or_directory)bad("cannot inspect gap application artifact");
    return fs::exists(state)||fs::is_symlink(state);
}
J application_record(const fs::path& bundle,const J& d,const scenarios::Bundle& b,V draftBytes){
    J files={{draft_file,sha256(draftBytes)},{scenarios::source_name,sha256(b.source)},
       {scenarios::memh_name,sha256(b.memh)},{scenarios::layout_name,sha256(b.layout.dump(2)+"\n")},
       {scenarios::program_name,b.program.empty()?J(nullptr):J(sha256(b.program))},
       {probe_file,d.at("code_probe").is_null()?J(nullptr):J(sha256(str(d,"code_probe")))}};
    J r={{"schema","svut.coverage.gap.application.v1"},{"status","APPLIED"},{"formal_signoff",false},
       {"bundle",pathstr(bundle)},{"project",d.at("project")},{"project_id",d.at("project_id")},
       {"gap_id",d.at("gap_id")},{"review_digest",d.at("review_digest")},{"seed",d.at("seed")},
       {"layout_sha256",b.layout.at("layout_sha256")},{"files",std::move(files)}};
    r["application_sha256"]=sha256(r.dump());return r;
}
struct Approved {J draft,receipt;scenarios::Bundle bundle;};
Approved checked_application(const fs::path& project,const fs::path& bundle){
    auto [persisted,receiptHash]=exact_file(bundle/applied_file,1024*1024);
    auto draftBytes=bytes(bundle/draft_file);
    auto d=recheck(project,ir::parse(draftBytes,draft_file));auto b=scenarios::verify(project,bundle);
    if(b.layout!=d.at("layout")||b.source!=d.at("source").get<S>())bad("applied candidate source/layout changed");
    const auto verified=application_record(bundle,d,b,draftBytes);
    if(verified!=persisted)bad("original applied coverage-gap authorization differs from proposed draft");
    // The layout/source/program and probe must all be exact original file
    // bytes, not just JSON-equivalent or a similar file at another path.
    for(const auto& [name,digest]:verified.at("files").items()){
        const auto p=bundle/sv::path_from_utf8(name);
        if(digest.is_null()){
            if(exists_entry(p))bad("unexpected artifact in coverage-gap application: "+name);
        }else{
            if(!real(p)||J(sha256_file(p))!=digest)bad("applied coverage-gap artifact changed: "+name);
        }
    }
    if(sha256_file(bundle/applied_file)!=receiptHash)bad("applied coverage-gap receipt changed during review");
    return {std::move(d),verified,std::move(b)};
}
J apply(const fs::path& project,const fs::path& draftPath,const S& approved,const fs::path& requested){
    auto [stored,storedHash]=exact_file(draftPath);
    if(stored.at("review_digest")!=approved||!hex(approved))bad("explicit exact review digest required");
    auto j=recheck(project,stored);
    auto output=fs::weakly_canonical(fs::absolute(requested));
    if(!outside(fs::canonical(project),output)||fs::exists(fs::symlink_status(requested))||!fs::is_directory(output.parent_path()))
        bad("new bundle directory outside project required");
    auto b=scenarios::compile(project,str(j,"source"),str(j,"seed"));
    if(b.layout!=j.at("layout")||sha256_file(draftPath)!=storedHash)bad("reviewed candidate changed before apply");
    ProjectTree t(output);
    t.set(scenarios::source_name,b.source);t.set(scenarios::memh_name,b.memh);
    if(!b.program.empty())t.set(scenarios::program_name,b.program);
    t.set(scenarios::layout_name,b.layout.dump(2)+"\n");
    const auto draftBytes=j.dump(2)+"\n";
    auto approval=application_record(output,j,b,draftBytes);
    t.set(draft_file,draftBytes);
    t.set(applied_file,approval.dump(2)+"\n");
    if(!j.at("code_probe").is_null())t.set(probe_file,str(j,"code_probe"));
    // Re-read original evidence and full source identity at the last
    // reversible point. Only the fresh, create-only scenario bundle is written.
    if(preview(project,j.at("request"))!=j||sha256_file(draftPath)!=storedHash)bad("reviewed inputs changed before create");
    t.verify();t.commit(false);
    return {{"schema","svut.coverage.gap.apply.v1"},{"status","APPLIED"},{"gap_state","OPEN"},{"formal_signoff",false},
       {"review_digest",approved},{"bundle",pathstr(output)},{"layout_sha256",b.layout.at("layout_sha256")},{"seed",j.at("seed")},
       {"application_sha256",approval.at("application_sha256")}};
}
J result(const J& d,V state){
    return {{"schema","svut.coverage.gap.result.v1"},{"status",state},{"gap_state",state=="CLOSED"?"CLOSED":"OPEN"},
       {"formal_signoff",false},{"source_ref",d.at("source_ref")},{"seed",d.at("seed")},
       {"gap_id",d.at("gap_id")},{"review_digest",d.at("review_digest")}};
}
J verify_functional(const fs::path& project,const fs::path& bundle,const J& d,const J& application,const scenarios::Bundle& b,const fs::path& receipt){
    auto [r,receiptSha]=exact_file(receipt);
    if(r.value("coverage_gap_application",J(nullptr))!=application)
        bad("actual run was not launched with this exact approved gap application");
    const auto& l=b.layout;
    if(r.at("layout_sha256")!=l.at("layout_sha256")||r.at("scenario_seed")!=d.at("seed")||
       r.at("project_id")!=l.at("project_id")||r.at("compile_identity")!=l.at("compile_identity")||
       r.at("run_id")==d.at("source_ref").at("run_id")||r.value("capture_timeout",false)||r.value("capture_overflow",false))
        bad("actual receipt is not a new execution of reviewed candidate");
    auto rawName=sv::path_from_utf8(str(r,"capture_file"));
    if(rawName.has_parent_path()||rawName.is_absolute()||rawName.empty())bad("invalid actual capture companion");
    auto log=receipt.parent_path()/rawName;
    coverage::Request q;q.project=project;q.log=log;q.receipt=receipt;q.run=str(r,"run_id");q.task=str(r,"task_id");
    q.expected_digest=str(r,"capture_sha256");
    auto actual=coverage::analyze(q);
    if(actual.at("evidence").at("state")!="complete"||actual.at("evidence").at("qualification")!="scenario_receipt_limited"||
       actual.at("evidence").at("plan_sha256")!=d.at("source_ref").at("plan_sha256")||
       actual.at("evidence").at("parameter_version")!=d.at("source_ref").at("parameter_version"))
        bad("new actual coverage receipt not applicable to exact gap");
    auto snap=judge::read_log(log);if(snap.digest!=q.expected_digest)bad("actual raw capture changed");
    if(l.at("schema_minor")==1){
       // Re-run independent actual scheduler review, not an editable
       // prefix flag. E03 program/layout/handshake evidence must agree.
       if(!snap.audit.scenario_event||snap.audit.scenario_event->layout!=l.at("layout_sha256").get<S>()||
          snap.audit.scenario_event->program!=l.at("program").at("program_sha256").get<S>())bad("raw dynamic schedule differs from candidate");
       std::ifstream stream(log,std::ios::binary);
       auto reviewed=sim::scenario_receipt::review(b,stream,r,snap.audit,q.run,q.task);
       if(!reviewed.verified||reviewed.report!=r.at("schedule"))bad("actual schedule not independently verified");
    }else if(!r.value("coverage_capture_scope_verified",false)||r.at("runtime_fnv64")!=l.at("runtime_fnv64")||
       r.at("rows")!=l.at("total_cycles"))bad("actual fixed runtime proof differs from reviewed layout");
    const auto& origin=r.at("trustIdentity").at("origin");
    const S suffix="_"+str(d,"seed");
    if(!q.task.ends_with(suffix)||q.task.size()<=suffix.size())bad("actual task/seed identity missing");
    const auto testcase=q.task.substr(0,q.task.size()-suffix.size());
    if(origin.at("cases")!=J::array({testcase}))bad("actual launch testcase scope differs from receipt");
    trust::Request current;current.project=project;current.bundle=bundle;current.observeBuild=false;
    // Scenario identity also includes the *actual selected TC's* canonical
    // source registration, not just the exported .stim/MEMH/layout. Match
    // exactly the single testcase that the original receipt actually ran.
    current.cases={testcase};current.profile=origin.at("profile").get<S>();
    current.explicitHarness=r.at("build_profile")=="explicit_external_harness";
    auto scenario=trust::capture(current).identity.at("categories").at("scenario");
    if(scenario!=r.at("trustIdentity").at("origin").at("categories").at("scenario"))
       bad("original launch scenario identity differs from applied draft");
    auto& ref=d.at("source_ref");auto& p=bin(actual.at("points"),str(ref,"bin_id"));
    auto col=str(ref,"column");auto& hit=p.at(col);bool closed=hit.at("covered")==true&&hit.at("hits").is_number_unsigned()&&
       hit.at("hits").get<U>()>=ref.at("minimum_hits").get<U>();
    if(sha256_file(receipt)!=receiptSha||sha256_file(log)!=q.expected_digest)bad("actual proof changed during closure review");
    auto out=result(d,closed?"CLOSED":"OPEN");
    out["actual_hits"]=hit.at("hits");out["stimulated_hits"]=p.at("stimulated").at("hits");out["verified_hits"]=p.at("verified").at("hits");
    out["first"]=hit.at("first");out["run_id"]=q.run;out["task_id"]=q.task;out["raw_sha256"]=q.expected_digest;
    out["original_audit"]=actual.at("evidence").at("original_audit");out["qualification"]="scenario_receipt_limited";
    out["reason"]=closed?"target minimum met by actual selected column only; no formal sign-off":
       "actual execution did not establish target minimum in selected column";
    return out;
}
J verify_code(const fs::path& project,const fs::path& bundle,const J& d,const J& application,const fs::path& snapshot){
    auto& ref=d.at("source_ref");J map={{"source_id",ref.at("source_id")},{"instance",ref.at("instance")},{"metric",ref.at("metric")},
       {"point_id",ref.at("point_id")},{"line",ref.at("line")}};
    auto s=code_point(project,snapshot,map);
    auto raw=sha256_file(snapshot);auto& manifest=s.view.at("manifest");
    if(s.view.at("native_evidence_state")!="VERIFIED"||s.view.at("run_id")==ref.at("run_id")||
       s.view.at("snapshot_sha256")==ref.at("snapshot_sha256")||
       s.line.at("source_sha256")!=ref.at("source_sha256")||manifest.at("context_sha256")!=ref.at("context_sha256")||
       manifest.at("tool_version")!=ref.at("tool_version")||s.point.at("threshold")!=ref.at("threshold"))
       bad("new native code snapshot is not same current measured point/context or distinct run");
    auto probe=bundle/probe_file;
    if(!real(probe)||sha256_file(probe)!=d.at("code_probe_sha256").get<S>()||
       manifest.at("harness_sha256")!=d.at("code_probe_sha256"))
       bad("new C05 producer harness not bound to reviewed candidate companion");
    auto pl=file(snapshot.parent_path()/"plan.json");
    if(pl.value("coverage_gap_application",J(nullptr))!=application||
       pl.at("top")!=ref.at("companion_top")||pl.at("testbench_sha256")!=d.at("code_probe_sha256")||
       !real(path(pl,"testbench"))||!fs::equivalent(path(pl,"testbench"),probe))
       bad("native code run did not execute exact applied companion");
    U count=decimal(str(s.point,"count")),threshold=decimal(str(s.point,"threshold"));
    if(sha256_file(snapshot)!=raw)bad("native snapshot changed during review");
    auto out=result(d,count>=threshold?"CLOSED":"OPEN");out["actual_hits"]=std::to_string(count);
    out["raw_sha256"]=s.view.at("snapshot_sha256");out["run_id"]=s.view.at("run_id");
    out["qualification"]="actual native code coverage; exact explicit companion, no formal sign-off";
    return out;
}
J verify(const fs::path& project,const fs::path& bundle,const std::map<S,S>& opts){
    auto approved=checked_application(project,bundle);const auto& d=approved.draft;
    const auto kind=d.at("source_ref").at("kind");J out;
    if(kind=="functional"){
       if(opts.size()!=1||!opts.contains("--receipt"))bad("one actual scenario receipt required");
       out=verify_functional(project,bundle,d,approved.receipt,approved.bundle,sv::path_from_utf8(opts.at("--receipt")));
    }else{
       if(opts.size()!=1||!opts.contains("--code-snapshot"))bad("one actual C05 snapshot required");
       out=verify_code(project,bundle,d,approved.receipt,sv::path_from_utf8(opts.at("--code-snapshot")));
    }
    if(checked_application(project,bundle).receipt!=approved.receipt)bad("gap application changed during closure review");
    out["application_sha256"]=approved.receipt.at("application_sha256");return out;
}
}
ir::Json preview_request(const fs::path& project,const ir::Json& request){return preview(project,request);}
ir::Json verify_application(const fs::path& project,const fs::path& bundle,const fs::path& proof,bool code){
    return verify(project,bundle,{{code?"--code-snapshot":"--receipt",pathstr(proof)}});
}
ir::Json application(const fs::path& project,const fs::path& bundle){
    if(!exists_entry(bundle/draft_file)&&!exists_entry(bundle/applied_file)&&!exists_entry(bundle/probe_file))return nullptr;
    return checked_application(project,bundle).receipt;
}
ir::Json probe_application(const fs::path& project,const fs::path& testbench){
    if(testbench.filename()!=probe_file)return nullptr;
    auto r=application(project,testbench.parent_path());
    if(r.is_null())bad("C03 companion requires its original applied authorization");
    if(r.at("files").at(probe_file).is_null())bad("not an applied code-gap companion");
    return r;
}
int cli(const std::vector<S>& a){
    const bool drafting=a.size()>2&&(a[2]=="preview"||a[2]=="code-preview");
    try{
       if(a.size()<4||a[0]!="coverage"||a[1]!="gap")bad("coverage gap preview/code-preview/apply/verify");
       auto project=fs::canonical(sv::path_from_utf8(a[3]));J j;
       if(drafting)j=preview(project,request(a,a[2]=="code-preview"));
       else if(a[2]=="apply"){
          if(a.size()<9)bad("coverage gap apply PROJECT DRAFT.json --accept DIGEST --output NEW_DIR");
          auto opts=options(a,5,{"--accept","--output"});
          j=apply(project,sv::path_from_utf8(a[4]),value(opts,"--accept"),sv::path_from_utf8(value(opts,"--output")));
       }else if(a[2]=="verify"){
          if(a.size()<7)bad("coverage gap verify PROJECT BUNDLE --receipt ACTUAL.json | --code-snapshot SNAPSHOT");
          j=verify(project,sv::path_from_utf8(a[4]),options(a,5,{"--receipt","--code-snapshot"}));
       }else bad("unknown gap operation");
       std::cout<<j.dump(2)<<"\n";return 0;
    }catch(const std::exception& e){std::cout<<invalid(drafting,e.what()).dump(2)<<"\n";return 1;}
}
}
