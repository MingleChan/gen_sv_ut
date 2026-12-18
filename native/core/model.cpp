#include "core/model.hpp"
#include <algorithm>
#include <string_view>

namespace svut {
namespace {
std::string trim(const std::string& text) {
    constexpr auto space = " \t\r\n\v\f";
    const auto first = text.find_first_not_of(space);
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(space) - first + 1);
}

bool converts_to_logic(std::string_view t) {
    return t.empty() || t == "wire" || t == "tri" || t == "wand" || t == "wor" || t == "reg";
}

bool scalar_base(std::string_view t) {
    return converts_to_logic(t) || t == "bit" || t == "logic";
}

std::string type_suffix(const PortInfo& p) {
    std::string result = p.is_signed ? " signed" : "";
    if (!p.packed_dim.empty()) result += " " + p.packed_dim;
    return result;
}
} // namespace

std::string ParamInfo::decl_str(bool with_semicolon) const {
    return param_kind + (data_type.empty() ? "" : " " + data_type) +
           " " + name + " = " + default_val + (with_semicolon ? ";" : "");
}

bool PortInfo::is_custom_type() const {
    const auto t = trim(data_type);
    return !scalar_base(t) && t != "byte" && t != "shortint" && t != "int" &&
           t != "longint" && t != "integer" && t != "time";
}

bool PortInfo::is_scalar() const {
    if (!unpacked_dim.empty() || !scalar_base(trim(data_type))) return false;
    auto dim = packed_dim;
    dim.erase(std::remove(dim.begin(), dim.end(), ' '), dim.end());
    return dim.empty() || dim == "[0:0]";
}

bool PortInfo::has_unpacked() const { return !trim(unpacked_dim).empty(); }

std::vector<std::string> PortInfo::unpacked_dim_list() const {
    std::vector<std::string> dims;
    int depth = 0;
    std::size_t start = 0;
    for (std::size_t i = 0; i < unpacked_dim.size(); ++i) {
        if (unpacked_dim[i] == '[' && depth++ == 0) start = i;
        if (unpacked_dim[i] == ']' && --depth == 0)
            dims.push_back(unpacked_dim.substr(start, i - start + 1));
    }
    return dims;
}

std::string PortInfo::sv_var_type() const {
    auto base = trim(data_type);
    if (converts_to_logic(base)) base = "logic";
    return base + type_suffix(*this);
}

std::string PortInfo::sv_net_type() const { return "wire" + type_suffix(*this); }

std::string PortInfo::zero_literal() const {
    std::string result = "'0";
    for (auto n = unpacked_dim_list().size(); n > 0; --n)
        result = "'{default: " + result + "}";
    return result;
}

std::string PortInfo::ones_literal() const {
    return has_unpacked() ? "'{default: '1}" : "'1";
}

std::string PortInfo::declaration() const {
    return direction + " " + (data_type.empty() ? "logic" : data_type) +
           type_suffix(*this) + " " + name + (unpacked_dim.empty() ? "" : " " + unpacked_dim);
}

DutSummary DutInfo::summary() const {
    namespace fs = std::filesystem;
    DutSummary result{module_name, fs::weakly_canonical(fs::absolute(dut_file)),
                      clk_name, has_clk_port, rst_name, has_rst_port, {}, {}};
    result.params.reserve(params.size());
    result.ports.reserve(ports.size());
    for (const auto& p : params) result.params.push_back({p.param_kind, p.name, p.decl_str(false)});
    for (const auto& p : ports) result.ports.push_back({p.name, p.direction, p.declaration()});
    return result;
}
} // namespace svut
