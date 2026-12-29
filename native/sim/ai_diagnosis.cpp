#include "sim/ai_diagnosis.hpp"
#include "sim/coverage_capture.hpp"
#include "sim/events.hpp"
#include "sim/judge.hpp"
#include "sim/trust_identity.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
namespace svut::ai_diagnosis {
namespace {
namespace fs=std::filesystem;
using J=Json;
using S=std::string;
using V=std::string_view;
using U=std::uint64_t;
constexpr U max_raw_bytes=512ULL*1024*1024;
constexpr std::size_t max_facts=64,max_proof_bytes=16*1024*1024,max_selector_bytes=64*1024;
struct Missing:std::runtime_error{using std::runtime_error::runtime_error;};
[[noreturn]] void bad(V why){throw std::invalid_argument(S(why));}
[[noreturn]] void missing(V why){throw Missing(S(why));}
bool sha_text(V s){
    return s.size()==64&&std::all_of(s.begin(),s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});
}
bool event_token(V s){
    return !s.empty()&&s.size()<=1024&&std::all_of(s.begin(),s.end(),[](unsigned char c){return c>=0x21&&c<=0x7e&&c!='"'&&c!='\\';});
}
bool digits(V s){
    return !s.empty()&&s.size()<=128&&std::all_of(s.begin(),s.end(),[](char c){return c>='0'&&c<='9';});
}
U event_number(V s){
    if(s.empty()||(s.size()>1&&s.front()=='0'))bad("event sequence must be exact positive decimal");
    U n=0;auto end=s.data()+s.size();auto r=std::from_chars(s.data(),end,n);
    if(r.ec!=std::errc{}||r.ptr!=end||!n)bad("event sequence must be exact positive decimal");
    return n;
}
bool regular(const fs::path& p){
    std::error_code ec;return fs::is_regular_file(fs::symlink_status(p,ec))&&!ec;
}
bool directory(const fs::path& p){
    std::error_code ec;return fs::is_directory(fs::symlink_status(p,ec))&&!ec;
}
// The caller supplies local paths explicitly. No symlink/reparse discovery
// or "latest" fallback: canonical lexical path and its file identity must
// agree throughout the read. Same-size/same-mtime content replacement is
// independently caught by the exact consumed SHA, not timestamp heuristics.
fs::path canonical_file(const fs::path& path,U limit,V what){
    if(!regular(path))missing(S(what)+" is missing or is not a regular original file");
    const auto absolute=fs::absolute(path).lexically_normal();
    const auto real=fs::canonical(path);
    if(absolute!=real)bad(S(what)+" traverses a symlink or noncanonical original path");
    if(fs::file_size(real)>limit)bad(S(what)+" exceeds bounded evidence size");
    return real;
}
struct Bytes{S bytes,digest,stamp;fs::path path;};
Bytes exact_file(const fs::path& path,std::size_t limit,V what){
    const auto real=canonical_file(path,limit,what);const auto stamp=events::file_identity(sv::utf8(real));
    std::ifstream f(real,std::ios::binary);if(!f)missing(S(what)+" is unreadable");
    S bytes;bytes.reserve(static_cast<std::size_t>(fs::file_size(real)));
    char buf[16384];
    while(f.read(buf,sizeof(buf))||f.gcount()){
        const auto n=static_cast<std::size_t>(f.gcount());
        if(n>limit||bytes.size()>limit-n)bad(S(what)+" exceeded bounded size while read");
        bytes.append(buf,n);
    }
    if(f.bad()||!f.eof())bad(S(what)+" changed while being read");
    if(events::file_identity(sv::utf8(real))!=stamp)bad(S(what)+" file identity changed");
    const auto digest=sha256(bytes);
    return {std::move(bytes),digest,stamp,real};
}
void verify_file(const Bytes& original,std::size_t limit,V what){
    const auto current=exact_file(original.path,limit,what);
    if(current.stamp!=original.stamp||current.digest!=original.digest)bad(S(what)+" digest or identity changed");
}
J decimal(std::optional<U> n){return n?J(std::to_string(*n)):J(nullptr);}
J name(const S& s){return s.empty()?J(nullptr):J(s);}
J bits(const std::optional<S>& v){return v?J(*v):J(nullptr);}
J selector_fields(const events::Event& e){
    return {{"run_id",e.run},{"task_id",e.task},{"domain",name(e.domain)},{"epoch",decimal(e.epoch)},
            {"channel",name(e.channel)},{"input_seq",decimal(e.input_seq)},{"beat",decimal(e.beat)},
            {"field",name(e.field)},{"event_seq",std::to_string(e.seq)}};
}
bool same_group(const events::Event& parent,const events::Event& e){
    // No inference from a nearby sample/time or an unlinked extra response.
    if(parent.domain.empty()||parent.channel.empty()||!parent.epoch||!parent.input_seq)return false;
    if(parent.run!=e.run||parent.task!=e.task||parent.domain!=e.domain||parent.channel!=e.channel||
        parent.epoch!=e.epoch||parent.input_seq!=e.input_seq)return false;
    return parent.beat==e.beat||(parent.beat&&!e.beat);
}
struct Row{events::Event event;U line;S line_sha;};
J fact(const Row& row,const S& digest,const S& relative_file){
    auto cite=selector_fields(row.event);
    cite["raw_sha256"]=digest;cite["relative_file"]=relative_file;cite["line"]=std::to_string(row.line);
    cite["line_sha256"]=row.line_sha; // protocol record without CRLF; file digest covers exact byte stream.
    const auto id=sha256(J::array({"svut.ai.fact.v1",cite}).dump());
    const auto& e=row.event;
    return {{"id",id},{"classification","fact"},{"citation",cite},
        {"event",{{"kind",e.kind},{"result",e.result},{"tick",decimal(e.tick)},
                  {"sim_time_fs",decimal(e.time_fs)},{"width",decimal(e.width)},
                  {"expected",bits(e.expected)},{"actual",bits(e.actual)},{"mask",bits(e.mask)},
                  {"sample_region",name(e.region)}}}};
}
J empty(const Request& req,V state,V reason){
    return {{"schema","svut.ai.diagnosis.v1"},{"state",S(state)},{"reason",S(reason)},
        {"scope",{{"run_id",req.run},{"task_id",req.task},{"raw_sha256",req.expected_digest},
                  {"proof_sha256",nullptr},{"seed_raw",req.seed.empty()?J(nullptr):J(req.seed)},
                  {"original_audit",nullptr},{"qualification","unverified"},{"source_applicability","unavailable"}}},
        {"facts",J::array()},{"hypotheses",J::array()},{"suggestions",J::array()},
        {"model_projection",{{"kind","diagnostic"},{"facts",J::array()}}},
        {"related_omitted","0"},{"formal_signoff",false},{"read_only",true}};
}
struct Provenance{J scope;S relative;Bytes proof;};
Provenance prove(const Request& req,const J& doc,const fs::path& log,const judge::Snapshot& snap){
    if(req.proof_dir.empty()==req.receipt.empty())missing("choose one original task proof or original scenario receipt");
    const auto& events=snap.audit.events;
    if(!events.complete()||events.run!=req.run||events.task!=req.task)
        bad("actual E03 run/task or complete event envelope differs from selected original proof");
    if(snap.digest!=req.expected_digest)bad("actual consumed raw log SHA256 differs from original proof");
    J scope={{"run_id",req.run},{"task_id",req.task},{"raw_sha256",req.expected_digest},
             {"current_project_id",doc.at("project_id")},{"original_project_id",nullptr},
             {"original_audit",snap.audit.verdict}};
    if(!req.proof_dir.empty()){
        if(req.case_name.empty()||req.case_name.size()>256||!std::all_of(req.case_name.begin(),req.case_name.end(),sv::word)||
           !digits(req.seed)||req.task!=req.case_name+"_"+req.seed)
            bad("original task identity / seed spelling differs");
        const auto parent=fs::canonical(req.project/"sim"/"log");
        if(!directory(req.proof_dir))missing("original task proof directory missing");
        const auto dir=fs::canonical(req.proof_dir);
        if(fs::absolute(req.proof_dir).lexically_normal()!=dir||(dir!=parent&&dir.parent_path()!=parent))
            bad("task proof must be inside the selected project's original log directory");
        const auto raw=canonical_file(dir/("sim_"+req.task+".log"),max_raw_bytes,"original task log");
        if(raw!=log)bad("task proof references a different raw log");
        auto proof=exact_file(dir/("judgment_"+req.task+".json"),max_proof_bytes,"original task judgment");
        // Existing E01 frozen proof reader consumes its expected raw SHA
        // and verifies the exact original execution/result/task witness.
        S verified;const auto outcome=judge::read_task_from_verified_snapshot(dir,req.case_name,req.seed,req.run,raw,snap,&verified);
        verify_file(proof,max_proof_bytes,"original task judgment");
        if(verified!=req.expected_digest||outcome.context.expected_event_run!=req.run||
           outcome.context.expected_event_task!=req.task||!outcome.context.reasons.empty())
            bad("original task judgment digest, context or run identity not verified");
        scope["proof_sha256"]=proof.digest;scope["original_audit"]=outcome.audit;
        scope["original_result"]=J::parse(outcome.json());scope["qualification"]="original_task_digest_verified";
        scope["seed_raw"]=req.seed;scope["source_applicability"]="historical raw log verified; original project/source provenance unavailable, current correspondence not established";
        return {std::move(scope),sv::utf8(log.lexically_relative(fs::canonical(req.project))),std::move(proof)};
    }
    auto proof=exact_file(req.receipt,max_proof_bytes,"original scenario receipt");
    const auto j=ir::parse(proof.bytes,"original scenario receipt");
    const auto schema=j.value("schema",S{}),seed=j.value("scenario_seed",S{});
    const bool scoped=schema=="svut.scenario.run.v2"?j.value("schedule",J::object()).value("prefix_verified",false):
        j.value("coverage_capture_scope_verified",false)||j.value("trial_scope_verified",false);
    // The physical run and exact captured bytes are historical facts even
    // when the current project source revision differs. Do not use current
    // RTL as an explanation, nor claim source applicability from its name.
    if((schema!="svut.scenario.run.v1"&&schema!="svut.scenario.run.v2")||!scoped||!digits(seed)||
       !req.task.ends_with("_"+seed)||(!req.seed.empty()&&req.seed!=seed)||
       (!req.case_name.empty()&&req.case_name+"_"+seed!=req.task)||
       j.at("run_id")!=req.run||j.at("task_id")!=req.task||
       j.at("capture_sha256")!=req.expected_digest||j.at("raw_log_verified")!=true||
       j.at("raw_audit")!=audit::as_json(snap.audit)||j.value("capture_overflow",false)||j.value("capture_timeout",false)||
       !j.value("runtime_receipt_error",S{}).empty()||!j.value("identity_error",S{}).empty()||
       !trust::valid_run(j.at("trustIdentity"),req.run))
        bad("original scenario receipt, capture digest or exact identity not verified");
    // A receipt may predate captured project provenance. A copied proof
    // cannot silently acquire the selected project's identity. When either
    // real original field is present it must agree with the current project
    // and the other original witness; otherwise source provenance is absent.
    const auto captured_project=j.value("project_id",S{});
    const auto trusted_project=j.at("trustIdentity").at("origin").value("project_id",S{});
    if((!captured_project.empty()&&J(captured_project)!=doc.at("project_id"))||
       (!trusted_project.empty()&&J(trusted_project)!=doc.at("project_id"))||
       (!captured_project.empty()&&!trusted_project.empty()&&captured_project!=trusted_project))
        bad("original captured scenario project identity differs from selected project");
    const auto original_project=captured_project.empty()?trusted_project:captured_project;
    if(!original_project.empty())scope["original_project_id"]=original_project;
    const auto captured=sv::path_from_utf8(j.at("capture_file").get<S>());
    if(captured.empty()||captured.is_absolute()||captured!=captured.filename()||captured=="."||captured=="..")
        bad("original scenario receipt must reference one relative capture filename");
    const auto path=canonical_file(proof.path.parent_path()/captured,max_raw_bytes,"receipt's original log");
    if(path!=log)bad("scenario receipt points to a different original raw log");
    const auto old_compile=j.value("compile_identity",S{});
    if(!old_compile.empty()&&!sha_text(old_compile))bad("original scenario compile identity is malformed");
    scope["proof_sha256"]=proof.digest;scope["seed_raw"]=seed;
    scope["qualification"]="scenario_receipt_limited";scope["original_compile_identity"]=name(old_compile);
    scope["source_applicability"]=original_project.empty()||old_compile.empty()?
        "historical raw log verified; original project/source provenance unavailable":
        J(old_compile)==doc.at("dut").at("compile_identity")?
        "historical raw log verified; canonical compile ID matches (current RTL bytes not independently proven)":
        "historical raw log verified; current canonical source identity differs";
    if(j.contains("judgment"))scope["original_result"]=j.at("judgment");
    verify_file(proof,max_proof_bytes,"original scenario receipt");
    // Relative to the exact receipt directory; never send this real name as
    // an M01 projection, and never invent a relative project/RTL source line.
    return {std::move(scope),sv::utf8(captured),std::move(proof)};
}
void describe(J& report,const Row& selected,const S& selected_id){
    const auto& e=selected.event;
    auto item=[&](V category,V status,V message){
        return J{{"classification",S(category)},{"status",S(status)},
                 {"citation_ids",J::array({selected_id})},{"text",S(message)}};
    };
    auto h=[&](V message){report["hypotheses"].push_back(item("hypothesis","unverified",message));};
    auto s=[&](V message){report["suggestions"].push_back(item("suggestion","recommended",message));};
    if(e.result=="DIFF"){
        h("记录证明该字段的原期望和实测采样不一致，但不能确定是DUT、独立规格/参考模型还是采样对齐问题。根因尚未确认。");
        s("使用原始Seed重放，分别核对独立规格、原参考模型和实际接收/响应时序；不要由DUT输出反向修改黄金值。");
    }else if(e.result=="UNKNOWN"||e.result=="VALID_X"){
        h("原采样记录存在未知态或未知有效条件。未知态产生的位置、时刻及原因仍未确认。");
        s("检查原始四态和掩码、复位及真实输入/输出采样；缺时刻时先补采证据，而不是猜一个周期。");
    }else if(e.result=="MISSING"||e.result=="EXTRA"||e.result=="SKIP"){
        h("原记录包含缺失、额外或跳过的检查/响应；仅凭此行无法确认是协议、计划还是实现导致。");
        s("沿原事务键核查实际 ACCEPT、输出完成及已声明的独立义务；不跨通道、beat或复位时代关联。");
    }else if(e.result=="TIMEOUT"){
        h("记录报告了超时；当前证据不能确认是等待条件未满足还是运行环境原因。");
        s("核查原日志的等待/终止原因及可采集的真实时钟、握手和复位记录。");
    }else if(events::is_failure(e.result)){
        h("原事件报告失败，但没有充分的独立证据确认根因。");
        s("沿原始事件与事务键重放，核对独立规格和采样证据。");
    }else{
        s("此记录只说明该次已采集事件。需要判断完整行为时仍应核对独立义务、原判定和其它实际样本。");
    }
    if(!e.tick||!e.time_fs)
        s("原事件没有完整的采样周期或物理时间；先补采真实证据，不将事件序号当作周期。");
}
}
Json projection(const Json& report){
    J out={{"kind","diagnostic"},{"facts",J::array()}};
    if(report.value("state",S{})!="verified")return out;
    const auto& facts=report.at("facts");
    if(!facts.is_array()||facts.size()>max_facts)bad("diagnostic projection exceeds bounded facts");
    std::map<S,S> domains,channels,fields;
    auto alias=[](std::map<S,S>& table,const J& v,char prefix)->J{
        if(v.is_null())return nullptr;
        const auto raw=v.get<S>();auto [it,inserted]=table.emplace(raw,S{});
        if(inserted)it->second=S(1,prefix)+std::to_string(table.size());
        return it->second;
    };
    for(const auto& fact:facts){
        const auto& c=fact.at("citation"),&e=fact.at("event");
        out["facts"].push_back({{"citation_id",fact.at("id")},{"event",e.at("kind")},{"result",e.at("result")},
            {"event_seq",c.at("event_seq")},{"epoch",c.at("epoch")},{"tick",e.at("tick")},{"sim_time_fs",e.at("sim_time_fs")},
            {"input_seq",c.at("input_seq")},{"beat",c.at("beat")},{"width",e.at("width")},
            {"domain_alias",alias(domains,c.at("domain"),'D')},{"channel_alias",alias(channels,c.at("channel"),'C')},
            {"field_alias",alias(fields,c.at("field"),'F')},{"expected",e.at("expected")},
            {"actual",e.at("actual")},{"mask",e.at("mask")}});
    }
    return out;
}
Json analyze(const Request& req){
    try{
        if(!event_token(req.run)||!event_token(req.task)||!sha_text(req.expected_digest))bad("explicit original run/task and lowercase SHA256 required");
        const auto selected_seq=event_number(req.event_seq);
        if(req.proof_dir.empty()&&req.receipt.empty())missing("the selected raw log has no verified original task/receipt proof");
        if(!req.proof_dir.empty()&&!req.receipt.empty())bad("choose exactly one original evidence proof");
        const auto doc=ir::load(req.project);const auto raw=canonical_file(req.log,max_raw_bytes,"selected original raw log");
        const auto identity=events::file_identity(sv::utf8(raw));
        auto still_same=[&]{
            if(events::file_identity(sv::utf8(raw))!=identity||fs::file_size(raw)>max_raw_bytes)
                bad("selected original raw log identity changed during diagnostic review");
        };
        events::Reader reader;audit::Reader audit_reader;U line_no=0;std::optional<Row> selected;S consumed;
        {
            std::ifstream f(raw,std::ios::binary);if(!f)missing("selected original raw log is unreadable");
            consumed=coverage::detail::scan_raw(f,req.expected_digest,[&](V line){
                ++line_no;reader.line(line);audit_reader.line(line);
                if(!selected&&line.starts_with(events::row_tag)&&reader.summary().count==selected_seq){
                    if(auto e=events::parse(line);e&&e->seq==selected_seq)
                        selected=Row{std::move(*e),line_no,sha256(line)};
                }
            },max_raw_bytes);
        }
        still_same();
        const auto& summary=reader.summary();
        if(!summary.complete()||summary.run!=req.run||summary.task!=req.task)
            bad("raw E03 stream is incomplete, invalid or belongs to another run/task");
        if(!selected)missing("exact original selected event was not captured");
        if(!req.selector.is_null()&&req.selector!=selector_fields(selected->event))
            bad("exact original selected event identity does not match the supplied selector");
        // Independent production audit of exactly the same bounded physical
        // stream, not an additional unbounded re-read. The E03 selector
        // independently validated its envelope and compares that summary.
        const judge::Snapshot original{audit_reader.finish(),consumed};still_same();
        if(original.digest!=req.expected_digest||original.audit.events!=summary)
            bad("independent original raw audit differs from selected physical evidence");
        const auto provenance=prove(req,doc,raw,original);
        still_same();
        // Second complete bounded pass: retain only exact linked facts. The
        // selected row is always retained, even if a long transaction must
        // omit some other records. No global raw log copy or timestamp guess.
        std::vector<Row> retained;retained.reserve(max_facts);U omitted=0;line_no=0;
        {
            std::ifstream f(raw,std::ios::binary);if(!f)missing("selected raw log not readable on linked review");
            coverage::detail::scan_raw(f,req.expected_digest,[&](V line){
                ++line_no;if(!line.starts_with(events::row_tag))return;
                auto e=events::parse(line);if(!e)bad("raw E03 row changed between diagnostic passes");
                if(e->seq==selected_seq){
                    if(line_no!=selected->line||sha256(line)!=selected->line_sha||*e!=selected->event)
                        bad("selected physical event changed between diagnostic passes");
                    return;
                }
                if(!same_group(selected->event,*e))return;
                if(retained.size()<max_facts-1)retained.push_back({std::move(*e),line_no,sha256(line)});
                else ++omitted;
            },max_raw_bytes);
        }
        still_same();verify_file(provenance.proof,max_proof_bytes,"original proof");
        auto report=empty(req,"verified","");
        report["scope"]=provenance.scope;report["related_omitted"]=std::to_string(omitted);
        const auto selected_fact=fact(*selected,req.expected_digest,provenance.relative);
        const auto selected_id=selected_fact.at("id").get<S>();
        retained.push_back(std::move(*selected));
        std::sort(retained.begin(),retained.end(),[](const Row& x,const Row& y){return x.event.seq<y.event.seq;});
        for(const auto& row:retained){
            auto f=fact(row,req.expected_digest,provenance.relative);
            if(row.event.seq==selected_seq)describe(report,row,selected_id);
            report["facts"].push_back(std::move(f));
        }
        report["selected_fact_id"]=selected_id;
        report["model_projection"]=projection(report);
        return report;
    }catch(const Missing& e){return empty(req,"unavailable",e.what());}
    catch(const std::exception& e){return empty(req,"invalid",e.what());}
}
int cli(const std::vector<S>& a){
    Request req;
    try{
        if(a.size()<3||a[0]!="ai"||a[1]!="diagnose"||((a.size()-3)%2))
            bad("Usage: svut ai diagnose PROJECT --log LOG --run RUN --task TASK --log-sha256 SHA [--proof-dir D --case TC --seed RAW | --receipt JSON] --event-seq N [--selector JSON]");
        req.project=sv::path_from_utf8(a[2]);std::set<S> seen;
        for(std::size_t i=3;i<a.size();i+=2){
            const auto& key=a[i];const auto& value=a[i+1];
            if(!seen.insert(key).second)bad("duplicate diagnostic argument");
            if(key=="--log")req.log=sv::path_from_utf8(value);
            else if(key=="--run")req.run=value;
            else if(key=="--task")req.task=value;
            else if(key=="--log-sha256")req.expected_digest=value;
            else if(key=="--proof-dir")req.proof_dir=sv::path_from_utf8(value);
            else if(key=="--receipt")req.receipt=sv::path_from_utf8(value);
            else if(key=="--case")req.case_name=value;
            else if(key=="--seed")req.seed=value;
            else if(key=="--event-seq")req.event_seq=value;
            else if(key=="--selector")
                req.selector=ir::parse(exact_file(sv::path_from_utf8(value),max_selector_bytes,"selected event identity").bytes,"selected event identity");
            else bad("unknown diagnostic argument");
        }
        const auto result=analyze(req);
        std::cout<<result.dump(2)<<'\n';
        return result.at("state")=="verified"?0:result.at("state")=="unavailable"?1:2;
    }catch(const std::exception& e){
        std::cout<<empty(req,"invalid",e.what()).dump(2)<<'\n';return 2;
    }
}
}
