#pragma once
#include "sim/sim.hpp"
#include "third_party/json.hpp"
#include <set>
namespace svut::trust {
struct Request {
    std::filesystem::path project,bundle,simulator;
    std::string profile="normal/0/0",make="make",cli="svut";
    std::vector<std::string> cases;
    sim::Args compileArgs;
    // Actual native cache decision (or verified original S13 build) and its
    // immutable executable digest. In the HUD a validated historical proof
    // supplies the same fields for rechecking applicability, not a new run.
    // An absent binding cannot be upgraded by a merely observed binary.
    std::string originalCompileKey,originalBinaryDigest;
    sim::EnvMap environment;
    bool explicitHarness=false,observeBuild=true;
};
struct Capture {
    nlohmann::json identity,build;
    std::set<std::filesystem::path> watch;
};
Capture capture(const Request&);
// Bind only a verified EXACT actual native receipt, never a preflight, error
// or unproven compilation. The subsequent capture rechecks the real native
// artifact and material. No newly observed binary can replace the binding.
bool bind_compile_receipt(Request&,const nlohmann::json& receipt);
bool valid(const nlohmann::json&);
bool verified(const nlohmann::json&);
std::vector<std::string> difference(const nlohmann::json& original,const nlohmann::json& current);
nlohmann::json run_proof(const std::string&,const nlohmann::json&,const nlohmann::json&,const nlohmann::json& build={});
bool valid_run(const nlohmann::json&,const std::string&);
}
