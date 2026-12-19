#pragma once
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace svut {
inline constexpr char state_file[] = ".ut-state.json";

// A disengaged value denotes an absent file or a planned deletion.
// Original bytes stay intact for optimistic checks, including line endings.
using FileImage = std::optional<std::string>;
using Images = std::map<std::string, FileImage>;
using Checkpoint = std::function<void(std::string_view, const std::string&)>;

class ProjectTree {
public:
    explicit ProjectTree(const std::filesystem::path& root);
    const std::filesystem::path& root() const { return root_; }
    bool exists() const { return exists_; }
    const Images& changes() const { return changes_; }
    // Remember the set as well as individual snapshots, so additions
    // during an open workbench transaction are also detected.
    const std::vector<std::string>& track_sources();
    // Exact snapshot, including original line endings. Stable for the lifetime of the tree.
    const FileImage& bytes(const std::string& name);
    FileImage text(const std::string& name);
    void set(const std::string& name, FileImage replacement);
    void verify() const;
    // Returns the retained backup directory, or an empty path.
    std::filesystem::path commit(bool backup = true, const Checkpoint& checkpoint = {}) const;
private:
    std::filesystem::path root_;
    bool exists_;
    std::optional<std::vector<std::string>> sources_;
    Images before_, changes_;
};
} // namespace svut
