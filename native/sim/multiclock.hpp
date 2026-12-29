#pragma once
#include "core/multiclock.hpp"
#include "sim/events.hpp"
#include <filesystem>
#include <memory>
#include <string_view>
namespace svut::multiclock {
// Compact project-bound declaration only, no source text or runtime data.
ir::Json expected_scope(const ir::Json& doc);
class EvidenceCollector {
public:
    EvidenceCollector();
    ~EvidenceCollector();
    EvidenceCollector(EvidenceCollector&&) noexcept;
    EvidenceCollector& operator=(EvidenceCollector&&) noexcept;
    // audit::Reader snapshots share immutable captured rows; only a
    // later actual relevant append detaches the bounded row inventory.
    EvidenceCollector(const EvidenceCollector&) noexcept;
    EvidenceCollector& operator=(const EvidenceCollector&) noexcept;
    void line(std::string_view raw);
    void seal(const events::Summary& original);
    ir::Json verify(const ir::Json& scope,bool detail=false) const;
private:
    struct Impl;
    std::shared_ptr<Impl> impl;
};
// Scope-bound passive observation. Throws controlled diagnostic on missing,
// malformed or truncated original evidence; never upgrades E01's primary
// physical/F06 proof and never represents CDC signoff.
ir::Json inspect(const ir::Json& doc,const std::filesystem::path& raw,
                 std::string_view expected_sha={});
int cli(const std::vector<std::string>& args);
}
