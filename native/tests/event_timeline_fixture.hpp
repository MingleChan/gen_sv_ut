#pragma once
#include "third_party/json.hpp"
#include <cstdint>
#include <string>
#include <vector>
namespace timeline_fixture {
using J=nlohmann::json;
inline J row(std::uint64_t seq, std::string event, std::string result="OK", J epoch=1u,
             std::string domain="clk", J tick=3u, J channel="ADD", J input=0u, J beat=0u,
             J field=nullptr, J expected=nullptr, J actual=nullptr, J mask=nullptr) {
    return {{"schema","svut.event.v2"},{"run_id","run-a"},{"task_id","case_00042"},{"event_seq",seq},
        {"domain",domain.empty()?J(nullptr):J(domain)},{"epoch",epoch},{"tick",tick},
        {"sim_time_fs",tick.is_null()?J(nullptr):J("9007199254740993")},
        {"sample_region",tick.is_null()?J(nullptr):J("clocking_1step")},{"channel",channel},
        {"input_seq",input},{"beat",beat},{"event",event},{"field",field},
        {"width",expected.is_string()?J(expected.get<std::string>().size()):J(nullptr)},
        {"expected",expected},{"actual",actual},{"compare_mask",mask},{"result",result}};
}
inline std::string line(const J& r){return "[SVUT_EVENT_V2] "+r.dump()+"\n";}
inline std::string stream(const std::vector<J>& rows, bool ended=true){
    std::string out="[SVUT_EVENTS_BEGIN_V2]\n";
    for(const auto& r:rows)out+=line(r);
    if(ended)out+="[SVUT_EVENTS_END_V2] COUNT="+std::to_string(rows.size())+"\n";
    return out;
}
inline std::vector<J> rows(){return {
    row(1,"ACCEPT","OK",1u,"clk",1u,"ADD",0u,nullptr),
    row(2,"EXPECT","OK",1u,"clk",nullptr,"ADD",0u,0u,"out","101",nullptr,nullptr),
    row(3,"ACCEPT","OK",1u,"clk",1u,"SUB",0u,nullptr),
    row(4,"COMPARE","DIFF",1u,"clk",3u,"ADD",0u,0u,"out","101","100","111"),
    row(5,"COMPARE","MATCH",1u,"clk",3u,"ADD",0u,1u,"out","010","010","111"),
    row(6,"COMPARE","MATCH",1u,"clk",3u,"SUB",0u,0u,"out","101","101","111"),
    row(7,"CANCEL","OK",1u,"clk",4u,"ADD",0u,0u,"FLUSH"),
    row(8,"ISSUE","EXTRA",1u,"clk",4u,"ADD",nullptr,nullptr,"out"),
    row(9,"ISSUE","EXTRA",1u,"clk",4u,"ADD",nullptr,nullptr,"out"),
    row(10,"ACCEPT","OK",2u,"clk",1u,"ADD",0u,nullptr),
    row(11,"COMPARE","MATCH",2u,"clk",3u,"ADD",0u,0u,"out","001","001","111"),
    row(12,"COMPARE","MATCH",1u,"clk_b",3u,"ADD",0u,0u,"out","001","001","111"),
    row(13,"ISSUE","MISSING",1u,"clk",nullptr,"ADD",0u,0u,"out"),
    row(14,"COMPLETE","OK",1u,"clk",1000u,"ADD",0u,0u)
};}
}
