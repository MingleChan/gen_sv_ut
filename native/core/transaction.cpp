#include "core/transaction.hpp"
#include "core/sv_text.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <random>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace svut {
namespace {
namespace fs = std::filesystem;
using std::string;
using std::runtime_error;
using sv::utf8;

fs::file_status checked(const fs::path& path) {
    const auto status = fs::symlink_status(path);
    bool link = fs::is_symlink(status);
#ifdef _WIN32
    const auto attr = GetFileAttributesW(path.c_str());
    link |= attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT);
#endif
    if (link) throw runtime_error("Unsafe link in project path: " + utf8(path));
    return status;
}

bool directory(const fs::path& path) {
    const auto status = checked(path);
    if (!fs::exists(status)) return false;
    if (!fs::is_directory(status)) throw runtime_error("Expected directory: " + utf8(path));
    return true;
}

bool check_root(const fs::path& root) {
    auto path = root.root_path();
    for (const auto& part : root.relative_path()) {
        path /= part;
        if (!directory(path)) return false;
    }
    return true;
}

fs::path relative_file(const string& key) {
    const auto rel = sv::path_from_utf8(key);
    if (rel.has_root_path() || key.empty() || key.find('\0') != string::npos ||
        key.find('\\') != string::npos || key.find("//") != string::npos)
        throw runtime_error("Unsafe relative path: " + key);
    for (const auto& part : rel) {
        if (part.empty() || part == "." || part == ".." || part.has_root_path())
            throw runtime_error("Unsafe relative path: " + key);
#ifdef _WIN32
        const auto& name = part.native();
        if (name.find(L':') != string::npos || name.back() == L'.' || name.back() == L' ')
            throw runtime_error("Unsafe Windows path: " + key);
#endif
    }
    auto top = utf8(*rel.begin());
    for (char& c : top) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    if (top.starts_with(".ut-") && key != state_file)
        throw runtime_error("Reserved project path: " + key);
    return rel;
}

#ifdef __MINGW32__
// MinGW's directory iterator can report an empty directory beyond MAX_PATH
// even when file reads succeed. Never accept a partial source inventory.
template<class Visit>
void scan_sources(const fs::path& start, Visit visit) {
    std::vector<fs::path> pending{start};
    while (!pending.empty()) {
        const auto dir = std::move(pending.back());
        pending.pop_back();
        if (!directory(dir)) throw runtime_error("SV directory disappeared: " + utf8(dir));
        auto mask = dir / L"*";
        mask.make_preferred();
        WIN32_FIND_DATAW entry;
        struct Search {
            HANDLE handle;
            ~Search() { if (handle != INVALID_HANDLE_VALUE) FindClose(handle); }
        } search{FindFirstFileW(mask.c_str(), &entry)};
        if (search.handle == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND && directory(dir)) continue;
            throw fs::filesystem_error("FindFirstFileW", dir, std::error_code(error, std::system_category()));
        }
        do {
            const std::wstring_view name(entry.cFileName);
            if (name == L"." || name == L"..") continue;
            const auto path = dir / name;
            const auto status = checked(path);
            if (fs::is_directory(status)) pending.push_back(path);
            else visit(path, status);
        } while (FindNextFileW(search.handle, &entry));
        const auto error = GetLastError();
        if (error != ERROR_NO_MORE_FILES)
            throw fs::filesystem_error("FindNextFileW", dir, std::error_code(error, std::system_category()));
    }
}
#endif

std::vector<string> source_names(const fs::path& root) {
    std::vector<string> names;
    if (!directory(root / "tb")) return names;
    const auto collect = [&](const fs::path& path, fs::file_status status) {
        if (path.extension() != ".sv" && path.extension() != ".svh") return;
        if (!fs::is_regular_file(status)) throw runtime_error("Invalid SV source: " + utf8(path));
        const auto key = path.lexically_relative(root).generic_u8string();
        names.emplace_back(key.begin(),key.end());
    };
    for (const auto sub : {"tb/env","tb/tests"}) {
        if (!directory(root / sub)) continue;
#ifdef __MINGW32__
        scan_sources(root / sub, collect);
#else
        for (const auto& item : fs::recursive_directory_iterator(root / sub)) {
            const auto status = checked(item.path());
            if (!fs::is_directory(status)) collect(item.path(), status);
        }
#endif
    }
    std::sort(names.begin(),names.end());
    return names;
}

FileImage read_file(const fs::path& path) {
    const auto status = checked(path);
    if (!fs::exists(status)) return {};
    if (!fs::is_regular_file(status)) throw runtime_error("Expected file: " + utf8(path));
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const auto n = in.tellg();
    if (n < 0) throw runtime_error("Cannot read: " + utf8(path));
    string bytes(static_cast<std::size_t>(n), '\0');
    in.seekg(0);
    if (!in.read(bytes.data(), n) || in.peek() != std::char_traits<char>::eof() || in.bad())
        throw runtime_error("Read failed or file changed: " + utf8(path));
    return bytes;
}

FileImage snapshot(const fs::path& root, const string& key) {
    const auto relative = relative_file(key);
    auto parent = root;
    for (const auto& part : relative.parent_path()) {
        parent /= part;
        if (!directory(parent)) return {};
    }
    return read_file(root / relative);
}

void write_new(const fs::path& file, const string& text) {
#ifdef _WIN32
    // Legacy msvcrt can ignore fopen's 'x'. CREATE_NEW must fail even for
    // a different spelling of the same path on a case-insensitive volume.
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) throw runtime_error("Cannot stage " + utf8(file));
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto chunk = static_cast<DWORD>(std::min<std::size_t>(text.size() - offset, 1 << 20));
        DWORD written = 0;
        if (!WriteFile(handle, text.data() + offset, chunk, &written, nullptr) || !written) break;
        offset += written;
    }
    if (!CloseHandle(handle) || offset != text.size())
        throw runtime_error("Cannot write " + utf8(file));
#else
    auto* handle = std::fopen(file.c_str(), "wbx");
    if (!handle) throw runtime_error("Cannot stage " + utf8(file));
    const auto written = std::fwrite(text.data(), 1, text.size(), handle);
    if (std::fclose(handle) || written != text.size())
        throw runtime_error("Cannot write " + utf8(file));
#endif
}

// Never replace a file created after the last check. EL7 kernels may not
// implement renameat2. For files the private staging link can then stay
// until cleanup. For directories the caller takes the per-file path.
bool install(const fs::path& from, const fs::path& to, bool folder = false) {
#ifdef _WIN32
    (void)folder;
    if (!MoveFileW(from.c_str(), to.c_str()))
        throw fs::filesystem_error("MoveFile", from, to,
            std::error_code(static_cast<int>(GetLastError()), std::system_category()));
#else
#if defined(SYS_renameat2) && !defined(SVUT_NO_RENAMEAT2)
    constexpr unsigned no_replace = 1;
    if (syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), no_replace) == 0)
        return true;
    const int error = errno;
    if (error != ENOSYS && error != EINVAL && error != EOPNOTSUPP)
        throw fs::filesystem_error("renameat2", from, to, std::error_code(error, std::generic_category()));
#endif
    if (folder) return false;
    fs::create_hard_link(from, to);
#endif
    return true;
}

// Delete only an exclusively acquired, private staging directory. A failed
// restoration explicitly detaches the backup from automatic cleanup.
struct PrivateDir {
    fs::path path;
    bool owned = false;
    void claim(const fs::path& name) {
        path = name;
        if (!fs::create_directory(path))
            throw runtime_error("Project busy or directory already exists: " + utf8(path));
        owned = true;
#ifndef _WIN32
        fs::permissions(path, fs::perms::owner_all, fs::perm_options::replace);
#endif
    }
    ~PrivateDir() {
        std::error_code ignored;
        if (owned) fs::remove_all(path, ignored);
    }
};

struct Entry {
    string key;
    fs::path target, staged, saved;
    const FileImage& next;
    bool moved = false, installed = false;
};

void make_parents(const fs::path& root, const fs::path& relative, std::vector<fs::path>& made) {
    auto parent = root;
    for (const auto& name : relative.parent_path()) {
        parent /= name;
        if (!directory(parent) && fs::create_directory(parent)) made.push_back(parent);
        if (!directory(parent)) throw runtime_error("Cannot create directory " + utf8(parent));
    }
}

bool undo(const fs::path& root, const std::vector<Entry>& entries, const std::vector<fs::path>& made) {
    bool restored = true;
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (!it->installed && !it->moved) continue;
        try {
            if (!check_root(root)) throw runtime_error("Missing project");
            auto current = snapshot(root, it->key);
            if (it->installed && current) {
                if (current != it->next) throw runtime_error("Concurrent edit");
                fs::remove(it->target);
            }
            if (it->moved) install(it->saved, it->target);
        } catch (...) { restored = false; }
    }
    for (auto it = made.rbegin(); it != made.rend(); ++it) {
        std::error_code ignored;
        fs::remove(*it, ignored); // Nonrecursive: leave unrelated files untouched.
    }
    return restored;
}
} // namespace

ProjectTree::ProjectTree(const fs::path& root) {
    if (root.empty()) throw runtime_error("Empty output directory");
    root_ = fs::absolute(root);
    check_root(root_);
    root_ = root_.lexically_normal();
    while (root_ != root_.root_path() && !root_.has_filename()) root_ = root_.parent_path();
    exists_ = check_root(root_);
}

const std::vector<string>& ProjectTree::track_sources() {
    if (!sources_) sources_ = source_names(root_);
    return *sources_;
}

const FileImage& ProjectTree::bytes(const string& name) {
    auto it = before_.find(name);
    if (it == before_.end()) {
        auto image = snapshot(root_, name);
        if (image) sv::check_utf8(*image, name);
        it = before_.emplace(name, std::move(image)).first;
    }
    return it->second;
}

FileImage ProjectTree::text(const string& name) {
    auto bytes = this->bytes(name);
    if (bytes && bytes->find('\r') != string::npos) {
        std::size_t n = 0;
        for (std::size_t i = 0; i < bytes->size(); ++i) {
            const auto ch = (*bytes)[i];
            (*bytes)[n++] = ch == '\r' ? '\n' : ch;
            if (ch == '\r' && i + 1 < bytes->size() && (*bytes)[i+1] == '\n') ++i;
        }
        bytes->resize(n);
    }
    return bytes;
}

void ProjectTree::set(const string& name, FileImage replacement) {
    if (text(name) == replacement) { changes_.erase(name); return; }
    auto parent = relative_file(name).parent_path();
    while (!parent.empty()) {
        const auto s = parent.generic_u8string();
        if (changes_.contains(string(s.begin(), s.end())))
            throw runtime_error("File/directory collision: " + name);
        parent = parent.parent_path();
    }
    const auto child = changes_.lower_bound(name + "/");
    if (child != changes_.end() && child->first.starts_with(name + "/"))
        throw runtime_error("File/directory collision: " + name);
    changes_[name] = std::move(replacement);
}

void ProjectTree::verify() const {
    if (check_root(root_) != exists_) throw runtime_error("Project directory changed: " + utf8(root_));
    if (sources_ && source_names(root_) != *sources_) throw runtime_error("SV source set changed");
    for (const auto& [key, original] : before_)
        if (snapshot(root_, key) != original) throw runtime_error("File changed during generation: " + key);
}

fs::path ProjectTree::commit(bool backup, const Checkpoint& checkpoint) const {
    if (changes_.empty()) return {};
    verify();
    const auto step = [&](const char* what, const string& key) {
        if (checkpoint) checkpoint(what, key);
    };
    const auto parent = exists_ ? root_ : root_.parent_path();
    if (!exists_) fs::create_directories(parent);
    std::random_device random;
    const auto id = std::to_string(random()) + "-" + std::to_string(random());
    PrivateDir staging, previous;
    staging.claim(parent / (exists_ ? ".ut-write-lock" : ".ut-stage-" + id));
    const auto pending = staging.path / "new";
    fs::create_directory(pending);
    const auto saved = backup ? root_ / (".ut-backup-" + id) : staging.path / "old";
    std::vector<Entry> entries;
    entries.reserve(changes_.size());
    auto stage = [&](const string& key, const FileImage& next) {
        const auto rel = relative_file(key);
        entries.push_back({key, root_ / rel, pending / rel, saved / rel, next});
        if (next) {
            step("stage", key);
            fs::create_directories(entries.back().staged.parent_path());
            write_new(entries.back().staged, *next);
        }
    };
    for (const auto& [key, next] : changes_) if (key != state_file) stage(key, next);
    if (changes_.contains(state_file)) stage(state_file, changes_.at(state_file));
    verify();
    // Optional optimistic external-dependency gate at the last publish edge,
    // after staging all bytes but before any output project is installed.
    if (!exists_) step("publish", "");
    if (!exists_ && install(pending, root_, true)) return {};
    if (exists_) previous.claim(saved);

    std::vector<fs::path> made;
    try {
        if (!exists_) {
            if (!fs::create_directory(root_)) throw runtime_error("Output directory already exists");
            made.push_back(root_);
        }
        for (auto& entry : entries) {
            const auto& key = entry.key;
            const auto& old = before_.at(key);
            step("replace", key);
            if (!check_root(root_) || snapshot(root_, key) != old)
                throw runtime_error("File changed before replacement: " + key);
            make_parents(root_, relative_file(key), made);
            if (old) {
                fs::create_directories(entry.saved.parent_path());
                fs::rename(entry.target, entry.saved);
                entry.moved = true;
                if (read_file(entry.saved) != old)
                    throw runtime_error("File changed during replacement: " + key);
            }
            if (entry.next) {
                step("install", key);
                if (!check_root(root_) || snapshot(root_, key))
                    throw runtime_error("Target appeared during replacement: " + key);
                install(entry.staged, entry.target);
                entry.installed = true;
            }
            step("done", key);
        }
    } catch (...) {
        if (!undo(root_, entries, made)) {
            previous.owned = false;
            if (!backup) staging.owned = false;
            throw runtime_error("Rollback incomplete. Review project and recover originals from " + utf8(saved));
        }
        throw;
    }
    if (!exists_ || !backup) return {};
    previous.owned = false;
    return saved;
}
} // namespace svut
