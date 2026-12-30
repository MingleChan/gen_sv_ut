#pragma once

#include <stop_token>
#include <string>

namespace svut::audit {
// Detached, read-only "audit LOG [--provenance FILE]". Preview, digest and
// both machine reports describe the same input stream. No authority input.
struct ExternalAudit {
    std::string provenance, digest, preview, json, junit;
    bool preview_truncated = false;
};
ExternalAudit external_audit(const std::string& log, const std::string& provenance,
                             std::stop_token cancel = {});
} // namespace svut::audit
