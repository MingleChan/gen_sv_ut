#include "sim/coverage_suggestions.hpp"
#include "sim/coverage_capture.hpp"
#include "sim/ai_diagnosis.hpp"
#include "sim/code_coverage.hpp"
#include "sim/coverage_gap.hpp"
#include "sim/trust_identity.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "core/scenario_coverage.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <tuple>
#include <set>
#include <sstream>
#include <stdexcept>
namespace svut::ai_coverage {
namespace {
namespace fs=std::filesystem;using J=ir::Json;using S=std::string;using V=std::string_view;using U=std::uint64_t;
constexpr U max_request=4ULL*1024*1024,max_source=1024ULL*1024,max_proof=64ULL*1024*1024,max_raw=512ULL*1024*1024;
constexpr std::size_t max_items=2000,max_lines=10000,max_refs=128,max_report=64u*1024u*1024u;
[[noreturn]]void bad(V why){throw std::invalid_argument("M04: "+S(why));}
bool hex(V v){return v.size()==64&&v.find_first_not_of("0123456789abcdef")==V::npos;}
S str(const J& j,V key){const auto& x=j.at(S(key));if(!x.is_string()||x.get_ref<const S&>().empty())bad("missing string "+S(key));return x.get<S>();}
void keys(const J& x,std::initializer_list<V> allowed){
    if(!x.is_object())bad("expected object");
    for(const auto& [k,v]:x.items()){(void)v;if(std::find(allowed.begin(),allowed.end(),k)==allowed.end())bad("unknown field "+k);}
}
void array(const J& x,std::size_t limit,V at){if(!x.is_array()||x.size()>limit)bad("bounded array required: "+S(at));}
U decimal(V s){U n=0;auto r=std::from_chars(s.data(),s.data()+s.size(),n);if(s.empty()||s.size()>128||r.ec!=std::errc{}||r.ptr!=s.data()+s.size())bad("invalid exact decimal");return n;}
U number(const J& x){if(x.is_number_unsigned())return x.get<U>();if(x.is_string())return decimal(x.get<S>());bad("expected exact nonnegative integer");}
bool regular(const fs::path& p){std::error_code e;return fs::is_regular_file(fs::symlink_status(p,e))&&!e;}
S pstr(const fs::path& p){return sv::utf8(fs::canonical(p));}
fs::path path(const J& j,V key){return sv::path_from_utf8(str(j,key));}
std::vector<V> lines(V raw){
    std::vector<V> out;while(!raw.empty()){
        auto n=raw.find('\n');auto len=n==V::npos?raw.size():n+1;out.push_back(raw.substr(0,len));raw.remove_prefix(len);
        if(out.size()>max_lines)bad("RTL source exceeds 10000 physical lines");
    }return out;
}
S slice(const std::vector<V>& text,std::size_t start,std::size_t stop){S out;for(auto i=start;i<stop;++i)out+=text.at(i);return out;}
const J* find(const J& arr,V key,V value){
    const J* found=nullptr;
    for(const auto& row:arr)if(row.at(S(key))==J(value)){if(found)bad("ambiguous exact identity "+S(value));found=&row;}
    return found;
}
struct Reader {
    std::map<fs::path,S> watched;
    std::map<fs::path,U> sizes;
    U bytes=0;
    fs::path check(const fs::path& file,V expected,U limit){
        if(!regular(file)||fs::file_size(file)>limit)bad("missing/nonphysical/oversized original input: "+sv::utf8(file));
        auto p=fs::canonical(file);const auto size=fs::file_size(p);auto h=sha256_file(p);
        if(fs::file_size(p)!=size||size>limit)bad("original size changed while hashing");
        if(!expected.empty()&&(!hex(expected)||h!=expected))bad("original SHA differs: "+sv::utf8(p));
        auto it=watched.find(p);
        if(it==watched.end()){
            auto n=fs::file_size(p);if(n>4ULL*1024*1024*1024-bytes)bad("aggregate original evidence cap exceeded");
            bytes+=n;watched.emplace(p,h);sizes.emplace(p,n);
        }else if(it->second!=h||sizes.at(p)!=size)bad("original input changed while reading");
        return p;
    }
    S read(const fs::path& file,V expected,U limit){
        auto p=check(file,expected,limit);std::ifstream f(p,std::ios::binary);
        S raw;raw.reserve(static_cast<std::size_t>(sizes.at(p)));std::array<char,65536> block;
        while(f.read(block.data(),block.size())||f.gcount()){
            auto n=static_cast<std::size_t>(f.gcount());
            if(n>limit-raw.size())bad("bounded original file grew during read");
            raw.append(block.data(),n);
        }
        if(f.bad()||!f.eof()||raw.size()!=sizes.at(p)||sha256(raw)!=watched.at(p)||
            fs::file_size(p)!=sizes.at(p)||sha256_file(p)!=watched.at(p))bad("original file changed during read");
        return raw;
    }
    J json(const fs::path& p,V expected={},U max=max_proof){return ir::parse(read(p,expected,max),sv::utf8(p));}
    void verify()const{
        for(const auto& [p,h]:watched)if(!regular(p)||fs::file_size(p)!=sizes.at(p)||
            sha256_file(p)!=h||fs::file_size(p)!=sizes.at(p))bad("original evidence changed before report publication");
    }
};
struct Delta {
    S source,current_sha,old_sha,old_path,current_path;J hunks=J::array();
    std::size_t current_lines=0;
    J refs(U line,V relation="changed_or_context")const{
        J out=J::array();
        for(const auto& original:hunks){
            J h=original;h.erase("old_context");h.erase("new_context");
            const auto start=h.at("new_context_begin").get<U>(),end=h.at("new_context_end").get<U>();
            if(line<start||line>end)continue;
            const auto edit_begin=h.at("new_begin").get<U>(),edit_end=h.at("new_end").get<U>();
            h["reference_line"]=line;h["relation"]=line>=edit_begin&&line<=edit_end&&edit_begin<=edit_end?"CHANGED":"CONTEXT";
            h["association"]=relation;out.push_back(std::move(h));
        }return out;
    }
};
struct Item {J data;bool measured=false,covered=false;S scope;};
void append_unique(J& dst,const J& value){
    if(std::find(dst.begin(),dst.end(),value)==dst.end()){if(dst.size()>=max_refs)bad("per-point evidence references exceed cap");dst.push_back(value);}
}
void reason(Item& i,V why){append_unique(i.data["reasons"],J(why));}
struct Engine {
    fs::path project;Reader reader;J doc,request,report;
    std::map<S,Delta> deltas;
    std::map<S,Item> items;
    std::unique_ptr<ProjectTree> source_tree;
    struct NativeWitness {fs::path project,path;S view_sha;};
    std::vector<NativeWitness> native_witnesses;
    std::map<S,J> diagnostic_facts;
    S seed,ir_sha,request_sha;
    std::size_t normalized_bytes=0;
    explicit Engine(fs::path p,const fs::path& r):project(fs::canonical(p)){
        auto request_bytes=reader.read(r,{},max_request);request_sha=sha256(request_bytes);request=ir::parse(request_bytes,sv::utf8(r));
        keys(request,{"schema","seed","changes","functional","code","applications"});
        if(str(request,"schema")!="svut.ai.coverage.request.v1")bad("wrong request schema");
        seed=str(request,"seed");(void)decimal(seed);
        auto ir_bytes=reader.read(project/ir::filename,{},16*1024*1024);
        ir_sha=sha256(ir_bytes);doc=ir::parse(ir_bytes,ir::filename);ir::validate(doc,ir::filename);
        if(doc.at("schema_minor")!=0||doc.at("dut").at("compile_identity")!=J(ir::compile_fingerprint(doc)))bad("current canonical IR compile identity stale");
        source_tree=std::make_unique<ProjectTree>(project);
        ir::check_editor_sources(*source_tree,doc,false);source_tree->verify();
        array(request.at("changes"),16,"changes");array(request.at("functional"),16,"functional");
        array(request.at("code"),16,"code");array(request.at("applications"),64,"applications");
        if(request.at("changes").empty())bad("explicit changed source mapping required");
        report={{"schema","svut.ai.coverage.suggestions.v1"},{"formal_signoff",false},{"project",pstr(project)},
            {"project_id",doc.at("project_id")},{"ir_sha256",ir_sha},{"compile_identity",doc.at("dut").at("compile_identity")},
            {"seed",seed},{"request_sha256",request_sha},{"existing_check_count",doc.at("obligations").size()+doc.at("assertions").size()+doc.at("models").size()},
            {"existing_check_display_limit",16},{"changes",J::array()},{"items",J::array()},{"diagnostics",J::array()},
            {"coverage_impact","NONE: no coverage measurement/denominator change or simulator execution"},
            {"network","NONE: local deterministic suggestion"}};
    }
    void account(std::size_t bytes){if(bytes>max_report-normalized_bytes)bad("bounded normalized M04 report capacity exceeded");normalized_bytes+=bytes;}
    void append(J& dst,const J& value){
        if(std::find(dst.begin(),dst.end(),value)!=dst.end())return;
        if(dst.size()>=max_refs)bad("per-point evidence references exceed cap");
        account(value.dump().size()+16);dst.push_back(value);
    }
    const J& source(V id,const J& scope)const{
        auto* p=find(scope.at("sources"),"id",id);
        if(!p||p->at("kind")!="rtl"||scope.at("ownership").at(S(id)).at("kind")!="external")bad("selected source is not exact canonical RTL");
        return *p;
    }
    J native_view(const fs::path& root,const fs::path& snapshot){
        auto out=code_coverage::inspect(root,{snapshot}).at("snapshots").at(0);
        auto hash=sha256(out.dump());
        bool found=false;
        for(const auto& w:native_witnesses)if(w.project==root&&w.path==snapshot){
            if(w.view_sha!=hash)bad("original native source/proof changed during analysis");found=true;break;
        }
        if(!found)native_witnesses.push_back({root,snapshot,hash});
        return out;
    }
    void source_changes(){
        std::set<S> physical,old_physical;std::vector<fs::path> all_physical;U source_bytes=0;
        for(const auto& c:request.at("changes")){
            keys(c,{"source_id","before_path","before_sha256","current_sha256","before_project","before_snapshot","before_snapshot_sha256","before_source_id"});
            auto id=str(c,"source_id"),before_hash=str(c,"before_sha256"),current_hash=str(c,"current_sha256");
            if(!hex(before_hash)||!hex(current_hash))bad("exact source SHA required");
            auto& row=source(id,doc);
            if(row.at("sha256")!=J(current_hash))bad("current selected RTL SHA differs from canonical source");
            auto cur=project/sv::path_from_utf8(str(row,"path"));auto before=path(c,"before_path");
            auto current=reader.read(cur,current_hash,max_source),old=reader.read(before,before_hash,max_source);
            if(current.size()+old.size()>64*1024*1024-source_bytes)bad("total diff source cap exceeded");
            source_bytes+=current.size()+old.size();
            sv::check_utf8(current,"M04 RTL");sv::check_utf8(old,"M04 old RTL");
            if(!physical.insert(pstr(cur)).second||!old_physical.insert(pstr(before)).second||deltas.contains(id))
                bad("duplicate or aliased physical source delta");
            for(const auto& candidate:{fs::canonical(cur),fs::canonical(before)}){
                for(const auto& seen:all_physical)if(fs::equivalent(candidate,seen))bad("duplicate/hardlink-aliased physical source delta");
                all_physical.push_back(candidate);
            }
            const bool old_proof=c.contains("before_project")||c.contains("before_snapshot")||c.contains("before_snapshot_sha256")||c.contains("before_source_id");
            J baseline={{"kind","REVIEWED_BYTES"},{"claim","explicit selected baseline bytes, not independently measured historic version"}};
            if(old_proof){
                auto old_project=fs::canonical(path(c,"before_project"));auto old_snapshot=reader.check(path(c,"before_snapshot"),str(c,"before_snapshot_sha256"),max_proof);
                auto old_doc=ir::load(old_project);auto& old_src=source(str(c,"before_source_id"),old_doc);
                if(old_src.at("sha256")!=J(before_hash))bad("before source differs from original old project");
                reader.check(old_project/sv::path_from_utf8(str(old_src,"path")),before_hash,max_source);
                auto v=native_view(old_project,old_snapshot);
                if(v.at("native_evidence_state")!="VERIFIED"||v.at("manifest").at("project_id")!=old_doc.at("project_id"))bad("before native proof unavailable");
                auto* bound=find(v.at("manifest").at("sources"),"source_id",str(c,"before_source_id"));
                if(!bound||bound->at("sha256")!=J(before_hash))bad("before actual native source scope mismatch");
                baseline={{"kind","ACTUAL_NATIVE_OLD_SOURCE"},{"snapshot_sha256",v.at("snapshot_sha256")},
                    {"run_id",v.at("run_id")},{"source_id",str(c,"before_source_id")},{"project_id",old_doc.at("project_id")},
                    {"claim","separate original measured source revision; never current coverage"}};
            }
            auto a=lines(old),b=lines(current);Delta delta{id,current_hash,before_hash,pstr(before),pstr(cur),J::array(),b.size()};
            for(const auto& h:diff_ranges(old,current)){
                auto old_lo=h.old_begin>3?h.old_begin-3:0,new_lo=h.new_begin>3?h.new_begin-3:0;
                auto old_hi=std::min(a.size(),h.old_end+3),new_hi=std::min(b.size(),h.new_end+3);
                J x={{"source_id",id},{"before_sha256",before_hash},{"current_sha256",current_hash},
                    {"old_begin",h.old_begin+1},{"old_end",h.old_end},{"new_begin",h.new_begin+1},{"new_end",h.new_end},
                    {"old_context_begin",old_lo+1},{"old_context_end",old_hi},{"new_context_begin",new_lo+1},{"new_context_end",new_hi},
                    {"old_context",slice(a,old_lo,old_hi)},{"new_context",slice(b,new_lo,new_hi)},
                    {"deletion_only",h.new_begin==h.new_end}};
                x["hunk_id"]=sha256(J::array({id,before_hash,current_hash,h.old_begin,h.old_end,h.new_begin,h.new_end}).dump());
                account(x.dump().size()+16);delta.hunks.push_back(std::move(x));
            }
            std::ostringstream diff;unified_diff(diff,old,current,delta.old_path,delta.current_path);account(diff.str().size()+512);
            report["changes"].push_back({{"source_id",id},{"before_path",delta.old_path},{"current_path",delta.current_path},
                {"before_sha256",before_hash},{"current_sha256",current_hash},{"baseline",baseline},{"diff",diff.str()},
                {"hunks",delta.hunks}});
            deltas.emplace(id,std::move(delta));
        }
    }
    J checks()const{
        J rows=J::array();for(auto group:{"obligations","assertions","models"})
            for(const auto& r:doc.at(group)){
                if(rows.size()>=16)return rows;
                J ref={{"id",r.at("id")},{"group",group},{"kind",r.value("kind",S{})},
                    {"note","configured current check/model identity, not proof of this target's hit"}};
                for(auto k:{"channel_id","port_id","source_id","enabled","independent_obligations"})if(r.contains(k))ref[k]=r.at(k);
                rows.push_back(std::move(ref));
            }
        return rows;
    }
    Item& item(V kind,const J& target,const J& identity){
        auto key=sha256(J::array({doc.at("project_id"),kind,identity}).dump());auto i=items.find(key);
        if(i!=items.end())return i->second;
        if(items.size()>=max_items)bad("bounded semantic gap item cap exceeded");
        Item row;row.scope=sha256(identity.dump());
        row.data={{"id",key},{"kind",kind},{"target",target},{"state","UNVERIFIABLE"},{"suggestible",false},
            {"c03_request",nullptr},{"diff_refs",J::array()},{"evidence_refs",J::array()},{"existing_checks",checks()},
            {"reasons",J::array()},{"applications",J::array()},{"counts_as_new_coverage",false}};
        account(row.data.dump().size()+16);return items.emplace(key,std::move(row)).first->second;
    }
    void evidence(Item& i,const J& ref,bool known,bool hit,const J& c03,const J& diffs){
        append(i.data["evidence_refs"],ref);
        for(const auto& d:diffs)append(i.data["diff_refs"],d);
        if(known){i.measured=true;if(hit)i.covered=true;}
        if(known&&!hit&&!diffs.empty()&&c03.is_object()&&i.data.at("c03_request").is_null()){
            account(c03.dump().size()+16);i.data["c03_request"]=c03;
        }
        if(diffs.empty())reason(i,"no exact current changed hunk/context relation; not actionable");
        if(!known)reason(i,"actual current measured point unavailable or unknown");
    }
    J current_identity(const J& actualReceipt,V run){
        const auto& p=actualReceipt.at("trustIdentity");
        if(!trust::valid_run(p,S(run))||!p.at("finish_reasons").empty()||
           p.at("finish_version")!=p.at("origin").at("version"))
            bad("original actual U04 source/build/run identity not stable");
        // A stable external harness can honestly have verified=false (not
        // formal build proof); only its observed C02/C03 evidence is used.
        // A structurally sealed yet unstable origin cannot be attributed
        // to the current source, even with a physically genuine hit log.
        const auto& orig=p.at("origin");
        if(actualReceipt.at("project_id")!=doc.at("project_id")||
           actualReceipt.at("compile_identity")!=doc.at("dut").at("compile_identity")||
           orig.at("project_id")!=doc.at("project_id")||
           orig.at("parameter_id")!=doc.at("dut").at("parameter_set_id"))
            bad("original actual U04 project/parameter scope differs");
        trust::Request now;now.project=project;now.observeBuild=false;
        now.profile=str(orig,"profile");now.cases=orig.at("cases").get<std::vector<S>>();
        // Mirror the actual scenario launch environment capture (see
        // scenario_run.cpp). An empty EnvMap implicitly drops nonempty
        // compile/loader settings and can misattribute historical hits.
        for(const auto* key:{"PATH","DEFINES","INC_DIRS","EXTRA_ARGS","VERBOSITY","VERDI_HOME","LD_LIBRARY_PATH",
                             "WAVE","COV","MAKEFLAGS","GNUMAKEFLAGS","MFLAGS","MAKEFILES","SKIP_COMP","MAKEOVERRIDES","SVUT"})
            if(const auto* value=std::getenv(key))now.environment[key]=value;
        if(const auto* own=std::getenv("SVUT");own&&*own)now.cli=own;
#ifdef __linux__
        {std::error_code ec;auto executable=fs::read_symlink("/proc/self/exe",ec);if(!ec)now.cli=sv::utf8(executable);}
#endif
        const auto profile=str(actualReceipt,"build_profile");
        now.explicitHarness=profile=="explicit_external_harness";
        auto current=trust::capture(now).identity;
        if(!trust::valid(current)||current.at("project_id")!=orig.at("project_id")||
           current.at("project_key")!=orig.at("project_key")||current.at("parameter_id")!=orig.at("parameter_id"))
            bad("current U04 exact project path/parameter scope differs");
        const auto& oc=orig.at("categories");const auto& cc=current.at("categories");
        for(auto k:{"rtl","header","defines","ir","template","rm","parameters"})
            if(oc.at(k)!=cc.at(k))bad("original coverage source/context is historical or stale: "+S(k));
        // Keep actual originating backend/tool/build identity, never
        // substitute live tools or silently combine different harnesses.
        // Scenario bytes alone are intentionally allowed to vary.
        const auto simulator=str(actualReceipt,"simulator_sha256");
        const auto& graph=actualReceipt.at("build_graph_sha256");
        if(!hex(simulator)||(!graph.is_null()&&(!graph.is_string()||!hex(graph.get<S>())))||
           !orig.at("backend_identity").is_string())
            bad("missing or invalid original observed simulator/build identity");
        J scope=oc;scope.erase("scenario");
        return {{"categories",scope},{"project_key",orig.at("project_key")},
            {"parameter_id",orig.at("parameter_id")},{"build_profile",profile},
            {"backend",str(orig,"backend")},{"backend_identity",orig.at("backend_identity")},
            {"simulator_sha256",simulator},{"build_graph_sha256",graph},
            {"qualification",str(actualReceipt,"qualification")}};
    }
    J verified_fact(const J& mapping,const coverage::Request& q){
        auto fact_id=str(mapping,"fact_id"),seq=str(mapping,"event_seq");if(!hex(fact_id))bad("exact M02 fact ID required");
        (void)decimal(seq);
        auto cache_key=sha256(J::array({q.run,q.task,q.expected_digest,seq}).dump());
        auto it=diagnostic_facts.find(cache_key);
        if(it==diagnostic_facts.end()){
            if(diagnostic_facts.size()>=16)bad("bounded distinct original M02 fact rechecks exceeded");
            ai_diagnosis::Request req;req.project=project;req.log=q.log;req.receipt=q.receipt;
            req.run=q.run;req.task=q.task;req.expected_digest=q.expected_digest;req.event_seq=seq;
            auto actual=ai_diagnosis::analyze(req);
            if(actual.at("state")!="verified"||actual.at("selected_fact_id")!=J(fact_id))bad("selected original M02 fact failed independent replay");
            auto* fact=find(actual.at("facts"),"id",fact_id);
            if(!fact||fact->at("classification")!="fact")bad("selected original M02 fact unavailable");
            const auto& cite=fact->at("citation");
            if(cite.at("run_id")!=J(q.run)||cite.at("task_id")!=J(q.task)||cite.at("raw_sha256")!=J(q.expected_digest)||
                number(cite.at("event_seq"))!=decimal(seq))bad("M02 fact scope does not match selected original C02 capture");
            it=diagnostic_facts.emplace(cache_key,*fact).first;
        }
        if(it->second.at("id")!=J(fact_id))bad("M02 fact identity differs");
        return it->second;
    }
    void functional(){
        for(const auto& f:request.at("functional")){
            keys(f,{"log","log_sha256","receipt","receipt_sha256","run","task","mappings"});
            array(f.at("mappings"),512,"mappings");
            auto raw=reader.check(path(f,"log"),str(f,"log_sha256"),max_raw);
            auto receipt_path=reader.check(path(f,"receipt"),str(f,"receipt_sha256"),max_proof);
            auto r=reader.json(receipt_path,str(f,"receipt_sha256"));auto scope=current_identity(r,str(f,"run"));
            coverage::Request q;q.project=project;q.log=raw;q.receipt=receipt_path;q.run=str(f,"run");q.task=str(f,"task");q.expected_digest=str(f,"log_sha256");
            auto actual=coverage::analyze(q);auto& ev=actual.at("evidence");
            if(ev.at("state")!="complete"||ev.at("qualification")!="scenario_receipt_limited"||ev.at("raw_sha256")!=q.expected_digest||
                ev.at("run_id")!=q.run||ev.at("task_id")!=q.task)bad("original C02 actual scope not verified");
            auto plan=coverage::load_plan(doc);
            if(ev.at("plan_sha256")!=plan.digest||ev.at("project_id")!=doc.at("project_id"))bad("actual C02 plan scope differs");
            for(auto& m:f.at("mappings")){
                keys(m,{"bin_id","column","source_id","source_sha256","line","kind","reason","fact_id","event_seq"});
                const auto mapping_kind=str(m,"kind");
                if((mapping_kind!="reviewed_mapping"&&mapping_kind!="m02_fact_mapping")||str(m,"reason").size()>2048)
                    bad("functional hunk relation requires explicit reviewed mapping");
                if(mapping_kind=="reviewed_mapping"&&(m.contains("fact_id")||m.contains("event_seq")))bad("unverified fact metadata not allowed");
                J fact=mapping_kind=="m02_fact_mapping"?verified_fact(m,q):J(nullptr);
                auto id=str(m,"bin_id"),col=str(m,"column");
                if(col!="stimulated"&&col!="verified")bad("functional selected coverage column invalid");
                auto* pt=find(actual.at("points"),"id",id);
                auto* definition=find(plan.canonical.at("points"),"id",id);
                if(!pt||!definition)bad("functional original point unknown");
                auto dit=deltas.find(str(m,"source_id"));
                if(dit==deltas.end()||dit->second.current_sha!=str(m,"source_sha256"))bad("functional current source mapping differs");
                auto ln=number(m.at("line"));
                if(!ln||ln>dit->second.current_lines)bad("functional source line outside actual current RTL");
                const auto& selected=pt->at(col);
                const bool measured=pt->at("in_denominator")==true&&definition->at("disposition")=="normal"&&
                    selected.at("covered").is_boolean()&&selected.at("hits").is_number_unsigned();
                const J target={{"bin_id",id},{"column",col},{"minimum_hits",definition->at("min_hits")},
                    {"predicate",definition->at("predicate")},{"phase",definition->at("phase")},
                    {"plan_sha256",plan.digest},{"parameter_version",ev.at("parameter_version")}};
                auto& row=item("functional",target,J{{"scope",scope},{"target",target}});
                J ref={{"kind","actual_C02"},{"run_id",q.run},{"task_id",q.task},{"raw_sha256",q.expected_digest},
                    {"receipt_sha256",str(f,"receipt_sha256")},{"plan_sha256",plan.digest},{"original_audit",ev.at("original_audit")},
                    {"qualification",ev.at("qualification")},{"hits",selected.at("hits")},{"covered",selected.at("covered")},
                    {"source_relation",fact.is_null()?"explicit reviewed mapping, not proof of DUT reachability":
                        "independently replayed M02 original E03 fact + explicit reviewed current RTL association, not proof of reachability"},
                    {"mapping",m},{"m02_fact",fact}};
                J c03={{"kind","functional"},{"seed",seed},{"log",pstr(raw)},{"run",q.run},{"task",q.task},
                    {"log_sha256",q.expected_digest},{"receipt",pstr(receipt_path)},{"bin",id},{"column",col}};
                evidence(row,ref,measured,measured&&selected.at("covered")==true,c03,dit->second.refs(ln,"reviewed functional mapping"));
            }
        }
    }
    void code(){
        for(const auto& entry:request.at("code")){
            keys(entry,{"snapshot","snapshot_sha256","hypotheses"});array(entry.at("hypotheses"),max_items,"code hypotheses");
            auto snapshot_path=reader.check(path(entry,"snapshot"),str(entry,"snapshot_sha256"),max_proof);
            auto view=native_view(project,snapshot_path);
            const auto& manifest=view.at("manifest");
            if(manifest.is_null()||manifest.at("project_id")!=doc.at("project_id")||view.at("native_evidence_state")!="VERIFIED"){
                report["diagnostics"].push_back("unverified, imported or historical native source snapshot; no current code suggestion");continue;
            }
            std::set<std::size_t> used_hypotheses;
            for(const auto& l:view.at("lines")){
                if(!l.at("source_id").is_string())continue;
                auto d=deltas.find(str(l,"source_id"));if(d==deltas.end())continue;
                if(l.at("source_sha256")!=J(d->second.current_sha)){
                    append_unique(report["diagnostics"],"code coverage source hash differs from exact current delta");continue;
                }
                auto observed_line=number(l.at("line"));auto refs=d->second.refs(observed_line,"native physical source annotation");
                if(refs.empty())continue;
                for(const auto& point:l.at("points")){
                    const auto anchor=number(point.at("anchor_line"));
                    J target={{"source_id",l.at("source_id")},{"source_sha256",l.at("source_sha256")},{"instance",l.at("instance")},
                        {"metric",l.at("metric")},{"point_id",point.at("point_id")},{"column",point.at("column")},{"line",anchor},
                        {"threshold",point.at("threshold")},{"context_sha256",manifest.at("context_sha256")}};
                    if(point.contains("transition"))target["transition"]=point.at("transition");
                    J identity={{"target",target},{"backend",manifest.at("backend")},{"tool_version",manifest.at("tool_version")},
                        {"context",manifest.at("context_sha256")}};
                    auto& row=item("code",target,identity);
                    bool measured=point.at("availability")=="MEASURED"&&l.at("state")!="STALE"&&l.at("state")!="NO_DATA"&&
                        l.at("state")!="EXCLUDED"&&!point.at("count").is_null();
                    const bool hit=measured&&number(point.at("count"))>=number(point.at("threshold"));
                    J c03=nullptr;std::optional<std::size_t> match;
                    for(std::size_t n=0;n<entry.at("hypotheses").size();++n){
                        const auto& h=entry.at("hypotheses").at(n);
                        keys(h,{"source_id","instance","metric","point_id","line","hypothesis","hypothesis_sha256"});
                        if(h.at("source_id")==target.at("source_id")&&h.at("instance")==target.at("instance")&&
                            h.at("metric")==target.at("metric")&&h.at("point_id")==target.at("point_id")&&number(h.at("line"))==anchor){
                            if(match)bad("duplicate exact code target hypothesis");
                            match=n;
                        }
                    }
                    if(match){
                        const auto& h=entry.at("hypotheses").at(*match);
                        auto hyp=reader.check(path(h,"hypothesis"),str(h,"hypothesis_sha256"),1024*1024);
                        used_hypotheses.insert(*match);
                        c03={{"kind","code"},{"seed",seed},{"snapshot",pstr(snapshot_path)},{"source_id",target.at("source_id")},
                            {"instance",target.at("instance")},{"metric",target.at("metric")},{"point_id",target.at("point_id")},{"line",anchor},
                            {"hypothesis",pstr(hyp)}};
                    }else if(measured&&!hit)reason(row,"explicit reviewed independent input hypothesis required for executable code-gap draft");
                    J ref={{"kind","actual_C05_native"},{"snapshot_sha256",view.at("snapshot_sha256")},{"file_sha256",str(entry,"snapshot_sha256")},
                        {"run_id",view.at("run_id")},{"native_evidence_state",view.at("native_evidence_state")},
                        {"observed_count",point.at("count")},{"threshold",point.at("threshold")},{"measured",measured},{"covered",measured?J(hit):J(nullptr)}};
                    evidence(row,ref,measured,hit,c03,refs);
                }
            }
            if(used_hypotheses.size()!=entry.at("hypotheses").size())bad("reviewed code hypothesis did not bind an exact selected physical point");
        }
    }
    void finish_items(){
        for(auto& [id,i]:items){
            (void)id;auto& x=i.data;
            if(i.covered){x["state"]="ALREADY_COVERED";x["suggestible"]=false;x["c03_request"]=nullptr;}
            else if(i.measured&&!x.at("diff_refs").empty()){
                x["state"]="CANDIDATE";x["suggestible"]=x.at("c03_request").is_object();
            }
        }
    }
    Item* application_target(const J& draft){
        const auto& source_ref=draft.at("source_ref");
        if(draft.at("project_id")!=doc.at("project_id")||draft.at("compile_identity")!=doc.at("dut").at("compile_identity"))return nullptr;
        Item* found=nullptr;
        for(auto& [id,row]:items){
            (void)id;const auto& target=row.data.at("target");
            if(row.data.at("kind")!=source_ref.at("kind"))continue;
            bool same=true;
            if(row.data.at("kind")=="functional"){
                for(auto k:{"bin_id","column","plan_sha256","parameter_version"})if(target.at(k)!=source_ref.at(k))same=false;
                if(same)same=std::any_of(row.data.at("evidence_refs").begin(),row.data.at("evidence_refs").end(),[&](const J& e){
                    return e.at("run_id")==source_ref.at("run_id")&&e.at("task_id")==source_ref.at("task_id")&&e.at("raw_sha256")==source_ref.at("raw_sha256");});
            }else{
                for(auto k:{"source_id","source_sha256","instance","metric","point_id","line","threshold","context_sha256"})if(target.at(k)!=source_ref.at(k))same=false;
                if(same)same=std::any_of(row.data.at("evidence_refs").begin(),row.data.at("evidence_refs").end(),[&](const J& e){return e.at("snapshot_sha256")==source_ref.at("snapshot_sha256");});
            }
            if(same){if(found)bad("application matches multiple incompatible semantic scopes");found=&row;}
        }
        return found;
    }
    void applications(){
        std::set<S> seen;
        for(const auto& a:request.at("applications")){
            keys(a,{"bundle","application_file_sha256","receipt","receipt_sha256","code_snapshot","code_snapshot_sha256"});
            auto bundle=fs::canonical(path(a,"bundle"));
            auto approved=reader.json(bundle/"gap.applied.json",str(a,"application_file_sha256"),1024*1024);
            auto draft=reader.json(bundle/"gap.draft.json",{},max_proof);
            auto* item=application_target(draft);
            if(!item){append_unique(report["diagnostics"],"existing application not bound to an exact selected current semantic item");continue;}
            auto binding=coverage_gap::application(project,bundle);if(binding!=approved)bad("original exact C03 application differs");
            for(const auto& [file,digest]:approved.at("files").items())
                if(digest.is_string())reader.check(bundle/sv::path_from_utf8(file),digest.get<S>(),max_proof);
            const bool code=draft.at("source_ref").at("kind")=="code";
            const bool has_proof=a.contains("receipt")||a.contains("receipt_sha256")||a.contains("code_snapshot")||a.contains("code_snapshot_sha256");
            J result={{"application_sha256",approved.at("application_sha256")},{"bundle",pstr(bundle)},
                {"state","APPLIED_NOT_EXECUTED"},{"review_digest",approved.at("review_digest")}};
            if(has_proof){
                if((code&&(a.contains("receipt")||a.contains("receipt_sha256")))||(!code&&(a.contains("code_snapshot")||a.contains("code_snapshot_sha256"))))bad("wrong proof kind for exact C03 application");
                auto k=code?"code_snapshot":"receipt";
                auto proof=reader.check(path(a,k),str(a,S(k)+"_sha256"),max_proof);
                result["selected_proof_sha256"]=str(a,S(k)+"_sha256");
                try{
                    auto actual=coverage_gap::verify_application(project,bundle,proof,code);
                    if(code){(void)native_view(project,proof);}
                    else{
                        auto receipt=reader.json(proof,str(a,S(k)+"_sha256"));auto raw=sv::path_from_utf8(str(receipt,"capture_file"));
                        if(raw.empty()||raw.is_absolute()||raw.has_parent_path())bad("invalid original actual C03 raw companion");
                        reader.check(proof.parent_path()/raw,str(receipt,"capture_sha256"),max_raw);
                        auto scope=current_identity(receipt,str(actual,"run_id"));
                        auto actual_scope=sha256(J{{"scope",scope},{"target",item->data.at("target")}}.dump());
                        if(actual_scope!=item->scope)
                            bad("actual C03 receipt has incompatible original source/tool/backend identity for this selected gap");
                    }
                    if(actual.at("application_sha256")!=approved.at("application_sha256"))bad("C03 actual application identity differs");
                    if(actual.at("status")!="CLOSED"&&actual.at("status")!="OPEN")bad("C03 actual proof status invalid");
                    result["state"]=actual.at("status")=="CLOSED"?"ACTUAL_HIT":"EXECUTED_NO_HIT";
                    result["actual"]=std::move(actual);
                }catch(const std::exception& e){result["state"]="UNVERIFIABLE";result["reason"]=e.what();}
            }
            auto key=sha256(result.dump());if(!seen.insert(key).second)continue;
            append(item->data["applications"],result);
            item->data["suggestible"]=false;item->data["c03_request"]=nullptr;
            const auto priority=[](V state){
                if(state=="ACTUAL_HIT")return 5;
                if(state=="ALREADY_COVERED")return 4;
                if(state=="EXECUTED_NO_HIT")return 3;
                if(state=="UNVERIFIABLE")return 2;
                if(state=="APPLIED_NOT_EXECUTED")return 1;
                return 0;
            };
            if(priority(str(result,"state"))>priority(str(item->data,"state")))item->data["state"]=result.at("state");
        }
    }
    J run(){
        source_changes();functional();code();finish_items();applications();
        for(auto& [id,i]:items){(void)id;report["items"].push_back(std::move(i.data));}
        // Native C05 companion files are verified by its own loader; replay
        // those proofs before publishing, in addition to watched raw SHA and
        // project tree. No newly observed latest file replaces prior proof.
        for(const auto& w:native_witnesses){
            auto replay=code_coverage::inspect(w.project,{w.path}).at("snapshots").at(0);
            if(sha256(replay.dump())!=w.view_sha)bad("original native source/companion evidence changed before publication");
        }
        source_tree->verify();reader.verify();
        auto bytes=report.dump();if(bytes.size()>64ULL*1024*1024)bad("normalized suggestion report exceeds 64MiB cap");
        report["report_sha256"]=sha256(report.dump());return report;
    }
};
}
J inspect(const fs::path& project,const fs::path& request){return Engine(project,request).run();}
J preview(const fs::path& project,const fs::path& request,V id,V expected_report){
    if(!hex(id)||!hex(expected_report))bad("exact selected semantic ID and report SHA required");
    auto first=inspect(project,request);
    if(first.at("report_sha256")!=J(expected_report))bad("original reviewed suggestion report changed, inspect again");
    auto* row=find(first.at("items"),"id",id);
    if(!row||row->at("state")!="CANDIDATE"||row->at("suggestible")!=true||!row->at("c03_request").is_object())
        bad("selected item has no actionable reviewed C03 candidate");
    auto draft=coverage_gap::preview_request(fs::canonical(project),row->at("c03_request"));
    if(inspect(project,request)!=first)bad("physical source/evidence changed during draft preview");
    return draft;
}
int cli(const std::vector<S>& a){
    try{
        if(a.size()==5&&a[2]=="inspect"){
            std::cout<<inspect(sv::path_from_utf8(a[3]),sv::path_from_utf8(a[4])).dump(2)<<'\n';return 0;
        }
        if(a.size()==9&&a[2]=="preview"&&a[5]=="--id"&&a[7]=="--expect-report"){
            std::cout<<preview(sv::path_from_utf8(a[3]),sv::path_from_utf8(a[4]),a[6],a[8]).dump(2)<<'\n';return 0;
        }
        bad("Usage: svut ai coverage-suggestions inspect PROJECT REQUEST.json | preview PROJECT REQUEST.json --id ID --expect-report SHA");
    }catch(const std::exception& e){std::cerr<<"[ERROR] "<<e.what()<<'\n';return 1;}
}
}
