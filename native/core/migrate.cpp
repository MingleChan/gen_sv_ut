#include "core/project.hpp"
#include "core/workbench/graph.hpp"
#include "core/regions.hpp"
#include "core/sv_text.hpp"

#include <algorithm>
#include <stdexcept>

namespace svut {
namespace {
namespace fs = std::filesystem;
using std::string;
using std::string_view;
using std::runtime_error;

// Keep byte offsets and newlines while excluding comments and string literals
// from signature and endfunction searches.
string mask(string_view text) {
    string copy(text);
    for (std::size_t i = 0; i < text.size();) {
        const auto tag = text.substr(i, 2);
        std::size_t end;
        if (tag == "//") end = text.find('\n', i + 2);
        else if (tag == "/*") {
            end = text.find("*/", i + 2);
            if (end == string_view::npos) throw runtime_error("Unclosed migration comment");
            end += 2;
        } else if (text[i] == '"') {
            end = sv::skip_literal(text, i);
            if (end == i) throw runtime_error("Unclosed migration string");
        } else { ++i; continue; }
        if (end == string_view::npos) end = text.size();
        while (i < end) {
            if (copy[i] != '\n') copy[i] = ' ';
            ++i;
        }
    }
    return copy;
}

struct Body { std::size_t first, length; };

Body hook(string_view code, const string& name, const string& key) {
    std::optional<Body> result;
    auto fail = [&] { throw runtime_error(key + ": missing or ambiguous hook " + name); };
    for (std::size_t pos = 0; pos < code.size();) {
        const auto start = pos;
        const auto nl = code.find('\n', start);
        pos = nl == string_view::npos ? code.size() : nl + 1;
        const auto line = sv::trim(code.substr(start, nl - start));
        if (!line.starts_with("static function ") && !line.starts_with("virtual function ")) continue;
        const auto open = line.find('(');
        if (open == string_view::npos) continue;
        const auto decl = sv::trim(line.substr(0, open));
        if (!decl.ends_with(name) || sv::id_char(decl[decl.size() - name.size() - 1])) continue;
        if (result) fail();
        auto after = static_cast<std::size_t>(line.data() - code.data()) + open;
        sv::balanced(code, after, '(', ')');
        const auto header = code.find('\n', after);
        if (header == string_view::npos || sv::trim(code.substr(after, header - after)) != ";") fail();
        const auto first = header + 1;
        for (pos = first; pos < code.size();) {
            const auto end = code.find('\n', pos);
            const auto body_line = sv::trim(code.substr(pos, end - pos));
            if (sv::identifier(body_line) == "endfunction") {
                result = Body{first, pos - first};
                break;
            }
            if (body_line.starts_with("static function ") || body_line.starts_with("virtual function ") ||
                body_line.starts_with("function ") || body_line.starts_with("endclass")) fail();
            pos = end == string_view::npos ? code.size() : end + 1;
        }
        if (!result) fail();
    }
    if (!result) fail();
    return *result;
}

string transfer(const string& key, const string& name, const string& prior, const string& target) {
    if (name == "is_kind_head" && sv::trim(mask(prior)) == "return 1'b0;") return target;
    const auto src = regions(key, prior), dst = regions(key, target);
    if (dst.empty() && src.empty()) return prior;
    if (dst.size() != 1 || src.size() > 1 || (!src.empty() && src.front().name != dst.front().name))
        throw runtime_error(name + ": incompatible user region");
    if (!src.empty()) return prior;
    // Legacy functions have no markers. Keep the generated initializer and
    // wrap only the algorithm. A different initializer needs manual review.
    const auto tag = target.find("// USER_CODE_BEGIN:");
    const auto prefix = target.substr(0, tag);
    const auto last = prefix.find_last_not_of(sv::spaces);
    const auto n = last == string::npos ? 0 : last + 1;
    if (prior.compare(0, n, prefix, 0, n) != 0)
        throw runtime_error(name + ": custom initialization, merge manually");
    const auto body = prior.find_first_not_of('\n', n);
    return target.substr(0, dst.front().begin) + (body == string::npos ? "" : prior.substr(body)) +
           target.substr(dst.front().end);
}

void component(ProjectTree& source, ProjectTree& target, const string& key,
               std::initializer_list<string> names) {
    const auto old = source.text(key), current = target.text(key);
    if (!old || !current) throw runtime_error("Missing migration file: " + key);
    const auto from = mask(*old), to = mask(*current);
    std::map<std::size_t, std::pair<std::size_t, string>, std::greater<>> edits;
    for (const auto& name : names) {
        const auto src = hook(from, name, key), dst = hook(to, name, key);
        edits[dst.first] = {dst.length, transfer(key, name, old->substr(src.first, src.length),
                                               current->substr(dst.first, dst.length))};
    }
    string merged = *current;
    for (const auto& [at, edit] : edits) merged.replace(at, edit.first, edit.second);
    regions(key, merged);
    target.set(key, std::move(merged));
}

bool contains(const fs::path& root, fs::path path) {
    for (;;) {
        if (fs::equivalent(root, path)) return true;
        if (path == path.root_path()) return false;
        path = path.parent_path();
    }
}
} // namespace

void plan_migration(ProjectTree& source, ProjectTree& target) {
    require_legacy_workbench_schema(source);
    require_legacy_workbench_schema(target);
    const auto state = target.text(state_file);
    if (!state || !source.exists() || contains(source.root(), target.root()) ||
        contains(target.root(), source.root()))
        throw runtime_error("Generate a separate target with the new generator first");
    validate_state(*state);
    component(source, target, "tb/env/dut_protocol.sv",
              {"get_instruction_table", "is_kind_head", "is_in_handshake",
               "is_out_handshake", "apply_ctrl_defaults"});
    component(source, target, "tb/env/dut_rm.sv",
              {"calc_expected", "calc_pipe_expected", "calc_multicycle"});
    source.verify();
}
} // namespace svut
