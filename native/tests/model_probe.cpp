// Line-oriented test adapter. Keep test transport out of the core library.
#include "core/model.hpp"
#include <iomanip>
#include <iostream>

int main() {
    svut::DutInfo dut;
    dut.module_name = "probe";
    dut.dut_file = std::filesystem::path(u8"工作 目录/dut.sv");
    std::string tag;
    while (std::cin >> tag) {
        if (tag == "param") {
            auto& p = dut.params.emplace_back();
            if (!(std::cin >> std::quoted(p.name) >> std::quoted(p.param_kind)
                           >> std::quoted(p.data_type) >> std::quoted(p.default_val))) return 2;
            std::cout << p.is_local() << '\n' << p.decl_str() << '\n';
        } else if (tag == "port") {
            auto& p = dut.ports.emplace_back();
            if (!(std::cin >> std::quoted(p.name) >> std::quoted(p.direction)
                           >> std::quoted(p.data_type) >> p.is_signed
                           >> std::quoted(p.packed_dim) >> std::quoted(p.unpacked_dim))) return 2;
            std::cout << p.is_custom_type() << p.is_scalar() << p.has_unpacked() << '\n';
            for (const auto& d : p.unpacked_dim_list()) std::cout << d << '\n';
            std::cout << p.sv_var_type() << '\n' << p.sv_net_type() << '\n'
                      << p.zero_literal() << '\n' << p.ones_literal() << '\n';
        } else return 2;
    }
    const auto s = dut.summary();
    const auto path = s.dut_file.u8string();
    std::cout << s.module << '\n' << std::string(path.begin(), path.end()) << '\n'
              << s.clk_name << s.has_clk_port << s.rst_name << s.has_rst_port << dut.rst_pol << '\n';
    for (const auto& p : s.params) std::cout << p.kind << ' ' << p.name << ' ' << p.text << '\n';
    for (const auto& p : s.ports) std::cout << p.name << ' ' << p.direction << ' ' << p.text << '\n';
}
