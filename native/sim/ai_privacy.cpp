#include "sim/ai_privacy.hpp"
#include "sim/ai_transport.hpp"
#include "sim/evidence_archive.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>
#include <regex>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <cerrno>
#endif
namespace svut::ai_privacy {
namespace fs=std::filesystem;using S=std::string;using V=std::string_view;
namespace {
constexpr size_t doc_limit=4*1024*1024,source_limit=16*1024*1024,body_limit=4*1024*1024;
constexpr char plan_file[]="plan.json",body_file[]="request.body",decision_file[]="decision.json",audit_file[]="audit.json",response_file[]="response.json",cancel_file[]="cancel.request",ca_file[]="tls-ca.pem";
constexpr char policy_schema[]="svut.ai.privacy.v1",request_schema[]="svut.ai.request.v1",plan_schema[]="svut.ai.plan.v1",audit_schema[]="svut.ai.audit.v1";
struct Refusal:std::runtime_error{using std::runtime_error::runtime_error;};
[[noreturn]] void bad(V why){throw Refusal(S(why));}
S utf(const fs::path& p){auto x=p.generic_u8string();return {x.begin(),x.end()};}
fs::path path(V s){return sv::path_from_utf8(s);}
uint64_t now(){return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());}
S nonce(){std::random_device rng;static const char digits[]="0123456789abcdef";S s;for(unsigned i=0;i<32;++i)s+=digits[rng()&15];return s;}
bool hash(V s){return s.size()==64&&s.find_first_not_of("0123456789abcdef")==V::npos;}
void keys(const J& j,std::initializer_list<V> req,std::initializer_list<V> optional={}){
    if(!j.is_object())bad("expected strict object");for(auto k:req)if(!j.contains(S(k)))bad("required declaration member missing: "+S(k));
    for(auto i=j.begin();i!=j.end();++i){V k=i.key();if(std::find(req.begin(),req.end(),k)==req.end()&&std::find(optional.begin(),optional.end(),k)==optional.end())bad("unknown declaration member");}
}
S text(const J& j,size_t limit=256){if(!j.is_string())bad("expected string");auto s=j.get<S>();if(s.empty()||s.size()>limit||s.find('\0')!=S::npos)bad("invalid bounded string");sv::check_utf8(s,"AI declaration");return s;}
uint64_t num(const J& j,uint64_t lo,uint64_t hi){if(!j.is_number_unsigned())bad("expected exact unsigned policy value");auto v=j.get<uint64_t>();if(v<lo||v>hi)bad("bounded policy value outside limits");return v;}
bool decimal(V s){if(s.empty()||s.size()>20||(s.size()>1&&s.front()=='0'))return false;uint64_t n=0;auto r=std::from_chars(s.data(),s.data()+s.size(),n);return r.ec==std::errc()&&r.ptr==s.data()+s.size();}
void nullable_decimal(const J& j){if(!j.is_null()&&!decimal(text(j,20)))bad("invalid exact event/spec integer");}
void alias(const J& j,char prefix,bool nullable=true){if(j.is_null()&&nullable)return;auto s=text(j,12);if(s.size()<2||s.front()!=prefix||!decimal(V(s).substr(1))||s[1]=='0')bad("expected redacted ordinal alias");}
void enum_value(const J& j,std::initializer_list<V> allowed){auto s=text(j,128);if(std::find(allowed.begin(),allowed.end(),s)==allowed.end())bad("unsupported enum in typed payload");}
std::set<S> strings(const J& j,size_t limit=64){if(!j.is_array()||j.size()>limit)bad("invalid bounded allowlist");std::set<S> out;for(const auto& x:j)if(!out.insert(text(x,2048)).second)bad("duplicate allowlist entry");return out;}
S lower(V s){S out(s);for(char& c:out)if(c>='A'&&c<='Z')c+=32;return out;}
// Fail closed on sensitive paths/credential-like content. No raw message
// from the tool, environment, trace or an undeclared source is forwarded.
void safe(V value){
    if(value.size()>256*1024||value.find('\0')!=V::npos)bad("unsafe or oversized outgoing text");sv::check_utf8(value,"outgoing AI text");
    for(unsigned char c:value)if((c<32&&c!='\r'&&c!='\n'&&c!='\t')||c==127)bad("control byte in outgoing text");
    static const std::regex credentials(R"((-----BEGIN [A-Z ]*PRIVATE KEY-----|(^|[^A-Za-z0-9_])sk-[A-Za-z0-9_-]{12,256}|gh[pousr]_[A-Za-z0-9_]{12,256}|github_pat_[A-Za-z0-9_]{12,256}|AKIA[A-Z0-9]{16}|([a-z]+://)[^ /:@]{1,256}:[^ /@]{1,256}@))",std::regex::icase);
    static const std::regex assignment(R"((^|[^A-Za-z0-9_])(password|passwd|secret|api[_-]?key|access[_-]?key|credential|authorization|private[_-]?key|license[_-]?key|auth[_-]?token|refresh[_-]?token|token)["']?\s*[:=]\s*["']?[^\s"';,)}\]]{1,256})",std::regex::icase);
    static const std::regex absolute(R"((^|[\s"\x27=,(;])(/[A-Za-z0-9_.\x80-\xff-]{1,240}(/[^\s"'<>|,;)]{0,1024})?|[A-Za-z]:[\\/][^\s"'<>|,;)]{1,1024}|\\\\[^\s"'<>|,;)]{1,240}\\[^\s"'<>|,;)]{1,1024}))");
    if(std::regex_search(value.begin(),value.end(),credentials)||std::regex_search(value.begin(),value.end(),assignment)||std::regex_search(value.begin(),value.end(),absolute))bad("outbound scope contains a sensitive path or credential; request blocked");
}
fs::path canonical_dir(const fs::path& f){std::error_code ec;auto abs=fs::absolute(f).lexically_normal();auto p=fs::canonical(abs,ec);if(ec||p!=abs||!fs::is_directory(p))bad("explicit canonical existing directory required");return p;}
fs::path canonical_file(const fs::path& f){std::error_code ec;auto abs=fs::absolute(f).lexically_normal();if(!fs::is_regular_file(fs::symlink_status(abs,ec))||ec||fs::canonical(abs,ec)!=abs||ec)bad("missing or unsafe selected file");return abs;}
S bytes(const fs::path& p,size_t limit=doc_limit){const auto f=canonical_file(p);return evidence_bundle::bounded_read(f,limit);}
J json(V b){try{return ir::parse(b,"M01 private declaration");}catch(...){bad("malformed or duplicate-key declaration");}}
J json_file(const fs::path& f){return json(bytes(f));}
bool beneath(const fs::path& root,const fs::path& child){auto a=root.begin(),b=child.begin();for(;a!=root.end();++a,++b)if(b==child.end()||*a!=*b)return false;return true;}
void directory(const fs::path& p){
#ifdef _WIN32
    if(!CreateDirectoryW(p.c_str(),nullptr))bad("session directory must be new");
#else
    if(mkdir(p.c_str(),0700))bad("session directory must be new and private");
#endif
}
// Exact create-only records preserve a durable single winner across two
// independent CLI processes. Existing paths, even links, are never opened.
bool write_new(const fs::path& file,V data){
#ifdef _WIN32
    HANDLE h=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(h==INVALID_HANDLE_VALUE){auto e=GetLastError();if(e==ERROR_FILE_EXISTS||e==ERROR_ALREADY_EXISTS)return false;bad("cannot reserve private receipt");}
    bool ok=true;for(size_t pos=0;pos<data.size();){DWORD n=DWORD(std::min<size_t>(65536,data.size()-pos)),w=0;if(!WriteFile(h,data.data()+pos,n,&w,nullptr)||!w){ok=false;break;}pos+=w;}if(!FlushFileBuffers(h))ok=false;CloseHandle(h);if(!ok)bad("private receipt write failed");return true;
#else
    int fd=open(file.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);if(fd<0){if(errno==EEXIST)return false;bad("cannot reserve private receipt");}
    bool ok=true;for(size_t pos=0;pos<data.size();){auto n=write(fd,data.data()+pos,std::min<size_t>(65536,data.size()-pos));if(n<0&&errno==EINTR)continue;if(n<=0){ok=false;break;}pos+=size_t(n);}if(fsync(fd))ok=false;if(close(fd))ok=false;if(!ok)bad("private receipt write failed");return true;
#endif
}
void output_new(const fs::path& p,const J& j){if(!write_new(p,j.dump(2)+"\n"))bad("private receipt already exists");}
bool has_file(const fs::path& f){std::error_code ec;auto p=fs::symlink_status(f,ec);if(ec&&ec!=std::errc::no_such_file_or_directory)bad("cannot inspect session file");return p.type()!=fs::file_type::not_found;}
J error(V why){return {{"status","REJECTED"},{"error",why},{"network_attempted",false},{"request_body_sent",false},{"attempts",0},{"model_verified",false}};}
J sealed(J value,V field){value[S(field)]=sha256(value.dump());return value;}
void verify_seal(const J& j,V field){auto copy=j;auto digest=text(copy.at(S(field)),64);copy.erase(S(field));if(!hash(digest)||sha256(copy.dump())!=digest)bad("private review or audit digest mismatch");}
const J& source_row(const J& doc,V id){for(const auto& r:doc.at("sources"))if(r.at("id")==J(S(id)))return r;bad("source is not in the current canonical IR inventory");}
S slice(V raw,unsigned first,unsigned last){S out;unsigned line=1;size_t p=0;bool got=false;while(p<raw.size()){
    auto n=raw.find('\n',p);auto end=n==V::npos?raw.size():n;if(line>=first&&line<=last){out.append(raw.substr(p,end-p));if(n!=V::npos)out+='\n';if(line==last){got=true;break;}}
    if(n==V::npos)break;p=n+1;++line;
}if(!got)bad("selected source line range unavailable");if(out.size()>256*1024)bad("selected source exceeds outbound scope budget");safe(out);return out;}
// Diagnostic/spec/coverage adapters are typed only. The source proof is
// checked by their owning M02/M03/M04 local modules, never by declaring a
// model response authoritative. Only alias/citation IDs go into this wire.
void diagnostic(const J& sec){keys(sec,{"kind","facts"});const auto& facts=sec.at("facts");if(!facts.is_array()||facts.empty()||facts.size()>64)bad("invalid diagnostic fact inventory");
    std::set<S> seen;
    for(const auto& f:facts){keys(f,{"citation_id","event","result","event_seq","epoch","tick","sim_time_fs","input_seq","beat","width","domain_alias","channel_alias","field_alias","expected","actual","mask"});auto id=text(f.at("citation_id"),64);if(!hash(id)||!seen.insert(id).second)bad("invalid or duplicate diagnostic citation alias");
        enum_value(f.at("event"),{"COMPARE","OBSERVE","OFFER","ACCEPT","AVAILABLE","COMPLETE","CANCEL","TIMEOUT","DRAIN","EXPECT","ISSUE","SAMPLE"});enum_value(f.at("result"),{"MATCH","DIFF","UNKNOWN","SKIP","MISSING","EXTRA","VALID_X","TIMEOUT","FAIL","OK","NONE"});
        if(!decimal(text(f.at("event_seq"),20))||f.at("event_seq")=="0")bad("invalid event sequence alias");for(auto k:{"epoch","tick","sim_time_fs","input_seq","beat","width"})nullable_decimal(f.at(k));alias(f.at("domain_alias"),'D');alias(f.at("channel_alias"),'C');alias(f.at("field_alias"),'F');unsigned width=0;if(!f.at("width").is_null()){auto w=text(f.at("width"),20);uint64_t n=0;std::from_chars(w.data(),w.data()+w.size(),n);if(n<1||n>16384)bad("diagnostic width outside bounds");width=unsigned(n);}
        for(auto k:{"expected","actual","mask"})if(!f.at(k).is_null()){auto b=text(f.at(k),16384);if(!width||b.size()!=width||b.find_first_not_of(V(k)=="mask"?"01":"01xz")!=S::npos)bad("invalid exact diagnostic bit projection");}
    }
}
void specification(const J& sec){keys(sec,{"kind","spec_sha256","specification"});if(!hash(text(sec.at("spec_sha256"),64)))bad("invalid confirmed spec identity");const auto& d=sec.at("specification");keys(d,{"schema","operator","operand_a","operand_b","result","divide_by_zero","overflow","rules","trajectory_labels"});if(d.at("schema")!="svut.ai.spec.projection.v1")bad("unsupported spec projection schema");
    enum_value(d.at("operator"),{"add_unsigned_wrap","add_signed_wrap","shift_left_zero","shift_right_logical_zero","shift_right_arithmetic","divide_unsigned","divide_signed"});
    for(auto k:{"operand_a","operand_b","result"}){const auto& p=d.at(k);keys(p,{"alias","width","signed"});alias(p.at("alias"),'P',false);num(p.at("width"),1,1024);if(!p.at("signed").is_boolean())bad("explicit signedness required");}
    unsigned w=unsigned(num(d.at("result").at("width"),1,1024));for(auto k:{"divide_by_zero","overflow"})if(!d.at(k).is_null()){auto b=text(d.at(k),1024);if(b.size()!=w||b.find_first_not_of("01")!=S::npos)bad("invalid specified result bits");}
    const auto& rules=d.at("rules");if(!rules.is_array()||rules.size()>32)bad("invalid spec rule inventory");for(const auto& r:rules){keys(r,{"kind"},{"port_alias","max_cycles","min","max","value"});enum_value(r.at("kind"),{"RV_VALID_HOLD","DATA_STABLE","CTRL_KNOWN","DATA_KNOWN","RESET_CONTROL","RESET_RELEASE","RESPONSE_BOUND","NO_SPURIOUS_RESPONSE","FIFO_LEVEL_RANGE"});if(r.contains("port_alias"))alias(r.at("port_alias"),'P');for(auto k:{"max_cycles","min","max","value"})if(r.contains(k))nullable_decimal(r.at(k));}
    const auto& labels=d.at("trajectory_labels");if(!labels.is_array()||labels.size()>128)bad("invalid trajectory alias inventory");for(auto& l:labels){keys(l,{"alias","expected","rule_alias"});alias(l.at("alias"),'T',false);alias(l.at("rule_alias"),'A',false);enum_value(l.at("expected"),{"PASS","FAIL"});}
}
void coverage(const J& sec){keys(sec,{"kind","facts"});const auto& facts=sec.at("facts");if(!facts.is_array()||facts.empty()||facts.size()>64)bad("invalid selected coverage projections");for(auto& f:facts){keys(f,{"point_id","source_alias","metric","hits","required","state"});if(!hash(text(f.at("point_id"),64)))bad("invalid redacted coverage identity");alias(f.at("source_alias"),'S');enum_value(f.at("metric"),{"functional","line","branch","toggle","fsm"});nullable_decimal(f.at("hits"));nullable_decimal(f.at("required"));enum_value(f.at("state"),{"candidate","executed","verified_hit","unverified"});}}
struct Prepared {J basis;S body,ca_pem;};
Prepared prepare(const fs::path& root,const fs::path& policy_path,const fs::path& request_path){
    const auto project=canonical_dir(root),policy_file=canonical_file(policy_path);const auto policy_bytes=bytes(policy_file);auto pol=json(policy_bytes);
    keys(pol,{"schema","project_id","project_root_sha256","mode","endpoints","models","scopes","source_ids","service_label","timeout_ms","max_request_bytes","max_response_bytes"},{"tls_ca_file","tls_ca_sha256","authorization"});if(pol.at("schema")!=policy_schema)bad("unknown privacy policy schema");
    S mode=text(pol.at("mode"));if(mode=="off")bad("privacy policy disables model access (no network)");if(mode!="loopback"&&mode!="https")bad("unknown privacy transport mode");
    const auto project_key=sha256(utf(project));const auto ir_bytes=bytes(project/ir::filename,source_limit);auto doc=ir::parse(ir_bytes,"M01 project");ir::validate(doc,"M01 project");
    if(pol.at("project_id")!=doc.at("project_id")||pol.at("project_root_sha256")!=project_key)bad("privacy policy belongs to another physical project");
    const auto endpoints=strings(pol.at("endpoints")),models=strings(pol.at("models")),scopes=strings(pol.at("scopes")),source_ids=strings(pol.at("source_ids"),256);
    if(endpoints.empty()||models.empty()||scopes.empty())bad("empty explicit project allowlist");for(auto& e:endpoints)(void)ai_transport::endpoint(mode,e);
    for(auto& m:models){if(m.size()>128||m.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._:-/")!=S::npos)bad("invalid exact model identifier");safe(m);}
    for(auto& s:scopes)if(s!="note"&&s!="source"&&s!="diagnostic"&&s!="spec"&&s!="coverage")bad("unknown privacy scope");for(auto& id:source_ids)(void)source_row(doc,id);
    S service=text(pol.at("service_label"));if(service!="fixture"&&service!="user_service")bad("explicit service qualification label required");
    const auto timeout=num(pol.at("timeout_ms"),100,120000),maxreq=num(pol.at("max_request_bytes"),256,body_limit),maxresp=num(pol.at("max_response_bytes"),128,body_limit);
    S auth=pol.contains("authorization")?text(pol.at("authorization")):"none";if(auth!="none"&&auth!="ephemeral_bearer")bad("unsupported authorization mode");if(auth!="none"&&mode!="https")bad("credentials not accepted for plain local HTTP");
    S ca_path,ca_sha,ca_pem;if(mode=="https"){
        if(pol.contains("tls_ca_file")!=pol.contains("tls_ca_sha256"))bad("explicit TLS trust file requires SHA-256");
        fs::path ca;if(pol.contains("tls_ca_file")){ca=canonical_file(path(text(pol.at("tls_ca_file"),4096)));ca_sha=text(pol.at("tls_ca_sha256"),64);if(!hash(ca_sha))bad("invalid TLS trust digest");}
        else{for(const auto* f:{"/etc/ssl/certs/ca-certificates.crt","/etc/pki/tls/certs/ca-bundle.crt"}){std::error_code ec;auto p=fs::canonical(f,ec);if(!ec&&fs::is_regular_file(p)){ca=p;break;}}if(ca.empty())bad("no explicitly identifiable local TLS certificate trust file");}
        ca_pem=bytes(ca,source_limit);auto actual=sha256(ca_pem);if(!ca_sha.empty()&&ca_sha!=actual)bad("TLS trust file changed");ca_sha=actual;ca_path=utf(ca);
    }else if(pol.contains("tls_ca_file")||pol.contains("tls_ca_sha256"))bad("TLS trust declaration does not apply to local HTTP");
    const auto request_file=canonical_file(request_path);const auto req_bytes=bytes(request_file);auto req=json(req_bytes);keys(req,{"schema","endpoint","model","purpose","sections"});if(req.at("schema")!=request_schema)bad("unknown request schema");
    S endpoint=text(req.at("endpoint"),2048),model=text(req.at("model"),128),purpose=text(req.at("purpose"));if(!endpoints.contains(endpoint)||!models.contains(model))bad("endpoint/model not specifically allowed by this project");(void)ai_transport::endpoint(mode,endpoint);
    if(purpose!="diagnosis"&&purpose!="test_draft"&&purpose!="coverage_gap")bad("unsupported AI purpose");
    const auto& sections=req.at("sections");if(!sections.is_array()||sections.empty()||sections.size()>64)bad("bounded explicit scope selection required");J selected=J::array(),sources=J::array();std::set<S> selected_source_lines;
    for(const auto& sec:sections){auto kind=text(sec.at("kind"));if(!scopes.contains(kind))bad("outbound scope not explicitly allowed");
        if(kind=="note"){keys(sec,{"kind","text"});auto note=text(sec.at("text"),8192);safe(note);selected.push_back(sec);}
        else if(kind=="source"){
            keys(sec,{"kind","source_id","first_line","last_line"});auto id=text(sec.at("source_id"));if(!source_ids.contains(id))bad("source not explicitly selected by project privacy policy");
            unsigned first=unsigned(num(sec.at("first_line"),1,1000000)),last=unsigned(num(sec.at("last_line"),first,std::min<unsigned>(1000000,first+511)));
            const auto& row=source_row(doc,id);const auto own=doc.at("ownership").at(id).at("kind").get<S>();auto source_path=path(row.at("path").get<S>());
            auto location=canonical_file(project/source_path);if(own!="external"&&!beneath(project,location))bad("managed source escapes selected project");if(!row.at("sha256").is_string()||!hash(row.at("sha256").get<S>()))bad("source has no original current fingerprint");
            auto raw=bytes(location,source_limit);auto digest=sha256(raw);if(J(digest)!=row.at("sha256"))bad("source changed since canonical IR review");auto key=id+":"+std::to_string(first)+":"+std::to_string(last);if(!selected_source_lines.insert(key).second)bad("duplicate source scope");
            auto content=slice(raw,first,last);auto name="S"+std::to_string(sources.size()+1);selected.push_back({{"kind","source"},{"source_alias",name},{"first_line",first},{"last_line",last},{"text",content}});sources.push_back({{"source_id",id},{"source_alias",name},{"path",utf(location)},{"sha256",digest},{"first_line",first},{"last_line",last}});
        }else if(kind=="diagnostic"){if(purpose!="diagnosis"&&purpose!="coverage_gap")bad("typed diagnostic selection not allowed for this purpose");diagnostic(sec);selected.push_back(sec);}
        else if(kind=="spec"){if(purpose!="test_draft")bad("typed spec selection not allowed for this purpose");specification(sec);selected.push_back(sec);}
        else if(kind=="coverage"){if(purpose!="coverage_gap")bad("typed coverage selection not allowed for this purpose");coverage(sec);selected.push_back(sec);}
        else bad("unsupported outbound scope");
    }
    // This is the complete actual body; no implicit messages, machine path,
    // environment, tools, raw project source or hidden context is inserted.
    J payload={{"model",model},{"stream",false},{"messages",J::array({
        {{"role","system"},{"content","You are an untrusted suggestion service. Use only the reviewed selected context. Return text only. Do not claim signoff, write files, run commands, change golden values or coverage, or fabricate evidence."}},
        {{"role","user"},{"content",J({{"purpose",purpose},{"sections",selected}}).dump()}}
    })}};
    auto body=payload.dump();if(body.size()>maxreq)bad("actual outgoing JSON exceeds reviewed request cap");
    if(body.find(utf(project))!=S::npos)bad("private project path would leave approved request");
    J basis={{"project_path",utf(project)},{"project_id",doc.at("project_id")},{"project_root_sha256",project_key},{"project_ir_sha256",sha256(ir_bytes)},
        {"policy_path",utf(policy_file)},{"policy_sha256",sha256(policy_bytes)},{"request_path",utf(request_file)},{"input_request_sha256",sha256(req_bytes)},
        {"mode",mode},{"endpoint",endpoint},{"model",model},{"service_label",service},{"purpose",purpose},{"authorization",auth},{"tls_ca_file",ca_path},{"tls_ca_sha256",ca_sha},
        {"timeout_ms",timeout},{"max_request_bytes",maxreq},{"max_response_bytes",maxresp},{"sources",sources},{"request_sha256",sha256(body)},{"request_bytes",body.size()}};
    return {std::move(basis),std::move(body),std::move(ca_pem)};
}
struct Session {fs::path root;J proof,basis;S body,digest,ca_pem;};
// The immutable review seal identifies a single decision independently of
// mutable payload artifacts. In particular, a damaged/deleted request or
// CA file must never prevent stopping a transfer which is already active.
Session open_session(const fs::path& input){
    Session s;s.root=canonical_dir(input);s.proof=json_file(s.root/plan_file);
    keys(s.proof,{"schema","nonce","created_ms","expires_ms","session_path","basis","plan_sha256"});
    if(s.proof.at("schema")!=plan_schema)bad("unsupported private plan schema");
    verify_seal(s.proof,"plan_sha256");
    // The one-shot decision belongs to this exact original local directory.
    // A copied preview with no decision is not another authorized session.
    // This is not an OS sandbox or a guarantee against a hostile same-user
    // deletion/rollback of the original directory or its decision record.
    if(s.proof.at("session_path")!=utf(s.root))bad("review belongs to another canonical private session");
    s.digest=text(s.proof.at("plan_sha256"),64);s.basis=s.proof.at("basis");return s;
}
void verify_payload(Session& s){
    s.body=bytes(s.root/body_file,body_limit);
    if(J(sha256(s.body))!=s.basis.at("request_sha256")||J(s.body.size())!=s.basis.at("request_bytes"))bad("actual reviewed request bytes changed");
    if(s.basis.at("mode")=="https"){
        s.ca_pem=bytes(s.root/ca_file,source_limit);
        if(J(sha256(s.ca_pem))!=s.basis.at("tls_ca_sha256"))bad("exact private TLS trust bytes changed");
    }else if(has_file(s.root/ca_file))bad("unexpected TLS trust artifact for local HTTP");
}
J decision(const Session& s,V action){return sealed(J{{"schema","svut.ai.decision.v1"},{"action",action},{"plan_sha256",s.digest},{"at_ms",now()}},"decision_sha256");}
bool reserve(const Session& s,V action){return write_new(s.root/decision_file,decision(s,action).dump(2)+"\n");}
J read_decision(const Session& s){auto d=json_file(s.root/decision_file);keys(d,{"schema","action","plan_sha256","at_ms","decision_sha256"});verify_seal(d,"decision_sha256");if(d.at("schema")!="svut.ai.decision.v1"||d.at("plan_sha256")!=s.digest||(d.at("action")!="SEND"&&d.at("action")!="CANCEL"))bad("invalid consumed approval decision");return d;}
J finish(const Session& s,const ai_transport::Result& r){S response_sha;if(r.status=="RECEIVED"){if(!write_new(s.root/response_file,r.response))bad("response file already exists");response_sha=sha256(r.response);}
    J audit={{"schema",audit_schema},{"plan_sha256",s.digest},{"decision_sha256",read_decision(s).at("decision_sha256")},{"request_sha256",s.basis.at("request_sha256")},
        {"request_bytes",s.basis.at("request_bytes")},{"endpoint",s.basis.at("endpoint")},{"model",s.basis.at("model")},{"service_label",s.basis.at("service_label")},{"status",r.status},{"error",r.error},
        {"network_attempted",r.network_attempted},{"request_body_sent",r.request_body_sent},{"body_bytes_sent",r.body_bytes_sent},{"attempts",r.attempts},{"http_status",r.http_status},{"response_sha256",response_sha},{"response_bytes",r.response.size()},{"model_verified",false},{"at_ms",now()}};
    audit=sealed(std::move(audit),"audit_sha256");output_new(s.root/audit_file,audit);return audit;
}
}
J plan(const fs::path& project,const fs::path& privacy,const fs::path& request,const fs::path& target){auto p=prepare(project,privacy,request);auto root=canonical_dir(project);auto dest=fs::absolute(target).lexically_normal();if(dest.filename().empty()||canonical_dir(dest.parent_path())!=dest.parent_path()||beneath(root,dest))bad("preview session must be a fresh private directory outside the managed project");
    const auto stamp=now();auto proof=sealed(J{{"schema",plan_schema},{"nonce",nonce()},{"created_ms",stamp},{"expires_ms",stamp+900000},{"session_path",utf(dest)},{"basis",p.basis}},"plan_sha256");
    directory(dest);try{output_new(dest/plan_file,proof);if(!write_new(dest/body_file,p.body))bad("cannot create exact private request bytes");if(!p.ca_pem.empty()){if(!write_new(dest/ca_file,p.ca_pem))bad("cannot create private TLS trust snapshot");
#ifndef _WIN32
        fs::permissions(dest/ca_file,fs::perms::owner_read,fs::perm_options::replace);
#endif
    }}catch(...){std::error_code ec;fs::remove(dest/plan_file,ec);fs::remove(dest/body_file,ec);fs::remove(dest/ca_file,ec);fs::remove(dest,ec);throw;}
    J headers={{"Content-Type","application/json"},{"Accept","application/json"}};if(p.basis.at("authorization")=="ephemeral_bearer")headers["Authorization"]="Bearer [masked, ephemeral input only]";
    return {{"status","WAIT_APPROVAL"},{"plan_sha256",proof.at("plan_sha256")},{"request_sha256",p.basis.at("request_sha256")},{"request_bytes",p.body.size()},{"request_body",p.body},
        {"endpoint",p.basis.at("endpoint")},{"model",p.basis.at("model")},{"service_label",p.basis.at("service_label")},{"headers",headers},{"mode",p.basis.at("mode")},{"network_attempted",false},{"model_verified",false},{"expires_ms",proof.at("expires_ms")}};
}
J send(const fs::path& folder,V approval,V bearer){auto session=open_session(folder);if(approval!=session.digest||!hash(approval))return error("explicit approval digest differs");if(!reserve(session,"SEND"))return error("preview was already cancelled or consumed; create a new preview");ai_transport::Result r;
    try{
        // Matching explicit approval is spent before any mutable-byte
        // check. Restoring a rejected payload cannot revive an approval.
        verify_payload(session);
        if(now()>num(session.proof.at("expires_ms"),0,std::numeric_limits<uint64_t>::max()))bad("private preview expired");
        auto current=prepare(path(session.basis.at("project_path").get<S>()),path(session.basis.at("policy_path").get<S>()),path(session.basis.at("request_path").get<S>()));
        if(current.basis!=session.basis||current.body!=session.body||current.ca_pem!=session.ca_pem)bad("reviewed project, model, scope, policy or source bytes changed");
        if((session.basis.at("authorization")=="ephemeral_bearer")!=!bearer.empty())bad("ephemeral credential mode differs from reviewed headers");
        auto stopped=[&]{return has_file(session.root/cancel_file);};if(stopped()){r.status="CANCELLED";r.error="cancelled before any network attempt";}else{
            ai_transport::Request req;req.mode=session.basis.at("mode").get<S>();req.url=session.basis.at("endpoint").get<S>();req.body=session.body;req.ca_pem=session.ca_pem;req.bearer=bearer;req.timeout_ms=session.basis.at("timeout_ms").get<unsigned>();req.max_response_bytes=session.basis.at("max_response_bytes").get<unsigned>();r=ai_transport::send(req,stopped);std::fill(req.bearer.begin(),req.bearer.end(),'\0');
        }
    }catch(const Refusal& e){r.status="REJECTED";r.error=e.what();}catch(...){r.status="REJECTED";r.error="privacy revalidation failed before network";}
    return finish(session,r);
}
J cancel(const fs::path& folder){auto s=open_session(folder);if(reserve(s,"CANCEL")){ai_transport::Result r;r.status="CANCELLED";r.error="cancelled before any network request";return finish(s,r);}if(has_file(s.root/audit_file))return error("session already terminal");
    // A competing sender may still be writing the create-only decision.
    // Do not require parsing its partially written record before leaving
    // cancellation intent: the actual sender checks this marker before I/O.
    if(!write_new(s.root/cancel_file,"cancel requested\n"))return error("cancellation already requested");return {{"status","CANCEL_REQUESTED"},{"network_attempted",nullptr},{"model_verified",false},{"notice","Already-sent bytes cannot be recalled; final local audit records actual state."}};
}
J verify(const fs::path& folder){auto s=open_session(folder);verify_payload(s);J out={{"status","VERIFIED"},{"plan_sha256",s.digest},{"request_sha256",s.basis.at("request_sha256")},{"session_state","WAIT_APPROVAL"},{"network_attempted",false},{"model_verified",false}};
    if(!has_file(s.root/decision_file))return out;auto d=read_decision(s);if(!has_file(s.root/audit_file)){out["session_state"]=d.at("action")=="SEND"?"SENDING_OR_INTERRUPTED":"CANCELLED_UNRECORDED";out["network_attempted"]=nullptr;return out;}
    auto a=json_file(s.root/audit_file);verify_seal(a,"audit_sha256");if(a.at("schema")!=audit_schema||a.at("plan_sha256")!=s.digest||a.at("decision_sha256")!=d.at("decision_sha256")||a.at("request_sha256")!=s.basis.at("request_sha256")||a.at("endpoint")!=s.basis.at("endpoint")||a.at("model")!=s.basis.at("model")||a.at("service_label")!=s.basis.at("service_label")||a.at("model_verified")!=false)bad("private audit does not match reviewed request");
    if(a.at("status")=="RECEIVED"){auto response=bytes(s.root/response_file,body_limit);if(J(sha256(response))!=a.at("response_sha256")||J(response.size())!=a.at("response_bytes"))bad("untrusted received response has changed");}else if(has_file(s.root/response_file))bad("failed session has unexpected response artifact");
    out["session_state"]=a.at("status");out["network_attempted"]=a.at("network_attempted");out["audit_sha256"]=a.at("audit_sha256");return out;
}
int cli(const std::vector<S>& a){try{J out;int rc=0;if(a.size()==2&&a[1]=="capabilities")out={{"status","AVAILABLE"},{"default","OFF"},{"loopback","literal_only"},{"https",ai_transport::https_capability()},{"network_attempted",false},{"model_verified",false}};
    else if(a.size()==9&&a[1]=="plan"&&a[3]=="--policy"&&a[5]=="--request"&&a[7]=="--session")out=plan(path(a[2]),path(a[4]),path(a[6]),path(a[8]));
    else if((a.size()==5||a.size()==6)&&a[1]=="send"&&a[3]=="--approve"&&(a.size()==5||a[5]=="--token-stdin")){S bearer;if(a.size()==6){for(char c;std::cin.get(c)&&c!='\n';){if(bearer.size()>=4096)bad("invalid ephemeral credential input");bearer+=c;}if(bearer.empty())bad("invalid ephemeral credential input");}out=send(path(a[2]),a[4],bearer);std::fill(bearer.begin(),bearer.end(),'\0');if(out.at("status")!="RECEIVED")rc=1;}
    else if(a.size()==3&&a[1]=="cancel"){out=cancel(path(a[2]));if(out.at("status")=="REJECTED")rc=1;}
    else if(a.size()==3&&a[1]=="verify")out=verify(path(a[2]));
    else bad("AI is OFF unless exact project policy and explicit request are provided. Usage: svut ai plan PROJECT --policy POLICY --request REQUEST --session NEW_DIR | send SESSION --approve SHA [--token-stdin] | cancel SESSION | verify SESSION | capabilities");
    std::cout<<out.dump(2)<<'\n';return rc;
}catch(const Refusal& e){std::cout<<error(e.what()).dump(2)<<'\n';return 1;}catch(...){std::cout<<error("invalid local privacy declaration or session").dump(2)<<'\n';return 1;}}
}
