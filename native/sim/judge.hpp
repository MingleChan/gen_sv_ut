#pragma once
#include "sim/audit.hpp"
#include "sim/formal_authority.hpp"
#include <filesystem>
#include <optional>
#include <set>
#include <map>
#include <utility>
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
    // qualification is the requested cap on input and the effective cap on
    // output. Distinct metadata never grants authority and is not staleness.
    std::string qualification_request,qualification_basis;
    std::string bound_project; // canonical observed project, not an env claim
};
struct Snapshot;
struct Outcome {
    Context context;
    std::string audit,reason;
    std::vector<svut::audit::Cause> sources;
    // A historical assertion is retained for diagnosis only, never a
    // trusted current verdict. Not serialized into json() recursively.
    std::optional<nlohmann::json> archived_claim;
    Outcome()=default;
    Outcome(Context c,std::string a,std::string r,std::vector<svut::audit::Cause> src)
        :context(std::move(c)),audit(std::move(a)),reason(std::move(r)),sources(std::move(src)){}
    bool formal_pass() const;
    bool smoke_pass() const;
    std::string status() const;
    std::string json() const;
    std::string original_json() const{return archived_claim?archived_claim->dump():json();}
private:
    bool site_authority_verified_=false,observed_smoke_=false;
    friend Outcome evaluate(const audit::Result&,Context);
    friend Outcome evaluate_verified(const Snapshot&,Context,const std::filesystem::path&,
        const formal_authority::Binding&,const formal_authority::SiteSnapshot*);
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
    std::filesystem::path actual_path;
};
struct ParentManifestSnapshot {
    std::string digest, run_id;
    bool has_auxiliary_scope=false;
    Context required_auxiliary;
    // Group readers also freeze absence/invalidity, so a missing or damaged
    // shared parent does not trigger repeated parsing per task.
    bool absent=false, require_identity=false;
    std::string problem;
};
Snapshot read_log(const std::filesystem::path&);
// Only an observed stable raw snapshot and an exact protected site binding
// can establish FULL. No CLI/manual qualification or project proof can.
Outcome evaluate_verified(const Snapshot&,Context,const std::filesystem::path& actual_log,
    const formal_authority::Binding&,const formal_authority::SiteSnapshot* site=nullptr);
Outcome capture_task(const std::filesystem::path& dir,const std::string& tc,const std::string& seed,Context,
    const std::string& expected_digest,const std::optional<formal_authority::Binding>& binding=std::nullopt,
    const formal_authority::SiteSnapshot* site=nullptr);
Outcome read_task(const std::filesystem::path& dir,const std::string& tc,const std::string& seed,
                  const std::string& expected_event_run={}, std::string* verified_digest=nullptr,
                  const ParentManifestSnapshot* cached_parent=nullptr,
                  audit::Result* audited_out=nullptr,const formal_authority::SiteSnapshot* site=nullptr);
// Linear-time batch ingress for actual GUI regression finalization, not an
// alternative authority source. A validated parent and protected site are
// loaded once. Each original task is independently audited, then exact
// original file bytes and the shared parent/site are rechecked before publish.
struct BatchIntegrity {
    std::string global_reason;
    std::map<std::pair<std::string,std::string>,std::string> task_reasons;
};
class TaskBatchReader {
public:
    explicit TaskBatchReader(const std::filesystem::path& dir,const std::string& expected_run);
    Outcome read(const std::string& testcase,const std::string& seed,std::string* verified_digest=nullptr);
    BatchIntegrity finish() const;
private:
    struct FileStamp {
        bool present=false;
        std::string identity,digest;
    };
    struct ObservedTask { FileStamp raw,proof; };
    static FileStamp stamp(const std::filesystem::path&);
    static bool matches(const std::filesystem::path&,const FileStamp&,bool exact);
    std::filesystem::path dir_;
    std::string run_;
    ParentManifestSnapshot parent_;
    FileStamp parent_stamp_;
    std::set<std::pair<std::string,std::string>> parent_pairs_;
    std::map<std::pair<std::string,std::string>,ObservedTask> observed_;
    std::map<std::pair<std::string,std::string>,std::string> initial_problems_;
    formal_authority::SiteSnapshot site_;
    bool safe_directory_=false,observed_full_=false;
};
// Preserve the recorded original judgement and first cause; only current
// eligibility/evidence is invalidated by a later batch integrity failure.
void invalidate_batch(Outcome&,const std::string& reason);

// Local trusted caller already consumed and hashed the bounded original stream;
// caller verifies file identity before/after. Reuse original sidecar judgment.
Outcome read_task_from_verified_snapshot(const std::filesystem::path& dir,const std::string& tc,const std::string& seed,
    const std::string& expected_event_run,const std::filesystem::path& verified_raw,const Snapshot& snapshot,
    std::string* verified_digest=nullptr,const formal_authority::SiteSnapshot* site=nullptr);
}
