#pragma once
#include "core/generic_scenario.hpp"
#include <optional>
#include <set>
#include <vector>
namespace svut::shrink {
using J=nlohmann::json;
struct Fragment {
    std::string id,reason;
    unsigned first=0,last=0;
    bool protected_unit=false;
    std::vector<unsigned> requires_ids; // strictly earlier reviewed fragments
};
struct Plan {
    unsigned rows=0;
    std::vector<Fragment> fragments;
    std::vector<bool> reconstructable_requests;
};
using Selection=std::vector<bool>; // true means removed; all unlisted rows kept
Plan parse(const scenarios::Bundle&,const J&);
Selection original(const Plan&);
std::vector<unsigned> removable(const Plan&,const Selection&);
std::optional<Selection> erase(const Plan&,const Selection&,const std::vector<unsigned>&,std::string* blocked=nullptr);
std::vector<unsigned> kept_rows(const Plan&,const Selection&);
// Rebuild from original concrete words, never reevaluate surviving random
// commands or infer opaque transaction boundaries from absolute positions.
scenarios::Bundle materialize(const std::filesystem::path& project,const scenarios::Bundle& original,
    const std::vector<unsigned>& kept);
}
