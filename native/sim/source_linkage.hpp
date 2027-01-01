#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace svut::ev05 {

struct SourceLinkRequest {
    std::string file_path;
    std::string expected_sha256;
    std::string signal_field;
    std::string run_id;
    std::string task_id;
    std::optional<std::uint64_t> window_from_fs;
    std::optional<std::uint64_t> window_to_fs;
};

struct SourceCandidate {
    unsigned line = 0; // 1-based line number in verified RTL source
    std::string snippet;
    std::string mapping_basis;
    bool speculative = true; // true -> 推测候选; false -> 精确端口声明匹配
    std::string confidence_label; // "推测候选" | "精确声明"
};

struct SourceLinkResult {
    bool ok = false;
    std::string state; // "READY", "VERSION_MISMATCH", "FILE_MISSING", "NO_MATCH"
    std::string file_path;
    std::string expected_sha256;
    std::string actual_sha256;
    std::string source_version_label;
    std::string mapping_basis;
    std::string degrade_reason;
    bool verdict_immutable = true;
    std::vector<SourceCandidate> candidates;
};

// Read-only RTL source location resolver. Verifies on-disk SHA-256 against
// expected_sha256 before scanning; never modifies source files and never
// fabricates line numbers on mismatch or missing file.
SourceLinkResult resolve_source_link(const SourceLinkRequest& req);

} // namespace svut::ev05
