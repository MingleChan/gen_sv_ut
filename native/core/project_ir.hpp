#pragma once
#include "core/transaction.hpp"
#include "third_party/json.hpp"
namespace svut::ir {
using Json=nlohmann::json;
inline constexpr char filename[]="svut.project.json";
Json parse(std::string_view text,std::string_view source);
void validate(const Json& doc,std::string_view source);
Json load(const std::filesystem::path& root);
Json load_file(const std::filesystem::path& path);
std::string compile_fingerprint(const Json& doc);
// Exact existing I05 managed-check preview, staged in tree but not committed.
// A caller accepting a prior review must re-plan fresh and compare the digest.
struct ManagedChecksPlan {Json document,files;std::string review_digest,diff;};
ManagedChecksPlan plan_managed_checks(ProjectTree& tree,std::string_view config_bytes,
                                     std::string_view provenance="confirmed spec",bool scenario_coverage=false);
struct Migration {Json document;std::string review_digest;};
Migration plan_migration(ProjectTree& tree,std::string_view accepted={});
void check_editor_sources(ProjectTree& tree,const Json& doc,bool accept_disk,
                          const std::map<std::string,std::string>& hot_sources={});
void check_projection(const Json& doc,const Json& gui,const Json& metadata,bool accept_disk);
void validate_editable_declaration(const Json& current,const Json& desired);
void stage_editor_projection(ProjectTree& tree,Json doc,const Json& editor);
// E07 private create-only project variant. Empty destination performs a
// read-only re-elaboration; nonempty destination publishes the same binding.
Json rebuild_variant(const std::filesystem::path& base,const std::filesystem::path& destination,
                     const std::map<std::string,std::string>& overrides,const std::string& variant_id);
// Same canonical preflight for CLI and desktop; read-only, no subprocess.
Json inspect_import(const std::vector<std::string>& args);
Json create_project(const std::vector<std::string>& args); // same canonical create path; no process-global stdout capture
// EV01: interface evolution, existing-project CSR/peripheral editing, and atomic rollback.
Json evolve_project(const std::vector<std::string>& args);
Json edit_auxiliary(const std::vector<std::string>& args,bool is_csr);
Json rollback_project(const std::vector<std::string>& args);
Json auxiliary_presentation(const Json& doc);
int patch_cli(const std::vector<std::string>& args);
int cli(const std::vector<std::string>& args);
}
