#include "core/project.hpp"
#include "core/sv_text.hpp"

#include <algorithm>

namespace svut {
namespace {
using std::string;
using std::string_view;

string quote(string_view s) {
    constexpr char hex[] = "0123456789abcdef";
    string out;
    out.reserve(s.size() + 2);
    out += '"';
    for (unsigned char ch : s) {
        switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (ch < 32) {
                out += "\\u00";
                out += hex[ch >> 4];
                out += hex[ch & 15];
            } else out += static_cast<char>(ch);
        }
    }
    out += '"';
    return out;
}

template<class Range, class Format>
string items(const Range& range, int indent, Format format) {
    string result;
    const string pad(indent, ' ');
    for (const auto& entry : range) {
        if (!result.empty()) result += ',';
        result += "\n" + pad + "  " + format(entry);
    }
    if (!result.empty()) result += "\n" + pad;
    return result;
}

} // namespace

string state_json(const DutInfo& dut, const string& created, const Files& digests) {
    const auto summary = dut.summary();
    const auto pins = items(dut.ports, 2, [](const PortInfo& p) {
        return quote(p.name) + ": " + quote(p.direction + " " + p.sv_var_type() + p.unpacked_dim);
    });
    const auto params = items(summary.params, 4, [](const DutSummary::Param& p) {
        return "{\n        \"kind\": " + quote(p.kind) + ",\n        \"name\": " + quote(p.name) +
            ",\n        \"text\": " + quote(p.text) + "\n      }";
    });
    const auto ports = items(summary.ports, 4, [](const DutSummary::Port& p) {
        return "{\n        \"name\": " + quote(p.name) + ",\n        \"direction\": " + quote(p.direction) +
            ",\n        \"text\": " + quote(p.text) + "\n      }";
    });
    const auto hashes = items(digests, 2, [](const auto& file) {
        return quote(file.first) + ": " + quote(file.second);
    });
    return "{\n  \"created\": " + quote(created) + ",\n  \"ports\": {" + pins + "},\n  \"dut\": {"
        "\n    \"module\": " + quote(summary.module) +
        ",\n    \"dut_file\": " + quote(sv::utf8(summary.dut_file)) +
        ",\n    \"clk_name\": " + quote(summary.clk_name) +
        ",\n    \"has_clk_port\": " + (summary.has_clk_port ? "true" : "false") +
        ",\n    \"rst_name\": " + quote(summary.rst_name) +
        ",\n    \"has_rst_port\": " + (summary.has_rst_port ? "true" : "false") +
        ",\n    \"params\": [" + params + "],\n    \"ports\": [" + ports +
        "]\n  },\n  \"files\": {" + hashes + "}\n}";
}

Checklist collect_todos(const Files& files) {
    Checklist list;
    for (const auto& [key, text] : files) {
        if (!key.ends_with(".sv") && !key.ends_with(".f") && key != "Makefile" && !key.ends_with("/Makefile"))
            continue;
        // Search for the rare marker before counting lines in large generated SV files.
        std::size_t line = 1, counted = 0;
        std::size_t next = 0;
        while (true) {
            const auto i = text.find("TODO", next);
            if (i == string::npos) break;
            next = i + 4;
            auto before = i;
            while (before && (text[before-1] == ' ' || text[before-1] == '\t')) --before;
            if (!(before && text[before-1] == '#') && !(before >= 2 && text.compare(before-2, 2, "//") == 0))
                continue;
            const auto end = text.find('\n', i);
            auto tail = sv::trim(string_view(text).substr(i + 4, end - i - 4));
            const auto bracket = tail.find(']');
            if (!tail.starts_with('[') || bracket == string::npos || bracket < 2) continue;
            const auto tag = tail.substr(1, bracket - 1);
            tail = sv::trim(tail.substr(bracket + 1));
            if (tail.starts_with(':')) tail.remove_prefix(1);
            else if (tail.starts_with("：")) tail.remove_prefix(string_view("：").size());
            else continue;
            line += std::count(text.begin() + counted, text.begin() + i, '\n');
            counted = i;
            auto& dest = tag.find("必改") == string_view::npos ? list.optional : list.required;
            dest.push_back("  - " + key + ":" + std::to_string(line) + " -> [" + string(tag) + "] " + string(sv::trim(tail)));
            if (end == string::npos) break;
            next = end + 1;
        }
    }
    return list;
}

} // namespace svut
