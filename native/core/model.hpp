#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace svut {

struct ParamInfo {
    std::string name, param_kind, data_type, default_val;
    bool is_local() const { return param_kind == "localparam"; }
    std::string decl_str(bool with_semicolon = true) const;
};

struct PortInfo {
    std::string name, direction, data_type;
    bool is_signed = false;
    std::string packed_dim, unpacked_dim;

    bool is_custom_type() const;
    bool is_scalar() const;
    bool has_unpacked() const;
    std::vector<std::string> unpacked_dim_list() const;
    std::string sv_var_type() const;
    std::string sv_net_type() const;
    std::string zero_literal() const;
    std::string ones_literal() const;
    std::string declaration() const;
};

struct InterfaceInfo {
    std::string name, type;
    struct Field { std::string flat_name, member_name; };
    std::vector<Field> fields;
};

// Keep the state-file projection distinct from parser-only data.
struct DutSummary {
    struct Param { std::string kind, name, text; };
    struct Port { std::string name, direction, text; };
    std::string module;
    std::filesystem::path dut_file;
    std::string clk_name;
    bool has_clk_port;
    std::string rst_name;
    bool has_rst_port;
    std::vector<Param> params;
    std::vector<Port> ports;
};

struct DutInfo {
    std::string module_name;
    std::filesystem::path dut_file;
    std::vector<std::string> pkg_imports;
    std::vector<ParamInfo> params;
    std::vector<PortInfo> ports;
    std::string clk_name = "tb_clk";
    bool has_clk_port = false;
    std::string rst_name = "tb_rst_n";
    bool has_rst_port = false;
    std::string rst_pol = "low";
    std::vector<std::filesystem::path> include_dirs;
    std::vector<std::string> defines;
    std::vector<InterfaceInfo> interfaces;

    DutSummary summary() const;
};

} // namespace svut
