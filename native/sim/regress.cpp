#include "sim/sim.hpp"
#include "sim/judge.hpp"
#include "sim/triage.hpp"
#include "core/sv_text.hpp"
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

namespace svut::sim {
namespace {
bool number(const string& s) { return !s.empty() && s.find_first_not_of("0123456789")==string::npos; }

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

judge::Context context_for(const fs::path& log,int rc,const string& pattern,
               const std::optional<std::vector<string>>& failLiterals,judge::Context ctx,string& digest) {
    ctx.execution=rc?judge::Execution::Failed:judge::Execution::Success;
    // Built-in failures come solely from the shared auditor. A user-defined
    // pattern may add a failure, but cannot manufacture a PASS.
    auto raw=judge::read_log(log);
    digest=raw.digest;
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
    const auto binding=svut::triage::prepare_binding(dir,eventRunId,a[1],a[9],a[7],a[8],a[4],cases,seeds);
    const auto path=dir/"regress_summary.log", temp=dir/"regress_summary.tmp";
    const string header="  DUT: "+a[3]+" | UVS 回归开始 (WAVE="+a[7]+", COV="+a[8]+
                        ", JOBS="+a[4]+", TASKS="+std::to_string(total)+")\n";
    std::ofstream progress(path,std::ios::binary);
    if (!progress) throw std::runtime_error("Cannot open regression summary");
    progress<<header<<std::flush;
    std::cout<<header<<std::flush;
    Args results(total);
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
                string reviewedDigest;
                auto context=context_for(log,rc,a[10],failLiterals,requestContext,reviewedDigest);
                context.expected_event_run=eventRunId;
                context.expected_event_task=tag;
                if(binding) context.run_manifest_digest=binding->digest;
                results[i]=judge::capture_task(dir,tc,seed,std::move(context),reviewedDigest).status();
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
    if(binding) {
        const auto finalBinding=svut::triage::prepare_binding(dir,eventRunId,a[1],a[9],a[7],a[8],a[4],cases,seeds,true);
        if(finalBinding && finalBinding->digest==binding->digest) {
            try {svut::triage::install_binding(*binding);}
            catch(const std::exception&) {std::cerr<<"[SVUT_TRIAGE] production context could not be installed; historical comparison unverified\n";}
        } else std::cerr<<"[SVUT_TRIAGE] source identity changed; historical comparison unverified\n";
    }
    progress.close();
    const size_t passed=std::count(results.begin(),results.end(),"PASS");
    const size_t smokepassed=std::count(results.begin(),results.end(),"SMOKE_PASS");
    const size_t unchecked=std::count(results.begin(),results.end(),"UNCHECKED");
    const size_t failed=std::count(results.begin(),results.end(),"FAIL");
    const size_t errored=std::count(results.begin(),results.end(),"ERROR");
    const size_t timedout=std::count(results.begin(),results.end(),"TIMEOUT");
    const size_t other=total-passed-smokepassed-unchecked-failed-errored-timedout;
    const string footer=(smokepassed==0 && unchecked==0)
        ? ("  回归汇总: Total="+std::to_string(total)+
           ", PASS="+std::to_string(passed)+
           ", FAIL="+std::to_string(total-passed)+"\n")
        : ("  回归汇总: Total="+std::to_string(total)+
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
    const bool ok=requestContext.smoke ? (passed+smokepassed==total) : (passed==total);
    return ok?0:1;
}
} // namespace svut::sim
