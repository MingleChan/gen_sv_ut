#include "sim/sim.hpp"
#include "sim/judge.hpp"
#include "sim/regression_policy.hpp"
#include "sim/triage.hpp"
#include "core/sv_text.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "sim/cache_explain.hpp"
#include "sim/backend.hpp"
#include "sim/formal_authority.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <random>
#include <fstream>
#include <cstdlib>
#include <limits>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
extern char** environ;
#endif

namespace svut::sim {
namespace {
bool number(const string& s) { return !s.empty() && s.find_first_not_of("0123456789")==string::npos; }
// This runner is entered only by the dedicated native CLI executable.
// Normalize the strict default or explicitly selected v3 policy before creating any child
// process or worker thread. The GUI uses its own per-process environment;
// no process-global GUI environment or unrelated EDA inputs are changed.
RegressionPolicy selected_policy(const Args& args) {
    string option="strict";
    if(args.size()==13){
        if(args[11]!="--policy")throw std::invalid_argument("Expected --policy strict|allow-smoke");
        option=args[12];
    }else if(const auto* v=std::getenv("SVUT_REGRESS_POLICY");v&&*v)option=v;
    auto result=parse_regression_policy(option);
    if(!result)throw std::invalid_argument("Invalid regression policy; expected strict|allow-smoke");
    auto set=[](const char* key,const string& value){
#ifdef _WIN32
        if(_putenv_s(key,value.c_str())!=0 || !SetEnvironmentVariableA(key,value.c_str()))
#else
        if(::setenv(key,value.c_str(),1)!=0)
#endif
            throw std::runtime_error("Cannot establish explicit regression child environment");
    };
    // Allowing true smoke outcomes is NOT requesting that every child be
    // recorded as smoke. Only actual audited evidence marks a smoke task.
    set("SVUT_SMOKE","0");
    set("SVUT_REGRESS_POLICY",string(regression_policy_key(*result)));
    return *result;
}

// Parse simple ERE literal alternations such as "(\[FAIL\]|\[ERROR\]|TEST_FAIL|assert on)"
// into exact literal substrings so verdict() can scan in-process in one pass without
// forking grep. Any regex metacharacter falls back to grep -Eq for 100% POSIX parity.
std::optional<std::vector<string>> parseLiteralAlternation(std::string_view raw) {
    if (raw.empty()) return std::nullopt;
    if (raw.size()>=2 && raw.front()=='(' && raw.back()==')') {
        int depth=0;
        bool wrapsAll=true;
        for (size_t i=0;i+1<raw.size();++i) {
            if (raw[i]=='\\') { ++i; continue; }
            if (raw[i]=='(') ++depth;
            else if (raw[i]==')' && --depth==0) { wrapsAll=false; break; }
        }
        if (wrapsAll && depth==1) raw=raw.substr(1,raw.size()-2);
    }
    std::vector<string> out;
    string cur;
    for (size_t i=0;i<raw.size();++i) {
        const char c=raw[i];
        if (c=='\\') {
            if (i+1>=raw.size()) return std::nullopt;
            const char next=raw[++i];
            if (std::string_view("[]().+*?^$|\\/-").find(next)==std::string_view::npos)
                return std::nullopt;
            cur+=next;
        } else if (c=='|') {
            if (cur.empty()) return std::nullopt;
            out.push_back(std::move(cur));
            cur.clear();
        } else if (std::string_view("[]().+*?{}^$").find(c)!=std::string_view::npos) {
            return std::nullopt;
        } else {
            cur+=c;
        }
    }
    if (cur.empty()) return std::nullopt;
    out.push_back(std::move(cur));
    return out;
}

Args uniqueWords(const string& raw,bool numeric) {
    std::istringstream list(raw);
    Args items;
    std::set<string> seen;
    for (string word;list>>word;) {
        if (numeric ? !number(word) : !sv::alpha(word.front()) || !std::all_of(word.begin(),word.end(),sv::word))
            throw std::invalid_argument("Invalid testcase or seed: "+word);
        if (seen.insert(word).second) items.push_back(word);
    }
    if (items.empty()) throw std::invalid_argument("Empty case or seed list");
    return items;
}

// Actual enrollment material is observed once before the worker pool and
// re-observed before publishing qualified END records. A mutable Make/IR/
// receipt/user declaration alone is never an authorization. The fixed
// independent provider must approve *each* exact task's final binding.
struct AuthorityParent {
    string project,profile,tool,toolSha,version,inputSha,makeId,binaryId,environmentSha;
    Args compileArgv;
};
string actual_environment_digest(){
#ifdef _WIN32
    // Windows has no independent site provider in v3.
    return {};
#else
    std::map<string,string> material;
    for(char** e=environ;e&&*e;++e){
        string item(*e);const auto split=item.find('=');
        if(split==string::npos||split==0)return {};
        const auto key=item.substr(0,split);
        // These change only aggregate accounting, not simulation evidence
        // (the explicit v3 path has already normalized SVUT_SMOKE=0).
        if(key=="SVUT_REGRESS_POLICY")continue;
        if(!material.emplace(key,svut::sha256(item.substr(split+1))).second)return {};
    }
    // Hashes only; never persist environment secrets.
    return svut::sha256(nlohmann::json(material).dump());
#endif
}
std::optional<AuthorityParent> authority_parent(const std::optional<svut::triage::RunBinding>& bound,
        const Args& a)try{
    if(!bound)return {};
    const auto cwd=fs::canonical(fs::current_path()),project=cwd.parent_path();
    const auto& context=bound->manifest.at("context");
    if(context.at("project")!=svut::sha256(sv::utf8(project)) || cwd.filename()!="sim")return {};
    if(cwd!=project/"sim" || !fs::is_regular_file(project/ir::filename))return {};
    const auto receipt=cache_explanation(cwd);
    const auto decision=receipt.at("decision").get<string>();
    if(receipt.at("inspection_only")!=false||(decision!="HIT"&&decision!="REBUILT"))return {};
    const auto argv=receipt.at("observed_compile_argv").get<Args>();
    if(argv.empty()||sv::utf8(sv::path_from_utf8(argv.front()).filename())!="uvs")return {};
    const auto& current=receipt.at("current");
    if(current.at("schema")!="svut.cache.inputs.v1"||current.at("complete")!=true||
       !current.at("unproven").empty())return {};
    const auto key=current.at("key").get<string>();
    if(key!=svut::sha256(nlohmann::json{{"schema","svut.cache.inputs.v1"},{"inputs",current.at("inputs")}}.dump()))return {};
    const auto binary=receipt.at(decision=="HIT"?"current_binary_id":"published_binary_id").get<string>();
    if(!native_cache_material_matches(cwd,key,binary,argv))return {};
    const auto tool=fs::canonical(resolve_tool(cwd,argv.front()));
    const auto toolId=executable_id(tool);
    const auto make=fs::canonical(resolve_tool(cwd,a[1]));
    const auto makeId=executable_id(make);
    const auto toolDigest=svut::sha256_file(tool);
    if(toolId.empty()||makeId.empty()||current.at("inputs").at("tool").at("path")!=sv::utf8(tool)||
       current.at("inputs").at("tool").at("sha256")!=toolDigest)return {};
    const auto version=backend::observe_commercial_version(tool,"uvs");
    if(!version||executable_id(tool)!=toolId||executable_id(cwd/"uvsim")!=binary||
       executable_id(make)!=makeId)return {};
    const auto env=actual_environment_digest();
    if(env.empty())return {};
    nlohmann::json material={{"context",context},{"native_compile",current},
        {"observed_compile_argv",argv},{"compiled_binary",binary},
        {"canonical_ir_sha256",svut::sha256_file(project/ir::filename)},
        {"generator_state_sha256",svut::sha256_file(project/state_file)},
        {"makefile_sha256",svut::sha256_file(cwd/"Makefile")},{"actual_environment_sha256",env},
        {"commercial_tool_identity",toolId},{"observed_version",*version},{"make_identity",makeId}};
    AuthorityParent parent;
    parent.project=sv::utf8(project);parent.profile=context.at("profile").get<string>();
    parent.tool=sv::utf8(tool);parent.toolSha=toolDigest;parent.version=*version;
    parent.inputSha=svut::sha256(material.dump());parent.makeId=makeId;
    parent.binaryId=binary;parent.environmentSha=env;parent.compileArgv=argv;
    return parent;
}catch(const std::exception&){return {};}
std::optional<formal_authority::Binding> task_authority(const AuthorityParent& parent,const fs::path& log,
    const fs::path& dir,const string& run,const string& tc,const string& seed,
    const Args& actualMakeArgv,const string& digest,const judge::Context& ctx)try{
    if(ctx.execution!=judge::Execution::Success||ctx.custom_failure||!ctx.reasons.empty()||
       ctx.qualification!="FULL"||ctx.smoke||digest.empty()||tc=="all"||
       !fs::is_regular_file(fs::symlink_status(log)))return {};
    const auto actual=fs::canonical(log);
    if(actual.parent_path()!=fs::canonical(dir)||actual.filename()!=log.filename())return {};
    nlohmann::json invocation={{"actual_make_argv",actualMakeArgv},{"make_identity",parent.makeId},
        {"observed_compile_argv",parent.compileArgv},{"compiled_simulator_identity",parent.binaryId},
        {"actual_environment_sha256",parent.environmentSha}};
    return formal_authority::Binding{parent.project,sv::utf8(actual),run,tc,seed,
        "uvs",parent.version,parent.profile,parent.tool,parent.toolSha,
        svut::sha256(invocation.dump()),parent.inputSha,digest,judge::execution_key(ctx.execution)};
}catch(const std::exception&){return {};}

judge::Context context_for(const fs::path& log,int rc,const string& pattern,
               const std::optional<std::vector<string>>& failLiterals,judge::Context ctx,string& digest,
               bool& completeCandidate,bool& lightCandidate) {
    ctx.execution=rc?judge::Execution::Failed:judge::Execution::Success;
    // Built-in failures come solely from the shared auditor. A user-defined
    // pattern may add a failure, but cannot manufacture a PASS.
    auto raw=judge::read_log(log);
    digest=raw.digest;
    completeCandidate=raw.audit.verdict=="COMPLETE"&&!raw.audit.lightweight_backend;
    lightCandidate=raw.audit.verdict=="COMPLETE"&&raw.audit.lightweight_backend&&!raw.audit.obligations.empty();
    if (raw.audit.verdict=="FAIL" || raw.audit.verdict=="INVALID" || raw.digest.empty()) return ctx;
    if (failLiterals) {
        std::ifstream input(log,std::ios::binary);
        for (string line;std::getline(input,line);) {
            if (std::any_of(failLiterals->begin(),failLiterals->end(),[&](const auto& token){
                return line.find(token)!=string::npos;})) {ctx.custom_failure=true;break;}
        }
        if(input.bad()) ctx.execution=judge::Execution::ToolError;
    } else {
        const int failed=execute({"grep","-Eq","--",pattern,sv::utf8(log)});
        if(failed==0)ctx.custom_failure=true;
        else if(failed!=1)ctx.execution=judge::Execution::ToolError;
    }
    return ctx;
}
}

int regress(const Args& a) {
    const auto policy=selected_policy(a);
    const auto dir=sv::path_from_utf8(a[2]);
    if (!number(a[4]) || a[4].size()>2 || a[4][0]=='0' || std::stoi(a[4])>64)
        throw std::invalid_argument("REGRESS_JOBS must be 1..64");
    for (int i : {7,8}) if (a[i]!="1" && a[i]!="0") throw std::invalid_argument("Invalid wave/coverage switch");
    if (!number(a[9])) throw std::invalid_argument("Invalid TXN_NUM");
    const auto cases=uniqueWords(a[5],false), seeds=uniqueWords(a[6],true);
    const auto failLiterals=parseLiteralAlternation(a[10]);
    auto requestContext=judge::environment();
    if(fs::current_path().filename()=="sim")judge::bind_project(requestContext,fs::current_path().parent_path());
    const auto jobs=std::stoul(a[4]);
    if (cases.size()>std::numeric_limits<size_t>::max()/seeds.size())
        throw std::invalid_argument("Too many regression tasks");
    const size_t total=cases.size()*seeds.size();
    const auto requested=std::getenv("SVUT_RUN_EVENTS");
    const string runId=requested?requested:"";
    const bool events=runId.size()==36 && std::all_of(runId.begin(),runId.end(),[](char c){
        return (c>='0' && c<='9') || (c>='a' && c<='f') || c=='-';
    });
    // One actual parent run, independent of the number of child tasks or
    // scheduling order. The existing V1 live transport ID remains authoritative
    // when supplied by Studio. A standalone CLI run creates its own identity.
    const auto supplied=std::getenv("SVUT_EVENT_RUN");
    const string requestedEventRun=supplied?supplied:"";
    auto identityToken=[](const string& id) {
        return !id.empty() && id.size()<=128 && std::all_of(id.begin(),id.end(),[](char c) {
            return (c>='0' && c<='9') || (c>='a' && c<='z') ||
                   (c>='A' && c<='Z') || c=='-' || c=='_' || c=='.';
        });
    };
    if (!requestedEventRun.empty() && !identityToken(requestedEventRun))
        throw std::invalid_argument("Invalid SVUT_EVENT_RUN identity");
    if (events && !requestedEventRun.empty() && requestedEventRun!=runId)
        throw std::invalid_argument("Conflicting regression run identities");
    string eventRunId=events?runId:requestedEventRun;
    if (eventRunId.empty()) {
        std::random_device entropy;
        std::ostringstream id;
        id<<"run-"<<std::chrono::system_clock::now().time_since_epoch().count()
          <<'-'<<std::hex<<entropy()<<entropy();
        eventRunId=id.str();
    }
    fs::create_directories(dir);
    // A log directory may be reused by a standalone CLI. Do not let a
    // previous accepted policy receipt survive an interrupted new run.
    // Invalidate only this reserved file, never follow a link or remove a
    // directory. Any failure stops before output truncation or child launch.
    const auto policyReceipt=dir/"regress_policy.json";
    const auto oldReceipt=fs::symlink_status(policyReceipt);
    if(oldReceipt.type()!=fs::file_type::not_found){
        if((!fs::is_regular_file(oldReceipt)&&!fs::is_symlink(oldReceipt))||
           !fs::remove(policyReceipt)||fs::symlink_status(policyReceipt).type()!=fs::file_type::not_found)
            throw std::runtime_error("Cannot invalidate prior regression policy receipt");
    }
    const auto binding=svut::triage::prepare_binding(dir,eventRunId,a[1],a[9],a[7],a[8],a[4],cases,seeds);
    const auto site=formal_authority::load_site();
    const auto authority=(site.available()&&requestContext.qualification=="FULL"&&!requestContext.smoke&&requestContext.reasons.empty())?
        authority_parent(binding,a):std::optional<AuthorityParent>{};
    if(requestContext.qualification=="FULL"&&!requestContext.smoke) {
        if(!site.available())std::cout<<"[SVUT_AUTHORITY] Independent site qualification unavailable; raw audit does not grant FULL.\n"<<std::flush;
        else if(!authority)std::cout<<"[SVUT_AUTHORITY] Actual native compiler/executable/recipe/source binding incomplete; FULL is not established.\n"<<std::flush;
    }
    const auto path=dir/"regress_summary.log", temp=dir/"regress_summary.tmp";
    string header="  DUT: "+a[3]+" | UVS 回归开始 (WAVE="+a[7]+", COV="+a[8]+
                        ", JOBS="+a[4]+", TASKS="+std::to_string(total)+")\n";
    header+="  判定策略: "+string(regression_policy_key(policy))+
        "（逐任务原判与资格独立保留）\n";
    std::ofstream progress(path,std::ios::binary);
    if (!progress) throw std::runtime_error("Cannot open regression summary");
    progress<<header<<std::flush;
    std::cout<<header<<std::flush;
    Args results(total);
    struct Pending {judge::Context context;string rawDigest;std::optional<formal_authority::Binding> bound;};
    std::vector<std::optional<Pending>> deferred(total);
    std::atomic<size_t> next{0};
    std::mutex mutex;
    auto line=[&](size_t i){
        std::ostringstream out;
        out<<"  "<<std::left<<std::setw(24)<<cases[i/seeds.size()]<<" SEED="
           <<std::setw(10)<<seeds[i%seeds.size()]<<" : "<<results[i]<<'\n';
        return out.str();
    };
    auto worker=[&]{
        for (;;) {
            const auto i=next.fetch_add(1);
            if (i>=total) return;
            const auto& tc=cases[i/seeds.size()];
            const auto& seed=seeds[i%seeds.size()];
            const auto tag=tc+"_"+seed;
            if (events) {
                std::lock_guard<std::mutex> guard(mutex);
                std::cout<<"[SVUT_RUN_V1] "<<runId<<" START "<<tc<<" "<<seed<<'\n'<<std::flush;
            }
            string tail;
            try {
                const auto log=dir/("sim_"+tag+".log");
                fs::remove(log);
                fs::remove(dir/("judgment_"+tag+".json"));
                fs::remove(dir/("regress_"+tag+".bins"));
                Args simCmd{a[1],"--no-print-directory","sim","TC="+tc,"SEED="+seed,
                    "REGRESS_BINS=1","TXN_NUM="+a[9],"WAVE="+a[7],"COV="+a[8],"LOG_DIR="+a[2],
                    "E03_RUN_ID="+eventRunId};
                if(binding) simCmd.push_back("MODE="+binding->mode);
                if (const char* waveDir=std::getenv("SVUT_WAVE_DIR"); waveDir && *waveDir)
                    simCmd.push_back(string("WAVE_DIR=")+waveDir);
                int rc=execute(simCmd,jobs>1?&tail:nullptr);
                string reviewedDigest;bool candidateComplete=false,lightCandidate=false;
                auto context=context_for(log,rc,a[10],failLiterals,requestContext,reviewedDigest,candidateComplete,lightCandidate);
                context.expected_event_run=eventRunId;
                context.expected_event_task=tag;
                if(binding) context.run_manifest_digest=binding->digest;
                const auto candidate=(authority&&candidateComplete)?
                    task_authority(*authority,log,dir,eventRunId,tc,seed,simCmd,reviewedDigest,context):
                    std::optional<formal_authority::Binding>{};
                const bool authorizedCandidate=candidate&&formal_authority::authorize(*candidate,site).approved;
                const bool boundSmoke=binding&&lightCandidate&&!context.custom_failure&&
                    context.execution==judge::Execution::Success&&context.reasons.empty();
                if(authorizedCandidate||boundSmoke){
                    deferred[i]=Pending{std::move(context),reviewedDigest,authorizedCandidate?candidate:std::nullopt};
                    std::lock_guard<std::mutex> guard(mutex);
                    // A terminal positive requires the final parent binding.
                    // Both FULL candidates and scope-bound actual lightweight
                    // success stay pending until source identity is verified.
                    std::cout<<"[SVUT_REGRESS] "<<tag<<" executed; integrity verification pending\n"<<std::flush;
                    continue;
                }
                results[i]=judge::capture_task(dir,tc,seed,std::move(context),reviewedDigest,candidate,&site).status();
            } catch (const std::exception& e) {
                results[i]="ERROR";
                tail=e.what();
            }
            std::lock_guard<std::mutex> guard(mutex);
            if (!tail.empty() && results[i]=="ERROR") std::cerr<<"["<<tag<<"] "<<tail<<'\n';
            progress<<line(i)<<std::flush;
            if (events)
                std::cout<<"[SVUT_RUN_V1] "<<runId<<" END "<<tc<<" "<<seed<<" "<<results[i]<<'\n';
            std::cout<<line(i)<<std::flush;
        }
    };
    std::vector<std::thread> pool;
    try {
        for (size_t i=1;i<jobs && i<total;++i) pool.emplace_back(worker);
    } catch (...) {
        next.store(total);
        for (auto& thread : pool) thread.join();
        throw;
    }
    worker();
    for (auto& thread : pool) thread.join();
    const auto finalBinding=binding?svut::triage::prepare_binding(dir,eventRunId,a[1],a[9],a[7],a[8],a[4],cases,seeds,true):std::optional<svut::triage::RunBinding>{};
    const bool graphStillBound=binding&&finalBinding&&finalBinding->digest==binding->digest;
    bool manifestInstalled=false;
    string installedIdentity;
    const auto manifestPath=dir/"triage_run.json";
    if(graphStillBound) {
        try {
            svut::triage::install_binding(*binding);
            installedIdentity=svut::events::file_identity(svut::sv::utf8(manifestPath));
            manifestInstalled=true;
        }catch(const std::exception&) {std::cerr<<"[SVUT_TRIAGE] production context could not be installed; historical comparison unverified\n";}
    } else if(binding)std::cerr<<"[SVUT_TRIAGE] source identity changed; historical comparison unverified\n";
    const auto manifestCurrent=[&]()->bool{
        if(!manifestInstalled||!binding)return false;
        try{return fs::is_regular_file(fs::symlink_status(manifestPath))&&
            svut::events::file_identity(svut::sv::utf8(manifestPath))==installedIdentity&&svut::sha256_file(manifestPath)==binding->digest&&
            svut::events::file_identity(svut::sv::utf8(manifestPath))==installedIdentity;}
        catch(const std::exception&){return false;}
    };
    const bool pending=std::any_of(deferred.begin(),deferred.end(),[](const auto& item){return item.has_value();});
    if(pending)manifestInstalled=manifestCurrent();
    const bool pendingFormal=std::any_of(deferred.begin(),deferred.end(),[](const auto& item){return item&&item->bound.has_value();});
    const auto finalAuthority=(pendingFormal&&manifestInstalled)?authority_parent(finalBinding,a):std::optional<AuthorityParent>{};
    const bool materialCurrent=authority&&finalAuthority&&authority->inputSha==finalAuthority->inputSha;
    const bool approved=materialCurrent&&formal_authority::still_current(site);
    struct Unpublished {string digest;bool formal=false;};
    std::map<size_t,Unpublished> unpublishedProofs;
    auto captureDeferred=[&](size_t i,bool useAuthority){
        const auto& tc=cases[i/seeds.size()];const auto& seed=seeds[i%seeds.size()];
        auto& task=*deferred[i];auto context=task.context;
        if(!manifestInstalled){
            // Keep the actual raw audit outcome and explicit stale reason,
            // but do not claim a parent manifest that never became valid.
            context.run_manifest_digest.clear();
            context.reasons.push_back("required regression parent context not installed or changed");
        }
        if(task.bound&&!materialCurrent)context.reasons.push_back("inputs or native tool identity changed during regression");
        const auto candidate=useAuthority&&manifestInstalled?task.bound:std::nullopt;
        auto out=judge::capture_task(dir,tc,seed,std::move(context),task.rawDigest,candidate,candidate?&site:nullptr);
        results[i]=out.status();
        if(out.formal_pass()||out.smoke_pass())unpublishedProofs[i]={svut::sha256_file(dir/("judgment_"+tc+"_"+seed+".json")),out.formal_pass()};
    };
    for(size_t i=0;i<total;++i)if(deferred[i])try{
        captureDeferred(i,approved);
    }catch(const std::exception& e){results[i]="ERROR";std::cerr<<"[SVUT_REGRESS] final task proof failed: "<<e.what()<<'\n';}
    // Before announcing any positive, check the common parent once again.
    // A replaced/lost manifest revokes both smoke and formal candidates;
    // loss of independent site authority revokes formal candidates only.
    // Re-capture only our own unannounced positive proof, never user files.
    if(!unpublishedProofs.empty()){
        manifestInstalled=manifestCurrent();
        const bool hasFormal=std::any_of(unpublishedProofs.begin(),unpublishedProofs.end(),[](const auto& item){return item.second.formal;});
        const bool siteCurrent=!hasFormal||formal_authority::still_current(site);
        for(const auto& [i,proofData]:unpublishedProofs)if(!manifestInstalled||(proofData.formal&&!siteCurrent))try{
            const auto proof=dir/("judgment_"+cases[i/seeds.size()]+"_"+seeds[i%seeds.size()]+".json");
            if(!fs::is_regular_file(fs::symlink_status(proof))||svut::sha256_file(proof)!=proofData.digest)
                throw std::runtime_error("unannounced proof externally changed");
            if(!fs::remove(proof))throw std::runtime_error("could not invalidate unannounced proof");
            captureDeferred(i,false);
        }catch(const std::exception& e){results[i]="ERROR";std::cerr<<"[SVUT_REGRESS] parent/authority recheck: "<<e.what()<<'\n';}
    }
    for(size_t i=0;i<total;++i)if(deferred[i]){
        const auto& tc=cases[i/seeds.size()];const auto& seed=seeds[i%seeds.size()];
        progress<<line(i)<<std::flush;
        if(events)std::cout<<"[SVUT_RUN_V1] "<<runId<<" END "<<tc<<" "<<seed<<" "<<results[i]<<'\n';
        std::cout<<line(i)<<std::flush;
    }
    progress.close();
    const size_t passed=std::count(results.begin(),results.end(),"PASS");
    const size_t smokepassed=std::count(results.begin(),results.end(),"SMOKE_PASS");
    const size_t unchecked=std::count(results.begin(),results.end(),"UNCHECKED");
    const size_t failed=std::count(results.begin(),results.end(),"FAIL");
    const size_t errored=std::count(results.begin(),results.end(),"ERROR");
    const size_t timedout=std::count(results.begin(),results.end(),"TIMEOUT");
    const size_t other=total-passed-smokepassed-unchecked-failed-errored-timedout;
    const string footer=("  回归汇总: Total="+std::to_string(total)+
           ", PASS="+std::to_string(passed)+
           ", SMOKE_PASS="+std::to_string(smokepassed)+
           ", UNCHECKED="+std::to_string(unchecked)+
           ", FAIL="+std::to_string(failed)+
           ", ERROR="+std::to_string(errored+other)+
           ", TIMEOUT="+std::to_string(timedout)+"\n");
    // Keep the completion-order log intact until the full ordered log is ready.
    fs::remove(temp);
    std::ofstream final(temp,std::ios::binary);
    final<<header;
    for (size_t i=0;i<total;++i) final<<line(i);
    final<<footer;
    final.close();
    if (!final) throw std::runtime_error("Failed writing ordered summary");
    fs::rename(temp,path);
    std::cout<<footer<<"  报告路径: "<<sv::utf8(path)<<'\n';
    // Only explicitly requested smoke regressions may treat SMOKE_PASS as exit 0;
    // formal regressions must reject lower-qualification results.
    const bool ok=regression_policy_accepts(policy,total,passed,smokepassed);
    {
        // Machine-readable aggregate policy/result. The sidecars/HTML/raw
        // logs retain each original independent task judgment.
        nlohmann::json receipt={{"schema","svut.regression.policy.v1"},{"run_id",eventRunId},
            {"policy",string(regression_policy_key(policy))},{"accepted",ok},
            {"counts",{{"TOTAL",total},{"PASS",passed},{"SMOKE_PASS",smokepassed},
                       {"UNCHECKED",unchecked},{"FAIL",failed},{"ERROR",errored+other},{"TIMEOUT",timedout}}}};
        if(!cache_atomic_write(policyReceipt,receipt.dump(2)+"\n"))
            throw std::runtime_error("Failed writing regression policy receipt");
    }
    return ok?0:1;
}
} // namespace svut::sim
