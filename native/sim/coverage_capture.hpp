#pragma once
#include "third_party/json.hpp"
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <cstdint>
#include <string_view>
#include <string>
#include <vector>
namespace svut::coverage {
struct Request {
    std::filesystem::path project,log,proof_dir,receipt;
    std::string run,task,expected_digest,case_name,seed;
};
namespace detail {
// Consume exact raw bytes, hash before CRLF normalization, and deliver
// bounded lines. Throws on a changed digest, stream error or actual byte
// limit. Shared by production analyzer and deterministic integrity test.
std::string scan_raw(std::istream&,std::string_view expected_digest,
    const std::function<void(std::string_view)>& consumer,
    std::uint64_t max_bytes=512ULL*1024*1024);
}
// Analysis is separate from E01: never creates a formal sign-off.
nlohmann::json analyze(const Request&);
int cli(const std::vector<std::string>& args);
}
