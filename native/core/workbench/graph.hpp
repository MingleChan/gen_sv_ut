#pragma once

#include "core/transaction.hpp"

namespace svut {

// Storage identity and current source location are separate from display names.
// v4 projection IDs are read-only, session-scoped identities; they are not v5 IDs.
struct InstructionGroup {
    std::string id, name, model_code, model_source, function, model_file;
    std::vector<std::string> members;
    std::string diagnostic;
    bool model_resolved = false;
};

struct GroupCase {
    std::string id, name, registration, instruction_id, file;
};

struct InstructionGraph {
    int schema = 4;
    std::vector<InstructionGroup> instructions;
    std::vector<GroupCase> cases;
    std::vector<std::string> diagnostics;
};

// No config writes, upgrading, backup creation or other disk changes.
InstructionGraph read_instruction_graph(const std::filesystem::path& root);

using GroupIdFactory = std::function<std::string()>;
struct GroupPreview {
    InstructionGraph graph;
    std::vector<std::string> conflicts;
    // Changes refer to an isolated target copy, never to the source directory.
    Images changes;
    std::string source_revision;
};

// Graph conversion and byte-exact source checks. A conflict returns no changes.
// IDs in a successful preview are allocated once by the given factory.
GroupPreview preview_instruction_grouping(const std::filesystem::path& root,
                                           const GroupIdFactory& make_id = {});

// Explicitly experimental copy only. No caller may enable this in production
// UI/CLI before the target simulator has validated the format.
class GroupingReview {
public:
    const GroupPreview& preview() const { return preview_; }
    const std::vector<std::string>& target_files() const { return target_files_; }
    const std::string& review_digest() const { return digest_; }
    // Provides only captured originals of changed paths, not a fresh disk read.
    FileImage reviewed_original(const std::string& key) const {
        if (!preview_.changes.contains(key)) return {};
        const auto before=target_images_.find("group-review/originals/"+key+".txt");
        return before==target_images_.end() ? FileImage{} : before->second;
    }

    // Writes only a new directory outside the source tree. Digest must be the
    // one actually reviewed. Source snapshots are rechecked before publication.
    void write_experimental_copy(const std::filesystem::path& target,
                                 std::string_view accepted_digest,
                                 const Checkpoint& checkpoint = {}) const;

private:
    explicit GroupingReview(const std::filesystem::path& source) : source_(source) {}
    friend GroupingReview prepare_grouping_review(const std::filesystem::path&,
                                                   const GroupIdFactory&);
    ProjectTree source_;
    GroupPreview preview_;
    Images target_images_;
    std::vector<std::string> target_files_;
    std::string digest_;
    std::filesystem::path rtl_source_;
    std::string rtl_digest_;
};

GroupingReview prepare_grouping_review(const std::filesystem::path& source,
                                       const GroupIdFactory& make_id = {});

// Guards all old in-place project writers, including --force and old migrate.
void require_legacy_workbench_schema(ProjectTree& tree);

} // namespace svut
