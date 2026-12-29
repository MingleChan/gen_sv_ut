#include "sim/judge.hpp"
#include <iostream>
#include <stdexcept>
using namespace svut;
int main(){
    try{
        audit::Reader r;
        r.line("[SVUT_FIELD_V1] CH=ADD FIELD=out REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0");
        r.line("[SVUT_FIELDS_END_V1] COUNT=1");
        r.line("[TB_TOP] SIMULATION PASS");
        auto raw=r.finish();
        judge::Context ctx;
        const std::string id="p10_111111111111111111111111";
        ctx.expected_auxiliaries={{id,"SRAM"}};
        auto result=judge::evaluate(raw,ctx);
        if(result.formal_pass()||result.audit!="INVALID")throw std::runtime_error("missing entire auxiliary evidence gave PASS");
        raw.auxiliary_receipts.push_back({id,"SRAM",10,1,1,0,0,0,1,1});
        const auto matched=judge::evaluate(raw,ctx);
        if(matched.audit!="COMPLETE"||matched.formal_pass()||matched.context.qualification!="LIMITED")
            throw std::runtime_error("matching expected witness rejected or unapproved authority acquired");
        raw.auxiliary_receipts[0].kind="SINK";
        if(judge::evaluate(raw,ctx).audit!="INVALID")throw std::runtime_error("wrong kind accepted");
        raw.auxiliary_receipts[0].kind="SRAM";
        raw.auxiliary_receipts.push_back({"p10_222222222222222222222222","SRAM"});
        if(judge::evaluate(raw,ctx).audit!="INVALID")throw std::runtime_error("foreign witness accepted");
        std::cout<<"auxiliary context PASS\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
