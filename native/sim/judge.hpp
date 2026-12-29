#pragma once
#include "sim/audit.hpp"
#include <filesystem>
namespace svut::judge {
enum class Execution { NotStarted, Running, Success, Failed, Timeout, Cancelled, ToolError };
struct Context {
    Execution execution=Execution::Success;
    std::string qualification="FULL";
    std::vector<std::string> reasons;
    bool smoke=false;
    bool custom_failure=false;
    // Empty is an old/unbound caller. Whenever present, verify a V2 log's
    // physical identity against actual launch context; V1 remains compatible.
    std::string expected_event_run, expected_event_task, run_manifest_digest;
    std::map<std::string,std::string> expected_auxiliaries;
    // P09 canonical independent command minimum and exact data count.
    std::map<std::string,std::pair<std::uint64_t,std::uint64_t>> expected_csr_counts;
    // Explicit opt-in physical producer contracts, persisted from the
    // canonical reviewed project and independently verified at judgment.
    // No key is emitted for a legacy project.
    nlohmann::json expected_extension_evidence=nlohmann::json::object();
};
struct Outcome {
    Context context;
    std::string audit,reason;
    std::vector<svut::audit::Cause> sources;
    bool formal_pass() const;
    bool smoke_pass() const;
    std::string status() const;
    std::string json() const;
};
Execution execution_from(std::string_view);
std::string execution_key(Execution);
void validate(const Context&);
Context environment();
void bind_project(Context&,const std::filesystem::path& project);
nlohmann::json auxiliary_scope(const Context&);
void read_auxiliary_scope(Context&,const nlohmann::json&);
bool same_auxiliary_scope(const Context&,const Context&);
Outcome evaluate(const audit::Result&,Context);
Outcome outcome_from_json(const nlohmann::json&);
struct Snapshot {
    audit::Result audit;
    std::string digest;
};
struct ParentManifestSnapshot {
    std::string digest, run_id;
    bool has_auxiliary_scope=false;
    Context required_auxiliary;
};
Snapshot read_log(const std::filesystem::path&);
Outcome capture_task(const std::filesystem::path& dir,const std::string& tc,const std::string& seed,Context,const std::string& expected_digest);
Outcome read_task(const std::filesystem::path& dir,const std::string& tc,const std::string& seed,
                  const std::string& expected_event_run={}, std::string* verified_digest=nullptr,
                  const ParentManifestSnapshot* cached_parent=nullptr,
                  audit::Result* audited_out=nullptr);
// Local trusted caller already consumed and hashed the bounded original stream;
// caller verifies file identity before/after. Reuse original sidecar judgment.
Outcome read_task_from_verified_snapshot(const std::filesystem::path& dir,const std::string& tc,const std::string& seed,
    const std::string& expected_event_run,const std::filesystem::path& verified_raw,const Snapshot& snapshot,
    std::string* verified_digest=nullptr);
}
