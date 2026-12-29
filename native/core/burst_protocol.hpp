#pragma once
#include "core/project_ir.hpp"
#include "core/model.hpp"
#include <map>
#include <string>
#include <vector>
namespace svut::burst {
struct BurstWord {
    std::string data, strobe;
};
struct PlannedBurst {
    std::string id_bits,address_hex,address_bits,length_bits,size_bits;
    unsigned beats=0,aw_gap=0,w_gap=0,b_stall=0;
    std::vector<BurstWord> words;
};
struct BurstPlan {
    std::string id,plan_sha256,plan_seed,domain,channel="default";
    std::map<std::string,std::string> pins;
    std::map<std::string,unsigned> widths;
    unsigned data_width=0,id_width=0,address_width=0,max_beats=0,wait_w_ready=0,wait_w_offer=0;
    std::vector<PlannedBurst> bursts;
};
bool enabled(const ir::Json& doc);
void configure(ir::Json& doc,const ir::Json& raw);
void validate(const ir::Json& doc,std::string_view source);
void bind(DutInfo& dut,const ir::Json& doc);
ir::Json identity(const ir::Json& doc);
void describe(ir::Json& doc);
ir::Json expected_scope(const ir::Json& doc);
}
