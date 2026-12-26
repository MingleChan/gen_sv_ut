#include "sim/audit.hpp"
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
using Task=std::pair<string,std::uint64_t>;
using Signature=std::tuple<string,string,string,string>;
struct Run {
    J context;
    std::map<Task, Signature> tasks;
};
const Signature passed{};
bool uncertain(const Signature& signature) {
    const auto& kind=std::get<0>(signature);
    return kind=="UNVERIFIED" || kind=="INVALID" || kind=="INCOMPLETE";
}

string token(const J& row,const string& key) {
    const auto s=row.at(key).get<string>();
    if (s.empty() || s.size()>512 || s.find('\0')!=s.npos) throw std::invalid_argument("bad "+key);
    return s;
}

Run inspect(const fs::path& index) {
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
    Run run{data.at("context"),{}};
    for (const auto key:{"model","rules","parameters"}) token(run.context,key);
    auto& rows=data.at("tasks");
    if (!rows.is_array() || rows.empty() || rows.size()>100000)
        throw std::invalid_argument("expected 1..100000 tasks");
    for (const auto& row:rows) {
        if (!row.at("seed").is_number_unsigned() || row.at("seed")>UINT32_MAX)
            throw std::invalid_argument("invalid seed");
        Task task{token(row,"case"),row["seed"].get<std::uint64_t>()};
        auto path=sv::path_from_utf8(token(row,"log"));
        if (path.has_root_path()) throw std::invalid_argument("expected relative log path");
        auto full=index.parent_path();
        for (const auto& part:path) {
            full/=part;
            if (part==".." || fs::is_symlink(full)) throw std::invalid_argument("unsafe log path");
        }
        if (!fs::is_regular_file(full)) throw std::invalid_argument("missing log for "+task.first);
        std::ifstream log(full);
        const auto result=audit::read(log);
        Signature sig=passed;
        if (result.verdict!="COMPLETE") {
            const auto& err=result.first;
            // Do not cluster unclassified errors across different tasks.
            if (!err || result.verdict=="INVALID" || result.verdict=="UNVERIFIED")
                sig={result.verdict,"-",task.first,std::to_string(task.second)};
            else sig={err->kind,err->channel,err->field,row.contains("timing")?token(row,"timing"):"unspecified"};
        }
        if (!run.tasks.emplace(task,sig).second) throw std::invalid_argument("duplicate case/seed");
    }
    return run;
}

J key(const Task& task) {
    return {{"case",task.first},{"seed",task.second}};
}
} // namespace

int triage(const Args& args) {
    if (args.size()!=2 && !(args.size()==4 && args[2]=="--baseline"))
        throw std::invalid_argument("usage: svut triage INDEX.json [--baseline OLD.json]");
    const auto current=inspect(sv::path_from_utf8(args[1]));
    const bool compare=args.size()==4;
    const auto base=compare?inspect(sv::path_from_utf8(args[3])):Run{};
    const bool compatible=compare && base.context==current.context;
    std::map<Signature,std::vector<J>> groups;
    J changes=J::array();
    auto change=[&](const Task& task,const string& state) {
        auto line=key(task);
        line["state"]=state;
        changes.push_back(std::move(line));
    };
    for (const auto& [task,signature]:current.tasks) {
        if (signature!=passed) groups[signature].push_back(key(task));
        if (!compatible) continue;
        auto old=base.tasks.find(task);
        if (uncertain(signature)) change(task,"unverified");
        else if (old!=base.tasks.end() && uncertain(old->second))
            change(task,signature==passed?"now_verified":"previously_unverified");
        else if (old==base.tasks.end()) change(task,signature==passed?"new_pass":"new_failure");
        else if (signature==passed && old->second!=passed) change(task,"resolved");
        else if (signature!=passed) change(task,old->second==passed?"new_failure":
                                              old->second==signature?"persistent":"changed_failure");
    }
    bool missing=false;
    if (compatible) for (const auto& [task,sig]:base.tasks)
        if (!current.tasks.contains(task)) { missing=true; change(task,"not_run"); }
    J list=J::array();
    for (const auto& [sig,members]:groups) {
        auto& [kind,ch,field,offset]=sig;
        J row={{"kind",kind},{"members",members}};
        if (kind=="INVALID" || kind=="UNVERIFIED" || kind=="INCOMPLETE" || kind=="FAIL")
            row["unclassified"]=true;
        else {
            row["channel"]=ch;
            row["field"]=field;
            row["timing"]=offset;
        }
        list.push_back(std::move(row));
    }
    std::cout<<J{{"schema","svut.triage.summary.v1"},{"tasks",current.tasks.size()},
                 {"groups",list},{"changes",changes},
                 {"baseline",!compare?"none":compatible?"comparable":"incompatible"}}.dump()<<'\n';
    return !missing && groups.empty() && (!compare || compatible) ? 0:1;
}
} // namespace svut::sim
