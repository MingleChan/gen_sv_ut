#pragma once
#include "third_party/json.hpp"
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace svut::blueprint_profiles {
using Json=nlohmann::json;
struct Definition {
    std::string id,title,top,rtl,scene,assertions,mutation,before,after;
    Json obligations,elastic,csr,responders,plan;
    bool auxiliary()const{return !csr.empty()||!responders.empty();}
};
using Rows=std::vector<std::map<std::string,std::uint64_t>>;
bool known(std::string_view id);
Definition definition(const std::string& id);
std::vector<std::string> adapters(const Definition&);
void verify_ir(const Definition&,const Json& doc);
void publish_auxiliary_scene(const Definition&,const std::filesystem::path& project,const std::filesystem::path& scene);
Json verify_auxiliary_scene(const Definition&,const std::filesystem::path& project,const std::filesystem::path& scene);
std::string harness(const Definition&,const Json& doc,const Rows& static_rows={});
}
