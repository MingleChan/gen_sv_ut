#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace svut::ev04 {

enum class BehaviorState {
    Unconfigured, // 未配置
    Unreached,    // 未触达
    MissedCheck,  // 漏检 (hit-only, no completed independent check)
    Verified,     // 已验证 (real hit + completed independent check)
    Waived        // 豁免
};

std::string state_code(BehaviorState s);
std::string state_label_zh(BehaviorState s);

struct ParameterGroup {
    std::string parameter_set_id;
    std::string parameter_sha256;
    std::string summary;
    bool operator==(const ParameterGroup&) const = default;
};

struct BehaviorItem {
    std::string id;
    std::string name;
    std::string category; // "fifo" | "arithmetic"
    ParameterGroup params;
    BehaviorState state = BehaviorState::Unconfigured;
    bool configured = false;
    std::uint64_t stimulated_hits = 0;
    std::uint64_t verified_hits = 0;
    bool cancelled = false;
    bool evidence_valid = false;
    std::string basis;
    std::string independent_check;
    std::string draft_stimulus;
    std::string draft_expectation;
    std::string waiver_reason;
    std::string closure_note;
};

struct BehaviorObservation {
    std::string behavior_id;
    ParameterGroup params;
    std::uint64_t stimulated_hits = 0;
    std::uint64_t verified_hits = 0;
    bool cancelled = false;
    bool evidence_valid = false;
    std::string run_id;
};

struct DraftPreview {
    bool ok = false;
    std::string code; // "OK", "ALREADY_VERIFIED", "WAIVED", "UNKNOWN_BEHAVIOR"
    std::string behavior_id;
    std::string case_name;
    std::string basis;
    std::string independent_check;
    std::string stimulus_preview;
    std::string expectation_preview;
};

struct DraftCommitResult {
    bool ok = false;
    bool duplicate_deduped = false;
    std::string code; // "OK", "DUPLICATE_DEDUPED", "INVALID_DRAFT"
    std::string case_name;
    std::string message;
    std::size_t total_generated_cases = 0;
};

struct MergeOutcome {
    bool ok = false;
    std::string code; // "OK", "PARAMETER_GROUP_MISMATCH", "CLOSURE_BLOCKED", "NO_COVERAGE_FILE"
    std::string message;
    std::vector<std::string> warnings;
    std::vector<std::string> blocked_closures;
};

struct MetricSummary {
    bool collected = false;
    std::uint64_t verified = 0;
    std::uint64_t total = 0;
    std::optional<double> percent; // nullopt when uncollected (NEVER 0%!)
    std::string display_text;      // "未采集" when !collected
};

struct SeparatedCoverageSummary {
    MetricSummary functional_checks;
    MetricSummary code_coverage;
};

// Recompute 5-state classification strictly enforcing EV04-01/EV04-02 invariants.
BehaviorState classify_behavior(const BehaviorItem& item);

// Build standard domain catalogs for F6 FIFO and F2 saturated arithmetic.
std::vector<BehaviorItem> default_fifo_behaviors(const ParameterGroup& params, int depth);
std::vector<BehaviorItem> default_arithmetic_behaviors(const ParameterGroup& params, int bits);

// Preview gap draft explaining basis + corresponding independent check.
DraftPreview preview_gap_draft(const BehaviorItem& item);

// Commit generated draft to project_root/svut.ev04.drafts.json with deduplication.
DraftCommitResult commit_gap_draft(const std::string& project_root, const DraftPreview& preview);

// Merge observations into catalog with strict parameter-group isolation,
// hit-only -> 漏检 (never 已验证), cancelled/no-evidence closure blocking.
MergeOutcome merge_behavior_observations(std::vector<BehaviorItem>& items,
                                         const std::vector<BehaviorObservation>& obs,
                                         bool functional_file_present);

// Produce strictly separated functional check summary vs code coverage summary.
// Missing coverage file ALWAYS produces collected=false, percent=nullopt, display_text="未采集".
SeparatedCoverageSummary summarize_separated_coverage(const std::vector<BehaviorItem>& items,
                                                      bool functional_file_present,
                                                      bool code_cov_file_present,
                                                      std::uint64_t code_hits = 0,
                                                      std::uint64_t code_total = 0);

} // namespace svut::ev04
