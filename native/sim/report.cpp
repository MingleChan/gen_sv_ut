#include "sim/sim.hpp"
#include "sim/judge.hpp"
#include <algorithm>
#include "core/sv_text.hpp"
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <thread>
#include <tuple>
#include <vector>

namespace svut::sim {
namespace {
using Points=std::map<std::tuple<string,string,unsigned>,unsigned>;

inline bool isSpace(char c) { return c==' ' || c=='\t' || c=='\r' || c=='\n'; }
inline bool isWordCh(char c) {
    return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_';
}
inline bool isDigit(char c) { return c>='0' && c<='9'; }

inline std::string_view nextToken(std::string_view& s) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    size_t n=0;
    while (n<s.size() && !isSpace(s[n])) ++n;
    auto tok=s.substr(0,n);
    s.remove_prefix(n);
    return tok;
}

unsigned integer(std::string_view s,int base=10) {
    unsigned n;
    auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),n,base);
    if (ec!=std::errc{} || end!=s.data()+s.size()) throw std::invalid_argument("Invalid integer");
    return n;
}

bool parsePlanned(std::string_view line,unsigned& out) {
    const auto j=line.find("JOBS=");
    if (j==std::string_view::npos) return false;
    size_t p=j+5;
    if (p>=line.size() || !isDigit(line[p])) return false;
    while (p<line.size() && isDigit(line[p])) ++p;
    constexpr std::string_view mid=", TASKS=";
    if (line.substr(p,mid.size())!=mid) return false;
    p+=mid.size();
    const size_t start=p;
    while (p<line.size() && isDigit(line[p])) ++p;
    if (p==start || p>=line.size() || line[p]!=')') return false;
    out=integer(line.substr(start,p-start));
    return true;
}

bool parseTask(std::string_view line,string& tc,string& seed,string& status) {
    size_t p=0;
    while (p<line.size() && isSpace(line[p])) ++p;
    const size_t tcStart=p;
    while (p<line.size() && isWordCh(line[p])) ++p;
    if (p==tcStart) return false;
    const auto tcView=line.substr(tcStart,p-tcStart);
    const size_t sp1=p;
    while (p<line.size() && isSpace(line[p])) ++p;
    if (p==sp1 || line.substr(p,5)!="SEED=") return false;
    p+=5;
    const size_t seedStart=p;
    while (p<line.size() && isWordCh(line[p])) ++p;
    if (p==seedStart) return false;
    const auto seedView=line.substr(seedStart,p-seedStart);
    while (p<line.size() && isSpace(line[p])) ++p;
    if (p>=line.size() || line[p]!=':') return false;
    ++p;
    while (p<line.size() && isSpace(line[p])) ++p;
    const size_t stStart=p;
    while (p<line.size() && isWordCh(line[p])) ++p;
    if (p==stStart) return false;
    tc.assign(tcView);
    seed.assign(seedView);
    status.assign(line.substr(stStart,p-stStart));
    return true;
}

bool parseAllCount(std::string_view line,unsigned& out) {
    constexpr std::string_view prefix="[TEST_MGR] Running ALL ";
    constexpr std::string_view suffix=" registered testcases";
    const auto pos=line.find(prefix);
    if (pos==std::string_view::npos) return false;
    size_t p=pos+prefix.size(), start=p;
    while (p<line.size() && isDigit(line[p])) ++p;
    if (p==start || line.substr(p,suffix.size())!=suffix) return false;
    out=integer(line.substr(start,p-start));
    return true;
}

void appendPercentMeters(std::string_view line,string& bars) {
    for (size_t i=0;i<line.size();) {
        if (!isDigit(line[i]) && line[i]!='.') { ++i; continue; }
        const size_t start=i;
        while (i<line.size() && (isDigit(line[i]) || line[i]=='.')) ++i;
        if (i<line.size() && line[i]=='%') {
            const auto value=line.substr(start,i-start);
            if (!bars.empty()) bars+=' ';
            bars+="<meter max=\"100\" value=\"";
            bars+=value;
            bars+="\"></meter> ";
            bars+=value;
            bars+='%';
            ++i;
        }
    }
}

bool readWholeFile(const fs::path& path,string& out) {
    out.clear();
    std::error_code ec;
    if(!fs::is_regular_file(fs::symlink_status(path,ec)) || ec) return false;
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if (!file) return false;
    const auto pos=file.tellg();
    if (pos<0) return false;
    const auto sz=static_cast<size_t>(pos);
    if (sz==0) return true;
    out.resize(sz);
    file.seekg(0,std::ios::beg);
    file.read(out.data(),static_cast<std::streamsize>(sz));
    return !file.bad();
}

void merge(Points& dest,const Points& src) {
    if (src.empty() || (!dest.empty() && dest.size()!=src.size()))
        throw std::invalid_argument("Incomplete coverage");
    if (dest.empty()) { dest=src; return; }
    // Check every key before taking the union, so incompatible runs cannot
    // contribute a partial mask to the next run.
    for (const auto& [point,_] : src)
        if (!dest.contains(point)) throw std::invalid_argument("Incompatible coverage");
    for (const auto& [point,bits] : src) dest.at(point)|=bits;
}

Points bins(const fs::path& path,unsigned expected,string& buf) {
    if (!readWholeFile(path,buf)) throw std::invalid_argument("Missing blocks");
    std::string_view all(buf);
    size_t pos=0;
    auto nextLine=[&](std::string_view& out)->bool{
        if (pos>=all.size()) return false;
        const auto nl=all.find('\n',pos);
        if (nl==std::string_view::npos) {
            out=all.substr(pos);
            pos=all.size();
        } else {
            out=all.substr(pos,nl-pos);
            pos=nl+1;
        }
        if (!out.empty() && out.back()=='\r') out.remove_suffix(1);
        return true;
    };
    Points merged;
    unsigned blocks=0;
    std::string_view sv;
    while (nextLine(sv)) {
        const auto begin=nextToken(sv), count=nextToken(sv), extra=nextToken(sv);
        if (begin!="BEGIN" || count.empty() || !extra.empty())
            throw std::invalid_argument("Invalid block");
        Points points;
        bool in=false,out=false;
        const auto n=integer(count);
        for (unsigned i=0;i<n;++i) {
            std::string_view row;
            if (!nextLine(row)) throw std::invalid_argument("Missing points");
            const auto side=nextToken(row), label=nextToken(row), w=nextToken(row), hex=nextToken(row), tail=nextToken(row);
            if (side.empty() || label.empty() || w.empty() || hex.empty() || !tail.empty() || (side!="IN" && side!="OUT"))
                throw std::invalid_argument("Invalid point");
            const auto width=integer(w), mask=integer(hex,16);
            if (!width || width>8 || mask>=(1u<<width)) throw std::invalid_argument("Invalid mask");
            points[{string(side),string(label),width}]=mask;
            if (side=="IN") in=true; else out=true;
        }
        std::string_view endLine;
        if (!nextLine(endLine) || sv::trim(endLine)!="END" || !in || !out || points.size()!=n)
            throw std::invalid_argument("Incomplete block");
        merge(merged,points);
        ++blocks;
    }
    if (blocks!=expected) throw std::invalid_argument("Missing blocks");
    return merged;
}

string escape(std::string_view text) {
    string result;
    result.reserve(text.size());
    for (char c : text) switch (c) {
        case '<': result+="&lt;"; break;
        case '>': result+="&gt;"; break;
        case '&': result+="&amp;"; break;
        case '"': result+="&quot;"; break;
        case '\'': result+="&#x27;"; break;
        default: result+=c;
    }
    return result;
}

string score(const Points& points,const string& group) {
    double sum=0;
    unsigned n=0;
    for (const auto& [key,mask] : points) {
        if (!group.empty() && std::get<0>(key)!=group) continue;
        sum+=double(std::popcount(mask))/std::get<2>(key);
        ++n;
    }
    std::ostringstream text;
    text<<std::fixed<<std::setprecision(2)<<100*sum/n<<"%";
    return text.str();
}

std::string_view lineAround(std::string_view all,size_t pos) {
    const auto prevNl=all.rfind('\n',pos);
    const size_t start=(prevNl==std::string_view::npos)?0:prevNl+1;
    const auto nextNl=all.find('\n',pos);
    size_t end=(nextNl==std::string_view::npos)?all.size():nextNl;
    if (end>start && all[end-1]=='\r') --end;
    return all.substr(start,end-start);
}
}

void report(const fs::path& dir) {
    std::ifstream summary(dir/"regress_summary.log",std::ios::binary);
    if (!summary) throw std::runtime_error("Missing regression summary");
    struct TaskInput {
        string tc,seed,status;
    };
    std::vector<TaskInput> tasks;
    unsigned runs=0;
    {
        string tc,seed,status;
        for (string line;std::getline(summary,line);) {
            parsePlanned(line,runs);
            if (!parseTask(line,tc,seed,status)) continue;
            tasks.push_back({tc,seed,status});
        }
    }
    if (summary.bad()) throw std::runtime_error("Failed reading summary");
    const unsigned records=static_cast<unsigned>(tasks.size());
    std::map<std::pair<string,string>,size_t> repetitions,firstRow;
    for(size_t i=0;i<tasks.size();++i){
        const auto key=std::make_pair(tasks[i].tc,tasks[i].seed);
        ++repetitions[key];firstRow.emplace(key,i);
    }

    struct TaskResult {
        string name,reason,bars;
        Points points;
        bool pointsOk=false;
        judge::Outcome judgment;
    };
    std::vector<TaskResult> results(tasks.size());
    // One exact parent manifest and immutable protected site for the
    // entire report. Workers still scan independent tasks concurrently;
    // no repeated parent hashing/parsing or per-task registry reads.
    judge::TaskBatchReader batch(dir,{});

    auto processOne=[&](size_t idx,string& logData,string& binsData){
        const auto& t=tasks[idx];
        auto& out=results[idx];
        const string tag=t.tc+"_"+t.seed;
        out.name="sim_"+tag+".log";
        const auto key=std::make_pair(t.tc,t.seed);
        // Duplicate summary rows are not independent executions. Audit the
        // original only once; after the pool joins, copy the same rejected
        // judgment to its duplicate rows without inventing another claim.
        if(firstRow.at(key)==idx){
            out.judgment=batch.read(t.tc,t.seed);
            const auto invalidate=[&](const string& why){
                if(!out.judgment.archived_claim)out.judgment.archived_claim=nlohmann::json::parse(out.judgment.json());
                out.judgment.audit="INVALID";out.judgment.reason=why;
            };
            if(repetitions.at(key)!=1)invalidate("duplicate regression task identity; evidence is not independent");
            else if((out.judgment.formal_pass()&&t.status!="PASS")||
                    (out.judgment.smoke_pass()&&t.status!="SMOKE_PASS"))
                invalidate("conflicting regression summary and individual judgment");
        }
        unsigned expected=1;
        if (readWholeFile(dir/out.name,logData)) {
            const std::string_view all(logData);
            size_t earliest=std::string_view::npos;
            for (std::string_view error : {"[ERROR]","MISMATCH]","TIMEOUT","[FATAL]","SIMULATION FAIL"}) {
                const auto hit=all.find(error);
                if (hit<earliest) earliest=hit;
            }
            if (earliest!=std::string_view::npos) {
                const auto detail=sv::trim(lineAround(all,earliest));
                size_t end=0;
                for (int n=0;n<250 && end<detail.size();++n) {
                    ++end;
                    while (end<detail.size() && (detail[end]&0xc0)==0x80) ++end;
                }
                out.reason=escape(detail.substr(0,end));
            }
            for (size_t p=all.find("[TEST_MGR]");p!=std::string_view::npos;) {
                const auto ln=lineAround(all,p);
                parseAllCount(ln,expected);
                const auto nextLine=all.find('\n',p);
                p=(nextLine==std::string_view::npos)?std::string_view::npos:all.find("[TEST_MGR]",nextLine+1);
            }
            for (size_t p=all.find("[COVERAGE SUMMARY]");p!=std::string_view::npos;) {
                const auto ln=lineAround(all,p);
                appendPercentMeters(ln,out.bars);
                const auto nextLine=all.find('\n',p);
                p=(nextLine==std::string_view::npos)?std::string_view::npos:all.find("[COVERAGE SUMMARY]",nextLine+1);
            }
        }
        try {
            out.points=bins(dir/("regress_"+tag+".bins"),expected,binsData);
            out.pointsOk=true;
        } catch (const std::invalid_argument&) {
            out.pointsOk=false;
        }
    };

    const unsigned hw=std::max(1u,std::thread::hardware_concurrency());
    const size_t workers=(tasks.size()>=16 && hw>1)?std::min<size_t>({size_t(hw),size_t(8),tasks.size()}):1;
    if (workers==1) {
        string logData,binsData;
        logData.reserve(32*1024);
        binsData.reserve(4*1024);
        for (size_t i=0;i<tasks.size();++i) processOne(i,logData,binsData);
    } else {
        std::atomic<size_t> next{0};
        std::vector<std::thread> pool;
        pool.reserve(workers);
        for (size_t w=0;w<workers;++w) {
            pool.emplace_back([&]{
                string logData,binsData;
                logData.reserve(32*1024);
                binsData.reserve(4*1024);
                while (true) {
                    const size_t i=next.fetch_add(1,std::memory_order_relaxed);
                    if (i>=tasks.size()) break;
                    processOne(i,logData,binsData);
                }
            });
        }
        for (auto& th:pool) th.join();
    }

    // The first original was read exactly once after all parallel workers
    // finished. Every duplicate has the same archived claim and INVALID
    // current result; there is no separate positive raw task.
    for(size_t i=0;i<tasks.size();++i){
        const auto first=firstRow.at({tasks[i].tc,tasks[i].seed});
        if(i!=first)results[i].judgment=results[first].judgment;
    }
    Points merged;
    std::vector<bool> mergeOk(tasks.size(),false);
    unsigned valid=0;
    std::set<string> seen;
    for (size_t i=0;i<tasks.size();++i) {
        const auto& t=tasks[i];
        const auto& res=results[i];
        const string tag=t.tc+"_"+t.seed;
        try {
            if (repetitions.at({t.tc,t.seed})!=1 || !seen.insert(tag).second || !res.pointsOk) throw std::invalid_argument("Invalid run");
            merge(merged,res.points);
            mergeOk[i]=true;++valid;
        } catch (const std::invalid_argument&) { }
    }
    if(!runs)runs=records;
    const auto temp=dir/"report.html.tmp";
    const auto writePage=[&]{
        string rows;rows.reserve(tasks.size()*160+1024);
        for(size_t i=0;i<tasks.size();++i){
            const auto& t=tasks[i];const auto& res=results[i];
            const auto currentJson=res.judgment.json();
            const auto originalJson=res.judgment.archived_claim?res.judgment.original_json():currentJson;
            rows+="<tr data-judgment=\""+escape(currentJson)+"\" data-original-judgment=\""+escape(originalJson)+"\"><td><a href=\"";rows+=res.name;rows+="\">";rows+=t.tc;
            rows+="</a><td>";rows+=t.seed;rows+="<td>";rows+=res.judgment.status();
            rows+=" · "+escape(res.judgment.context.qualification);
            if(!res.judgment.context.qualification_basis.empty())rows+="<br><small>"+escape(res.judgment.context.qualification_basis)+"</small>";
            for(const auto& why:res.judgment.context.reasons)
                rows+="<br><small>Stale evidence: "+escape(why)+"</small>";
            if(res.judgment.archived_claim)rows+="<br><small>Original claim (not current authority): "+
                escape(res.judgment.archived_claim->at("status").get<string>())+" · "+escape(res.judgment.archived_claim->at("qualification").get<string>())+"</small>";
            rows+="<td>";rows+=res.bars;if(!mergeOk[i])rows+=" · 无合并数据";
            rows+="<td>";rows+=res.reason;rows+="<td>";rows+=escape(t.status);
        }
        fs::remove(temp);
        std::ofstream page(temp,std::ios::binary);
        page<<"<!doctype html><meta charset=\"utf-8\"><title>UVS regression</title>"
            "<style>body{font:16px system-ui;margin:3em}td,th{padding:.6em;text-align:left}"
            "tr:nth-child(even){background:#eef4fa}</style><h1>UVS regression</h1>"
            "<h2>Regression functional coverage · 自动生成的覆盖点</h2>";
        if (!valid || valid!=runs || records!=runs)
            page<<"<p>总覆盖率 N/A · 有效数据 "<<valid<<"/"<<runs<<"。缺少完整或一致的命中数据，请更新工程并重新回归。</p>";
        else
            page<<"<p><strong>总覆盖率 "<<score(merged,"")<<"</strong> · IN "<<score(merged,"IN")
                <<" · OUT "<<score(merged,"OUT")<<"</p><p>合并 "<<runs
                <<" 次运行，按覆盖点对命中 bin 取并集，再对覆盖点等权平均。不含手写覆盖点、cross 或代码覆盖率。</p>";
        page<<"<table><tr><th>Case<th>Seed<th>Verdict<th>Functional coverage (IN / OUT)<th>First error<th>Original summary (not proof)"
            <<rows<<"</table>";
        page.close();
        if(!page)throw std::runtime_error("Failed writing report");
    };
    writePage();
    // Even rendering a large report may take time. Final exact raw,
    // sidecar, shared parent identity/digest and rare protected site check
    // occur immediately before publication. No per-task parent rescans.
    const auto integrity=batch.finish();
    if(!integrity.global_reason.empty()||!integrity.task_reasons.empty()){
        for(size_t i=0;i<tasks.size();++i){
            const auto& t=tasks[i];auto& result=results[i];
            const auto local=integrity.task_reasons.find({t.tc,t.seed});
            const auto why=!integrity.global_reason.empty()?integrity.global_reason:
                local!=integrity.task_reasons.end()?local->second:string{};
            if(why.empty())continue;
            judge::invalidate_batch(result.judgment,why);
            if(!result.reason.empty())result.reason="Unverified raw text: "+result.reason;
        }
        // Do not repeat coverage aggregation. A re-render after a detected
        // integrity failure is conservative: any other formerly full
        // approval is also no longer granted at this publication boundary.
        for(auto& result:results)if(result.judgment.context.qualification=="FULL")
            judge::invalidate_batch(result.judgment,"grouped report evidence changed before publication");
        writePage();
    }
    fs::rename(temp,dir/"report.html");
}
} // namespace svut::sim
