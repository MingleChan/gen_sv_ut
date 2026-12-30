#include "sim/evidence_bundle.hpp"
#include "sim/evidence_archive.hpp"
#include "sim/judge.hpp"
#include "sim/trust_identity.hpp"
#include "sim/sim.hpp"
#include "core/filelist.hpp"
#include "core/generic_scenario.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/dpi_model.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
namespace svut::evidence_bundle {
namespace fs=std::filesystem;using J=Json;using std::string;using V=std::string_view;
namespace {
constexpr std::size_t doc_limit=16u<<20, source_limit=16u<<20, log_limit=256u<<20;
struct Rejection:std::invalid_argument{using std::invalid_argument::invalid_argument;};
[[noreturn]] void bad(const char* msg){throw Rejection(msg);}
bool hash(V h){return h.size()==64&&h.find_first_not_of("0123456789abcdef")==V::npos;}
string str(const fs::path& p){auto u=p.generic_u8string();return {u.begin(),u.end()};}
string low(V x){string s(x);for(char& c:s)if(c>='A'&&c<='Z')c+='a'-'A';return s;}
bool secret_name(V k){
    auto l=low(k);
    for(auto s:{"password","passwd","secret","api_key","apikey","access_key","accesskey","credential","authorization","license_key","private_key","client_secret","auth_token","bearer","refresh_token"})if(l.find(s)!=string::npos)return true;
    return l=="token"||l.ends_with("_token");
}
bool credential(V);
bool raw_id(V s){
    return !s.empty()&&s.size()<=256&&std::all_of(s.begin(),s.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='.'||c=='-';});
}
bool id(V s){return raw_id(s)&&!secret_name(s)&&!credential(s);}
bool digits(V s){return !s.empty()&&s.size()<=64&&s.find_first_not_of("0123456789")==V::npos;}
string clean_id(V s){return s.empty()?string{}:id(s)?string(s):"[redacted]";}
string choice(const J& j,const char* key,std::initializer_list<V> allowed){
    auto s=j.value(key,string{});for(auto a:allowed)if(s==a)return s;return "UNVERIFIED";
}
string digest_value(const J& j,const char* k){auto x=j.value(k,string{});return hash(x)?x:string{};}
J load(const fs::path& p,std::size_t limit=doc_limit){
    auto s=bounded_read(p,limit);if(s.find('\0')!=s.npos)bad("invalid evidence JSON");
    return ir::parse(s,"evidence JSON");
}
bool credential(V s){
    // Deny specific credential formats and named assignments. Never print
    // the offending value or use an arbitrary regex-cleaned line as a log.
    static const std::regex token(R"((-----BEGIN [A-Z ]*PRIVATE KEY-----|(^|[^A-Za-z0-9_])sk-[A-Za-z0-9_-]{12,256}|gh[pousr]_[A-Za-z0-9_]{12,256}|github_pat_[A-Za-z0-9_]{12,256}|AKIA[A-Z0-9]{16}|[a-z]+://[^ /:@]{1,256}:[^ /@]{1,256}@))",std::regex::icase);
    static const std::regex assign(R"((^|[^A-Za-z0-9_])(password|passwd|secret|api[_-]?key|access[_-]?key|credential|authorization|private[_-]?key|license[_-]?key|auth[_-]?token|refresh[_-]?token|token)["']?\s*[:=]\s*["']?[^\s"';,)}\]]{1,256})",std::regex::icase);
    return std::regex_search(s.begin(),s.end(),token)||std::regex_search(s.begin(),s.end(),assign);
}
bool absolute_text(V s){
    // Match token-boundary absolute paths, including Unicode components;
    // a slash in an HDL division, URL syntax, or // comment is not itself
    // a private filesystem path. Explicit known roots are also checked.
    static const std::regex p(R"((^|[\s"\x27=,(;])(/[A-Za-z0-9_.\x80-\xff-]{1,240}(/[^\s"'<>|,;)]{0,1024})?|[A-Za-z]:[\\/][^\s"'<>|,;)]{1,1024}|\\\\[^\s"'<>|,;)]{1,240}\\[^\s"'<>|,;)]{1,1024}))");
    return std::regex_search(s.begin(),s.end(),p);
}
bool safe_text(V s,bool allow_absolute=false){
    if(s.find('\0')!=V::npos)return false;
    if(s.find_first_not_of("0123456789abcdefABCDEF\n\r")==V::npos)return true;
    if(credential(s)||(!allow_absolute&&absolute_text(s)))return false;
    if(std::any_of(s.begin(),s.end(),[](unsigned char c){return c<32&&c!='\n'&&c!='\r'&&c!='\t';}))return false;
    try{sv::check_utf8(s,"evidence text");}catch(...){return false;}return true;
}
bool safe_json(const J& j,bool paths=false){
    if(j.is_string()){const auto& s=j.get_ref<const string&>();return (paths||!s.starts_with('/'))&&safe_text(s,paths);}
    if(j.is_object())for(auto i=j.begin();i!=j.end();++i){if(!safe_text(i.key(),paths)||secret_name(i.key())||!safe_json(i.value(),paths))return false;}
    if(j.is_array())for(const auto& x:j)if(!safe_json(x,paths))return false;
    return true;
}
bool macro(V v){
    auto eq=v.find('=');auto k=v.substr(0,eq);
    if(k.empty()||k.size()>128||secret_name(k)||!sv::alpha(k.front())||!std::all_of(k.begin(),k.end(),sv::word))return false;
    if(eq==V::npos)return true;
    v.remove_prefix(eq+1);if(v.empty()||v.size()>64)return false;
    if(v=="true"||v=="false")return true;
    const auto* allowed="0123456789abcdefABCDEFxXzZbBoOdDhHsS_' +-";
    return (v.front()>='0'&&v.front()<='9'||v.front()=='-'||v.front()=='+'||v.front()=='\'')&&v.find_first_not_of(allowed)==V::npos;
}
J macros(const J& doc,bool& clean){
    J out=J::array();for(const auto& m:doc.at("dut").value("defines",J::array())){
        auto s=m.get<string>();if(macro(s))out.push_back(s);else{out.push_back("[redacted]");clean=false;}}
    return out;
}
J judgment(const J& in){
    J j={{"audit",choice(in,"audit",{"COMPLETE","INCOMPLETE","FAIL","INVALID","UNVERIFIED"})},
        {"execution",choice(in,"execution",{"NOT_STARTED","RUNNING","SUCCESS","FAILED","TIMEOUT","CANCELLED","TOOL_ERROR"})},
        {"qualification",choice(in,"qualification",{"FULL","LIMITED","UNSUPPORTED","UNVERIFIED"})},
        {"status",choice(in,"status",{"PASS","SMOKE_PASS","FAIL","ERROR","TIMEOUT","UNCHECKED","STOPPED","CANCELLED","UNKNOWN"})},
        {"formal_pass",in.value("formal_pass",false)},{"smoke_pass",in.value("smoke_pass",false)}};
    auto reason=in.value("reason",string{});
    static const std::set<string> known{"simulation or check failure","failure and missing checks","declared field checks complete",
        "invalid, duplicate or contradictory evidence","missing obligation trailer","missing field trailer",
        "unattributed multi-testcase evidence","scoreboard bypassed","missing terminal result","no required fields",
        "offline golden comparison pending","missing checks","required field not exercised","cannot read simulation log",
        "event run/task identity does not match launched task","auxiliary receipt inventory does not match frozen project",
        "CSR execution evidence does not match frozen command and data plan","actual bounded event plan stopped",
        "dynamic event plan source, actual wire trace or original receipt cannot be proven"};
    j["reason"]=known.contains(reason)?reason:reason.empty()?"not captured":"[redacted: original reason outside allowlist]";
    j["failure_sources"]=J::array();if(in.contains("failure_sources")&&in["failure_sources"].is_array()){
        for(const auto& c:in["failure_sources"]){if(j["failure_sources"].size()>=512)break;
            j["failure_sources"].push_back({{"source",clean_id(c.value("source",string{}))},{"kind",clean_id(c.value("kind",string{}))},
                {"line",c.value("line",0ull)},{"count",c.value("count",0ull)}});}
    }
    if(in.contains("staleness")&&in["staleness"].is_object())j["staleness"]=choice(in["staleness"],"state",{"CURRENT","STALE","UNKNOWN","UNVERIFIED"});
    return j;
}
J optional_num(const std::optional<std::uint64_t>& x){return x?J(*x):J(nullptr);}
J bits(const std::optional<string>& x){return x&&x->size()<=16384&&x->find_first_not_of("01xz")==string::npos?J(*x):J(nullptr);}
J event(const events::Event& e){
    // Only the actual typed record, never e.wire or an unknown raw field.
    return {{"event_seq",e.seq},{"run_id",clean_id(e.run)},{"task_id",clean_id(e.task)},{"domain",clean_id(e.domain)},
        {"channel",clean_id(e.channel)},{"epoch",optional_num(e.epoch)},{"tick",optional_num(e.tick)},
        {"sim_time_fs",e.time_fs?J(std::to_string(*e.time_fs)):J(nullptr)},{"sample_region",clean_id(e.region)},
        {"input_seq",optional_num(e.input_seq)},{"beat",optional_num(e.beat)},{"kind",e.kind},{"result",e.result},
        {"field",clean_id(e.field)},{"width",optional_num(e.width)},{"expected",secret_name(e.field)?J(nullptr):bits(e.expected)},
        {"actual",secret_name(e.field)?J(nullptr):bits(e.actual)},{"compare_mask",secret_name(e.field)?J(nullptr):bits(e.mask)}};
}
struct Original {
    J history=J::object(), receipt=J::object(), originalProof=J::object(), runManifest=J::object();
    fs::path raw;
    string rawSha,recordSha,run,task,tc,seed,profile;
    bool rawVerified=false,judgmentVerified=false;
    judge::Snapshot snapshot;
    string redacted;
};
string redact_log(const Original& o){
    J header={{"schema","svut.evidence.redacted-log.v1"},{"raw_sha256",o.rawSha},{"raw_verified",o.rawVerified},
        {"notice","Typed diagnostic projection only; never a replayable raw transcript."}};
    if(!o.rawVerified)return header.dump()+"\n";
    string body;std::ifstream in(o.raw,std::ios::binary);if(!in)return header.dump()+"\n";
    string line;std::uint64_t lines=0,kept=0,omitted=0;bool overflow=false;
    auto flush=[&](){
        ++lines;if(!overflow&&kept<2048)if(auto e=events::parse(line)){
            if(e->run==o.run&&e->task==o.task){auto row=event(*e).dump()+"\n";
                if(row.size()+body.size()<=4u<<20){body+=row;++kept;line.clear();overflow=false;return;}}
        }
        ++omitted;line.clear();overflow=false;
    };
    char ch;while(in.get(ch)){if(ch=='\n'){flush();continue;}if(!overflow){if(line.size()<events::max_line)line+=ch;else{line.clear();overflow=true;}}}
    if(!line.empty()||overflow)flush();
    if(in.bad()||sha256_file(o.raw)!=o.rawSha)bad("raw log changed during redaction");
    header["lines"]=lines;header["retained"]=kept;header["omitted"]=omitted;
    if(o.snapshot.audit.events.first)header["first_error"]=event(*o.snapshot.audit.events.first);
    return header.dump()+"\n"+body;
}
fs::path canonical_file(const fs::path& p){
    auto a=fs::absolute(p).lexically_normal();if(!fs::is_regular_file(fs::symlink_status(a))||fs::canonical(a)!=a)bad("unsafe or missing original file");
    return a;
}
std::string raw_history_sha(const J& h){return sha256(h.dump());}
Original original(const Request& r,const fs::path& root){
    Original o;J saved;
    if(!r.receipt.empty()){
        auto f=canonical_file(r.receipt);auto bytes=bounded_read(f,doc_limit);o.recordSha=sha256(bytes);saved=ir::parse(bytes,"scenario receipt");
        if(saved.value("schema",string{})!="svut.scenario.run.v2")bad("unsupported scenario receipt");
        o.receipt=saved;o.run=saved.at("run_id").get<string>();o.task=saved.at("task_id").get<string>();o.seed=saved.at("scenario_seed").get<string>();
        auto suffix="_"+o.seed;if(!o.task.ends_with(suffix))bad("scenario task/seed mismatch");
        o.tc=o.task.substr(0,o.task.size()-suffix.size());o.profile="scenario/0/0";
        if((!r.testcase.empty()&&r.testcase!=o.tc)||(!r.seed.empty()&&r.seed!=o.seed))bad("selected scenario task differs");
        if(!raw_id(o.run)||!raw_id(o.task)||!raw_id(o.tc)||!digits(o.seed))bad("invalid original scenario task");
        auto doc=ir::load(root);if(doc.at("project_id")!=saved.at("project_id"))bad("receipt belongs to another project");
        auto capture=saved.at("capture_file").get<string>();if(!safe_name(capture)||capture.find('/')!=string::npos)bad("unsafe receipt capture name");
        o.raw=f.parent_path()/sv::path_from_utf8(capture);o.rawSha=digest_value(saved,"capture_sha256");
        o.originalProof=saved.value("trustIdentity",J::object());
        o.history={{"source","scenario_receipt"},{"project_id",clean_id(saved.at("project_id").get<string>())},
            {"compile_identity",digest_value(saved,"compile_identity")},{"layout_sha256",digest_value(saved,"layout_sha256")},
            {"simulator_sha256",digest_value(saved,"simulator_sha256")},{"backend",choice(saved,"build_profile",{"explicit_external_harness","canonical_stamped_uvs"})}};
        auto current=judge::outcome_from_json(saved.at("judgment"));o.history["judgment"]=judgment(saved["judgment"]);
        try{
            if(!hash(o.rawSha)||canonical_file(o.raw)!=o.raw.lexically_normal()||fs::file_size(o.raw)>log_limit)bad("unverified original log");
            o.snapshot=judge::read_log(o.raw);
            o.rawVerified=saved.value("raw_log_verified",false)&&o.snapshot.digest==o.rawSha&&
                o.snapshot.audit.events.complete()&&o.snapshot.audit.events.run==o.run&&o.snapshot.audit.events.task==o.task;
            o.judgmentVerified=o.rawVerified&&audit::as_json(o.snapshot.audit)==saved.at("raw_audit")&&o.snapshot.audit.verdict==current.audit;
        }catch(...){o.rawVerified=false;o.judgmentVerified=false;}
    }else{
        const auto& h=r.history;
        if(!h.is_object()||h.value("version",0)!=2||h.value("projectKey",string{})!=sha256(str(root)))bad("history belongs to another project");
        o.recordSha=raw_history_sha(h);o.run=h.at("runId").get<string>();o.tc=r.testcase;o.seed=r.seed;
        if(!raw_id(o.run)||!raw_id(o.tc)||!digits(o.seed))bad("exact selected history testcase and raw seed required");
        o.task=o.tc+"_"+o.seed;o.profile=h.value("sourceProfile",string{});
        std::optional<J> selected;
        for(const auto& row:h.at("pairs"))if(row.at("testcase")==o.tc&&row.at("seed")==o.seed){if(selected)bad("duplicate original task");selected=row;}
        if(!selected)bad("task is not in original history");
        auto mode=h.value("kind",string{});
        auto dir=h.value(mode=="replay"?"replaySubdirectory":"logSubdirectory",string{});
        if(!dir.empty()&&(!raw_id(dir)||(!(mode=="replay"&&dir.starts_with("replay-"))&&dir!="run-"+o.run)))bad("unsafe history scope");
        auto name="sim_"+o.task+".log",relative=dir+"/"+name;
        if(!dir.empty()){o.raw=root/"sim/log"/sv::path_from_utf8(relative);o.rawSha=digest_value(h.value("logFingerprints",J::object()),relative.c_str());}
        o.originalProof=h.value("trustIdentity",J::object());
        o.history={{"source","native_history"},{"status",choice(*selected,"status",{"PASS","FAIL","ERROR","TIMEOUT","UNCHECKED","STOPPED","CANCELLED","UNKNOWN"})},
            {"parent_run",clean_id(h.value("parentRun",string{}))},{"transactions",digits(h.value("transactions",string{}))?h.at("transactions"):J(nullptr)},
            {"source_revision",digest_value(h,"sourceRevision")},{"source_fingerprint",digest_value(h,"sourceFingerprint")},
            {"source_make",digest_value(h,"sourceMake")},{"source_options",digest_value(h,"sourceOptions")}};
        if(selected->contains("judgment")){
            (void)judge::outcome_from_json(selected->at("judgment"));o.history["judgment"]=judgment(selected->at("judgment"));
        }else o.history["judgment"]=judgment(J::object());
        try{
            if(dir.empty()||!hash(o.rawSha)||fs::file_size(regular_beneath(root,"sim/log/"+relative))>log_limit)bad("unverified original log");
            o.snapshot=judge::read_log(o.raw);string checked;
            o.rawVerified=o.snapshot.digest==o.rawSha&&(!o.snapshot.audit.events.began||
                (o.snapshot.audit.events.run==o.run&&o.snapshot.audit.events.task==o.task));
            auto actual=judge::read_task(o.raw.parent_path(),o.tc,o.seed,o.run,&checked);
            o.judgmentVerified=o.rawVerified&&checked==o.rawSha&&selected->contains("judgment")&&J::parse(actual.json())==selected->at("judgment");
            if(mode=="regression"&&o.judgmentVerified){
                auto manifest=regular_beneath(root,"sim/log/"+dir+"/triage_run.json");
                auto raw=bounded_read(manifest,doc_limit);auto m=ir::parse(raw,"original run manifest");
                auto sidecar=load(regular_beneath(root,"sim/log/"+dir+"/judgment_"+o.task+".json"));
                if(sidecar.value("run_manifest_sha256",string{})!=sha256(raw)||m.at("schema")!="svut.triage.run.v1"||
                    m.at("run_id")!=o.run||m.at("context").at("project")!=h.at("projectKey"))bad("unverified original run manifest");
                bool found=false;for(const auto& pair:m.at("pairs"))if(pair.at("case")==o.tc&&pair.at("seed")==o.seed){if(found)bad("duplicate original task");found=true;}
                if(!found)bad("missing original task");
                const auto& ctx=m.at("context");J safe={{"schema","svut.evidence.run-manifest.v1"},{"original_sha256",sha256(raw)},
                    {"run_id",clean_id(o.run)},{"case",clean_id(o.tc)},{"seed",o.seed},{"task_count",m.at("pairs").size()}};
                for(auto key:{"revision","build_inputs","rules_and_make","model_and_options","effective_options"})safe[key]=digest_value(ctx,key);
                o.runManifest=std::move(safe);
            }
        }catch(...){o.judgmentVerified=false;}
    }
    o.history["run_id"]=clean_id(o.run);o.history["task_id"]=clean_id(o.task);o.history["case"]=clean_id(o.tc);o.history["seed"]=o.seed;
    o.history["record_sha256"]=o.recordSha;o.history["raw_log_sha256"]=o.rawSha;o.history["raw_evidence_verified"]=o.rawVerified;o.history["judgment_corroborated"]=o.judgmentVerified;
    o.history["original_trust_sha256"]=trust::valid_run(o.originalProof,o.run)?digest_value(o.originalProof,"proof_sha256"):string{};
    if(trust::valid_run(o.originalProof,o.run)){
        const auto& origin=o.originalProof.at("origin");o.history["tool_identity_sha256"]=digest_value(origin.at("categories"),"tool");
        o.history["backend_identity_sha256"]=digest_value(origin,"backend_identity");
        o.history["tool_version_state"]="VERSION_NOT_CAPTURED";
    }
    if(o.rawVerified&&o.snapshot.audit.events.first)o.history["first_error"]=event(*o.snapshot.audit.events.first);
    else if(o.rawVerified&&o.snapshot.audit.first){
        const auto& e=*o.snapshot.audit.first;
        o.history["first_issue"]={{"kind",clean_id(e.kind)},{"channel",clean_id(e.channel)},{"field",clean_id(e.field)},
            {"txn",digits(e.txn)?e.txn:string{}},{"cycle",digits(e.cycle)?e.cycle:string{}}};
    }
    o.redacted=redact_log(o);
    return o;
}
struct Temp {
    fs::path path;
    Temp(){auto base=fs::canonical(fs::temp_directory_path());std::random_device rng;for(int i=0;i<16;++i){auto p=base/("svut-evidence-"+std::to_string(rng())+"-"+std::to_string(rng()));if(fs::create_directory(p)){path=p;
#ifndef _WIN32
        fs::permissions(path,fs::perms::owner_all,fs::perm_options::replace);
#endif
        return;}}bad("cannot reserve private portability check");}
    ~Temp(){if(!path.empty()){std::error_code ec;fs::remove_all(path,ec);}}
};
void stage(const fs::path& dir,const Images& files){
    for(const auto& [n,s]:files){if(!safe_name(n))bad("unsafe stage file");auto p=dir/sv::path_from_utf8(n);fs::create_directories(p.parent_path());std::ofstream f(p,std::ios::binary|std::ios::trunc);f.write(s.data(),std::streamsize(s.size()));f.close();if(!f)bad("portable check write failed");}
}
struct Item {string id,group,destination,digest,bytes;std::size_t size=0;fs::path source;bool available=false,selected=false;string reason;};
struct Prepared{
    Request request;fs::path root;Original original;J doc=J::object(),state=J::object(),configuration=J::object(),preview;
    std::vector<Item> items;std::shared_ptr<const scenarios::Bundle> scene;bool sourceMatched=false,macroSafe=true;
    std::map<fs::path,string> mapping;
    std::map<fs::path,string> dirs;
    std::set<string> blockers;
};
bool under(const fs::path& p,const fs::path& root){auto q=p.lexically_relative(root);return !q.empty()&&!q.is_absolute()&&*q.begin()!="..";}
fs::path common_root(const std::vector<fs::path>& paths){
    if(paths.empty())return {};
    auto base=paths.front().parent_path();
    for(const auto& p:paths){while(!under(p,base)&&p!=base){auto up=base.parent_path();if(up==base)return {};base=std::move(up);}}
    if(base==base.root_path())return {};return base;
}
string mapped(const Prepared& p,const fs::path& old,bool folder=false){
    auto q=fs::weakly_canonical(old.is_absolute()?old:p.root/old);
    if(folder){if(auto it=p.dirs.find(q);it!=p.dirs.end())return it->second;}
    if(auto it=p.mapping.find(q);it!=p.mapping.end())return it->second;
    bad("unmapped portable dependency");
}
string relative_from_sim(V dest){return "../"+string(dest);}
string quote_filelist(V s){return s.find_first_of(" #")!=V::npos?"\""+string(s)+"\"":string(s);}
string rewrite_rtl(const Prepared& p,V input){
    string out;while(!input.empty()){
        auto n=input.find('\n');auto line=input.substr(0,n);input=n==V::npos?V{}:input.substr(n+1);
        auto words=filelist_line(line);
        if(words.empty()){if(!safe_text(line))bad("unsafe filelist comment");out+=line;out+='\n';continue;}
        if(words.size()!=1)bad("unsupported custom/compound RTL filelist");
        auto w=words.front();
        if(w.starts_with("+incdir+")){
            auto path=sv::path_from_utf8(w.substr(8));auto dest=mapped(p,path.is_absolute()?path:p.root/"sim"/path,true);
            out+="+incdir+"+quote_filelist(relative_from_sim(dest))+"\n";
        }else if(w.starts_with("+define+")){
            if(!macro(V(w).substr(8)))bad("private or unsupported compile macro");out+=w+"\n";
        }else{
            if(w.starts_with('-')||w.starts_with('+'))bad("unsupported RTL filelist option");
            auto path=sv::path_from_utf8(w);auto dest=mapped(p,path.is_absolute()?path:p.root/"sim"/path);
            out+=quote_filelist(relative_from_sim(dest))+"\n";
        }
    }return out;
}
bool match_original(Prepared& p){
    const auto& proof=p.original.originalProof;
    if(!p.original.judgmentVerified||!trust::valid_run(proof,p.original.run)||!proof.at("finish_reasons").empty())return false;
    try{
        trust::Request q;q.project=p.root;q.profile=p.original.profile;q.cases={p.original.tc};q.observeBuild=false;
        if(!p.request.scene.empty())q.bundle=fs::canonical(p.request.scene);
        if(!p.original.receipt.empty()){
            q.explicitHarness=p.original.receipt.at("build_profile")=="explicit_external_harness";
            if(q.explicitHarness){
                q.simulator=canonical_file(p.request.simulator);
                if(sha256_file(q.simulator)!=p.original.history.at("simulator_sha256").get<string>())return false;
            }else return false; // exact stamped native compile argv must remain supplied separately
        }else{
            std::set<string> cases;for(const auto& x:p.request.history.at("pairs"))cases.insert(x.at("testcase").get<string>());
            // Preserve actual original ordered scope, not current UI selection.
            q.cases=proof.at("origin").at("cases").get<std::vector<string>>();
            if(std::set<string>(q.cases.begin(),q.cases.end())!=cases)return false;
            // Studio trustRunRequest does not observe uvsim as a source
            // tool; the immutable build receipt is bound separately.
        }
        if(!p.request.environment.empty())q.environment=p.request.environment;
        else for(const char* key:{"PATH","DEFINES","INC_DIRS","EXTRA_ARGS","VERBOSITY","VERDI_HOME","LD_LIBRARY_PATH","WAVE","COV","MAKEFLAGS","GNUMAKEFLAGS","MFLAGS","MAKEFILES","SKIP_COMP","MAKEOVERRIDES","SVUT"})
            if(const auto* v=std::getenv(key))q.environment[key]=v;
        if(!p.request.local_cli.empty())q.cli=p.request.local_cli;
        else{
            if(const auto* own=std::getenv("SVUT");own&&*own)q.cli=own;
#ifdef __linux__
            {std::error_code ec;auto exe=fs::read_symlink("/proc/self/exe",ec);if(!ec)q.cli=sv::utf8(exe);}
#endif
        }
        const auto now=trust::capture(q).identity;
        const auto& old=proof.at("origin");
        return now.at("project_id")==old.at("project_id")&&now.at("parameter_id")==old.at("parameter_id")&&
            now.at("categories")==old.at("categories")&&now.at("profile")==old.at("profile")&&
            now.at("cases")==old.at("cases")&&now.at("project_key")==old.at("project_key");
    }catch(...){return false;}
}
Prepared prepare(const Request& request){
    Prepared p;p.request=request;p.root=fs::canonical(request.project);
    if(request.grade!="diagnostic"&&request.grade!="reproduction"&&request.grade!="full")bad("unknown evidence grade");
    if(request.grade!="full"&&!request.include.empty())bad("only full grade accepts explicit file selections");
    p.original=original(request,p.root);
    if(!p.original.rawVerified)p.blockers.insert("ORIGINAL_RAW_LOG_UNAVAILABLE");
    if(!p.original.judgmentVerified)p.blockers.insert("ORIGINAL_JUDGMENT_NOT_CORROBORATED");
    if(!id(p.original.tc)||!id(p.original.run)||!id(p.original.task))p.blockers.insert("PRIVATE_TASK_ID_REDACTED");
    if(request.grade=="diagnostic"){
        p.preview={{"schema","svut.evidence.plan.v1"},{"grade",request.grade},{"historical",p.original.history},{"candidates",J::array()},{"blockers",p.blockers}};
        p.preview["preview_entries"]=J::array({"manifest.json","diagnostic/history.json","diagnostic/redacted-log.ndjson"});
        p.preview["self_containment"]="DIAGNOSTIC_ONLY";p.preview["replay_qualification"]="BLOCKED";
        p.preview["plan_sha256"]=sha256(p.preview.dump());return p;
    }
    try{
        p.doc=ir::load(p.root);ir::validate(p.doc,"canonical project");
        const auto statePath=regular_beneath(p.root,".ut-state.json");p.state=load(statePath);
        p.configuration={{"schema","svut.evidence.configuration.v1"},{"project_id",clean_id(p.doc.at("project_id").get<string>())},
            {"module",clean_id(p.doc.at("dut").at("module").get<string>())},{"compile_identity",digest_value(p.doc.at("dut"),"compile_identity")},
            {"parameters_sha256",sha256(p.doc.at("parameter_sets").dump())},{"defines",macros(p.doc,p.macroSafe)}};
        // Include typed parameter values, never arbitrary expression strings,
        // opaque extensions or embedded RM/config source in the default grade.
        J groups=J::array();for(const auto& g:p.doc.at("parameter_sets")){
            J values=J::object();for(const auto& [k,v]:g.at("values").items()){
                if(id(k)&&!secret_name(k)&&(v.is_number_integer()|| (v.is_string()&&macro(k+"="+v.get<string>()))))values[k]=v;
                else{p.macroSafe=false;values["redacted_parameter"]="[redacted]";}
            }
            groups.push_back({{"id",clean_id(g.at("id").get<string>())},{"values",values}});
        }
        p.configuration["parameter_sets"]=std::move(groups);
        if(!p.macroSafe)p.blockers.insert("PRIVATE_OR_UNSUPPORTED_MACRO_OR_PARAMETER");
        // Raw environment is never contained in an archive. Explicit
        // nonempty free-form runtime/compiler flags require external review.
        for(auto key:{"DEFINES","INC_DIRS","EXTRA_ARGS","MAKEFLAGS","GNUMAKEFLAGS","MFLAGS","MAKEFILES","SKIP_COMP","MAKEOVERRIDES"})
            if((!request.environment.empty()&&request.environment.contains(key)&&!request.environment.at(key).empty())||
               (request.environment.empty()&&std::getenv(key)&&*std::getenv(key)))p.blockers.insert("EXTERNAL_OPTIONS_REQUIRE_REVIEW");
        if(!request.scene.empty()){
            if(p.original.receipt.empty())bad("native history does not bind a selected scenario artifact");
            auto scene=std::make_shared<scenarios::Bundle>(scenarios::verify(p.root,fs::canonical(request.scene)));
            if(!p.original.receipt.empty()&&scene->layout.at("layout_sha256")!=p.original.history.at("layout_sha256"))bad("original scenario layout drift");
            // Exact vector/source bytes never undergo text redaction: omit
            // unsafe material rather than silently altering replay inputs.
            if(!safe_text(scene->source)||!safe_json(scene->layout)||!safe_text(scene->memh)||!safe_text(scene->program))bad("private data in exact scene");
            p.scene=std::move(scene);
        }else if(!p.original.receipt.empty())p.blockers.insert("ORIGINAL_SCENARIO_NOT_SELECTED");
        p.sourceMatched=match_original(p);
        if(!p.sourceMatched)p.blockers.insert("ORIGINAL_SOURCE_OR_TOOL_IDENTITY_UNVERIFIED");
    }catch(...){p.blockers.insert("CANONICAL_CONFIGURATION_OR_SCENARIO_UNVERIFIED");}
    if(request.grade=="full"&&p.doc.is_object()&&p.doc.contains("sources")){
        std::vector<fs::path> external;
        for(const auto& s:p.doc.at("sources"))if(p.doc.at("ownership").at(s.at("id").get<string>()).at("kind")=="external")
            external.push_back(fs::weakly_canonical(p.root/sv::path_from_utf8(s.at("path").get<string>())));
        // A single reviewed external tree may retain relative include
        // relationships. Never retain the absolute common ancestor name.
        for(const auto& i:p.doc.at("dut").value("include_dirs",J::array()))
            external.push_back(fs::weakly_canonical(p.root/sv::path_from_utf8(i.get<string>()))/"__include_anchor__");
        auto common=common_root(external);
        if(common.empty())p.blockers.insert("EXTERNAL_TREE_NOT_PORTABLY_MAPPED");
        std::set<string> chosen(request.include.begin(),request.include.end()),known,used;
        if(chosen.size()!=request.include.size())bad("duplicate full file authorization");
        std::uint64_t inspectedBytes=0;
        auto add=[&](string idv,string group,string destination,fs::path src,string declared,bool transformed=false){
            Item it;it.id=std::move(idv);it.group=std::move(group);it.destination=std::move(destination);it.source=std::move(src);it.selected=chosen.contains(it.id);
            if(!known.insert(it.id).second)bad("duplicate evidence candidate identity");
            try{
                if(!id(it.id)||!safe_name(it.destination)||!used.insert(low(it.destination)).second)bad("unsafe portable candidate name");
                if(it.source.empty())bad("original source unavailable");
                auto safe=canonical_file(it.source);it.size=fs::file_size(safe);
                if(it.size>archive_limit-inspectedBytes)bad("candidate byte budget");
                inspectedBytes+=it.size;it.bytes=bounded_read(safe,source_limit);it.digest=sha256(it.bytes);
                if(!declared.empty()&&it.digest!=declared)bad("original source changed");
                if(!safe_text(it.bytes,transformed))bad("private/unsupported content");
                if(safe.extension()==".json"){
                    auto j=ir::parse(it.bytes,"candidate JSON");if(!safe_json(j,transformed))bad("private JSON value");
                }
                // Non-config executable source cannot contain private abs
                // paths or opaque binary bytes; source must remain exact.
                it.available=true;
                if(!it.selected)it.bytes.clear();
            }catch(...){it.available=false;it.bytes.clear();it.reason="MISSING_CHANGED_OR_PRIVATE_FILE";}
            if(it.selected&&!it.available)p.blockers.insert("SELECTED_FILE_UNAVAILABLE");
            p.items.push_back(std::move(it));
        };
        for(const auto& s:p.doc.at("sources")){
            const auto sid=s.at("id").get<string>(),name=s.at("path").get<string>(),kind=s.at("kind").get<string>();
            const auto owner=p.doc.at("ownership").at(sid).at("kind");
            auto old=fs::weakly_canonical(p.root/sv::path_from_utf8(name));string dst,group;
            bool transform=false;
            if(owner=="external"){
                if(!common.empty()&&under(old,common))dst="portable_inputs/"+str(old.lexically_relative(common));
                group="rtl";
                // External source filelists may contain arbitrary invocations,
                // and are not silently rewritten as executable commands.
                if(kind=="filelist"){p.blockers.insert("EXTERNAL_FILELIST_NEEDS_REVIEW");dst.clear();}
            }else{
                dst=name;
                if(name=="rtl/rtl.f"||name=="sim/Makefile"||name=="ut_gui_config.json")group="config";
                else if(name.find("rm")!=string::npos||name.starts_with("tb/model"))group="model";
                else group="testbench";
                transform=name=="rtl/rtl.f";
                // Generated project sources, exact reviewed user regions.
                if(!(name=="rtl/rtl.f"||name=="sim/Makefile"||name=="ut_gui_config.json"||name.starts_with("tb/")))dst.clear();
            }
            if(!dst.empty()&&safe_name(dst))p.mapping[old]=dst;
            if(dst.empty())dst="unavailable/"+sid;
            add(sid,group,"project/"+dst,old,s.at("sha256").is_string()&&name!="ut_gui_config.json"?s.at("sha256").get<string>():string{},transform);
            if(kind=="filelist"&&owner=="external"){auto& last=p.items.back();last.available=false;last.reason="EXTERNAL_FILELIST_NEEDS_REVIEW";last.bytes.clear();}
        }
        for(const auto& i:p.doc.at("dut").value("include_dirs",J::array())){
            auto dir=fs::weakly_canonical(p.root/sv::path_from_utf8(i.get<string>()));
            if(!common.empty()&&(dir==common||under(dir,common))){
                auto rel=dir.lexically_relative(common);p.dirs[dir]=rel==fs::path(".")?"portable_inputs":"portable_inputs/"+str(rel);
            }
        }
        add("project-ir","config","project/svut.project.json",p.root/ir::filename,{},true);
        add("generation-state","config","project/.ut-state.json",p.root/".ut-state.json",{},true);
        // Explicitly scoped original VCD only when a full digest was saved.
        // No USDB/FST/DB opaque bytes, no simulator/license/scripts.
        if(request.receipt.empty()){
            const auto& h=request.history;auto dir=h.value(h.value("kind",string{})=="replay"?"replaySubdirectory":"logSubdirectory",string{});
            auto rel=dir+"/wave_"+p.original.task+".vcd";
            auto sha=h.value("fullVcdFingerprints",J::object()).value(rel,string{});
            if(hash(sha)&&p.original.rawVerified)add("task-vcd","wave","wave/task.vcd",p.root/"sim/wave"/sv::path_from_utf8(rel),sha);
        }
        for(const auto& x:chosen)if(!known.contains(x))bad("unknown explicit full candidate");
        if(p.items.size()+16>entry_limit)bad("too many full candidates");
    }
    J candidates=J::array();
    for(const auto& i:p.items)candidates.push_back({{"id",i.id},{"group",i.group},{"destination",i.destination},
        {"local_source",str(i.source)},{"available",i.available},{"selected",i.selected},{"sha256",i.digest},
        {"bytes",i.size},{"reason",i.reason}});
    p.preview={{"schema","svut.evidence.plan.v1"},{"grade",request.grade},{"historical",p.original.history},{"candidates",candidates},
        {"configuration",p.configuration},{"blockers",p.blockers},{"original_source_matched",p.sourceMatched},
        {"scene_sha256",p.scene?digest_value(p.scene->layout,"layout_sha256"):string{}},
        {"note","Local review only. Explicit full file authorization, no sharing."}};
    J entries=J::array({"manifest.json","diagnostic/history.json","diagnostic/redacted-log.ndjson","reproduction/run.json"});
    if(!p.original.runManifest.empty())entries.push_back("reproduction/original-run-manifest.json");
    if(p.scene){for(auto n:{"scene/scenario.stim","scene/scenario.layout.json","scene/scenario.memh"})entries.push_back(n);
        if(!p.scene->program.empty())entries.push_back("scene/scenario.program.memh");}
    bool pendingPortable=request.grade=="full"&&p.blockers.empty()&&std::all_of(p.items.begin(),p.items.end(),[](const Item& i){return i.group=="wave"||(i.available&&i.selected);});
    p.preview["preview_entries"]=entries;
    p.preview["self_containment"]=pendingPortable?"PENDING_PORTABLE_CHECK":"NEEDS_EXTERNAL";
    p.preview["replay_qualification"]=pendingPortable?"PENDING_PORTABLE_CHECK":"BLOCKED";
    p.preview["plan_sha256"]=sha256(p.preview.dump());return p;
}
string json(const J& j){return j.dump(2)+"\n";}
void add_scene(Images& files,const scenarios::Bundle& b,V prefix="scene/"){
    files[string(prefix)+scenarios::layout_name]=json(b.layout);
    files[string(prefix)+scenarios::source_name]=b.source;files[string(prefix)+scenarios::memh_name]=b.memh;
    if(!b.program.empty())files[string(prefix)+scenarios::program_name]=b.program;
}
J portable(Prepared& p,Images& files){
    // Entire required dependency inventory selected, explicitly reviewed and
    // original bytes unchanged. A partial selection remains a legitimate
    // team handoff but never a self-contained replay claim.
    for(const auto& i:p.items)if(i.group!="wave"&&(!i.selected||!i.available))p.blockers.insert("PORTABLE_DEPENDENCY_NOT_AUTHORIZED_OR_AVAILABLE");
    if(dpi_model::enabled(p.doc))p.blockers.insert("F09_PLATFORM_MODEL_REQUIRES_EXPLICIT_REBIND_REVIEW");
    if(!p.blockers.empty()||(!p.scene&&!p.original.receipt.empty()))return J::object();
    if(!p.scene){
        const auto profile=p.original.profile;
        if((profile!="normal/0/0"&&profile!="debug/1/0"&&profile!="coverage/0/1")||
            !digits(p.original.history.value("transactions",string{})))bad("native history replay conditions unavailable");
        if(files.at("project/sim/Makefile")!=builtin_makefile(p.doc.at("dut").at("module").get<string>()))bad("native recipe not stock");
    }
    const auto& doc=p.doc;J next=doc,state=p.state;
    auto dest_path=[&](const string& path,bool dir=false){return mapped(p,sv::path_from_utf8(path),dir);};
    for(auto& s:next["sources"]){
        const auto name=s.at("path").get<string>();
        s["path"]=dest_path(name);
    }
    next["dut"]["input_path"]=dest_path(doc.at("dut").at("input_path").get<string>());
    for(auto& dir:next["dut"]["include_dirs"])dir=dest_path(dir.get<string>(),true);
    for(auto& model:next["models"])if(model.contains("path")&&model["path"].is_string()&&!model["path"].get<string>().empty()){
        const auto old=model["path"].get<string>();model["path"]=dest_path(old);
    }
    state["dut"]["dut_file"]=dest_path(state.at("dut").at("dut_file").get<string>());
    const auto rtlName="project/rtl/rtl.f";
    auto rewritten=rewrite_rtl(p,files.at(rtlName));
    if(state.at("files").at("rtl/rtl.f")==sha256(files.at(rtlName)))state["files"]["rtl/rtl.f"]=sha256(rewritten);
    files[rtlName]=std::move(rewritten);
    for(auto& s:next["sources"])if(s.at("path")=="rtl/rtl.f")s["sha256"]=sha256(files.at(rtlName));
    next["dut"]["compile_identity"]=ir::compile_fingerprint(next);ir::validate(next,"portable declaration");
    if(!safe_json(next)||!safe_json(state)||!safe_text(files.at(rtlName)))bad("portable configuration redaction failed");
    files["project/svut.project.json"]=json(next);files["project/.ut-state.json"]=json(state);
    Temp tmp;stage(tmp.path,files);
    // Independently verify the actual compile closure in the relocated
    // staging tree. No external simulation tools, make, or scripts run here.
    const auto old=sim::source_material(p.root/"sim",{"uvs","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f"});
    const auto fresh=sim::source_material(tmp.path/"project/sim",{"uvs","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f"});
    if(!old.complete||!fresh.complete||old.defines!=fresh.defines||old.files.size()!=fresh.files.size()||old.lists.size()!=fresh.lists.size())bad("portable source closure differs");
    for(const auto& [path,sha]:old.files){
        auto name=mapped(p,path);auto current=fs::canonical(tmp.path/"project"/sv::path_from_utf8(name));
        if(!fresh.files.contains(current)||fresh.files.at(current)!=sha)bad("portable source bytes differ");
    }
    for(const auto& [path,sha]:old.lists){
        auto name=mapped(p,path);auto current=fs::canonical(tmp.path/"project"/sv::path_from_utf8(name));
        if(!fresh.lists.contains(current)||(name!="rtl/rtl.f"&&fresh.lists.at(current)!=sha))bad("portable filelist differs");
    }
    if(!p.scene){
        ProjectTree tree(tmp.path/"project");ir::check_editor_sources(tree,next,false);tree.verify();
        return {{"original_ir_sha256",sha256_file(p.root/ir::filename)},{"portable_ir_sha256",sha256(files.at("project/svut.project.json"))},
            {"original_compile_identity",digest_value(doc.at("dut"),"compile_identity")},{"portable_compile_identity",digest_value(next.at("dut"),"compile_identity")},
            {"original_project_id",clean_id(doc.at("project_id").get<string>())},{"source_closure_verified",true},{"kind","native_stock_make"}};
    }
    auto product=scenarios::compile(tmp.path/"project",p.scene->source,p.scene->layout.at("seed").get<string>());
    if(product.memh!=p.scene->memh||product.program!=p.scene->program||product.source!=p.scene->source)bad("portable vectors differ");
    auto oldLayout=p.scene->layout,newLayout=product.layout;
    for(auto key:{"ir_sha256","compile_identity","source_inventory_sha256","layout_sha256"}){oldLayout.erase(key);newLayout.erase(key);}
    if(oldLayout!=newLayout)bad("portable scenario semantics differ");
    files["original/scenario.layout.json"]=json(p.scene->layout);add_scene(files,product);
    return {{"original_ir_sha256",digest_value(p.scene->layout,"ir_sha256")},{"portable_ir_sha256",digest_value(product.layout,"ir_sha256")},
        {"original_compile_identity",digest_value(p.scene->layout,"compile_identity")},{"portable_compile_identity",digest_value(product.layout,"compile_identity")},
        {"original_layout_sha256",digest_value(p.scene->layout,"layout_sha256")},{"portable_layout_sha256",digest_value(product.layout,"layout_sha256")},
        {"source_memh_program_equal",true},{"original_project_id",clean_id(doc.at("project_id").get<string>())},
        {"source_closure_verified",true},{"kind","scenario"}};
}
bool legal_grade(V s){return s=="diagnostic"||s=="reproduction"||s=="full";}

void verify_historical_metadata(const J& manifest) {
    const auto& historical=manifest.at("historical");
    const auto& outcome=historical.at("judgment");
    if(!hash(manifest.at("historical_manifest_digest").get_ref<const string&>())||
       historical.at("record_sha256")!=manifest.at("historical_manifest_digest")||
       !historical.at("raw_evidence_verified").is_boolean()||!historical.at("judgment_corroborated").is_boolean()||
       !outcome.at("formal_pass").is_boolean()||!outcome.at("smoke_pass").is_boolean())
        bad("invalid historical metadata");
    for(const auto* key:{"run_id","task_id","case","seed","source"})
        if(historical.at(key).get_ref<const string&>().empty())bad("missing historical identity");
    for(const auto* key:{"execution","audit","qualification","status","reason"})
        if(outcome.at(key).get_ref<const string&>().empty())bad("missing historical judgment field");
}

bool verify_replay_metadata(const J& manifest) {
    const auto& grade=manifest.at("grade").get_ref<const string&>();
    const auto& scope=manifest.at("self_containment").get_ref<const string&>();
    const auto& qualification=manifest.at("replay_qualification").get_ref<const string&>();
    const auto& blockers=manifest.at("blockers");
    const auto& portable=manifest.at("portable");
    const auto& replay=manifest.at("replay");
    const auto& kind=replay.at("kind").get_ref<const string&>();
    const auto& approval=manifest.at("approval_sha256");
    if(!blockers.is_array()||!std::all_of(blockers.begin(),blockers.end(),[](const J& item){
        return item.is_string()&&id(item.get_ref<const string&>());
    })||replay.at("conditions").get_ref<const string&>().empty()||
       manifest.at("qualification_notice").get_ref<const string&>().empty())
        bad("invalid replay metadata");
    const bool full=grade=="full";
    if(full){
        const auto& authorized=manifest.at("authorized_files");
        if(!hash(approval.get_ref<const string&>())||!authorized.is_array()||authorized.empty())
            bad("missing full package approval");
    }else if(!approval.is_null()||manifest.contains("authorized_files"))
        bad("unexpected full package approval");

    const bool self=scope=="SELF_CONTAINED_INPUTS";
    const bool validScope=grade=="diagnostic"?scope=="DIAGNOSTIC_ONLY":scope=="NEEDS_EXTERNAL"||(full&&self);
    if(!validScope)
        bad("inconsistent package grade and containment");
    if(!self){
        if(qualification!="BLOCKED"||!portable.is_null()||kind!="none"||replay.size()!=2||
           (full&&blockers.empty()))bad("blocked package claims replay readiness");
        return false;
    }

    const auto& original=manifest.at("historical");
    if(qualification!="INPUTS_VERIFIED_TOOL_REQUIRED"||!blockers.empty()||
       original.at("raw_evidence_verified")!=true||original.at("judgment_corroborated")!=true||
       portable.at("kind")!=kind||portable.at("source_closure_verified")!=true||
       !id(portable.at("original_project_id").get_ref<const string&>()))
        bad("inconsistent portable replay qualification");
    for(const auto* key:{"original_ir_sha256","portable_ir_sha256","original_compile_identity","portable_compile_identity"})
        if(!hash(portable.at(key).get_ref<const string&>()))bad("invalid portable identity digest");
    const auto tc=original.at("case").get<string>();
    const auto seed=original.at("seed").get<string>();
    if(!id(tc)||!digits(seed))bad("invalid replay case or seed");
    const auto& argv=replay.at("argv");
    if(kind=="scenario"){
        if(original.at("source")!="scenario_receipt"||replay.size()!=3||
           argv!=J::array({"svut","scenario","run","project","scene","--case",tc,"--sim","USER_REVIEWED_SIMULATOR","--audit","NEW_RECEIPT.json"})||
           portable.at("source_memh_program_equal")!=true||
           !hash(portable.at("original_layout_sha256").get_ref<const string&>())||
           !hash(portable.at("portable_layout_sha256").get_ref<const string&>()))
            bad("invalid portable scenario recipe");
    }else if(kind=="native_stock_make"){
        const auto count=original.at("transactions").get<string>();
        const auto mode=argv.at(2).get<string>();
        if(original.at("source")!="native_history"||replay.size()!=4||
           replay.at("working_directory")!="project/sim"||!digits(count)||
           (mode!="MODE=normal"&&mode!="MODE=debug"&&mode!="MODE=coverage")||
           argv!=J::array({"make","all",mode,"TC="+tc,"SEED="+seed,"TXN_NUM="+count}))
            bad("invalid portable native recipe");
    }else bad("unsupported portable replay kind");
    return true;
}
}
Json plan(const Request& r){return prepare(r).preview;}
Json export_bundle(const Request& r,const fs::path& output,V approval){
    auto p=prepare(r);
    if(r.grade=="full"&&(r.include.empty()||approval!=p.preview.at("plan_sha256").get<string>()))bad("full grade requires exact explicit file authorization and matching plan SHA");
    if(r.grade!="full"&&!approval.empty())bad("unexpected full authorization for lower grade");
    Images files;files["diagnostic/history.json"]=json(p.original.history);files["diagnostic/redacted-log.ndjson"]=p.original.redacted;
    if(r.grade!="diagnostic"){
        files["reproduction/run.json"]=json(J{{"schema","svut.evidence.run.v1"},{"historical",p.original.history},{"configuration",p.configuration}});
        if(!p.original.runManifest.empty())files["reproduction/original-run-manifest.json"]=json(p.original.runManifest);
        if(p.scene)add_scene(files,*p.scene);
    }
    J portability;
    if(r.grade=="full"){
        // Freeze every approved candidate to exactly the bytes reviewed.
        // For failed portability, do not export raw paths/configurations.
        for(const auto& i:p.items)if(i.selected&&i.available)files[i.destination]=i.bytes;
        auto originalFiles=files;
        try{portability=portable(p,files);}catch(...){p.blockers.insert("PORTABLE_RELOCATION_OR_CLOSURE_UNVERIFIED");files=std::move(originalFiles);}
        if(portability.empty()){
            for(const auto& i:p.items)if(i.selected&&i.available){
                // The IR/state and old filelists may contain private paths.
                // An explicit selection does not authorize private secrets.
                if(i.id=="project-ir"||i.id=="generation-state"||i.destination=="project/rtl/rtl.f")files.erase(i.destination);
                else if(!safe_text(i.bytes))files.erase(i.destination);
            }
        }
    }
    const bool self=!portability.empty();
    J manifest={{"schema","svut.evidence.bundle.v1"},{"grade",r.grade},{"historical",p.original.history},
        {"self_containment",r.grade=="diagnostic"?"DIAGNOSTIC_ONLY":self?"SELF_CONTAINED_INPUTS":"NEEDS_EXTERNAL"},
        {"replay_qualification",self?"INPUTS_VERIFIED_TOOL_REQUIRED":"BLOCKED"},
        {"portable",portability.empty()?J(nullptr):portability},{"blockers",p.blockers},
        {"historical_manifest_digest",p.original.recordSha},{"approval_sha256",r.grade=="full"?J(string(approval)):J(nullptr)},
        {"qualification_notice","Historical outcome is immutable; this inventory is integrity, not a signature or a new formal judgment."}};
    if(self&&p.scene){
        manifest["replay"]={{"kind","scenario"},{"argv",J::array({"svut","scenario","run","project","scene","--case",p.original.tc,"--sim","USER_REVIEWED_SIMULATOR","--audit","NEW_RECEIPT.json"})},
            {"conditions","Existing compatible local simulator; rebuilt from verified portable inputs; external harness remains LIMITED. Never execute stored commands automatically."}};
    }else if(self){
        manifest["replay"]={{"kind","native_stock_make"},{"working_directory","project/sim"},
            {"argv",J::array({"make","all","MODE="+p.original.profile.substr(0,p.original.profile.find('/')),"TC="+p.original.tc,"SEED="+p.original.seed,"TXN_NUM="+p.original.history.at("transactions").get<string>()})},
            {"conditions","Review stock recipe, install matching local UVS/UVSIM and license, use a clean new directory and explicitly launch. No tool/credential included; no automatic execution."}};
    }else manifest["replay"]={{"kind","none"},{"conditions","Missing source/tool/config authorization or historical proof; no Studio-free exact replay claimed."}};
    if(r.grade=="full"){
        manifest["authorized_files"]=J::array();
        for(const auto& i:p.items)if(i.selected){
            auto it=files.find(i.destination);manifest["authorized_files"].push_back({{"id",clean_id(i.id)},{"group",i.group},{"path",i.destination},
                {"original_sha256",i.digest},{"included",it!=files.end()},{"exported_sha256",it!=files.end()?sha256(it->second):string{}}});
        }
    }
    manifest["files"]=J::array();std::uint64_t total=0;
    std::vector<string> privateRoots{str(p.root)};
    for(const auto& path:{r.receipt,r.scene,r.simulator})if(!path.empty())privateRoots.push_back(str(fs::absolute(path).lexically_normal()));
    for(auto key:{"HOME","USERPROFILE"})if(auto v=std::getenv(key);v&&*v)privateRoots.emplace_back(v);
    for(const auto& [name,bytes]:files){
        const bool privateRoot=std::any_of(privateRoots.begin(),privateRoots.end(),[&](const string& path){return path.size()>1&&bytes.find(path)!=string::npos;});
        if(privateRoot||!safe_name(name)||!safe_text(bytes)||bytes.size()>archive_limit-total)bad("private/unsafe/oversized final payload");
        if(name.ends_with(".json")&&!safe_json(ir::parse(bytes,"final payload")))bad("private final structured payload");
        total+=bytes.size();manifest["files"].push_back({{"path",name},{"bytes",bytes.size()},{"sha256",sha256(bytes)}});
    }
    if(!safe_json(manifest))bad("private evidence manifest");
    // Re-read original receipt, selected authorized bytes and raw source
    // before publication. An approval is bound to the exact live snapshot.
    if(!r.receipt.empty()&&sha256_file(canonical_file(r.receipt))!=p.original.recordSha)bad("original receipt changed");
    if(p.original.rawVerified&&sha256_file(canonical_file(p.original.raw))!=p.original.rawSha)bad("original raw log changed");
    for(const auto& i:p.items)if(i.selected&&i.available&&sha256_file(canonical_file(i.source))!=i.digest)bad("approved source changed");
    if(p.scene&&scenarios::verify(p.root,fs::canonical(r.scene)).layout!=p.scene->layout)bad("original scene changed before publication");
    manifest["manifest_sha256"]=sha256(manifest.dump());files["manifest.json"]=json(manifest);
    write_zip(output,files);return manifest;
}
Json verify(const fs::path& extracted){
    J out={{"schema","svut.evidence.verify.v1"},{"integrity","INVALID"},{"replay_qualification","BLOCKED"},{"historical",nullptr}};
    try{
        const auto root=fs::canonical(extracted);
        if(root!=fs::absolute(extracted).lexically_normal())bad("unsafe extracted directory");
        auto m=load(regular_beneath(root,"manifest.json"));
        auto check=m;check.erase("manifest_sha256");
        if(m.at("schema")!="svut.evidence.bundle.v1"||!legal_grade(m.at("grade").get<string>())||
            m.at("manifest_sha256")!=sha256(check.dump())||!safe_json(m))bad("invalid manifest identity");
        verify_historical_metadata(m);
        out["historical"]=m.at("historical");
        const bool portable=verify_replay_metadata(m);
        out["self_containment"]=m.at("self_containment");out["original_manifest_sha256"]=m.at("manifest_sha256");
        J missing=J::array(),invalid=J::array(),extra=J::array();std::set<string> names{"manifest.json"},folded{"manifest.json"};std::uint64_t total=0;
        const auto& entries=m.at("files");
        if(!entries.is_array()||entries.empty()||entries.size()>=entry_limit)bad("invalid manifest entries");
        for(const auto& e:entries){
            auto n=e.at("path").get<string>();auto size=e.at("bytes").get<std::uint64_t>();auto sha=e.at("sha256").get<string>();
            if(e.size()!=3||!e.at("bytes").is_number_unsigned()||!safe_name(n)||!names.insert(n).second||
               !folded.insert(low(n)).second||!hash(sha)||size>archive_limit-total)bad("invalid manifest path/size/hash");
            total+=size;auto p=root/sv::path_from_utf8(n);
            const auto state=beneath_status(root,n);
            if(state==PathState::Missing){missing.push_back(n);continue;}
            if(state!=PathState::Regular){invalid.push_back(n);continue;}
            try{
                auto exact=regular_beneath(root,n);auto bytes=bounded_read(exact,std::size_t(size));
                if(bytes.size()!=size||sha256(bytes)!=sha||!safe_text(bytes)){
                    invalid.push_back(n);
                    continue;
                }
                if(n.ends_with(".json")){
                    const auto payload=ir::parse(bytes,"verified payload");
                    if(!safe_json(payload)||(n=="diagnostic/history.json"&&payload!=m.at("historical"))||
                       (n=="reproduction/run.json"&&payload.at("historical")!=m.at("historical")))
                        invalid.push_back(n);
                }
            }catch(...){invalid.push_back(n);}
        }
        if(!names.contains("diagnostic/history.json")||!names.contains("diagnostic/redacted-log.ndjson")||
           (m.at("grade")=="diagnostic"?names.size()!=3:!names.contains("reproduction/run.json")))
            bad("manifest missing required inventory");
        std::set<string> directories;
        for(const auto& n:names)for(auto at=n.find('/');at!=string::npos;at=n.find('/',at+1)){
            auto prefix=n.substr(0,at);if(names.contains(prefix)||folded.contains(low(prefix)))bad("manifest file/directory collision");
            directories.insert(prefix);
        }
        unsigned walked=0;
        for(auto it=fs::recursive_directory_iterator(root);it!=fs::recursive_directory_iterator();++it){
            if(++walked>entry_limit*2)bad("extracted inventory bound");
            auto n=str(it->path().lexically_relative(root));
            if(path_linklike(it->path())||(!it->is_directory()&&!it->is_regular_file())){
                it.disable_recursion_pending();extra.push_back(safe_name(n)?n:"[unsafe path]");continue;}
            if((it->is_regular_file()&&!names.contains(n))||(it->is_directory()&&!directories.contains(n))){
                if(it->is_directory())it.disable_recursion_pending();extra.push_back(safe_name(n)?n:"[unsafe path]");
            }
        }
        out["missing"]=missing;out["invalid"]=invalid;out["extra"]=extra;
        if(!invalid.empty()||!extra.empty())return out;
        if(!missing.empty()){out["integrity"]="INCOMPLETE";return out;}
        if(portable){
            auto project=root/"project";auto doc=load(regular_beneath(root,"project/svut.project.json"));
            ir::validate(doc,"portable inventory");
            const auto& identity=m.at("portable");
            if(doc.at("project_id")!=identity.at("original_project_id")||
               doc.at("dut").at("compile_identity")!=identity.at("portable_compile_identity")||
               sha256_file(project/ir::filename)!=identity.at("portable_ir_sha256").get<string>()||
               ir::compile_fingerprint(doc)!=identity.at("portable_compile_identity").get<string>())
                bad("portable project identity differs");
            for(const auto& s:doc.at("sources")){
                auto n=s.at("path").get<string>();if(!safe_name(n)||!names.contains("project/"+n))bad("portable source escapes inventory");
                (void)regular_beneath(project,n);
            }
            if(m.at("portable").at("kind")=="scenario"){
                auto product=scenarios::verify(project,root/"scene");
                if(product.layout.at("layout_sha256")!=identity.at("portable_layout_sha256")||
                    product.layout.at("project_id")!=identity.at("original_project_id"))bad("portable scenario identity differs");
            }else{
                if(bounded_read(regular_beneath(root,"project/sim/Makefile"),source_limit)!=
                   builtin_makefile(doc.at("dut").at("module").get<string>()))bad("portable recipe not stock");
                ProjectTree tree(project);ir::check_editor_sources(tree,doc,false);tree.verify();
            }
        }
        auto verified=out;
        verified.update(J{{"integrity","VERIFIED"},{"replay_qualification",m.at("replay_qualification")},
                          {"blockers",m.at("blockers")},{"replay",m.at("replay")}});
        return verified;
    }catch(...){out["error"]="invalid, unsafe or unverifiable evidence inventory";return out;}
}
int cli(const std::vector<string>& args)try{
    // args[0] is the registered evidence command, matching other native CLI.
    if(args.size()==3&&args[1]=="verify"){auto result=verify(sv::path_from_utf8(args[2]));std::cout<<result.dump()<<'\n';return result["integrity"]=="VERIFIED"?0:1;}
    if(args.size()<3||(args[1]!="plan"&&args[1]!="export"))bad("usage: svut evidence plan|export PROJECT --history ENTRY --case TC --seed RAW | --receipt FILE [--scene DIR] [--sim EXE] --grade diagnostic|reproduction|full [--include ID...] [--approve SHA --out ZIP]");
    Request r;r.project=sv::path_from_utf8(args[2]);fs::path output;string approval;std::set<string> seen;
    for(std::size_t i=3;i<args.size();++i){
        auto k=args[i];if(++i==args.size()||(k!="--include"&&!seen.insert(k).second))bad("missing or duplicate evidence option");
        const auto& v=args[i];
        if(k=="--receipt")r.receipt=sv::path_from_utf8(v);
        else if(k=="--history")r.history=load(canonical_file(sv::path_from_utf8(v)));
        else if(k=="--scene")r.scene=sv::path_from_utf8(v);
        else if(k=="--sim")r.simulator=sv::path_from_utf8(v);
        else if(k=="--case")r.testcase=v;
        else if(k=="--seed")r.seed=v;
        else if(k=="--grade")r.grade=v;
        else if(k=="--include")r.include.push_back(v);
        else if(k=="--approve")approval=v;
        else if(k=="--out")output=sv::path_from_utf8(v);
        else bad("unknown evidence option");
    }
    if(r.receipt.empty()==r.history.is_null())bad("select exactly one original history or scenario receipt");
    J result;
    if(args[1]=="plan"){if(!output.empty()||!approval.empty())bad("plan does not write an archive");result=plan(r);}
    else{if(output.empty())bad("explicit new local archive destination required");result=export_bundle(r,output,approval);}
    std::cout<<result.dump()<<'\n';return 0;
}catch(const std::exception& e){
    // CLI error text comes solely from our fixed diagnostics (or a lower
    // layer); never echo arbitrary original paths/values in machine output.
    auto safe=dynamic_cast<const Rejection*>(&e);
    std::cout<<J{{"error",safe?safe->what():"evidence operation rejected; verify original identity, local approval, paths and limits"}}.dump()<<'\n';return 1;
}
}
