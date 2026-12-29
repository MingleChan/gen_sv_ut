#pragma once
#include "core/project_ir.hpp"
#include <filesystem>
#include <string>
#include <vector>
namespace svut::coverage_gap {
// Null for an ordinary unrelated S13 bundle. If any C03 artifact is
// present, require the exact create-only approved application and current
// original proof. Used at actual launch and again at result/producer recheck.
ir::Json application(const std::filesystem::path& project,const std::filesystem::path& bundle);
ir::Json probe_application(const std::filesystem::path& project,const std::filesystem::path& testbench);
// Narrow shared M04 paths: run the same C03 preview/recheck and proof
// verification as the standalone CLI. These do not apply or run a draft.
ir::Json preview_request(const std::filesystem::path& project,const ir::Json& request);
ir::Json verify_application(const std::filesystem::path& project,const std::filesystem::path& bundle,
                            const std::filesystem::path& proof,bool code);
int cli(const std::vector<std::string>& args);
}
