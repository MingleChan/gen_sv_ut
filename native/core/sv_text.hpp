#pragma once
#include "core/parser.hpp"
#include <string_view>

namespace svut::sv {

using View = std::string_view;
inline constexpr View spaces = " \t\r\n\f\v";

inline bool alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
inline bool word(char c) { return alpha(c) || (c >= '0' && c <= '9'); }
inline bool id_char(char c) { return word(c) || c == '$'; }
inline std::string utf8(const std::filesystem::path& path) {
    const auto s = path.u8string();
    return std::string(s.begin(), s.end());
}
inline std::filesystem::path path_from_utf8(View s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

inline View trim(View text) {
    const auto start = text.find_first_not_of(spaces);
    if (start == View::npos) return {};
    return text.substr(start, text.find_last_not_of(spaces) - start + 1);
}
unsigned utf8_length(View bytes, std::size_t i);
void check_utf8(View bytes, const std::string& name);
std::string normalized(View text);
std::size_t skip_space(View text, std::size_t pos);
View identifier(View text, std::size_t pos = 0);
// Skip a quoted string or escaped identifier at pos, otherwise leave pos alone.
std::size_t skip_literal(View text, std::size_t pos);
View next_identifier(View text, std::size_t& pos);
View balanced(View text, std::size_t& pos, char open = '(', char close = ')');
std::vector<View> split(View text, char sep = ',');
inline void warning(const ParseOptions& options, const std::string& message) {
    if (options.warn) options.warn("[WARN] " + message);
}

} // namespace svut::sv
