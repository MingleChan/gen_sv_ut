#pragma once

#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace svut::audit {
struct Issue {
    std::string kind, channel, txn, cycle, field, expected, actual;
};
struct Field {
    std::string channel, name;
    std::uint64_t required, checked, missed, unknown, diff;
};
struct Obligation : Field {
    std::uint64_t beat, unreached, waived;
    std::string mask, reason_hex, reason;
};
struct Result {
    std::vector<Obligation> obligations;
    std::vector<Field> fields;
    std::optional<Issue> first;
    std::string verdict, reason;
};
std::optional<Issue> parse_issue(std::string_view line);
Result read(std::istream& stream);
int run(const std::vector<std::string>& args);
} // namespace svut::audit
