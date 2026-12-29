#pragma once
#include "third_party/json.hpp"
#include <filesystem>
#include <string>
#include <map>
#include <vector>
namespace svut::evidence_bundle {
using Json=nlohmann::json;
struct Request {
    std::filesystem::path project,receipt,scene,simulator;
    Json history;
    std::string testcase,seed,grade="diagnostic";
    std::vector<std::string> include;
    // Private current Studio execution environment for original identity
    // observation only. Never serialized or copied into package content.
    std::map<std::string,std::string> environment;
    std::string local_cli;
};
Json plan(const Request&);
Json export_bundle(const Request&,const std::filesystem::path& output,std::string_view approval={});
Json verify(const std::filesystem::path& extracted);
int cli(const std::vector<std::string>&);
}
