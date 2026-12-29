#pragma once
#include "core/project_ir.hpp"
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace svut::ai_diagnosis {
using Json=nlohmann::json;
struct Request {
    std::filesystem::path project,log,proof_dir,receipt;
    std::string run,task,expected_digest,case_name,seed,event_seq;
    Json selector=nullptr;
};
// Only original verified evidence can create facts. Read-only, no model
// invocation, network, project mutation or promotion of an E01 judgment.
Json analyze(const Request&);
// Formats an already re-derived report into M01's strict anonymous typed
// candidate. A projection is data, not a new proof or send authorization.
Json projection(const Json& report);
int cli(const std::vector<std::string>& args);
}
