#pragma once
#include "core/model.hpp"
#include "third_party/json.hpp"
#include <string_view>
#include <map>
namespace svut::coverage {
using Json=nlohmann::json;
struct Port {
    std::string id,name,direction;
    unsigned width=0;
    bool is_signed=false;
};
struct Plan {
    Json canonical;
    std::string digest,project_id,parameter_set_id,parameter_version,domain,mode;
    std::map<std::string,Port> ports; // physical IDs; only declared sampled fields
};
bool enabled(const Json&);
void configure(Json&,const Json& raw);
void validate(const Json&,std::string_view source);
void bind(DutInfo&,const Json&);
Json identity(const Json&);
void describe(Json&);
Plan load_plan(const Json& doc);
}
