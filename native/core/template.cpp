#include "core/generator.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace svut {
namespace {
using std::string;
using std::string_view;
using std::runtime_error;
namespace fs = std::filesystem;

struct Source { string_view name, text; };
constexpr Source builtins[] = {
#include "templates.inc"
};

enum class Op { literal, value, loop, when, unless, end };
struct Token {
    Op op;
    string_view text;
    string_view collection{};
    std::size_t end = 0;
};

bool placeholder(string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) {
        return sv::word(c) || c == '.' || sv::spaces.find(c) != string_view::npos ||
               static_cast<unsigned char>(c) >= 128;
    });
}

std::vector<string_view> words(string_view text) {
    std::vector<string_view> fields;
    for (auto rest = sv::trim(text); !rest.empty();) {
        const auto token = rest.substr(0, rest.find_first_of(sv::spaces));
        fields.push_back(token);
        rest = sv::trim(rest.substr(token.size()));
    }
    return fields;
}

// Pair block delimiters once. Skipping a false branch is then constant time.
std::vector<Token> compile(string_view text) {
    std::vector<Token> tokens;
    std::vector<std::size_t> stack;
    std::size_t start = 0, pos = 0;
    while ((pos = text.find("@@", pos)) != string_view::npos) {
        const auto stop = text.find("@@", pos + 2);
        if (stop == string_view::npos) break;
        const auto raw = text.substr(pos + 2, stop - pos - 2);
        if (!placeholder(raw)) { pos += 2; continue; }
        if (pos > start) tokens.push_back({Op::literal, text.substr(start, pos - start)});
        const auto parts = words(raw);
        if (raw == "ENDFOR" || raw == "ENDIF") {
            if (stack.empty() || (tokens[stack.back()].op == Op::loop) != (raw == "ENDFOR"))
                throw runtime_error("Unexpected " + string(raw) + " at offset " + std::to_string(pos));
            tokens[stack.back()].end = tokens.size();
            stack.pop_back();
            tokens.push_back({Op::end, raw});
        } else if (parts.size() == 4 && parts[0] == "FOR" && parts[2] == "IN") {
            stack.push_back(tokens.size());
            tokens.push_back({Op::loop, parts[1], parts[3]});
        } else if (parts.size() == 2 && (parts[0] == "IF" || parts[0] == "IFNOT")) {
            stack.push_back(tokens.size());
            tokens.push_back({parts[0] == "IF" ? Op::when : Op::unless, parts[1]});
        } else tokens.push_back({Op::value, raw});
        if (stack.size() > 256) throw runtime_error("Template nesting exceeds 256 levels");
        start = pos = stop + 2;
    }
    if (!stack.empty())
        throw runtime_error(tokens[stack.back()].op == Op::loop ? "Missing ENDFOR" : "Missing ENDIF");
    if (start < text.size()) tokens.push_back({Op::literal, text.substr(start)});
    return tokens;
}

string_view boolean(bool value) { return value ? "True" : "False"; }

struct Binding {
    string_view key;
    const PortInfo* port;
    const ParamInfo* param;
    const Binding* parent;
};

struct Renderer {
    const DutInfo& dut;
    const Context& context;
    const std::vector<Token>& tokens;
    string out;

    bool selected(string_view list, const PortInfo& p) const {
        if (list == "all_ports") return true;
        if (control(dut, p) || auxiliary(dut,p)) return false;
        return (list == "data_inputs" && p.direction == "input") ||
               (list == "outputs" && p.direction == "output") ||
               (list == "inouts" && p.direction == "inout");
    }

    // In test mode return Python-style truthiness; otherwise append a scalar.
    bool lookup(string_view expr, const Binding* binding, bool test) {
        auto scalar = [&](string_view s) { if (!test) out += s; return !s.empty(); };
        auto flag = [&](bool b) { if (!test) out += boolean(b); return b; };
        const auto dot = expr.find('.');
        const auto key = expr.substr(0, dot);
        const auto attr = dot == string_view::npos ? string_view{} : expr.substr(dot + 1);
        for (auto b = binding; b; b = b->parent) {
            if (b->key != key) continue;
            if (test && dot == string_view::npos) return true;
            if (auto p = b->port) {
                if (attr == "name") return scalar(p->name);
                if (attr == "direction") return scalar(p->direction);
                if (attr == "sv_type") return scalar(p->sv_var_type());
                if (attr == "packed_dim") return scalar(p->packed_dim);
                if (attr == "unpacked_dim") return scalar(p->unpacked_dim);
                if (attr == "is_scalar") return flag(p->is_scalar());
                if (attr == "has_unpacked") return flag(p->has_unpacked());
            } else {
                const auto& param = *b->param;
                if (attr == "name") return scalar(param.name);
                if (attr == "kind") return scalar(param.param_kind);
                if (attr == "type") return scalar(param.data_type);
                if (attr == "default") return scalar(param.default_val);
                if (attr == "is_local") return flag(param.is_local());
            }
            break;
        }
        if (auto it = context.find(expr); it != context.end()) return scalar(it->second);
        if (expr == "has_clk_port") return flag(dut.has_clk_port);
        if (expr == "has_rst_port") return flag(dut.has_rst_port);
        if (expr == "has_params") return flag(!dut.params.empty());
        if (expr == "has_inouts") return flag(std::any_of(dut.ports.begin(), dut.ports.end(),
            [&](const auto& p) { return selected("inouts", p); }));
        if (test) {
            if (expr == "params") return !dut.params.empty();
            return std::any_of(dut.ports.begin(), dut.ports.end(),
                               [&](const auto& p) { return selected(expr, p); });
        }
        throw runtime_error("Unresolved template placeholder(s): @@" + string(expr) + "@@");
    }

    void emit(std::size_t first, std::size_t last, const Binding* scope) {
        for (auto i = first; i < last; ++i) {
            const auto& token = tokens[i];
            if (token.op == Op::literal) { out += token.text; continue; }
            if (token.op == Op::value) { lookup(token.text, scope, false); continue; }
            if (token.op == Op::loop) {
                if (token.collection == "params") {
                    for (const auto& p : dut.params) {
                        const Binding child{token.text, nullptr, &p, scope};
                        emit(i + 1, token.end, &child);
                    }
                } else {
                    for (const auto& p : dut.ports) {
                        if (!selected(token.collection, p)) continue;
                        const Binding child{token.text, &p, nullptr, scope};
                        emit(i + 1, token.end, &child);
                    }
                }
            } else if (lookup(token.text, scope, true) == (token.op == Op::when))
                emit(i + 1, token.end, scope);
            i = token.end;
        }
    }
};

string read_template(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw runtime_error("Cannot read template " + sv::utf8(path));
    string text(std::istreambuf_iterator<char>{input}, {});
    sv::check_utf8(text, sv::utf8(path));
    if (text.find('\r') != string::npos) {
        std::size_t write = 0;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] != '\r') text[write++] = text[i];
            else {
                text[write++] = '\n';
                if (i + 1 < text.size() && text[i+1] == '\n') ++i;
            }
        }
        text.resize(write);
    }
    return text;
}
} // namespace

std::string render_template(std::string_view source, const DutInfo& dut, const Context& context) {
    const auto tokens = compile(source);
    Renderer renderer{dut, context, tokens, {}};
    renderer.out.reserve(source.size());
    renderer.emit(0, tokens.size(), nullptr);
    auto& out = renderer.out;
    for (auto i = out.find("@@"); i != string::npos; i = out.find("@@", i + 2)) {
        const auto end = out.find("@@", i + 2);
        if (end == string::npos) break;
        if (placeholder(string_view(out).substr(i + 2, end - i - 2)))
            throw runtime_error("Unresolved template placeholder(s): " + out.substr(i, end - i + 2));
    }
    return std::move(out);
}

std::string builtin_template_identity() {
    static const auto digest=[] {
        std::string material;
        for(const auto& source:builtins)material+=sha256(source.name)+sha256(source.text);
        return sha256(material);
    }();
    return digest;
}

std::string builtin_makefile(const std::string& module,bool dpi) {
    for (const auto& source : builtins)
        if (source.name == "sim/Makefile")
            return render_template(source.text, DutInfo{}, {{"TOP_MODULE", module},{"F09_ENABLED",dpi?"1":""}});
    throw runtime_error("Missing built-in Makefile");
}

Files render_templates(const DutInfo& dut, const Context& context, const std::filesystem::path& root) {
    Files files;
    auto render = [&](const string& key, string_view text) {
        if(key=="tb/env/dut_scenario_events.svh"&&(!context.contains("S05_SUPPORTED")||context.at("S05_SUPPORTED").empty()))return;
        if((key=="tb/env/dut_csr_agent.sv"&&!context.contains("P09_ENABLED"))||
           (key=="tb/peripheral/svut_responders.sv"&&!context.contains("P10_ACTIVE"))||
           (key=="tb/observation/svut_multiclock.sv"&&(!context.contains("P07_ACTIVE")||context.at("P07_ACTIVE").empty()))||
           ((key=="sim/svut_dpi_model_abi.h"||key=="sim/svut_dpi_sha256.h"||key=="sim/svut_dpi_bridge.cpp")&&!context.contains("F09_ENABLED")))return;
        try {
            if (key == ".ut-state.json" || files.contains(key)) throw runtime_error("Reserved or duplicate path");
            files.emplace(key, render_template(text, dut, context));
        } catch (const runtime_error& e) { throw runtime_error(key + ".tpl: " + e.what()); }
    };
    if (root.empty()) {
        for (const auto& source : builtins) render(string(source.name), source.text);
    } else {
        if (!fs::is_directory(root)) throw runtime_error("Template directory not found: " + sv::utf8(root));
        std::vector<fs::path> paths;
        for (const auto& item : fs::recursive_directory_iterator(root))
            if (item.is_regular_file() && item.path().extension() == ".tpl") paths.push_back(item.path());
        std::sort(paths.begin(), paths.end());
        for (const auto& path : paths) {
            const auto key = path.lexically_relative(root).replace_extension().generic_u8string();
            render(string(key.begin(), key.end()), read_template(path));
        }
        if (files.empty()) throw runtime_error("No '*.tpl' files found under " + sv::utf8(root));
    }
    return files;
}
} // namespace svut
