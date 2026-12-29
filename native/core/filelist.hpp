#pragma once
#include <optional>
#include <vector>
#include <string>
#include <string_view>
namespace svut {
std::optional<std::vector<std::string>> split_filelist_tokens(std::string_view line);
std::vector<std::string> filelist_line(std::string_view line);
}
