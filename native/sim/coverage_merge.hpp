#pragma once
#include "third_party/json.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace svut::coverage_merge {
using Json=nlohmann::json;
Json capture_scene(const std::filesystem::path& project,const std::filesystem::path& receipt,
                   const std::filesystem::path& out);
Json capture_history(const std::filesystem::path& project,const std::filesystem::path& history,
                     const std::filesystem::path& out);
Json capture_matrix(const std::filesystem::path& session,const std::filesystem::path& out);
Json summarize(const std::vector<std::filesystem::path>& capsules);
int cli(const std::vector<std::string>& args);
}
