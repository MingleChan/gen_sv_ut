#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace svut {
struct Region {
    std::string name;
    std::size_t begin, end;
};

std::vector<Region> regions(const std::string& key, std::string_view text);
void validate_state(const std::string& state);
} // namespace svut
