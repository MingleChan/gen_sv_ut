#include "core/golden_codegen.hpp"
namespace svut::golden {
void capture_context(Context& c,const DutInfo& dut){
    c["F08_SUPPORTED"]="";c["F08_ACTUAL_BODY"]="";c["F11_INPUT_BODY"]="";
    // The legacy template stream remains exactly frozen. F08 requires the
    // already-supported canonical S13 scenario and packed physical outputs.
    if(c["S13_SUPPORTED"].empty())return;
    for(const auto& p:dut.ports){
        if(p.direction!="output"||p.has_unpacked()||p.is_custom_type())continue;
        c["F08_ACTUAL_BODY"]+="        if (field_name == \""+p.name+"\") return $sformatf(\"%b\", txn."+p.name+");\n";
    }
    if(!c["F08_ACTUAL_BODY"].empty()){
        c["F08_SUPPORTED"]="1";
        for(const auto& p:dut.ports){
            if(p.direction!="input"||control(dut,p)||p.has_unpacked()||p.is_custom_type())continue;
            // Actual sampled input-only evidence. Source=null means this
            // physical cycle is not falsely labelled an accepted request.
            c["F11_INPUT_BODY"]+="        emit_event(\"SAMPLE\",\"NONE\",\"f11_input\",null,txn,\""+p.name+
                "\",$bits(txn."+p.name+"),\"-\",$sformatf(\"%b\",txn."+p.name+"),\"-\");\n";
        }
    }
}
}
