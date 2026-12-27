#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace svut {
struct Trial {
    std::string source_revision, draft_revision;
};

// Apply an edited sync document to a new project outside root. On success
// the caller owns dest, including any later simulation outputs. Throws on
// conflict or preparation failure. External RTL remains referenced in place.
Trial prepare_trial(const std::filesystem::path& root, std::string_view document,
                    const std::filesystem::path& dest);
} // namespace svut
