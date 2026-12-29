#include "core/declarations.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace svut {
namespace {
using namespace sv;

struct Module {
    View name;
    std::size_t begin, after_name;
};

std::vector<Module> modules_in(View text, const std::filesystem::path& file) {
    std::vector<Module> modules;
    std::unordered_set<View> names;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const auto token = next_identifier(text, pos);
        if (token != "module" && token != "macromodule") continue;
        const auto begin = pos - token.size();
        pos = skip_space(text, pos);
        auto name = identifier(text, pos);
        if (name == "automatic" || name == "static") {
            pos = skip_space(text, pos + name.size());
            name = identifier(text, pos);
        }
        if (name.empty()) continue;
        if (!names.insert(name).second)
            throw ParseError("Duplicate module '" + std::string(name) + "' in " + utf8(file));
        pos += name.size();
        modules.push_back({name, begin, pos});
    }
    return modules;
}

bool is_instance(View text, std::size_t pos) {
    pos = skip_space(text, pos);
    if (text.substr(pos).starts_with('#')) {
        pos = skip_space(text, pos + 1);
        if (!text.substr(pos).starts_with('(')) return false;
        balanced(text, pos);
        pos = skip_space(text, pos);
    }
    const auto instance = identifier(text, pos);
    if (instance.empty()) return false;
    pos = skip_space(text, pos + instance.size());
    while (text.substr(pos).starts_with('[')) {
        balanced(text, pos, '[', ']');
        pos = skip_space(text, pos);
    }
    return text.substr(pos).starts_with('(');
}

Module select_top(View text, const std::filesystem::path& path, View requested) {
    const auto modules = modules_in(text, path);
    if (!requested.empty()) {
        for (const auto& m : modules) if (m.name == requested) return m;
        throw ParseError("Module '" + std::string(requested) + "' not found in '" + utf8(path) + "'.");
    }
    if (modules.empty()) throw ParseError("No module found in " + utf8(path) + ". Check -I and -D.");
    if (modules.size() == 1) return modules.front();
    const auto stem = utf8(path.stem());
    std::unordered_set<View> roots;
    for (const auto& m : modules) {
        if (m.name == stem) return m;
        roots.insert(m.name);
    }
    std::size_t pos = 0;
    while (pos < text.size()) {
        const auto token = next_identifier(text, pos);
        if (roots.contains(token) && is_instance(text, pos)) roots.erase(token);
    }
    std::string candidates;
    for (const auto& m : modules) {
        if (roots.size() == 1 && roots.contains(m.name)) return m;
        if (!candidates.empty()) candidates += ", ";
        candidates += m.name;
    }
    throw ParseError("Cannot infer top in " + utf8(path) +
                     ". Use -m <module> to select from: " + candidates);
}

View module_contents(View text, const Module& top, const std::filesystem::path& file) {
    auto pos = top.after_name;
    while (pos < text.size()) {
        const auto token = next_identifier(text, pos);
        if (token == "endmodule") return text.substr(top.after_name, pos - token.size() - top.after_name);
        if (token == "module" || token == "macromodule") break;
    }
    throw ParseError("Matching 'endmodule' for '" + std::string(top.name) +
                     "' not found in '" + utf8(file) + "'.");
}

// Accept package imports, not DPI declarations. Keep first occurrence order.
bool import_at(View text, std::size_t& pos, std::vector<std::string>& imports) {
    if (identifier(text, pos) != "import") return false;
    const auto start = skip_space(text, pos + 6);
    const auto pkg = identifier(text, start);
    const auto scope = start + pkg.size();
    if (pkg.empty() || !text.substr(scope).starts_with("::")) return false;
    const auto end = text.find(';', scope + 2);
    if (end == View::npos || end == scope + 2) return false;
    const auto stmt = normalized(text.substr(pos, end - pos + 1));
    if (std::find(imports.begin(), imports.end(), stmt) == imports.end()) imports.push_back(stmt);
    pos = end + 1;
    return true;
}

void collect_imports(View text, std::vector<std::string>& imports, bool outside_units) {
    std::size_t pos = 0;
    while (pos < text.size()) {
        const auto token = next_identifier(text, pos);
        if (token == "import") {
            auto start = pos - token.size();
            if (import_at(text, start, imports)) pos = start;
        } else if (outside_units && (token == "module" || token == "macromodule" ||
                   token == "interface" || token == "package" || token == "class" || token == "program")) {
            const auto closing = token == "macromodule" ? "endmodule" : "end" + std::string(token);
            while (pos < text.size() && next_identifier(text, pos) != closing) {}
        }
    }
}

std::string lower(std::string value) {
    for (auto& c : value) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return value;
}

bool clock_pattern(View name) {
    while (!name.empty()) {
        const auto end = name.find('_');
        const auto token = name.substr(0, end);
        if (token == "clk" || token == "clock") return true;
        if (end == View::npos) break;
        name.remove_prefix(end + 1);
    }
    return false;
}

bool reset_pattern(View name) {
    const auto underscore = name.rfind('_');
    bool suffix = false;
    if (underscore != View::npos) {
        const auto tail = name.substr(underscore + 1);
        suffix = tail == "n" || tail == "b" || tail == "i" || tail == "l";
        if (suffix) name = name.substr(0, underscore);
    }
    const auto prefix = name.rfind('_');
    if (prefix != View::npos) name.remove_prefix(prefix + 1);
    if (!suffix && name.ends_with('i')) name.remove_suffix(1);
    if (name.ends_with('n')) name.remove_suffix(1);
    return name == "rst" || name == "reset" || name == "arst" || name == "areset";
}

void detect_pins(DutInfo& dut, const ParseOptions& options) {
    std::unordered_set<View> members;
    for (const auto& iface : dut.interfaces)
        for (const auto& field : iface.fields) members.insert(field.flat_name);

    std::unordered_set<View> inputs;
    std::unordered_map<std::string, View> scalar;
    std::vector<std::pair<std::string, View>> ordered;
    for (const auto& p : dut.ports) {
        if (p.direction != "input" || members.contains(p.name)) continue;
        inputs.insert(p.name);
        if (p.is_scalar()) {
            const auto key = lower(p.name);
            scalar.emplace(key, p.name);
            ordered.emplace_back(key, p.name);
        }
    }
    auto detect = [&](const std::string& label, const std::string& override_name,
                      std::initializer_list<const char*> preferred, bool (*pattern)(View),
                      std::string& name, bool& present) {
        View chosen = override_name;
        if (chosen.empty()) {
            for (const auto key : preferred) {
                const auto it = scalar.find(key);
                if (it != scalar.end()) { chosen = it->second; break; }
            }
        }
        if (chosen.empty()) {
            for (const auto& [key, pin] : ordered) {
                if (scalar.contains(key) && pattern(key)) { chosen = pin; break; }
            }
        }
        if (!chosen.empty()) name = chosen;
        present = inputs.contains(name);
        if (!present) warning(options, "Using TB-only " + label + " '" + name + "'.");
    };
    detect("clock", options.clk_override,
           {"clk","clk_i","i_clk","clock","aclk","pclk","hclk","sclk","sys_clk"},
           clock_pattern, dut.clk_name, dut.has_clk_port);
    scalar.erase(lower(dut.clk_name));
    detect("reset", options.rst_override,
           {"rst_n","rstn","reset_n","resetn","aresetn","presetn","hresetn","rst_ni","i_rst_n",
            "arst_n","srst_n","rst","reset","rst_i","i_rst","arst","srst"},
           reset_pattern, dut.rst_name, dut.has_rst_port);
    if (dut.clk_name == dut.rst_name) throw ParseError("Clock and reset must be distinct");
    if (!options.rst_pol_override.empty()) {
        dut.rst_pol = lower(options.rst_pol_override);
    } else {
        const auto name = lower(dut.rst_name);
        bool low = false;
        for (auto suffix : {"_n","_b","_l","_ni","_bi","_li"}) low |= name.ends_with(suffix);
        for (auto part : {"rstn","resetn","rst_n","reset_n"}) low |= name.find(part) != View::npos;
        dut.rst_pol = low ? "low" : "high";
    }
}
} // namespace

std::vector<ModuleCandidate> module_candidates(
    const std::vector<std::filesystem::path>& sources, const ParseOptions& options) {
    // Preprocess using exactly the reviewed options; don't search file names
    // or use a separate regex parser with different include/macro semantics.
    std::vector<ModuleCandidate> result;
    std::unordered_map<std::string, std::size_t> index;
    std::vector<std::string> contents;
    for (const auto& file : sources) {
        auto source = preprocess(file, options);
        for (const auto& m : modules_in(source, file)) {
            auto name=std::string(m.name);
            if (!index.emplace(name,result.size()).second)
                throw ParseError("Duplicate module '"+name+"' across ordered RTL sources: "+utf8(file));
            result.push_back({std::move(name),file,false});
            // Only scan module contents, not file/module names or comments.
            contents.emplace_back(module_contents(source,m,file));
        }
    }
    if (result.empty()) throw ParseError("No module found in ordered RTL list. Check -I and -D.");
    for (const auto& body : contents) {
        std::size_t pos=0;
        while(pos<body.size()) {
            const auto tok=next_identifier(body,pos);
            const auto it=index.find(std::string(tok));
            if(it!=index.end()&&is_instance(body,pos))
                result[it->second].referenced=true;
        }
    }
    return result;
}

DutInfo parse_file(const std::filesystem::path& file, const ParseOptions& options) {
    const auto source = preprocess(file, options);
    const auto top = select_top(source, file, options.top_module);
    const auto text = module_contents(source, top, file);
    DutInfo dut;
    dut.module_name = top.name;
    dut.dut_file = file;
    dut.include_dirs = options.include_dirs;
    dut.defines = options.defines;
    collect_imports(View(source).substr(0, top.begin), dut.pkg_imports, true);
    auto pos = skip_space(text, 0);
    while (import_at(text, pos, dut.pkg_imports)) pos = skip_space(text, pos);

    View params, ports, body;
    const bool hash_params = text.substr(pos).starts_with('#');
    if (hash_params) {
        pos = skip_space(text, pos + 1);
        params = balanced(text, pos);
        pos = skip_space(text, pos);
    }
    if (text.substr(pos).starts_with('(')) ports = balanced(text, pos);
    const auto semi = text.find(';', pos);
    if (semi != View::npos) body = text.substr(semi + 1);
    collect_imports(body, dut.pkg_imports, false);
    parse_declarations(dut, source, hash_params, params, ports, body);
    detect_pins(dut, options);
    return dut;
}

} // namespace svut
