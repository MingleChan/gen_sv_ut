#include "core/elastic_generator.hpp"
#include <algorithm>
#include <cstdint>
namespace svut::elastic {
namespace {
using std::string;
void line(string& block,const string& expr) { if(!block.empty())block+='\n';block+=expr; }
}
void context(Context& c,const DutInfo& dut) {
    const auto& p=dut.elastic;
    if(!p.enabled())return;
    c["ELASTIC"]="1";
    c["P08_MODE"]=p.mode;
    c["P08_CAPACITY"]=std::to_string(p.capacity);
    c["P08_WAIT_READY"]=std::to_string(p.wait_ready);
    c["P08_WAIT_AVAILABLE"]=std::to_string(p.wait_available);
    c["P08_WAIT_CONSUME"]=std::to_string(p.wait_consume);
    if(p.tagged())c["P08_TAGGED"]="1";
    if(p.wire_tagged())c["P08_WIRE_TAGGED"]="1";
    if(p.id_ordered()){
        c["P06"]="1";c["P06_ID_WIDTH"]=std::to_string(p.widths.at("request_id"));
        c["P06_DEPTH"]=std::to_string(p.same_id_depth);c["P06_REUSE"]=p.id_reuse;
        if(p.id_reuse=="exclusive")c["P06_EXCLUSIVE"]="1";
        unsigned width=p.widths.at("request_id");
        c["P06_WITNESS_JSON"]="false";c["P06_EPOCH_WIDTH_JSON"]="null";c["P06_SEQ_WIDTH_JSON"]="null";
        if(p.id_witness()){
            c["P06_WITNESS_JSON"]="true";
            c["P06_WITNESS"]="1";
            c["P06_EPOCH_WIDTH"]=std::to_string(p.widths.at("request_epoch"));
            c["P06_SEQ_WIDTH"]=std::to_string(p.widths.at("request_seq"));
            c["P06_EPOCH_WIDTH_JSON"]=c["P06_EPOCH_WIDTH"];c["P06_SEQ_WIDTH_JSON"]=c["P06_SEQ_WIDTH"];
            width+=p.widths.at("request_epoch")+p.widths.at("request_seq");
        }
        c["P06_WIRE_WIDTH"]=std::to_string(width);
    }
    if(p.ports.contains("flush"))c["P08_FLUSH"]="1";
    if(p.ports.contains("kill"))c["P08_KILL"]="1";
    auto map=[&](const char* key,const char* value){
        if(auto it=p.ports.find(key);it!=p.ports.end())c[value]=it->second;
    };
    map("request_valid","P08_REQ_V");map("request_ready","P08_REQ_R");
    map("response_valid","P08_RSP_V");map("response_ready","P08_RSP_R");
    map("request_id","P06_REQ_ID");map("response_id","P06_RSP_ID");
    map("request_epoch","P08_REQ_EPOCH");map("request_seq","P08_REQ_SEQ");
    map("response_epoch","P08_RSP_EPOCH");map("response_seq","P08_RSP_SEQ");
    map("flush","P08_FLUSH_PORT");map("kill","P08_KILL_PORT");
    map("kill_epoch","P08_KILL_EPOCH");map("kill_seq","P08_KILL_SEQ");
    if(p.wire_tagged()){
        c["P08_SEQ_MAX"]=p.widths.at("request_seq")==64?"64'hffffffffffffffff":
            "64'd"+std::to_string((std::uint64_t(1)<<p.widths.at("request_seq"))-1);
        c["P08_EPOCH_MAX"]=p.widths.at("request_epoch")==64?"64'hffffffffffffffff":
            "64'd"+std::to_string((std::uint64_t(1)<<p.widths.at("request_epoch"))-1);
    }
    auto& request=c["P08_REQ_STABLE"];
    for(const auto& n:p.request_payload)line(request,"                stable &= now_in."+n+" === old_in."+n+";");
    auto& response=c["P08_RSP_STABLE"];
    for(const auto& n:p.response_payload){
        line(response,"                stable &= now_out."+n+" === old_out."+n+";");
        line(c["P08_AUTO_RULES"],"        elastic_require(\""+n+"\");");
    }
    if(p.id_ordered()){
        const auto& in=p.ports.at("request_id");const auto& out=p.ports.at("response_id");
        line(request,"                stable &= now_in."+in+" === old_in."+in+";");
        line(response,"                stable &= now_out."+out+" === old_out."+out+";");
    }
    if(p.wire_tagged()){
        for(const auto& role:{"request_epoch","request_seq"}){
            const auto& n=p.ports.at(role);
            line(request,"                stable &= now_in."+n+" === old_in."+n+";");
        }
        for(const auto& role:{"response_epoch","response_seq"}){
            const auto& n=p.ports.at(role);
            line(response,"                stable &= now_out."+n+" === old_out."+n+";");
        }
    }
    // The single response-ready sink is the sole normal driver of that pin.
    // In replay mode S13 disables the entire driver and owns all input pins.
    const auto& ready=p.ports.at("response_ready");
    const auto& valid=p.ports.at("request_valid");
    auto owns=[&](const string& key){return p.ports.contains(key)?p.ports.at(key):string{};};
    auto& payload=c["DRV_DRIVE_PAYLOAD_BODY"];
    auto& idle=c["DRV_DRIVE_IDLE_BODY"];
    payload="        vif.drv_cb.ut_drive_epoch <= vif.ut_epoch;\n        vif.drv_cb.ut_valid_slot <= 1'b1;";
    idle="        vif.drv_cb.ut_drive_epoch <= vif.ut_epoch;\n        vif.drv_cb.ut_valid_slot <= 1'b0;";
    for(auto& port:dut.ports)if(!control(dut,port)&&!auxiliary(dut,port)&&port.direction=="input"){
        const auto& n=port.name;
        if(n==ready)continue;
        const auto data=n==valid?"1'b1":n==owns("request_epoch")?"vif.ut_epoch":
            n==owns("request_seq")?"p08_next_seq":"txn."+n;
        line(payload,"        vif.drv_cb."+n+" <= "+data+";");
        line(idle,"        vif.drv_cb."+n+" <= "+
            (port.has_unpacked()||port.is_custom_type()?"vif.ut_zero_"+n:"'0")+";");
    }
    // Support non-channel inouts only with the same legacy drive semantics.
    for(auto& port:dut.ports)if(port.direction=="inout"){
        auto& n=port.name;
        line(payload,"        vif.drv_cb."+n+"_drv <= txn."+n+"_drv;");
        line(payload,"        vif.drv_cb."+n+"_oe <= txn."+n+"_oe;");
        line(idle,"        vif.drv_cb."+n+"_oe <= 1'b0;");
    }
    for(const auto& role:{"flush","kill","kill_epoch","kill_seq"})
        if(p.ports.contains(role))line(c["P08_CTRL_DEFAULTS"],"        txn."+p.ports.at(role)+" = '0;");
    // The protocol's explicitly bound controls aren't random payload. The
    // functional coverage records physically accepted/consumed samples below.
    if(c["P08_CTRL_DEFAULTS"].empty())c["P08_CTRL_DEFAULTS"]="        // No optional cancel controls";
    // Opt-in F10 builds the stronger valid-only payload known predicates
    // directly in generator.cpp (including deduplicated Reactive actions).
    // Do not add the legacy valid&&ready implication a second time: with a
    // preceding idle disjunction it would instead require known idle data.
    if(std::any_of(dut.sva_rules.begin(),dut.sva_rules.end(),[](const auto& r){return r.enabled;}))return;
    // The existing generated output-known assertions must not reject an
    // undefined idle response payload. Ready/valid remain known controls.
    auto& checks=c["SVA_AUTO_CHECKS"];
    auto guard=[&](const string& field) {
        const string needle="!$isunknown("+field;
        auto pos=checks.find(needle);
        while(pos!=string::npos) {
            const auto suffix=pos+needle.size();
            if(suffix<checks.size()&&(checks[suffix]==')'||checks[suffix]=='[')) {
                const string prefix="("+p.ports.at("response_valid")+" === 1'b1 && "+p.ports.at("response_ready")+" === 1'b1) |-> ";
                checks.insert(pos,prefix);
                pos+=prefix.size();
            }
            pos=checks.find(needle,pos+needle.size());
        }
    };
    for(const auto& name:p.response_payload)guard(name);
    if(p.id_ordered())guard(p.ports.at("response_id"));
    if(p.wire_tagged()){guard(p.ports.at("response_epoch"));guard(p.ports.at("response_seq"));}
}
}
