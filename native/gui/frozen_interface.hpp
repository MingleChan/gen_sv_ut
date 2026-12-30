#pragma once
#include "core/model.hpp"
#include "third_party/json.hpp"

namespace svut::desktop {
inline bool matchesFrozenInterface(const nlohmann::json& doc,const DutInfo& observed) {
    const auto& dut=doc.at("dut");
    const auto& clock=doc.at("clock_domains").at(0);
    const auto& reset=doc.at("resets").at(0);
    if(dut.at("module")!=observed.module_name||clock.at("name")!=observed.clk_name||
       clock.at("edge")!=observed.clk_edge||clock.at("port_id").is_null()==observed.has_clk_port||
       reset.at("name")!=observed.rst_name||reset.at("polarity")!=observed.rst_pol||
       reset.at("port_id").is_null()==observed.has_rst_port)return false;

    auto parameters=nlohmann::json::object();
    for(const auto& parameter:observed.params)
        parameters[parameter.name]={{"kind",parameter.param_kind},{"declaration",parameter.decl_str(false)}};
    if(parameters!=doc.at("parameters"))return false;

    const auto& ports=doc.at("ports");
    if(ports.size()!=observed.ports.size())return false;
    for(size_t i=0;i<ports.size();++i){
        const auto& frozen=ports.at(i);
        const auto& port=observed.ports.at(i);
        // This is the same canonical declaration used when importing the
        // IR. Together with the frozen elaborated parameters it preserves
        // shape, direction and signedness independently of .ut-state.json.
        if(frozen.at("name")!=port.name||frozen.at("direction")!=port.direction||
           frozen.at("declaration")!=port.declaration())return false;
    }
    return true;
}

} // namespace svut::desktop
