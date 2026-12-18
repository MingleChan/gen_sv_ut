#include "sim/sim.hpp"
#include "core/sv_text.hpp"
#include <bit>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <tuple>

namespace svut::sim {
namespace {
using Points=std::map<std::tuple<string,string,unsigned>,unsigned>;

unsigned integer(const string& s,int base=10) {
    unsigned n;
    auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),n,base);
    if (ec!=std::errc{} || end!=s.data()+s.size()) throw std::invalid_argument("Invalid integer");
    return n;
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

Points bins(const fs::path& path,unsigned expected) {
    std::ifstream file(path);
    Points merged;
    unsigned blocks=0;
    for (string line;std::getline(file,line);) {
        std::istringstream header(line);
        string begin,count,extra;
        if (!(header>>begin>>count) || begin!="BEGIN" || header>>extra)
            throw std::invalid_argument("Invalid block");
        Points points;
        bool in=false,out=false;
        const auto n=integer(count);
        for (unsigned i=0;i<n;++i) {
            if (!std::getline(file,line)) throw std::invalid_argument("Missing points");
            std::istringstream row(line);
            string side,label,w,hex;
            if (!(row>>side>>label>>w>>hex) || row>>extra || (side!="IN" && side!="OUT"))
                throw std::invalid_argument("Invalid point");
            const auto width=integer(w), mask=integer(hex,16);
            if (!width || width>8 || mask>=(1u<<width)) throw std::invalid_argument("Invalid mask");
            points[{side,label,width}]=mask;
            if (side=="IN") in=true; else out=true;
        }
        if (!std::getline(file,line) || sv::trim(line)!="END" || !in || !out || points.size()!=n)
            throw std::invalid_argument("Incomplete block");
        merge(merged,points);
        ++blocks;
    }
    if (file.bad() || blocks!=expected) throw std::invalid_argument("Missing blocks");
    return merged;
}

string escape(std::string_view text) {
    string result;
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
}

void report(const fs::path& dir) {
    std::ifstream summary(dir/"regress_summary.log");
    if (!summary) throw std::runtime_error("Missing regression summary");
    const std::regex task(R"(^\s*(\w+)\s+SEED=(\w+)\s*:\s*(\w+))");
    const std::regex planned(R"(JOBS=\d+, TASKS=(\d+)\))");
    const std::regex all(R"(\[TEST_MGR\] Running ALL (\d+) registered testcases)");
    const std::regex percent(R"(([0-9.]+)%)");
    Points merged;
    std::ostringstream rows;
    unsigned valid=0,runs=0,records=0;
    std::set<string> seen;
    std::smatch match;
    for (string line;std::getline(summary,line);) {
        if (std::regex_search(line,match,planned)) runs=integer(match[1]);
        if (!std::regex_search(line,match,task)) continue;
        ++records;
        const string tc=match[1], seed=match[2], status=match[3], tag=tc+"_"+seed;
        const string name="sim_"+tag+".log";
        std::ifstream log(dir/name);
        string reason,bars,note;
        unsigned expected=1;
        for (string text;std::getline(log,text);) {
            if (reason.empty()) for (auto error : {"[ERROR]","MISMATCH]","TIMEOUT","[FATAL]","SIMULATION FAIL"}) {
                if (text.find(error)==string::npos) continue;
                auto detail=sv::trim(text);
                size_t end=0;
                for (int n=0;n<250 && end<detail.size();++n) {
                    ++end;
                    while (end<detail.size() && (detail[end]&0xc0)==0x80) ++end;
                }
                reason=escape(detail.substr(0,end));
                break;
            }
            if (text.find("[TEST_MGR]")!=string::npos && std::regex_search(text,match,all))
                expected=integer(match[1]);
            if (text.find("[COVERAGE SUMMARY]")!=string::npos) {
                for (std::sregex_iterator it(text.begin(),text.end(),percent),end;it!=end;++it) {
                    const string value=(*it)[1];
                    if (!bars.empty()) bars+=' ';
                    bars+="<meter max=\"100\" value=\""+value+"\"></meter> "+value+"%";
                }
            }
        }
        try {
            if (!seen.insert(tag).second) throw std::invalid_argument("Duplicate run");
            merge(merged,bins(dir/("regress_"+tag+".bins"),expected));
            ++valid;
        } catch (const std::invalid_argument&) { note=" · 无合并数据"; }
        rows<<"<tr><td><a href=\""<<name<<"\">"<<tc<<"</a><td>"<<seed<<"<td>"<<status
            <<"<td>"<<bars<<note<<"<td>"<<reason;
    }
    if (summary.bad()) throw std::runtime_error("Failed reading summary");
    if (!runs) runs=records;
    const auto temp=dir/"report.html.tmp";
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
    page<<"<table><tr><th>Case<th>Seed<th>Verdict<th>Functional coverage (IN / OUT)<th>First error"
        <<rows.str()<<"</table>";
    page.close();
    if (!page) throw std::runtime_error("Failed writing report");
    fs::rename(temp,dir/"report.html");
}
} // namespace svut::sim
