#pragma once
#include "sim/sim.hpp"
#include "third_party/json.hpp"
#include <filesystem>
#include <optional>

namespace svut::backend {
using Json=nlohmann::json;
// Matrix declares the maximum eligible scope, never a successful run. Exact
// version and feature flags must match an observed profile, unknown stays null.
Json declare(const std::string& name,const std::string& version,const sim::Args& flags);
Json catalog();
// Exact bounded observation only, never an authorization or run verdict.
std::optional<std::string> observe_commercial_version(const std::filesystem::path&,const std::string& family);
Json quick_preview(const sim::Args& args);
Json quick_json(const sim::Args& args);
// Internal, known U05 routes only. Not an arbitrary user harness/API and not
// a relaxation of ordinary backend quick or S13 auxiliary ownership.
Json blueprint_preview(const std::filesystem::path& project,const std::filesystem::path& scene,const std::string& id);
Json blueprint_run(const std::filesystem::path& project,const std::filesystem::path& scene,const std::string& id,
                   const std::string& compiler,const std::string& runtime,const std::filesystem::path& evidence);
int cli(const sim::Args& args);
}
