#include "core/scenario_codegen.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include <vector>
namespace svut::scenarios {
void replay_context(Context& c,const DutInfo& dut) {
    c["S13_SUPPORTED"]="";c["S05_SUPPORTED"]="";c["S05_ACTUAL_FIELDS"]="";
    for(auto key:{"S13_ROW_FIELDS","S13_DRIVE_FIELDS","S13_SAMPLE_FIELDS","S13_VALID_FIELDS","S13_ROW_BITS","S13_READY_FIELDS","S13_DRAIN_FIELDS"})c[key]="";
    if(dut.elastic.id_ordered())return; // Explicitly unsupported by existing ordered S13/S05 replay.
    if(!dut.auxiliary_owner.empty())return; // Independent adapters need their own approved replay protocol.
    if(dut.source_files.empty())return; // frozen legacy and external templates are not upgraded implicitly
    std::vector<const PortInfo*> inputs;
    for(const auto& port:dut.ports){
        if(control(dut,port))continue;
        if(port.direction=="inout"||(port.direction=="input"&&(port.has_unpacked()||port.is_custom_type())))return;
        if(port.direction=="input")inputs.push_back(&port);
        if(port.direction=="output"&&port.is_scalar())
            c["S13_READY_FIELDS"]+="            \""+port.name+"\": return mon_cb."+port.name+";\n";
    }
    for(unsigned i=0;i<inputs.size();++i){
        const auto& p=*inputs[i];auto name="f"+std::to_string(i);
        // Reverse declaration order to preserve input offset 0 first.
        c["S13_ROW_FIELDS"]="        "+p.sv_var_type()+" "+name+";\n"+c["S13_ROW_FIELDS"];
        c["S13_DRIVE_FIELDS"]+="        drv_cb."+p.name+" <= row."+name+";\n";
        c["S13_SAMPLE_FIELDS"]+="        if (mon_cb."+p.name+" !== row."+name+") $fatal(1, \"[S13] Actual pin mismatch: "+p.name+"\");\n";
        c["S05_ACTUAL_FIELDS"]+="        actual."+name+" = mon_cb."+p.name+";\n";
        if(p.is_scalar()){
            c["S13_VALID_FIELDS"]+="            \""+p.name+"\": return mon_cb."+p.name+";\n";
            c["S13_ROW_BITS"]+="            \""+p.name+"\": return row."+name+";\n";
            c["S13_DRAIN_FIELDS"]+="            \""+p.name+"\": row."+name+" = 1'b1;\n";
        }
    }
    using J=ir::Json;
    J ports=J::array(),params=J::object(),rtl=J::array();
    for(const auto& p:dut.ports)ports.push_back({p.name,p.direction,p.declaration()});
    for(const auto& p:dut.params)params[p.name]={{"kind",p.param_kind},{"declaration",p.decl_str(false)}};
    for(const auto& file:dut.source_files)rtl.push_back(sha256_file(file));
    c["S13_INTERFACE_SHA256"]=sha256(J({{"module",dut.module_name},{"ports",ports},{"parameters",params},{"rtl",rtl},
        {"clock",dut.clk_name},{"edge",dut.clk_edge},{"reset",dut.rst_name},{"polarity",dut.rst_pol}}).dump());
    c["S13_SUPPORTED"]="1";
    if(dut.elastic.enabled())c["S05_SUPPORTED"]="1";
}
}
