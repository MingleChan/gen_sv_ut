#pragma once
#include "third_party/json.hpp"
#include <map>
#include <vector>

namespace svut::table_check {
using Json = nlohmann::json;
struct Column {
    std::string name;
    unsigned bits;
    bool input, is_signed;
};
struct Layout {
    std::string binding;
    std::vector<Column> columns;
};
struct Plan {
    unsigned required = 0;
    std::map<std::string, std::string> masks;
    std::string body;
};

// The editor and the isolated CLI process independently derive the same
// interface. Neither accepts user-supplied SV expressions or source snippets.
Layout layout(const Json& ir);
Plan compile(const Json& ir, const Json& table);
}
