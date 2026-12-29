#include "core/burst_generator.hpp"
#include "core/burst_protocol.hpp"
namespace svut::burst {
void context(Context& c,const DutInfo& dut){
    if(!dut.burst_plan)return;
    const auto& b=*dut.burst_plan;
    c["P12"]="1";c["P12_ID"]=b.id;c["P12_PLAN_SHA"]=b.plan_sha256;c["P12_PLAN_SEED"]=b.plan_seed;
    c["P12_ID_WIDTH"]=std::to_string(b.id_width);c["P12_ADDR_WIDTH"]=std::to_string(b.address_width);
    c["P12_DATA_WIDTH"]=std::to_string(b.data_width);c["P12_STRB_WIDTH"]=std::to_string(b.data_width/8);
    c["P12_MAX_BEATS"]=std::to_string(b.max_beats);c["P12_WAIT_W_READY"]=std::to_string(b.wait_w_ready);
    c["P12_WAIT_W_OFFER"]=std::to_string(b.wait_w_offer);c["P12_AW_WIRE_WIDTH"]=std::to_string(b.address_width+8+3+2);
    c["P12_W_WIRE_WIDTH"]=std::to_string(b.data_width+b.data_width/8+1);c["P12_B_WIRE_WIDTH"]=std::to_string(b.id_width+2);
    unsigned size=0;for(unsigned bytes=b.data_width/8;bytes>1;bytes>>=1)size++;
    c["P12_SIZE"]=std::to_string(size);
    for(const auto& [from,to]:std::initializer_list<std::pair<const char*,const char*>>{
       {"aw_address","P12_AW_ADDR"},{"aw_length","P12_AW_LEN"},{"aw_size","P12_AW_SIZE"},{"aw_burst","P12_AW_BURST"},
       {"w_valid","P12_W_V"},{"w_ready","P12_W_R"},{"w_data","P12_W_DATA"},{"w_strb","P12_W_STRB"},{"w_last","P12_W_LAST"},{"b_resp","P12_B_RESP"}})
        c[to]=b.pins.at(from);
    auto literal=[](const std::string& raw){return std::to_string(raw.size())+"'b"+raw;};
    auto& body=c["P12_PLAN_BODY"];
    for(const auto& item:b.bursts){
        body+="        repeat("+std::to_string(item.aw_gap)+") @(vif.mon_cb);\n";
        body+="        p12_send_aw("+literal(item.id_bits)+","+literal(item.address_bits)+","+literal(item.length_bits)+", ok);\n";
        body+="        if(!ok) begin p12_running=0; return; end\n";
        for(unsigned i=0;i<item.words.size();i++){
            const auto& word=item.words[i];
            body+="        repeat("+std::to_string(item.w_gap)+") @(vif.mon_cb);\n";
            body+="        p12_send_w("+literal(word.data)+","+literal(word.strobe)+","+(i+1==item.words.size()?"1'b1":"1'b0")+", ok);\n";
            body+="        if(!ok) begin p12_running=0; return; end\n";
        }
        body+="        p12_wait_b("+std::to_string(item.b_stall)+", ok);\n";
        body+="        if(!ok) begin p12_running=0; return; end\n";
    }
}
}
