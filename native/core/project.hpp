#pragma once
#include "core/generator.hpp"
#include "core/transaction.hpp"
#include <iosfwd>

namespace svut {
struct Checklist {
    std::vector<std::string> required, optional;
};

std::string sha256(std::string_view bytes);
std::string sha256_file(const std::filesystem::path& path);
Checklist collect_todos(const Files& files);
std::string state_json(const DutInfo& dut, const std::string& created, const Files& digests);

struct Generation {
    Checklist todos;
    std::size_t file_count;
    std::vector<std::string> port_changes;
};

Generation plan_generation(ProjectTree& tree, const DutInfo& dut, const std::string& timestamp,
                           const std::filesystem::path& templates, bool force);
void plan_migration(ProjectTree& source, ProjectTree& target);
void preview(ProjectTree& tree, std::ostream& out, bool migration = false);
// Exact half-open, zero-based physical line edits. Existing unified_diff
// uses the same matching blocks; a deletion has empty new range.
struct DiffRange {
    std::size_t old_begin,old_end,new_begin,new_end;
};
std::vector<DiffRange> diff_ranges(std::string_view old_text,std::string_view new_text);
void unified_diff(std::ostream& out, std::string_view old_text, std::string_view new_text,
                  const std::string& old_name, const std::string& new_name);
} // namespace svut
