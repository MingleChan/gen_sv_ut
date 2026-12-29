#pragma once
#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/regions.hpp"
#include <set>
#include <stdexcept>
namespace svut::aux_ir {
// Call after the strict per-adapter schema validators. Keep primary role
// exclusion in one place so all canonical IR consumers use the same owner set.
inline bool active(const ir::Json& doc){
    const auto& ext=doc.at("extensions");
    if(ext.contains("control_plane")||ext.contains("p10_responders")||ext.contains("p07_multiclock")||ext.contains("dpi_model")||ext.contains("axi_write_burst"))return true;
    for(const auto& row:doc.at("channels"))if(row.value("mode",std::string{})=="id_ordered")return true;
    return false;
}
inline bool protected_path(const ir::Json& doc,std::string_view path){
    if(doc.at("extensions").contains("scenario_coverage")&&
       (path=="tb/env/dut_txn.sv"||path=="tb/env/dut_scb.sv"||
        path=="tb/env/dut_monitor.sv"||path=="tb/env/dut_stim_lib.sv"||path=="tb/env/dut_scenario_events.svh"))return true;
    if(doc.at("extensions").contains("p07_multiclock")&&path=="tb/observation/svut_multiclock.sv")return true;
    if(doc.at("extensions").contains("dpi_model")&&(path=="sim/Makefile"||path=="sim/svut_dpi_bridge.cpp"||path=="sim/svut_dpi_model_abi.h"||path=="sim/svut_dpi_sha256.h"))return true;
    if(!active(doc))return false;
    // Actual wiring, physical observation, primary arbitration, model and
    // terminal gate form one managed integration contract. Named user
    // regions remain editable but cannot change this generated skeleton.
    return path=="tb/tb.f"||path=="tb/tb_top.sv"||
        path=="tb/env/dut_csr_agent.sv"||path=="tb/peripheral/svut_responders.sv"||
        path=="tb/env/dut_if.sv"||path=="tb/env/dut_pkg.sv"||path=="tb/env/dut_driver.sv"||
        path=="tb/env/dut_txn.sv"||path=="tb/env/dut_monitor.sv"||path=="tb/env/dut_env.sv"||
        path=="tb/env/dut_protocol.sv"||path=="tb/env/dut_rm.sv"||path=="tb/env/dut_scb.sv"||
        path=="tb/tests/base_test.sv"||path=="tb/tests/dut_test_mgr.sv"||path=="tb/tests/tc_sanity.sv";
}
inline std::string skeleton(const std::string& path,std::string_view bytes){
    std::string normalized;normalized.reserve(bytes.size());
    for(std::size_t i=0;i<bytes.size();++i){
        if(bytes[i]=='\r'&&i+1<bytes.size()&&bytes[i+1]=='\n')continue;
        normalized+=bytes[i];
    }
    std::string material;std::size_t at=0;
    if(path.ends_with(".sv")||path.ends_with(".svh"))for(const auto& r:regions(path,normalized)){
        material.append(normalized,at,r.begin-at);
        material+="[SVUT_OWNED_USER_REGION:"+r.name+"]";
        at=r.end;
    }
    material.append(normalized,at,std::string::npos);
    return sha256(material);
}
inline std::set<std::string> port_ids(const ir::Json& doc){
    std::set<std::string> ids;
    const auto& ext=doc.at("extensions");
    auto claim=[&](const ir::Json& v){
        auto id=v.get<std::string>();
        if(!ids.insert(id).second)throw std::invalid_argument("Auxiliary IR has conflicting owners for "+id);
    };
    if(ext.contains("control_plane"))
        for(const auto& [role,p]:ext.at("control_plane").at("ports").items()){(void)role;claim(p);}
    if(ext.contains("p10_responders"))for(const auto& row:ext.at("p10_responders").at("responders")){
        const auto kind=row.at("kind");
        if(kind=="sram"){
            for(const auto& group:row.at("ports"))for(const auto& [role,p]:group.items()){(void)role;claim(p);}
        }else if(kind=="req_ack"){
            for(auto role:{"req","ack","cancel"})if(row.contains(role))claim(row.at(role));
        }else if(kind=="sink"){
            claim(row.at("valid"));claim(row.at("ready"));
            for(const auto& p:row.at("payload"))claim(p);
        }else throw std::invalid_argument("Unknown auxiliary responder");
    }
    if(ext.contains("p07_multiclock"))for(const auto& row:ext.at("p07_multiclock").at("observers")){
        auto bind=[&](const char* collection,const char* key){
            const auto& list=doc.at(collection);
            for(const auto& item:list)if(item.at("id")==row.at(key)){claim(item.at("port_id"));return;}
            throw std::invalid_argument("P07 secondary physical owner not resolved");
        };
        bind("clock_domains","clock_id");bind("resets","reset_id");
        for(const auto& p:row.at("gate_port_ids"))claim(p);
        claim(row.at("token_port_id"));
    }
    if(ext.contains("axi_write_burst"))for(auto role:{"w_valid","w_ready","w_data","w_strb","w_last"})
        claim(ext.at("axi_write_burst").at("roles").at(role));
    return ids;
}
}
