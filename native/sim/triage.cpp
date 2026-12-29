#include "sim/cache_explain.hpp"
#include "sim/audit.hpp"
#include "sim/triage.hpp"
#include "sim/judge.hpp"
#include "core/project.hpp"
#include "core/generator.hpp"
#include "core/dpi_model.hpp"
#include "core/project_ir.hpp"
#include <cstdlib>
#include <sstream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <charconv>
#include "sim/sim.hpp"
#include "core/sv_text.hpp"
#include "third_party/json.hpp"
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

namespace svut::sim {
namespace {
using J=nlohmann::json;
using svut::triage::Index;
using svut::triage::Signature;
using svut::triage::State;
using svut::triage::Key;
const Signature passed{};
string token(const J& row,const string& key) {
    const auto s=row.at(key).get<string>();
    if (s.empty() || s.size()>512 || s.find('\0')!=s.npos) throw std::invalid_argument("bad "+key);
    return s;
}

Index inspect(const fs::path& index) {
    if (!fs::is_regular_file(index) || fs::file_size(index)>16*1024*1024)
        throw std::runtime_error("missing or oversized regression index");
    std::ifstream in(index);
    std::vector<std::set<string>> keys;
    auto data=J::parse(in,[&](int depth, J::parse_event_t event,J& item) {
        if (depth>24) throw std::invalid_argument("regression index too deep");
        if (event==J::parse_event_t::object_start) keys.emplace_back();
        if (event==J::parse_event_t::object_end) keys.pop_back();
        if (event==J::parse_event_t::key && !keys.back().insert(item.get<string>()).second)
            throw std::invalid_argument("duplicate regression index key");
        return true;
    });
    if (data.at("schema")!="svut.triage.v1") throw std::invalid_argument("invalid index schema");
    Index run;run.context=data.at("context");run.verified_context=true;run.legacy=true;
    for (const auto key:{"model","rules","parameters"}) token(run.context,key);
    auto& rows=data.at("tasks");
    if (!rows.is_array() || rows.empty() || rows.size()>100000)
        throw std::invalid_argument("expected 1..100000 tasks");
    for (const auto& row:rows) {
        if (!row.at("seed").is_number_unsigned() || row.at("seed")>UINT32_MAX)
            throw std::invalid_argument("invalid seed");
        Key task{token(row,"case"),std::to_string(row["seed"].get<std::uint64_t>())};
        auto path=sv::path_from_utf8(token(row,"log"));
        if (path.has_root_path()) throw std::invalid_argument("expected relative log path");
        auto full=index.parent_path();
        for (const auto& part:path) {
            full/=part;
            if (part==".." || fs::is_symlink(full)) throw std::invalid_argument("unsafe log path");
        }
        if (!fs::is_regular_file(full)) throw std::invalid_argument("missing log for "+task.testcase);
        std::ifstream log(full);
        const auto result=audit::read(log);
        Signature sig=passed;
        if (result.verdict!="COMPLETE") {
            const auto& err=result.first;
            // Do not cluster unclassified errors across different tasks.
            if (!err || result.verdict=="INVALID" || result.verdict=="UNVERIFIED")
                sig={result.verdict,"-",task.testcase,task.seed};
            else sig={err->kind,err->channel,err->field,row.contains("timing")?token(row,"timing"):"unspecified"};
        }
        const auto state=result.verdict=="COMPLETE"?State::Passed:
            (result.verdict=="INVALID" || result.verdict=="UNVERIFIED" || result.verdict=="INCOMPLETE")?State::Unverified:State::Failed;
        if (!run.tasks.emplace(task,svut::triage::Task{state,sig,result.verdict,{}}).second)
            throw std::invalid_argument("duplicate case/seed");
    }
    return run;
}

} // namespace

int triage(const Args& args) {
    if(args.size()>=2 && args[1]=="--history") {
        if(args.size()!=4 && !(args.size()==6 && args[4]=="--baseline"))
            throw std::invalid_argument("usage: svut triage --history ROOT ENTRY.json [--baseline OLD.json]");
        const auto root=sv::path_from_utf8(args[2]);
        const auto now=svut::triage::load_history(root,sv::path_from_utf8(args[3]));
        std::optional<Index> prior;
        if(args.size()==6) prior=svut::triage::load_history(root,sv::path_from_utf8(args[5]));
        const auto result=svut::triage::summarize(now,prior?&*prior:nullptr);
        std::cout<<result.json.dump()<<'\n';
        return result.success?0:1;
    }
    if (args.size()!=2 && !(args.size()==4 && args[2]=="--baseline"))
        throw std::invalid_argument("usage: svut triage INDEX.json [--baseline OLD.json]");
    const auto current=inspect(sv::path_from_utf8(args[1]));
    const bool compare=args.size()==4;
    const auto base=compare?inspect(sv::path_from_utf8(args[3])):Index{};
    auto result=svut::triage::summarize(current,compare?&base:nullptr);
    std::cout<<result.json.dump()<<'\n';
    return result.success?0:1;
}
} // namespace svut::sim

namespace svut::triage {
namespace fs=std::filesystem;
using std::string;
using J=Json;
bool Key::operator<(const Key& o) const {
    // Canonical decimal v1 seeds retain the original numeric ordering.
    // v2 preserves leading zeroes as distinct keys with deterministic order.
    return std::make_tuple(testcase,seed.size(),seed)<std::make_tuple(o.testcase,o.seed.size(),o.seed);
}
string state_key(State s) {
    switch(s) {
    case State::Passed:return "PASS";
    case State::Failed:return "FAIL";
    case State::NotRun:return "NOT_RUN";
    case State::Unverified:return "UNVERIFIED";
    }
    return "UNVERIFIED";
}
namespace {
bool uncertain(State s) {return s==State::Unverified || s==State::NotRun;}
J key(const Index& index,const Key& k,const Task& task) {
    if(index.legacy) return {{"case",k.testcase},{"seed",std::stoull(k.seed)}};
    const bool retryable=index.verified_context&&task.state==State::Failed;
    J row={{"case",k.testcase},{"seed",k.seed},{"transactions",index.transactions},
            {"parameters",index.parameters},{"profile",index.profile},{"parent_run",index.run},
            {"evidence",state_key(task.state)},{"original_status",task.original_status},
            {"diagnostic",task.diagnostic},{"retryable",retryable}};
    if(retryable&&!task.qualification.empty()){
        const auto directory="sim/log/run-"+index.run+"/", tag=k.testcase+"_"+k.seed;
        row.update(J{{"qualification",task.qualification},{"raw_sha256",task.raw_sha256},
                     {"sidecar_sha256",task.sidecar_sha256},{"run_manifest_sha256",task.run_manifest_sha256},
                     {"log",directory+"sim_"+tag+".log"},{"sidecar",directory+"judgment_"+tag+".json"}});
    }
    return row;
}
bool unclassified(const Signature& s) {
    const auto& k=std::get<0>(s);
    return k=="INVALID" || k=="UNVERIFIED" || k=="INCOMPLETE" || k=="FAIL" || k=="NOT_RUN";
}
}
Analysis summarize(const Index& now,const Index* base) {
    const bool comparable=base && now.verified_context && base->verified_context &&
                          base->context==now.context;
    std::map<Signature,std::vector<J>> groups;
    J changes=J::array();
    bool missing=false;
    auto change=[&](const Key& k,const Task& task,const string& state,const Task* old=nullptr) {
        auto row=key(now,k,task);
        row["state"]=state;
        if (!now.legacy) {
            row["current"]=state=="not_run"?"NOT_RUN":state_key(task.state);
            if(state=="not_run") {
                row["evidence"]="NOT_RUN";row["retryable"]=false;
                for(const auto* name:{"qualification","raw_sha256","sidecar_sha256","run_manifest_sha256","log","sidecar"})row.erase(name);
            }
            row["previous"]=old?state_key(old->state):"NOT_RUN";
        }
        changes.push_back(std::move(row));
    };
    for(const auto& [k,t]:now.tasks) {
        if(t.state!=State::Passed) groups[t.signature].push_back(key(now,k,t));
        if(!comparable) continue;
        auto old=base->tasks.find(k);
        const Task* o=old==base->tasks.end()?nullptr:&old->second;
        if(t.state==State::NotRun) {missing=true;change(k,t,"not_run",o);}
        else if(uncertain(t.state)) change(k,t,"unverified",o);
        else if(o && uncertain(o->state)) change(k,t,t.state==State::Passed?"now_verified":"previously_unverified",o);
        else if(!o) change(k,t,t.state==State::Passed?"new_pass":"new_failure");
        else if(t.state==State::Passed && o->state==State::Failed) change(k,t,"resolved",o);
        else if(t.state==State::Failed) change(k,t,o->state==State::Passed?"new_failure":
             o->signature==t.signature?"persistent":"changed_failure",o);
    }
    if(comparable) for(const auto& [k,t]:base->tasks)
        if(!now.tasks.contains(k)) {missing=true;change(k,t,"not_run",&t);}
    J list=J::array();
    for(const auto& [sig,members]:groups) {
        const auto& [kind,ch,field,timing]=sig;
        J row={{"kind",kind},{"members",members}};
        if(unclassified(sig)) row["unclassified"]=true;
        else {row["channel"]=ch;row["field"]=field;row["timing"]=timing;}
        list.push_back(std::move(row));
    }
    J data={{"schema",now.legacy?"svut.triage.summary.v1":"svut.triage.summary.v2"},
            {"tasks",now.tasks.size()},{"groups",list},{"changes",changes},
            {"baseline",!base?"none":comparable?"comparable":"incompatible"}};
    if(!now.legacy) {data["context_verified"]=now.verified_context;data["parent_run"]=now.run;}
    return {std::move(data),now.verified_context && !missing && groups.empty() && (!base || comparable)};
}

namespace {
bool digest(std::string_view s) {return s.size()==64 && s.find_first_not_of("0123456789abcdef")==s.npos;}
string text(const J& object,const char* k,size_t limit=512) {
    auto s=object.at(k).get<string>();
    if(s.size()>limit || s.find('\0')!=s.npos) throw std::invalid_argument("invalid manifest text");
    return s;
}
bool id(std::string_view s) {
    if(s.size()!=36) return false;
    for(size_t i=0;i<s.size();++i) {
        if(i==8||i==13||i==18||i==23) {if(s[i]!='-') return false;}
        else if(string("0123456789abcdef").find(s[i])==string::npos) return false;
    }
    return true;
}
bool case_name(std::string_view s) {
    return !s.empty() && s!="all" && s.size()<=256 && sv::alpha(s.front()) &&
           std::all_of(s.begin(),s.end(),sv::word);
}
bool uint32_text(std::string_view raw,bool positive=false) {
    if(raw.empty() || raw.size()>20000 || raw.find_first_not_of("0123456789")!=raw.npos) return false;
    std::uint32_t n=0;
    auto v=std::from_chars(raw.data(),raw.data()+raw.size(),n);
    return v.ec==std::errc{} && v.ptr==raw.data()+raw.size() && (!positive || n!=0);
}
bool profile_ok(std::string_view s) {
    const auto at=s.find('/');
    return at!=s.npos && (s.substr(0,at)=="normal" || s.substr(0,at)=="debug" || s.substr(0,at)=="coverage") &&
        s.size()==at+4 && (s[at+1]=='0' || s[at+1]=='1') && s[at+2]=='/' &&
        (s[at+3]=='0' || s[at+3]=='1');
}
string generic_utf8(const fs::path& p) {
    const auto bytes=p.generic_u8string();return {bytes.begin(),bytes.end()};
}
bool regular(const fs::path& p) {
    std::error_code ec;return fs::is_regular_file(fs::symlink_status(p,ec)) && !ec;
}
bool directory(const fs::path& p) {
    std::error_code ec;return fs::is_directory(fs::symlink_status(p,ec)) && !ec;
}
J load_proof(const fs::path& path,size_t maximum,string* verified=nullptr) {
    if(!regular(path) || fs::file_size(path)>maximum)
        throw std::invalid_argument("missing or oversized evidence manifest");
    std::ifstream in(path,std::ios::binary);
    string raw{std::istreambuf_iterator<char>(in),{}};
    if(in.bad() || raw.size()>maximum || raw.find('\0')!=raw.npos)
        throw std::invalid_argument("invalid evidence manifest");
    std::vector<std::set<string>> keys;
    auto j=J::parse(raw,[&](int depth,J::parse_event_t event,J& item){
        if(depth>24) throw std::invalid_argument("evidence nesting limit");
        if(event==J::parse_event_t::object_start)keys.emplace_back();
        if(event==J::parse_event_t::object_end)keys.pop_back();
        if(event==J::parse_event_t::key && !keys.back().insert(item.get<string>()).second)
            throw std::invalid_argument("duplicate evidence manifest key");
        return true;
    });
    if(verified) *verified=sha256(raw);
    return j;
}
Signature singleton(const Key& k,const string& kind) {return {kind,"-",k.testcase,k.seed};}
Task uncertain_task(const Key& k,const string& status,string why) {
    const bool notRun=status=="QUEUED" || status=="CANCELLED" || status=="STARTED" || status=="STOPPED";
    return {notRun?State::NotRun:State::Unverified,singleton(k,notRun?"NOT_RUN":"UNVERIFIED"),status,std::move(why)};
}
Signature cause(const Key& k,const audit::Result& r,const judge::Outcome& out) {
    // E03 records exact physical sampling beat when collected. Do not guess a
    // relative latency from absolute simulation tick or transaction number.
    if (r.events.complete() && r.events.first && !out.sources.empty()) {
        const auto& e=*r.events.first;
        const auto& first=out.sources.front();
        const bool agreesWithLegacy=!r.first ||
            (r.first->kind==e.result && r.first->channel==e.channel && r.first->field==e.field);
        if(agreesWithLegacy && (first.kind==e.kind || first.kind==e.result) && !e.channel.empty() && !e.field.empty())
            return {first.source+":"+e.kind+":"+e.result,e.channel,e.field,(e.beat?"beat:"+std::to_string(*e.beat):"unspecified")+
                    (e.domain.empty()?"":"/domain:"+e.domain)};
    }
    if (r.first && !out.sources.empty() &&
        (out.sources.front().kind==r.first->kind))
        return {r.first->kind,r.first->channel,r.first->field,"unspecified"};
    return singleton(k,"FAIL");
}
// GNU make exports normal recursive command variables as
// MAKEFLAGS=" -- VAR=value LIST=a\\ b". Parse just that restricted shape,
// allowing no command/script evaluation, make variable expansion or ambiguous
// quoting. Unknown options are deliberately unverified, not a run error.
std::optional<std::vector<string>> recursive_words(std::string_view raw) {
    if(raw.size()>65536) return {};
    std::vector<string> words;
    string token;
    for(size_t i=0;i<raw.size();++i) {
        const char c=raw[i];
        if(c=='\\') {
            if(i+1==raw.size() || raw[i+1]!=' ') return {};
            token+=' ';++i;
        } else if(c==' ' || c=='\t') {
            if(!token.empty()) {words.push_back(std::move(token));token.clear();}
        } else {
            if(c<'!' || c==127) return {};
            token+=c;
        }
    }
    if(!token.empty())words.push_back(std::move(token));
    return words;
}
bool printing_flag(std::string_view word) {
    return word=="w" || word=="-w" || word=="--print-directory" || word=="--no-print-directory";
}
string environment_value(const char* key) {
    if(const auto* value=std::getenv(key))return value;
    return {};
}
string joined_words(const std::vector<string>& words) {
    string joined;
    for(const auto& word:words){if(!joined.empty())joined+=' ';joined+=word;}
    return joined;
}
// Nonempty only for a fully checked ordinary recursive request. Stock recipe
// uses its own Makefile and explicit command variables. Never trust external
// makefile injection, -e/-n/-i, substitutions or unrecognized overrides.
std::optional<bool> recursive_request(const std::map<string,string>& expected) {
    for(const auto* k:{"MAKEFILES","GNUMAKEFLAGS"})
        if(!environment_value(k).empty())return {};
    const auto overrides=environment_value("MAKEOVERRIDES");
    if(!overrides.empty() && overrides!="${-*-command-variables-*-}")return {};
    const auto mf=recursive_words(environment_value("MFLAGS"));
    if(!mf)return {};
    auto printing=mf->begin();
    // GNU Make 3.82 (stock EL7) exports the harmless legacy spelling
    // MFLAGS="- --no-print-directory". Accept its leading formatting
    // sentinel only when followed by the exact allowed printing flags.
    if(printing!=mf->end()&&*printing=="-"){
        ++printing;
        if(printing==mf->end())return {};
    }
    if(!std::all_of(printing,mf->end(),printing_flag))return {};
    const auto flags=recursive_words(environment_value("MAKEFLAGS"));
    if(!flags)return {};
    // Old Make without any options can also export just "VAR=value ..."
    // rather than the modern "-- VAR=value ..." delimiter. Require the
    // canonical recursive marker/level and empty MFLAGS, then verify every
    // argument against the same explicit whitelist and inherited value.
    const auto level=environment_value("MAKELEVEL");
    const bool legacy_bare=!flags->empty() && flags->front().find('=')!=string::npos &&
        overrides=="${-*-command-variables-*-}" && mf->empty() &&
        !level.empty() && level.find_first_not_of("0123456789")==string::npos &&
        level.find_first_not_of('0')!=string::npos;
    bool assignments=legacy_bare,skip=false;
    std::set<string> seen;
    for(const auto& word:*flags) {
        if(!assignments && word=="--"){assignments=true;continue;}
        if(!assignments) {if(!printing_flag(word))return {};continue;}
        const auto at=word.find('=');
        if(at==string::npos)return {};
        const auto name=word.substr(0,at),value=word.substr(at+1);
        if(!seen.insert(name).second)return {};
        if(name=="SKIP_COMP"){
            if(value!="1")return {};
            skip=true;continue;
        }
        auto known=expected.find(name);
        if(known==expected.end() || value!=known->second)return {};
        // When exported by GNU make, any independently inherited copy must
        // agree as well. (The direct CLI need not define these variables.)
        if(const auto* inherited=std::getenv(name.c_str());(inherited && value!=inherited)||(!inherited&&legacy_bare))return {};
    }
    if(!overrides.empty() && !assignments)return {};
    if(const auto* inherited=std::getenv("SKIP_COMP"); inherited && *inherited &&
       (!skip || string(inherited)!="1")) return {};
    // Recognize SKIP_COMP only as the canonical Studio recursion's explicit,
    // checked warm reuse request. Do not trust a direct environment override.
    if(skip && (!assignments || environment_value("SKIP_COMP")!="1" ||
       environment_value("SVUT_TRIAGE_CONTEXT").empty())) return {};
    return skip;
}
bool verified_cached_compile(const fs::path& sim,const string& wave,const string& cov) {
    // Do not run make -n here; even that can evaluate makefile functions.
    // Reconstruct the exact allowed stock compile command, not its generic
    // source-only fingerprint. Complex/untracked shell expansions fail closed.
    svut::sim::Args args{"uvs","-sv","-top","tb_top","-timescale","1ns/1ps",
        "-filelist","../rtl/rtl.f","-filelist","../tb/tb.f"};
    std::istringstream defines(environment_value("DEFINES"));
    for(string d;defines>>d;) {
        if(d.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_+=.,:-")!=d.npos) return false;
        args.push_back("-define");args.push_back(d);
    }
    args.insert(args.end(),{"-logfile","log/comp.log"});
    if(wave=="1")args.insert(args.end(),{"-ddb","-usdbon"});
    if(cov=="1")args.insert(args.end(),{"-cov","stmt,cond,tgl,fsm,assert,group","-covdir","cov/uvs.cdb"});
    const auto fingerprint=svut::sim::fingerprint(sim,args);
    const auto binary=svut::sim::executable_id(sim/"uvsim");
    if(!svut::sim::native_cache_matches(sim,fingerprint,binary))return false;
    if(cov=="1" && (!fs::exists(sim/"cov"/"uvs.cdb") || !fs::exists(sim/"cov"/".comp_base.cdb")))return false;
    if(wave=="1") {
        bool db=false;
        for(const auto& entry:fs::directory_iterator(sim))
            if(entry.path().extension()==".db" || entry.path().extension()==".ddb"){db=true;break;}
        if(!db)return false;
    }
    return true;
}
}

std::optional<RunBinding> prepare_binding(const fs::path& requested,const string& run,
    const string& make,const string& transactions,const string& wave,const string& cov,const string& jobs,
    const std::vector<string>& cases,const std::vector<string>& seeds,bool finishing) try {
    if(!id(run) || !uint32_text(transactions,true) || cases.empty() || seeds.empty() ||
       (wave!="0" && wave!="1") || (cov!="0" && cov!="1")) return {};
    const auto sim=fs::canonical(fs::current_path()),root=sim.parent_path();
    const auto folder=root/"sim"/"log"/("run-"+run);
    // Narrow opt-in: only an actual generated project's isolated native UUID.
    if(sim!=root/"sim" || fs::absolute(requested).lexically_normal()!=folder ||
       !directory(root/"sim") || !directory(root/"sim"/"log") || !directory(folder) ||
       (!finishing && fs::exists(fs::symlink_status(folder/"triage_run.json")))) return {};
    const auto statePath=root/".ut-state.json",makePath=sim/"Makefile";
    string stateDigest;
    const auto meta=load_proof(statePath,16*1024*1024,&stateDigest);
    if(!regular(makePath) || fs::symlink_status(sim/"GNUmakefile").type()!=fs::file_type::not_found
#ifndef _WIN32
       || fs::symlink_status(sim/"makefile").type()!=fs::file_type::not_found
#endif
        ) return {};
    std::ifstream recipe(makePath,std::ios::binary);
    string bytes{std::istreambuf_iterator<char>(recipe),{}};
    const auto canonical=fs::is_regular_file(root/ir::filename)?ir::load(root):ir::Json::object();
    const bool f09=canonical.contains("extensions")&&dpi_model::enabled(canonical);
    string modelInput;
    if(f09){dpi_model::verify_files(canonical);modelInput=dpi_model::identity(canonical).dump();
        if(const auto* flags=std::getenv("F09_DPI_LINK_FLAGS");flags&&*flags)return {};
    }
    if(recipe.bad() || bytes!=builtin_makefile(meta.at("dut").at("module").get<string>(),f09)) return {};
    const auto makeDigest=sha256(bytes);
    auto command=sv::path_from_utf8(make);
#ifdef _WIN32
    const char separator=';';
    if(!command.has_extension())command+=".exe";
#else
    const char separator=':';
#endif
    string makeTool;
    if(command.has_parent_path()) makeTool=svut::sim::executable_id(sim/command);
    else {
        const auto* search=std::getenv("PATH");
        std::istringstream paths(search?search:"");
        for(string path;std::getline(paths,path,separator);) {
            makeTool=svut::sim::executable_id(sim/sv::path_from_utf8(path)/command);
            if(!makeTool.empty()) break;
        }
    }
    svut::sim::Args inputsArgs={"uvs","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f"};
    if(f09)inputsArgs.push_back("svut_dpi_bridge.cpp");
    const auto inputs=svut::sim::reproduction_fingerprint(sim,inputsArgs);
    if(makeTool.empty() || inputs.empty()) return {};
    const auto sourceFingerprint=sha256(inputs+makeTool+modelInput);
    J actualOptions=J::object();
    for(const auto* k:{"DEFINES","VERBOSITY","EXTRA_ARGS","WAVE","COV","VERDI_HOME","LD_LIBRARY_PATH","INC_DIRS"})
        if(const auto* v=std::getenv(k)) actualOptions[k]=v;
    const auto actualDigest=sha256(actualOptions.dump());
    string mode="normal", options=actualDigest;
    if(const auto* env=std::getenv("MODE");env && *env)mode=env;
    // Studio contributes its actual frozen R03 launch snapshot. Recheck
    // the source graph in the real worker before binding. Effective child
    // environment has a separate digest; Make may export transformed values.
    const auto key=sha256(generic_utf8(root));
    if(const auto* launch=std::getenv("SVUT_TRIAGE_CONTEXT");launch && *launch) {
        const auto supplied=J::parse(launch);
        if(supplied.at("run_id")!=run || supplied.at("project")!=key ||
           supplied.at("revision")!=stateDigest || supplied.at("build_inputs")!=sourceFingerprint ||
           supplied.at("rules_and_make")!=makeDigest || supplied.at("transactions")!=transactions)
            return {};
        const auto profile=text(supplied,"profile",32);
        if(!profile_ok(profile) || profile.substr(profile.find('/')+1)!=wave+"/"+cov) return {};
        mode=profile.substr(0,profile.find('/'));
        options=text(supplied,"model_and_options",64);
        if(!digest(options)) return {};
    }
    const auto profile=mode+"/"+wave+"/"+cov;
    const std::map<string,string> recursion{{"MODE",mode},{"TXN_NUM",transactions},
        {"REGRESS_TCS",joined_words(cases)},{"REGRESS_SEEDS",joined_words(seeds)},
        {"REGRESS_WAVE",wave},{"REGRESS_COV",cov},{"REGRESS_JOBS",jobs},
        {"LOG_DIR","log/run-"+run},{"WAVE_DIR","wave/run-"+run}};
    const auto skip=recursive_request(recursion);
    if(!skip || (*skip && !verified_cached_compile(sim,wave,cov)))return {};
    if(!profile_ok(profile) || cases.size()>10000 || seeds.size()>10000 || cases.size()*seeds.size()>10000) return {};
    J context={{"project",key},{"revision",stateDigest},{"build_inputs",sourceFingerprint},
        {"rules_and_make",makeDigest},{"model_and_options",options},{"profile",profile},
        {"transactions",transactions},{"effective_options",actualDigest}};
    judge::Context auxiliaryContext;judge::bind_project(auxiliaryContext,root);
    if(auto frozen=judge::auxiliary_scope(auxiliaryContext);!frozen.empty())context["auxiliary_scope"]=std::move(frozen);
    J pairs=J::array();
    for(const auto& tc:cases)for(const auto& seed:seeds){
        if(!case_name(tc)||!uint32_text(seed))return {};
        pairs.push_back({{"case",tc},{"seed",seed}});
    }
    J manifest={{"schema","svut.triage.run.v1"},{"run_id",run},{"context",context},{"pairs",pairs}};
    const auto serialized=manifest.dump();
    if(serialized.size()>16*1024*1024) return {};
    return RunBinding{std::move(manifest),sha256(serialized+"\n"),mode,folder};
}catch(const std::exception&) {return {};}

void install_binding(const RunBinding& binding) {
    // Private exclusively created stage directory; no following an existing
    // stage/output symlink and no replacement of prior run evidence.
    const auto stage=binding.directory/".triage-stage";
    if(!fs::create_directory(stage)) throw std::runtime_error("cannot reserve production manifest stage");
    try {
        const auto tmp=stage/"manifest.json",dest=binding.directory/"triage_run.json";
        std::ofstream file(tmp,std::ios::binary);
        file<<binding.manifest.dump()<<'\n';file.close();
        if(!file)throw std::runtime_error("cannot write production manifest");
#ifdef _WIN32
        if(!MoveFileW(tmp.c_str(),dest.c_str()))throw std::runtime_error("cannot atomically install production manifest");
#else
        fs::create_hard_link(tmp,dest);fs::remove(tmp);
#endif
        fs::remove(stage);
    }catch(...){std::error_code ec;fs::remove(stage/"manifest.json",ec);fs::remove(stage,ec);throw;}
}

Index inspect_history(const fs::path& project,const J& history) {
    Index index;
    const auto root=fs::canonical(project);
    if(history.at("version")!=2 || history.at("kind")!="regression" || history.at("target")!="regress")
        throw std::invalid_argument("production triage requires a version 2 regression manifest");
    const auto projectKey=text(history,"projectKey",64);
    if(!directory(root) || projectKey!=sha256(generic_utf8(root))) throw std::invalid_argument("manifest belongs to a different project");
    index.run=text(history,"runId",36);
    if(!id(index.run)) throw std::invalid_argument("invalid historical run identity");
    const auto dir=text(history,"logSubdirectory",80);
    if(!dir.empty() && dir!="run-"+index.run) throw std::invalid_argument("invalid scoped evidence directory");
    index.transactions=text(history,"transactions",32);
    index.parameters=text(history,"sourceRevision",64);
    index.profile=text(history,"sourceProfile",32);
    const auto inputs=text(history,"sourceFingerprint",64),make=text(history,"sourceMake",64),options=text(history,"sourceOptions",64);
    index.verified_context=digest(index.parameters)&&digest(inputs)&&digest(make)&&digest(options)&&
                           profile_ok(index.profile)&&uint32_text(index.transactions,true)&&
                           text(history,"sourceProblem",512).empty()&&history.at("collected")==true;
    index.context={{"project",projectKey},{"revision",index.parameters},{"build_inputs",inputs},
                   {"rules_and_make",make},{"model_and_options",options},{"profile",index.profile},
                   {"transactions",index.transactions}};
    const auto& pairs=history.at("pairs");
    if(!pairs.is_array() || pairs.empty() || pairs.size()>10000 || history.at("total")!=pairs.size())
        throw std::invalid_argument("inconsistent regression manifest task count");
    const auto logs=root/"sim"/"log"/dir;
    const bool safe=dir=="run-"+index.run && directory(root/"sim") && directory(root/"sim"/"log") && directory(logs);
    const auto& proof=history.at("logFingerprints");
    if(!proof.is_object()) throw std::invalid_argument("invalid log fingerprint map");
    string runManifestDigest;
    std::optional<judge::ParentManifestSnapshot> parentSnapshot;
    try {
        if(!safe || !index.verified_context) throw std::invalid_argument("unverified historical context");
        const auto runManifest=load_proof(logs/"triage_run.json",16*1024*1024,&runManifestDigest);
        if(runManifest.at("schema")!="svut.triage.run.v1" || runManifest.at("run_id")!=index.run)
            throw std::invalid_argument("mismatched production run context");
        const auto& actual=runManifest.at("context");
        for(const auto& item:index.context.items())
            if(actual.at(item.key())!=item.value())throw std::invalid_argument("historical context differs from production manifest");
        if(!digest(text(actual,"effective_options",64)))throw std::invalid_argument("missing effective options");
        index.context["effective_options"]=actual.at("effective_options");
        J actualPairs=J::array();
        for(const auto& row:pairs) actualPairs.push_back({{"case",row.at("testcase")},{"seed",row.at("seed")}});
        if(runManifest.at("pairs")!=actualPairs) throw std::invalid_argument("historical task set differs from production manifest");
        judge::ParentManifestSnapshot snap;
        snap.digest=runManifestDigest;
        snap.run_id=index.run;
        snap.has_auxiliary_scope=actual.contains("auxiliary_scope");
        if(snap.has_auxiliary_scope)
            judge::read_auxiliary_scope(snap.required_auxiliary,actual.at("auxiliary_scope"));
        parentSnapshot=std::move(snap);
    }catch(const std::exception&) {index.verified_context=false;runManifestDigest.clear();parentSnapshot.reset();}
    const auto site=formal_authority::load_site();
    bool observedFull=false;
    for(const auto& row:pairs) {
        Key k{text(row,"testcase",256),text(row,"seed",20000)};
        const auto status=text(row,"status",32);
        if(!case_name(k.testcase) || !uint32_text(k.seed))
            throw std::invalid_argument("invalid registered testcase or 32-bit seed");
        Task task=uncertain_task(k,status,"original judgment or matched log proof unavailable");
        const auto tag=k.testcase+"_"+k.seed;
        const auto log=logs/("sim_"+tag+".log");
        auto hash=proof.find(dir+"/sim_"+tag+".log");
        if(index.verified_context && safe && parentSnapshot && hash!=proof.end() && hash->is_string() &&
           digest(hash->get_ref<const string&>()) && row.contains("judgment") && regular(log)) {
            try {
                // Verify the actual native per-task sidecar and the exact
                // captured raw digest independently of the saved history JSON.
                // Even V1 logs require a captured native parent identity in
                // the production archive. An unbound legacy/same-named proof
                // cannot be imported as this task's verified result.
                const auto sidecar=logs/("judgment_"+tag+".json");
                string sidecarDigest;
                const auto captured=load_proof(sidecar,8*1024*1024,&sidecarDigest);
                if(captured.at("expected_event_run")!=index.run ||
                   captured.at("raw_sha256")!=*hash || captured.at("run_manifest_sha256")!=runManifestDigest ||
                   captured.at("testcase")!=k.testcase || captured.at("seed")!=k.seed)
                    throw std::runtime_error("sidecar identity differs");
                string checked;
                audit::Result audited;
                auto outcome=judge::read_task(logs,k.testcase,k.seed,index.run,&checked,&*parentSnapshot,&audited,&site);
                // The archived claim may legitimately differ from the current
                // authorization (e.g. old FULL now LIMITED). Match the exact
                // original sidecar and its revalidated declaration instead
                // of treating a downgrade as evidence corruption. A claimed
                // manual smoke mode without its real required marker is not
                // an eligible diagnostic replay either.
                const bool smoke=captured.value("smoke",false)||outcome.context.smoke||audited.lightweight_backend||
                    captured.value("qualification_basis",string{})=="SMOKE requires actual complete lightweight backend and obligation receipts";
                if(checked!=hash->get<string>() || checked.empty() ||
                   captured.at("original_result")!=row.at("judgment") ||
                   J::parse(outcome.original_json())!=row.at("judgment") || !outcome.context.reasons.empty() || smoke ||
                   (outcome.context.qualification!="FULL"&&outcome.context.qualification!="LIMITED"))
                    throw std::runtime_error("task evidence or execution context differs");
                if(!regular(log) || sha256_file(log)!=checked || !regular(sidecar) || sha256_file(sidecar)!=sidecarDigest)
                    throw std::runtime_error("log or sidecar changed during triage");
                const bool full=outcome.context.qualification=="FULL";
                const bool positive=outcome.formal_pass() && status=="PASS";
                const bool fullFailure=full&&(outcome.audit=="FAIL" || (outcome.audit=="COMPLETE" &&
                    outcome.context.execution==judge::Execution::Failed)) &&
                    (status=="FAIL" || status=="ERROR" || status=="TIMEOUT");
                const auto measured=[](const auto& field){return field.required>0&&field.checked>0;};
                // LIMITED is a diagnostic failure only, not a formal result.
                // In particular do not retry unchecked normal runs, smoke,
                // a tool/timeout failure, naked failure markers or a custom
                // pattern with no measured audit failure.
                const bool diagnosticFailure=!full&&outcome.audit=="FAIL"&&audited.verdict=="FAIL"&&
                    outcome.context.execution==judge::Execution::Success&&status=="FAIL"&&
                    (std::any_of(audited.fields.cbegin(),audited.fields.cend(),measured)||
                     std::any_of(audited.obligations.cbegin(),audited.obligations.cend(),measured));
                if(positive) {observedFull=true;task={State::Passed,{},status,{}};}
                else if((fullFailure||diagnosticFailure)&&outcome.status()==status) {
                    observedFull|=full;
                    task={State::Failed,cause(k,audited,outcome),status,{},
                        outcome.context.qualification,checked,sidecarDigest,runManifestDigest};
                }else task=uncertain_task(k,status,"task is not a verified formal outcome or measured diagnostic failure");
            }catch(const std::exception&) {task=uncertain_task(k,status,"task evidence missing, changed or conflicting");}
        }
        if(!index.tasks.emplace(k,std::move(task)).second)
            throw std::invalid_argument("duplicate raw testcase/seed in manifest");
    }
    // Detect mid-pass replacement or modification of the shared parent manifest.
    if(index.verified_context && parentSnapshot) {
        bool manifestStable=false;
        try {
            manifestStable=regular(logs/"triage_run.json") && sha256_file(logs/"triage_run.json")==runManifestDigest;
        } catch(const std::exception&) { manifestStable=false; }
        if(!manifestStable||(observedFull&&!formal_authority::still_current(site))) {
            index.verified_context=false;
            for(auto& [k,t]:index.tasks)
                t=uncertain_task(k,t.original_status,manifestStable?"protected site authority changed during triage":
                                 "parent run manifest changed during triage");
        }
    }
    return index;
}
Index load_history(const fs::path& project,const fs::path& history) {
    return inspect_history(project,load_proof(history,16*1024*1024));
}
} // namespace svut::triage
