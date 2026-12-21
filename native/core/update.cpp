#include "core/project.hpp"
#include "core/workbench/graph.hpp"
#include "core/regions.hpp"
#include "core/sv_text.hpp"
#include "third_party/json.hpp"

#include <algorithm>
#include <ostream>
#include <set>

namespace svut {
namespace {
using std::string;
using std::string_view;
using std::runtime_error;
using Json = nlohmann::json;

Json read_state(const string& raw) try {
    std::vector<std::set<string>> keys;
    auto state = Json::parse(raw, [&](int depth, Json::parse_event_t event, Json& value) {
        using Event = Json::parse_event_t;
        if (depth > 128) throw runtime_error("Excessive nesting");
        if (event == Event::object_start) keys.emplace_back();
        if (event == Event::object_end) keys.pop_back();
        if (event == Event::key && !keys.back().insert(value.get<string>()).second)
            throw runtime_error("Duplicate JSON key");
        return true;
    });
    if (!state.is_object() || !state.at("created").is_string() || !state.at("files").is_object())
        throw runtime_error("Invalid project metadata");
    if (state.contains("dut") && !state.at("dut").is_object()) throw runtime_error("Invalid DUT");
    if (state.contains("ports")) {
        if (!state.at("ports").is_object()) throw runtime_error("Invalid ports");
        for (const auto& pin : state.at("ports"))
            if (!pin.is_string()) throw runtime_error("Invalid port type");
    }
    for (const auto& hash : state.at("files")) {
        const auto& s = hash.get_ref<const string&>();
        if (s.size() != 64 || s.find_first_not_of("0123456789abcdef") != string::npos)
            throw runtime_error("Invalid SHA-256");
    }
    return state;
} catch (const std::exception& e) {
    throw runtime_error(string("Invalid .ut-state.json: ") + e.what());
}

std::vector<string> port_changes(const DutInfo& dut, const Files& before) {
    std::vector<string> result;
    if (before.empty()) return result;
    std::map<string, std::pair<string, string>> pins;
    for (const auto& [key, decl] : before) pins[key].first = decl;
    for (const auto& p : dut.ports)
        pins[p.name].second = p.direction + " " + p.sv_var_type() + p.unpacked_dim;
    for (const auto& [key, types] : pins) {
        const auto& [old, next] = types;
        if (old != next) result.push_back("[PORT] " + key + ": " + (old.empty() ? "None" : old) +
                                         " -> " + (next.empty() ? "None" : next));
    }
    return result;
}

string overlay(const string& key, string_view source, string_view target) {
    std::map<string, string_view> bodies;
    for (const auto& r : regions(key, source))
        bodies.emplace(r.name, source.substr(r.begin, r.end - r.begin));
    const auto dest = regions(key, target);
    if (dest.size() != bodies.size()) throw runtime_error(key + ": conflicting user regions");
    string merged;
    std::size_t pos = 0;
    for (const auto& r : dest) {
        if (!bodies.contains(r.name)) throw runtime_error(key + ": conflicting user regions");
        merged += target.substr(pos, r.begin - pos);
        merged += bodies.at(r.name);
        pos = r.end;
    }
    merged += target.substr(pos);
    return merged;
}

void merge(const string& key, const string& old, string& next, const string& digest, const Files& hashes) {
    if (old == next) return;
    const auto base = hashes.find(key);
    if (base != hashes.end()) {
        if (digest == base->second) { next = old; return; }
        if (sha256(old) == base->second) return;
        // Verify that replacing ONLY the named bodies reconstructs the last
        // generated version before carrying local bodies over to the new text.
        if (sha256(overlay(key, next, old)) == base->second) {
            next = overlay(key, old, next);
            return;
        }
    }
    throw runtime_error(key + ": local edits conflict with regeneration. Review --force --dry-run");
}
} // namespace

void validate_state(const string& state) { read_state(state); }

std::vector<Region> regions(const string& key, string_view text) {
    std::vector<Region> result;
    std::set<string> names;
    constexpr string_view begin = "// USER_CODE_BEGIN:", end = "// USER_CODE_END:";
    bool open = false;
    auto fail = [&] { throw runtime_error(key + ": conflicting user regions"); };
    for (std::size_t pos = 0; pos < text.size();) {
        const auto nl = text.find('\n', pos);
        const auto line = sv::trim(text.substr(pos, nl - pos));
        const auto start = pos;
        pos = nl == string_view::npos ? text.size() : nl + 1;
        const bool opening = line.starts_with(begin);
        if (!opening && !line.starts_with(end)) continue;
        const string name(sv::trim(line.substr(opening ? begin.size() : end.size())));
        if (name.empty() || !std::all_of(name.begin(), name.end(), [](char c) {
                return sv::word(c) || static_cast<unsigned char>(c) >= 128;
            })) fail();
        if (opening) {
            if (open || !names.insert(name).second) fail();
            result.push_back({name, pos, 0});
        } else {
            if (!open || result.back().name != name) fail();
            result.back().end = start;
        }
        open = opening;
    }
    if (open) fail();
    return result;
}

Generation plan_generation(ProjectTree& tree, const DutInfo& dut, const string& timestamp,
                           const std::filesystem::path& templates, bool force) {
    require_legacy_workbench_schema(tree);
    const auto raw = tree.text(state_file);
    const auto before = raw ? read_state(*raw) : Json::object();
    const auto created = before.value("created", timestamp);
    const auto hashes = before.value("files", Files{});
    auto files = render_templates(dut, build_context(dut, created), templates);
    Files generated;
    for (auto& [key, text] : files) {
        auto lower = key;
        for (char& c : lower) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (lower == "ut_gui_config.json" || lower.starts_with("ut_gui_config.json/"))
            throw runtime_error("Reserved GUI configuration: " + key);
        auto& digest = generated[key];
        digest = sha256(text);
        if (auto old = tree.text(key); old && !force) merge(key, *old, text, digest, hashes);
    }
    Generation result{collect_todos(files), files.size(), port_changes(dut, before.value("ports", Files{}))};
    for (auto& [key, text] : files) tree.set(key, std::move(text));
    // Hash the pristine render even when a protected block was merged.
    auto state = state_json(dut, created, generated);
    if (!raw || (*raw != state && before != Json::parse(state)))
        tree.set(state_file, std::move(state));
    return result;
}

void preview(ProjectTree& tree, std::ostream& out, bool migration) {
    for (const auto& [key, next] : tree.changes()) {
        if (key == state_file) continue;
        const auto old = tree.text(key);
        unified_diff(out, old ? string_view(*old) : string_view{}, next ? string_view(*next) : string_view{},
                     migration ? key : "old/" + key, (migration ? "merged/" : "new/") + key);
        out << '\n';
    }
}
} // namespace svut
