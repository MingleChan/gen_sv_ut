#pragma once
#include "core/generic_scenario.hpp"
#include <optional>
namespace svut::coverage_gap {
using Json=nlohmann::json;
struct Candidate {
    std::string status="BLOCKED";
    Json conflicts=Json::array(),assignments=Json::array();
    std::optional<scenarios::Bundle> bundle;
    std::string code_probe;
};
// Canonical C02 point and optional additional *reviewed* pin restrictions.
// A satisfiable pin predicate is only a candidate, not DUT reachability.
Candidate functional(const std::filesystem::path& project,const Json& point,
                     const Json& constraints,const std::string& seed);
// Deliberately narrow fixed, one physical clock/reset, direct DUT instance,
// fully specified packed input hypothesis, no parameter override/hierarchy
// inference. Derives executable light probe from exactly compiled S13 rows.
Candidate code(const std::filesystem::path& project,const Json& hypothesis,
               const std::string& seed,const std::string& top,const std::string& instance);
}
