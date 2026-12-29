#pragma once
#include <string>
#include <vector>
#include "core/model.hpp"
#include "third_party/json.hpp"

namespace svut {
// E08: compare the actual external elaboration with the current generated
// contract, preserving current managed/user files. Read-only I04 index.
nlohmann::json impact_current(const std::filesystem::path& root,const DutInfo& observed);
int impact_cli(const std::vector<std::string>& args);
}
