#pragma once
#include "third_party/json.hpp"
#include <filesystem>
namespace svut::golden {
// Verified canonical generation and S13 bundle only; no simulator dependency.
// Result has svut.golden.v1 top identity fields and actual packed-output ports.
nlohmann::json binding(const std::filesystem::path& project,const std::filesystem::path& scenarioBundle);
}
