#pragma once

#include <string>
#include <vector>
#include "core/model.hpp"
#include "third_party/json.hpp"

namespace svut {
// args starts with "bind". Writes a JSON report to stdout, never to PROJECT.
// Same read-only I02/I03 analyzer, without creating a project state file.
nlohmann::json inspect_bindings(const DutInfo& dut,
    nlohmann::json choices=nlohmann::json::object());
int bind_cli(const std::vector<std::string>& args);
} // namespace svut
