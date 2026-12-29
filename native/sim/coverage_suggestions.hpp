#pragma once
#include "core/project_ir.hpp"
#include <filesystem>
#include <string_view>
namespace svut::ai_coverage {
// Deterministic local M04. Neither route executes a simulator or writes a
// project/candidate bundle. Actual C03 application and run remain explicit.
ir::Json inspect(const std::filesystem::path& project,const std::filesystem::path& request);
ir::Json preview(const std::filesystem::path& project,const std::filesystem::path& request,
                 std::string_view id,std::string_view expected_report);
int cli(const std::vector<std::string>& args);
}
