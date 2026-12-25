#include "sim/sim.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <array>
#include <atomic>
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
    out.emplace_back("SIMULATION FAIL");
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

string verdict(const fs::path& log,int rc,const string& pattern,
               const std::optional<std::vector<string>>& failLiterals) {
    std::ifstream input;
    std::array<char,64*1024> ioBuf;
    input.rdbuf()->pubsetbuf(ioBuf.data(),ioBuf.size());
    input.open(log,std::ios::binary);
    if (!input) return "ERROR";
    int passed=0;
    bool unchecked=false;
    bool matchedFail=false;
    constexpr std::string_view pass="[TB_TOP] SIMULATION PASS ";
    for (string line;std::getline(input,line);) {
        if (line.find("WATCHDOG TIMEOUT")!=string::npos || line.find("DRAIN TIMEOUT")!=string::npos)
            return "TIMEOUT";
        if (line.find("BYPASS_SCB UNCHECKED")!=string::npos) unchecked=true;
        auto i=line.find(pass);
        if (i!=string::npos) {
            const auto bar=line.find('|',i+pass.size());
            if (bar!=string::npos && line.find_first_not_of(' ',i+pass.size())==bar) ++passed;
        }
        if (failLiterals && !matchedFail) {
            for (const auto& tok:*failLiterals) {
                if (line.find(tok)!=string::npos) { matchedFail=true; break; }
            }
        }
    }
    if (input.bad()) return "ERROR";
    if (failLiterals) {
        if (matchedFail) return "FAIL";
        if (rc) return "ERROR";
        if (unchecked) return "UNCHECKED";
        return passed==1?"PASS":"ERROR";
    }
    // FAIL_PATTERN is an extended grep expression, including POSIX classes.
    const int failed=execute({"grep","-Eq","--",pattern+"|SIMULATION FAIL",sv::utf8(log)});
    if (failed==0) return "FAIL";
    if (failed!=1 || rc) return "ERROR";
    if (unchecked) return "UNCHECKED";
    return passed==1?"PASS":"ERROR";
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
    const auto jobs=std::stoul(a[4]);
    if (cases.size()>std::numeric_limits<size_t>::max()/seeds.size())
        throw std::invalid_argument("Too many regression tasks");
    const size_t total=cases.size()*seeds.size();
    const auto requested=std::getenv("SVUT_RUN_EVENTS");
    const string runId=requested?requested:"";
    const bool events=runId.size()==36 && std::all_of(runId.begin(),runId.end(),[](char c){
        return (c>='0' && c<='9') || (c>='a' && c<='f') || c=='-';
    });
    fs::create_directories(dir);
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
                fs::remove(dir/("regress_"+tag+".bins"));
                Args simCmd{a[1],"--no-print-directory","sim","TC="+tc,"SEED="+seed,
                    "REGRESS_BINS=1","TXN_NUM="+a[9],"WAVE="+a[7],"COV="+a[8],"LOG_DIR="+a[2]};
                if (const char* waveDir=std::getenv("SVUT_WAVE_DIR"); waveDir && *waveDir)
                    simCmd.push_back(string("WAVE_DIR=")+waveDir);
                int rc=execute(simCmd,jobs>1?&tail:nullptr);
                results[i]=verdict(log,rc,a[10],failLiterals);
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
    progress.close();
    const size_t passed=std::count(results.begin(),results.end(),"PASS");
    const string footer="  回归汇总: Total="+std::to_string(total)+", PASS="+std::to_string(passed)+
                        ", FAIL="+std::to_string(total-passed)+"\n";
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
    return passed==total?0:1;
}
} // namespace svut::sim
