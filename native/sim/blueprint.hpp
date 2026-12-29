#pragma once
#include "third_party/json.hpp"
#include <filesystem>
#include <string>
#include <vector>
namespace svut::blueprint {
using Json=nlohmann::json;
Json catalog();
Json generate(const std::string& id,const std::filesystem::path& destination,const std::string& variant="normal");
Json preview(const std::filesystem::path& destination);
Json run(const std::filesystem::path& destination,const std::string& compiler="iverilog",const std::string& runtime="vvp");
int cli(const std::vector<std::string>& args);
}
