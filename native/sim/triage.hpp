#pragma once
#include "third_party/json.hpp"
#include <filesystem>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

namespace svut::triage {
using Json=nlohmann::json;
using Signature=std::tuple<std::string,std::string,std::string,std::string>;
struct Key {
    std::string testcase,seed; // exact spelling, never cast to a simulator integer
    bool operator==(const Key&) const = default;
    bool operator<(const Key& other) const;
};
enum class State { Passed, Failed, Unverified, NotRun };
struct Task {
    State state=State::Unverified;
    Signature signature;
    std::string original_status, diagnostic;
    // Set only after actual scoped raw/sidecar/manifest revalidation; used
    // by the launcher for a diagnostic qualification cap and final per-task
    // identity check without rescanning the entire group.
    std::string qualification, raw_sha256, sidecar_sha256, run_manifest_sha256;
};
struct Index {
    Json context;
    std::string run,transactions,parameters,profile;
    bool verified_context=false, legacy=false;
    std::map<Key,Task> tasks;
};
struct Analysis {
    Json json;
    bool success=false;
};
// Pure grouping and historical comparison. Both old and production entry
// points use this kernel; the producer identity is NOT part of cross-run keys.
Analysis summarize(const Index&,const Index* prior=nullptr);
// Strictly inspect an actual scoped regression's saved manifest and bound log
// proofs. Read-only, no command/environment execution, no Qt dependencies.
Index inspect_history(const std::filesystem::path& project,const Json& history);
Index load_history(const std::filesystem::path& project,const std::filesystem::path& history);
std::string state_key(State);
struct RunBinding {
    Json manifest;
    std::string digest,mode;
    std::filesystem::path directory;
};
std::optional<RunBinding> prepare_binding(const std::filesystem::path& directory,
    const std::string& run,const std::string& make,const std::string& transactions,
    const std::string& wave,const std::string& cov,const std::string& jobs,const std::vector<std::string>& cases,
    const std::vector<std::string>& seeds,bool finishing=false);
void install_binding(const RunBinding& binding);
}
