#pragma once
#include "core/transaction.hpp"
#include <vector>
#include <string_view>

namespace svut {
// Use the same validation and formatting as the stimulus SV writeback.
std::string preview_stimulus(std::string_view signal,std::string_view type,std::string_view value);

// Canonical v4 managed registration, or empty for an invalid name. Accept
// either a bare name or one case-insensitive tc_ prefix; the caller handles the
// reserved tc_sanity name separately for more precise diagnostics.
std::string managed_case_registration(std::string_view name);

enum class EditAction { sync, draft, patch };

struct EditRequest {
    EditAction action = EditAction::sync;
    // The JSON returned by sync, with edits confined to gui.
    FileImage document;
    // Optional reviewed canonical IR input; supported only for patch planning.
    FileImage ir_document;
    bool write = false;
    bool accept_disk = false;
    bool discard_draft = false;
    bool allow_shared_rm = false;
    // Return read-only SV identities outside the persisted editor configuration.
    bool include_case_identities = false;
    // Desktop edits must never adopt user-authored constraint text implicitly.
    bool keep_external_stimulus = false;
    // E08-only read-only source drift observation, bound to stable exact SHA.
    // Not an IR update, not accept_disk, never available to a write or review.
    std::map<std::string,std::string> hot_source_observations;
};

struct EditResult {
    std::string document;
    std::vector<std::string> warnings, shared;
    Images changes;
    std::filesystem::path backup;
};

// Stage a reviewable transaction without writing. The caller must obtain
// consent for result.shared before committing this exact tree.
EditResult plan_edit(ProjectTree& tree, const EditRequest& request);

// No UI dependencies. A preview never commits. The caller may replay a
// reviewed document with write=true; all revisions are checked again.
EditResult edit_project(const std::filesystem::path& root, const EditRequest& request);
} // namespace svut
