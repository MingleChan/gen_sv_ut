#pragma once
#include "core/model.hpp"
#include <map>
#include <string_view>

namespace svut {

using Files = std::map<std::string, std::string>;
using Context = std::map<std::string, std::string, std::less<>>;

inline bool control(const DutInfo& dut, const PortInfo& port) {
    return (dut.has_clk_port && port.name == dut.clk_name) ||
           (dut.has_rst_port && port.name == dut.rst_name);
}

Context build_context(const DutInfo& dut, const std::string& timestamp);
Files render_templates(const DutInfo& dut, const Context& context,
                       const std::filesystem::path& template_dir = {});
std::string builtin_makefile(const std::string& module);
std::string render_template(std::string_view source, const DutInfo& dut, const Context& context);

} // namespace svut
