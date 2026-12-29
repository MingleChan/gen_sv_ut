#pragma once
#include "sim/sim.hpp"
#include "third_party/json.hpp"
#include <chrono>
namespace svut::sim {
int scenario_run(const Args& args);
// R04-only bounded actual trial, no golden/script/external command text.
// expected_scope is copied from the first frozen real baseline receipt.
struct ScenarioTrial {
    std::chrono::steady_clock::time_point deadline;
    std::uintmax_t byte_limit=0;
    nlohmann::json expected_scope;
};
nlohmann::json scenario_run_trial(const Args& args,const ScenarioTrial&);

// F11-only native launcher: same actual replay, immutable raw capture, no
// external reference invoked and no comparison claimed before approval.
nlohmann::json scenario_run_deferred(const Args& args,const string& plan_sha256);
nlohmann::json verify_deferred_capture(const fs::path& project,const fs::path& bundle,
    const fs::path& receipt,const fs::path& raw,const string& receipt_sha256,
    const string& raw_sha256,const string& plan_sha256);
nlohmann::json finish_deferred_capture(const fs::path& project,const fs::path& bundle,
    const fs::path& receipt,const fs::path& raw,const fs::path& vectors,
    const string& receipt_sha256,const string& raw_sha256,const string& plan_sha256);
// S13 sidecar binds actual canonical compile, not a user-supplied executable.
string scenario_build_snapshot(const fs::path& cwd, const Args& command);
bool scenario_build_matches(const fs::path& cwd, const string& snapshot, const string& key, const string& binary);
void clear_scenario_build_stamp(const fs::path& cwd);
void record_scenario_build(const fs::path& cwd, const string& snapshot, const string& key, const string& binary);
}
