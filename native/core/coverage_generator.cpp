#include "core/coverage_generator.hpp"
#include "core/scenario_coverage.hpp"
namespace svut::coverage {
void context(Context& c,const DutInfo& dut){
 if(!dut.scenario_coverage)return;
 auto& p=*dut.scenario_coverage;
 c["COVERAGE_CAPTURE"]="1";c["COVERAGE_PLAN_SHA"]=p.digest;
 c["COVERAGE_DOMAIN"]=p.domain;
 c["COVERAGE_MODE"]=p.mode;
 c["COVERAGE_SAMPLE_FIELDS"]="";
 // Source is a frozen physical input sample for COMPLETE. For OFFER and
 // ACCEPT the sample is the actually observed pre-edge transaction.
 for(const auto& [id,port]:p.ports){
    const auto from=port.direction=="input"?"head":"sample";
    const auto only=port.direction=="output"?" && kind == \"COMPLETE\"":"";
    c["COVERAGE_SAMPLE_FIELDS"]+="        if ("+std::string(from)+" != null"+only+") begin\n"
       "            if (value != \"{\") value={value,\",\"};\n"
       "            value={value,$sformatf(\"\\\""+id+"\\\":\\\"%b\\\"\", "+std::to_string(port.width)+"'("+from+"."+port.name+"))};\n"
       "        end\n";
 }
}
}
