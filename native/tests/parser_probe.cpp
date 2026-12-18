// Test adapter. The production CLI will consume the same parser in P3.
#include "core/parser.hpp"
#include "core/sv_text.hpp"
#include <iostream>

namespace {
using namespace svut;

// Use a flat, NUL-delimited stream so expressions may contain quotes and newlines.
void field(std::string_view s) { std::cout << s << '\0'; }
void flag(bool b) { field(b ? "1" : "0"); }

void dump(const DutInfo& d) {
    field(d.module_name);
    field(sv::utf8(d.dut_file));
    field(d.clk_name);
    flag(d.has_clk_port);
    field(d.rst_name);
    flag(d.has_rst_port);
    field(d.rst_pol);
    for (const auto& dir : d.include_dirs) { field("include"); field(sv::utf8(dir)); }
    for (const auto& def : d.defines) { field("define"); field(def); }
    for (const auto& imp : d.pkg_imports) { field("import"); field(imp); }
    for (const auto& p : d.params) {
        field("param"); field(p.name); field(p.param_kind); field(p.data_type); field(p.default_val);
    }
    for (const auto& p : d.ports) {
        field("port"); field(p.name); field(p.direction); field(p.data_type); flag(p.is_signed);
        field(p.packed_dim); field(p.unpacked_dim);
    }
    for (const auto& iface : d.interfaces) {
        field("interface"); field(iface.name); field(iface.type);
        for (const auto& p : iface.fields) {
            field("member"); field(p.flat_name); field(p.member_name);
        }
    }
}

int run(const std::vector<std::string>& args) {
    if (args.empty()) return 2;
    const auto path = sv::path_from_utf8(args.front());
    ParseOptions options;
    options.warn = [](const std::string& text) { std::cerr << text << '\n'; };
    bool preprocess_only = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const auto& opt = args[i];
        if (opt == "-E") { preprocess_only = true; continue; }
        if (++i == args.size()) return 2;
        if (opt == "-I") options.include_dirs.push_back(sv::path_from_utf8(args[i]));
        else if (opt == "-D") options.defines.push_back(args[i]);
        else if (opt == "-m") options.top_module = args[i];
        else if (opt == "--clk") options.clk_override = args[i];
        else if (opt == "--rst") options.rst_override = args[i];
        else if (opt == "--rst_pol") options.rst_pol_override = args[i];
        else return 2;
    }
    try {
        if (preprocess_only) std::cout << preprocess(path, options);
        else dump(parse_file(path, options));
    } catch (const ParseError& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.push_back(svut::sv::utf8(argv[i]));
    return run(args);
}
#else
int main(int argc, char** argv) {
    return run({argv + 1, argv + argc});
}
#endif
