#pragma once
#include "sim/events.hpp"
#include "third_party/json.hpp"
#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>

// Expected vectors for the D03 test. All four-state test rows pass the
// production E03 wire parser, not a private substitute event format.
namespace d03_fixture {
using J=nlohmann::json;
inline svut::events::Event event(std::uint64_t width,std::optional<std::string> expected,
    std::optional<std::string> actual,std::optional<std::string> mask,
    const std::string& result="DIFF",const std::string& kind="COMPARE") {
    auto value=[](const std::optional<std::string>& s){return s?J(*s):J(nullptr);};
    J row={{"schema","svut.event.v2"},{"run_id","d03-fixture-run"},{"task_id","d03-fixture-task"},
        {"event_seq",1u},{"domain","clk_b"},{"epoch",7u},{"tick",101u},
        {"sim_time_fs","1010000000"},{"sample_region","clocking_1step"},
        {"channel","default"},{"input_seq",8u},{"beat",0u},{"event",kind},{"field","data_o"},
        {"width",width},{"expected",value(expected)},{"actual",value(actual)},
        {"compare_mask",value(mask)},{"result",result}};
    auto parsed=svut::events::parse(std::string(svut::events::row_tag)+row.dump());
    if(!parsed)throw std::runtime_error("fixture rejected by actual E03 parser: "+row.dump());
    return *parsed;
}
inline svut::events::Event real_event(const std::string& path) {
    auto data=svut::events::index_file(path,svut::events::deep_limit);
    if(!data.summary.complete()||data.deep_truncated)
        throw std::runtime_error("accepted raw backend evidence unavailable");
    auto it=std::find_if(data.deep.begin(),data.deep.end(),[](const auto& e){
        return e.kind=="COMPARE"&&e.field=="rsp_data";
    });
    if(it==data.deep.end())throw std::runtime_error("accepted actual comparison not found");
    return *it;
}
}
