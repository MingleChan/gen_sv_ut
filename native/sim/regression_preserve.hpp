#pragma once

#include "third_party/json.hpp"
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace svut::ev03 {

struct FailureSignature {
    std::string source;
    std::string kind;
    std::string result;
    std::string domain;
    std::string channel;
    std::string field;
    int epoch = 0;
    int beat = 0;
    int width = 0;
    std::string expected;
    std::string actual;
    std::string mask;

    bool operator==(const FailureSignature& o) const;
    nlohmann::json to_json() const;
    static FailureSignature from_json(const nlohmann::json& j);
};

struct SaveRegressionRequest {
    std::filesystem::path project_root;
    std::string case_name;
    std::string scenario_id;
    std::string seed;
    std::string shrink_state; // Must be "DONE"
    int original_rows = 0;
    int shrunk_rows = 0;
    FailureSignature before_signature;
    FailureSignature after_signature;
    std::string shrunk_input_content;
    std::string independent_expectation_content;
    std::string parent_failure_run_id;
    std::filesystem::path parent_failure_file;
    std::string fix_record_id;
};

struct SaveRegressionResult {
    bool ok = false;
    std::string code; // OK, SHRINK_TIMEOUT, SIGNATURE_DRIFT, INVALID_STATE, DUPLICATE_CASE_NAME, EMPTY_EXPECTATION
    std::string message;
    std::filesystem::path saved_dir;
    std::string parent_sha256;
    nlohmann::json record;
};

SaveRegressionResult save_shrunk_regression(const SaveRegressionRequest& req);
nlohmann::json list_saved_regressions(const std::filesystem::path& project_root);

struct SelectivePlanRequest {
    std::vector<std::string> changed_files;
    std::map<std::string, std::vector<std::string>> dependency_map;
    std::vector<std::string> all_cases;
};

struct SelectivePlanResult {
    std::string scope; // "selective" or "full"
    bool fallback_to_full = false;
    std::string warning;
    std::vector<std::string> selected_cases;
    std::vector<std::string> unmapped_changes;
};

SelectivePlanResult plan_selective_tests(const SelectivePlanRequest& req);

struct VerdictPresentation {
    std::string verdict; // "SELECTIVE_PASS", "FULL_PASS", "LIMITED_PASS", "FAIL"
    std::string label;
    bool full_pass = false;
};

VerdictPresentation format_regression_verdict(const std::string& scope,
                                              bool all_selected_passed,
                                              const std::string& qualification);

} // namespace svut::ev03
