#include "core/trial.hpp"
#include "core/workbench/detail.hpp"
#include "core/filelist.hpp"

#include <sstream>

namespace svut {
namespace {
namespace fs = std::filesystem;
using namespace wb;

constexpr size_t file_limit = 16 * 1024 * 1024;
constexpr size_t total_limit = 64 * 1024 * 1024;

// Both arguments are existing, link-checked directories. Check identity too
// so case aliases and alternate spellings cannot put a trial inside root.
bool within(const fs::path& root, fs::path dir) {
    for (;;) {
        if (fs::equivalent(root, dir)) return true;
        if (dir == dir.root_path()) return false;
        dir = dir.parent_path();
    }
}

void unlocked(const fs::path& root) {
    if (fs::symlink_status(root / ".ut-write-lock").type() != fs::file_type::not_found)
        fail("Source project has a pending write lock");
}

bool hdl(const fs::path& path) {
    const auto ext = lower(sv::utf8(path.extension()));
    return ext == ".sv" || ext == ".svh" || ext == ".v" || ext == ".vh" || ext == ".inc";
}

string relative_name(const fs::path& path) {
    const auto bytes = path.generic_u8string();
    return {bytes.begin(), bytes.end()};
}

// Bound the inputs before plan_edit reads the SV. Never recurse into sim,
// project history, backups or paths supplied by the editor document.
Names inventory(const fs::path& root) {
    Names files;
    size_t remaining = total_limit;
    auto add = [&](const fs::path& path) {
        const auto key = relative_name(path.lexically_relative(root));
        const auto status = fs::symlink_status(path);
        if (fs::is_symlink(status)) fail("Unsafe link in trial inputs: " + key);
        if (!fs::is_regular_file(status))
            fail("Missing or unsafe trial input: " + key);
        const auto size = fs::file_size(path);
        if (size > file_limit || size > remaining || files.size() >= 10000)
            fail("Trial input limit exceeded: " + key);
        remaining -= size;
        files.insert(key);
    };
    for (const string sub : {"tb", "rtl", "sim"}) {
        const auto dir = root / sub;
        if (!ProjectTree(dir).exists()) fail("Missing trial input directory: " + sub);
        if (sub == "sim") continue;
        for (const auto& entry : fs::recursive_directory_iterator(dir)) {
            const auto& path = entry.path();
            const auto status = entry.symlink_status();
            if (fs::is_symlink(status)) fail("Unsafe link in trial inputs: " + sv::utf8(path));
            if (fs::is_directory(status)) {
#ifdef _WIN32
                // ProjectTree also detects junctions before the iterator descends.
                ProjectTree checked(path);
#endif
                continue;
            }
            if (hdl(path) || path.extension() == ".f" || path.extension() == ".memh") add(path);
        }
    }
    add(root / state_file);
    add(root / "sim/Makefile");
    for (const auto key : {config, "sim/uvs_tools.py"})
        if (fs::exists(fs::symlink_status(root / key))) add(root / key);
    return files;
}

const string& required(const Images& files, const string& key) {
    const auto it = files.find(key);
    if (it == files.end() || !it->second) fail("Missing trial input: " + key);
    return *it->second;
}

// Only leading .. may climb out of sim/ (or the directory of an -F list).
// Never cancel a possibly missing or linked component in "name/../".
fs::path local_path(fs::path base, const fs::path& path, bool rtl) {
    bool entered = false;
    for (const auto& part : path) {
        if (part == "..") {
            if (entered || base.empty()) fail("Trial filelist escapes the project: " + sv::utf8(path));
            base = base.parent_path();
        } else if (part != "." && !part.empty()) {
            entered = true;
            base /= part;
        }
    }
    if (base.empty() || *base.begin() != (rtl ? "rtl" : "tb"))
        fail("Unsafe trial filelist path: " + sv::utf8(path));
    return base;
}

// The generated Makefile interprets -filelist relative to sim/. Keep absolute
// RTL dependencies in place, but never resolve a relative escape against the
// *new* parent directory. No command expansion or copying from the filelist.
void check_lists(const fs::path& root, const Images& files) {
    Names active, checked;
    auto visit = [&](auto&& self, const string& key, bool rtl, const fs::path& base) -> void {
        const auto id = string(rtl ? "rtl:" : "tb:") + sv::utf8(base) + ":" + key;
        if (checked.contains(id)) return;
        if (active.size() >= 32 || !active.insert(id).second) fail("Trial filelist cycle: " + key);
        std::istringstream input(required(files, key));
        bool source = false;
        for (string line; std::getline(input, line);) {
            const auto tokens = svut::filelist_line(line);
            for (size_t i = 0; i < tokens.size(); ++i) {
                const auto& option = tokens[i];
                if (option == "-D" || option == "-define") {
                    if (++i == tokens.size()) fail("Missing define in " + key);
                    continue;
                }
                if (option.starts_with("+define+") || option.starts_with("-D")) continue;
                const bool nested = option == "-f" || option == "-F" || option == "-filelist";
                const bool dir = option.starts_with("+incdir+") || option == "-I" || option == "-incdir";
                if (nested || option == "-I" || option == "-incdir" || option == "-v") {
                    if (++i == tokens.size()) fail("Missing filelist operand in " + key);
                } else if (!dir && option.starts_with('-')) fail("Unsupported trial option: " + option);
                const auto name = option.starts_with("+incdir+") ? option.substr(8) : tokens[i];
                if (name.empty() || name.find_first_of("$`\r\n") != string::npos ||
                    (dir && name.find('+') != string::npos) ||
                    name.find('\0') != string::npos || name.front() == '+' || name.front() == '-')
                    fail("Unsafe trial filelist entry in " + key);
                const auto path = sv::path_from_utf8(name);
                if (path.is_absolute()) {
                    if (!rtl || nested || (!dir && !hdl(path))) fail("Unsafe external trial input: " + name);
                    ProjectTree parent(dir ? path : path.parent_path());
                    if (!parent.exists() || within(root, parent.root()) ||
                        (!dir && !fs::is_regular_file(fs::symlink_status(path))))
                        fail("Missing or unsafe external RTL: " + name);
                } else {
                    const auto rel = local_path(base, path, rtl);
                    const string local = relative_name(rel);
                    if (nested) self(self, local, rtl, option == "-F" ? rel.parent_path() : fs::path("sim"));
                    else if (dir) {
                        const auto first = files.lower_bound(local + "/");
                        if (first == files.end() || !first->first.starts_with(local + "/"))
                            fail("Missing trial include directory: " + name);
                    } else {
                        if (!hdl(rel)) fail("Invalid trial source: " + local);
                        required(files, local);
                    }
                }
                source |= !dir;
            }
        }
        if (!source) fail("No trial sources in " + key);
        active.erase(id);
        checked.insert(id);
    };
    visit(visit, "rtl/rtl.f", true, "sim");
    visit(visit, "tb/tb.f", false, "sim");
}

void check_inputs(const fs::path& root, const Images& files) {
    const auto state = document(required(files, state_file));
    const auto& generated = state.at("files");
    const string make_key = "sim/Makefile";
    const auto& make = required(files, make_key);
    if (sha256(make) != field(generated, make_key))
        fail("Modified trial driver needs review: " + make_key);
    const string helper = "sim/uvs_tools.py";
    if (make.find("uvs_tools.py") != string::npos && sha256(required(files, helper)) != field(generated, helper))
        fail("Modified trial driver needs review: " + helper);
    for (const auto& [key, bytes] : files) {
        if (!hdl(sv::path_from_utf8(key))) continue;
        const Code code(*bytes);
        for (size_t i = 0; i < code.size(); ++i) {
            if (!code.at(i, {"`", "include"})) continue;
            if (!quoted(code[i+2])) fail("Dynamic trial include in " + key);
            const auto name = unquote(code[i+2]);
            const auto path = sv::path_from_utf8(name);
            if (path.has_root_path() || name.find('\\') != string::npos ||
                std::find(path.begin(), path.end(), "..") != path.end())
                fail("Unsafe trial include in " + key + ": " + name);
            // RTL may also use the external search paths in rtl.f.
            if (key.starts_with("rtl/")) continue;
            const auto local = key.substr(0, key.rfind('/') + 1) + name;
            if (!files.contains(local) && !files.contains("tb/env/" + name) && !files.contains("tb/tests/" + name))
                fail("Missing or unsafe trial include in " + key + ": " + name);
        }
    }
    check_lists(root, files);
}
} // namespace

Trial prepare_trial(const fs::path& root, std::string_view document, const fs::path& dest) {
    if (root.native().find(fs::path::value_type{}) != string::npos ||
        dest.native().find(fs::path::value_type{}) != string::npos)
        fail("NUL in trial path");
    ProjectTree source(root), target(dest);
    auto raw = fs::absolute(dest);
    while (raw != raw.root_path() && !raw.has_filename()) raw = raw.parent_path();
    if (!source.exists() || !fs::is_directory(root)) fail("Missing source project");
    if (target.exists() || !fs::is_directory(raw.parent_path()) || within(source.root(), target.root().parent_path()))
        fail("Specify a new trial directory outside the source project in an existing parent");
    unlocked(source.root());
    if (document.size() > file_limit || document.find('\0') != V::npos)
        fail("Invalid trial document");
    const auto inputs = inventory(source.root());
    EditRequest request;
    request.action = EditAction::patch;
    request.keep_external_stimulus = true;
    request.document = string(document);
    const auto plan = plan_edit(source, request);
    if (!plan.shared.empty()) fail("Shared RM confirmation required: " + join(plan.shared, ", "));
    Trial result{val(wb::document(*request.document), "_revision"),
                 val(wb::document(plan.document), "_revision")};

    // changes() includes the persisted GUI config as well as SV additions
    // and deletions. Unchanged files retain their exact original bytes.
    for (const auto& name : inputs) {
        if (source.changes().contains(name)) continue;
        const auto& bytes = source.bytes(name);
        if (!bytes) fail("Trial input disappeared: " + name);
        target.set(name, bytes);
    }
    for (const auto& [name, next] : source.changes())
        if (next) target.set(name, next);
    check_inputs(source.root(), target.changes());
    // ProjectTree stages the state last and never replaces an existing root.
    // Repeat the check on the older per-file installation path as well.
    target.commit(false, [&](V step, const string& key) {
        if (key != state_file || (step != "stage" && step != "install")) return;
        if (inventory(source.root()) != inputs) fail("Trial input set changed");
        source.verify();
        check_lists(source.root(), target.changes());
        unlocked(source.root());
    });
    return result;
}
} // namespace svut
