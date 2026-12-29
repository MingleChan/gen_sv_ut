#pragma once
#include "core/generic_scenario.hpp"
#include "sim/audit.hpp"
#include <iosfwd>
namespace svut::sim::scenario_receipt {
struct Result {
    nlohmann::json report;
    bool verified=false,complete=false;
};
// Independent consumer: replays exact reviewed program using only actual
// E03 handshake events and same-sample wire rows from the physical monitor.
// Host never credits planned work as DRIVE, ACCEPT or COMPLETE.
Result review(const scenarios::Bundle&,std::istream&,const nlohmann::json& actual,
    const audit::Result&,const std::string& run,const std::string& task);
}
