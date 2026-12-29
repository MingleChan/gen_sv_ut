#include "core/burst_protocol.hpp"
#include "core/generator.hpp"
#include <memory>
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <limits>
#include <set>
#include <stdexcept>
namespace svut::burst {
namespace {
using J=ir::Json;using S=std::string;using V=std::string_view;using U=std::uint64_t;
constexpr V extension="axi_write_burst",schema="svut.axi_write_burst.v1",kind="axi4_write_incr";
struct Role {V name,dir;unsigned width;bool auxiliary;};
constexpr Role roles[]={{"aw_address","input",0,false},{"aw_length","input",8,false},{"aw_size","input",3,false},{"aw_burst","input",2,false},
    {"w_valid","input",1,true},{"w_ready","output",1,true},{"w_data","input",0,true},{"w_strb","input",0,true},
    {"w_last","input",1,true},{"b_resp","output",2,false}};
[[noreturn]] void bad(V s){throw std::invalid_argument("S12: "+S(s));}
void keys(const J& j,std::initializer_list<V> req,std::initializer_list<V> optional={}){
    if(!j.is_object())bad("expected strict object declaration");
    std::set<S> names;for(auto n:req){names.emplace(n);if(!j.contains(S(n)))bad("missing "+S(n));}
    for(auto n:optional)names.emplace(n);
    for(auto it=j.begin();it!=j.end();++it)if(!names.contains(it.key()))bad("unexpected "+it.key());
}
S str(const J& j,V k){auto& v=j.at(S(k));if(!v.is_string()||v.get_ref<const S&>().empty())bad("expected nonempty text "+S(k));return v.get<S>();}
U number(const J& j,V k,U lo,U hi){
    auto& v=j.at(S(k));if(!v.is_number_unsigned())bad("expected bounded unsigned integer "+S(k));
    auto n=v.get<U>();if(n<lo||n>hi)bad("bounded value invalid "+S(k));return n;
}
const J& port(const J& doc,V key,V value){for(const auto& p:doc.at("ports"))if(p.at(S(key))==J(S(value)))return p;bad("unknown physical port "+S(value));}
bool simple(V s){return !s.empty()&&sv::alpha(s.front())&&std::all_of(s.begin(),s.end(),sv::word);}
unsigned packed(const J& p,V dir,unsigned max){
    auto n=str(p,"name"),decl=str(p,"declaration");auto end=decl.rfind(n);
    auto& w=p.at("width").at("bits");
    auto type=[&](V tag){for(auto k=decl.find(tag);k!=S::npos;k=decl.find(tag,k+1)){
        auto last=k+tag.size();if((!k||!sv::id_char(decl[k-1]))&&(last==decl.size()||!sv::id_char(decl[last])))return true;
    }return false;};
    if(p.at("direction")!=J(S(dir))||!w.is_number_unsigned()||!w.get<U>()||w.get<U>()>max||!simple(n)||end==S::npos||
       !sv::trim(V(decl).substr(end+n.size())).empty()||
       !(type("logic")||type("wire")||type("reg")||type("bit")||type("byte")||type("int")||type("integer")||type("shortint")||type("longint")))
        bad("unresolved/nonpacked/wrong-direction role "+n);
    return w.get<unsigned>();
}
S raw_bits(const J& v,unsigned width){
    if(!v.is_string())bad("exact binary bit text required");auto t=v.get<S>();
    if(t.size()!=width||t.find_first_not_of("01")!=S::npos)bad("unresolved or wrong-width literal");
    return t;
}
S binary(U n,unsigned width){S result(width,'0');for(unsigned i=0;i<width;i++)result[width-i-1]=((n>>i)&1)?'1':'0';return result;}
U addr_mask(unsigned width){return width==64?~U(0):(U(1)<<width)-1;}
U address(V text,unsigned width){
    if(text.size()!=(width+3)/4||text.find_first_not_of("0123456789abcdef")!=V::npos)bad("address must be exact lowercase hexadecimal port-width text");
    U n=0;auto r=std::from_chars(text.data(),text.data()+text.size(),n,16);
    if(r.ec!=std::errc{}||r.ptr!=text.data()+text.size()||n>addr_mask(width))bad("address exceeds physical width");return n;
}
void seed(V s){U n=0;auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||s.size()>64||s.find_first_not_of("0123456789")!=V::npos||r.ec!=std::errc{}||r.ptr!=s.data()+s.size())bad("raw exact unsigned plan_seed text required");
}
unsigned size_exponent(unsigned bytes){unsigned n=0;while(bytes>1){bytes>>=1;n++;}return n;}
S stable(const J& doc){return "s12_"+sha256(J::array({doc.at("project_id"),"axi_write_burst","svut.axi_write_burst.v1"}).dump()).substr(0,24);}
J material(const J& cfg){auto x=cfg;x.erase("plan_sha256");x.erase("source_id");return x;}
const J& channel(const J& doc){
    if(doc.at("channels").size()!=1||doc.at("channels")[0].at("mode")!="id_ordered")bad("canonical single P06 AW/B channel required");
    return doc.at("channels")[0];
}
BurstPlan parse(const J& doc,const J& cfg){
    keys(cfg,{"schema","kind","id","plan_sha256","roles","max_beats","wait_w_ready","wait_w_offer","plan_seed","bursts"},{"source_id"});
    if(cfg.dump().size()>900*1024)bad("reviewed burst plan exceeds 900 KiB canonical wire evidence budget");
    if(cfg.contains("source_id")){
        const auto id=str(cfg,"source_id");bool found=false;
        for(const auto& row:doc.at("sources"))if(row.at("id")==id&&row.at("path")=="tb/env/dut_monitor.sv")found=true;
        if(!found||!doc.at("ownership").contains(id)||doc.at("ownership").at(id).at("kind")!="managed")
            bad("burst source_id must name the managed physical monitor");
    }
    if(cfg.at("schema")!=J(S(schema))||cfg.at("kind")!=J(S(kind))||cfg.at("id")!=stable(doc)||cfg.at("plan_sha256")!=sha256(material(cfg).dump()))
        bad("burst identity, version or frozen plan digest mismatch");
    if(doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1||doc.at("clock_domains")[0].at("virtual")==true||
       doc.at("resets")[0].at("virtual")==true)bad("single real clock/reset only");
    const auto& ch=channel(doc);const auto& p=ch.at("protocol");
    if(p.contains("request_epoch")||p.contains("request_seq")||p.contains("flush")||p.contains("kill"))
        bad("standard AXI4 AW/B ID-only subset; no extra witness/flush/kill");
    // No other independently scheduled adapters share this reviewed W owner.
    // Supported combinations must establish a separate reviewed scheduling contract.
    for(const auto* x:{"control_plane","responders","peripheral_responders","p10_responders","multi_clock","p07_multiclock","dpi_model","scenario_coverage"})
        if(doc.at("extensions").contains(x))bad("other optional adapter not supported by the S12 single-owner plan");
    BurstPlan out;out.id=str(cfg,"id");out.plan_sha256=str(cfg,"plan_sha256");out.plan_seed=str(cfg,"plan_seed");seed(out.plan_seed);
    out.domain=str(port(doc,"id",str(doc.at("clock_domains")[0],"port_id")),"name");
    auto& v=cfg.at("roles");keys(v,{"aw_address","aw_length","aw_size","aw_burst","w_valid","w_ready","w_data","w_strb","w_last","b_resp"});
    std::set<S> unique,payload_inputs;
    for(const auto& role:roles){
        auto id=str(v,role.name);const auto& pin=port(doc,"id",id);auto w=packed(pin,role.dir,1024);
        if(!unique.insert(id).second||id==doc.at("clock_domains")[0].at("port_id").get<S>()||
           id==doc.at("resets")[0].at("port_id").get<S>())bad("duplicate or clock/reset burst role "+S(role.name));
        if(role.width&&w!=role.width)bad("incorrect AXI field width "+S(role.name));
        if(role.auxiliary){
            for(const auto& [k,value]:p.items()){
                if(value.is_string()&&value==id)bad("W port overlaps P06 primary role");
                if(value.is_array())for(const auto& q:value)if(q==id)bad("W port overlaps P06 payload");
            }
        }else if(role.dir=="input")payload_inputs.insert(id);
        out.pins[S(role.name)]=str(pin,"name");out.widths[S(role.name)]=w;
    }
    if(p.at("request_payload").size()!=4||p.at("response_payload").size()!=1||p.at("response_payload")[0]!=v.at("b_resp"))
        bad("AW/B must be the sole P06 AW attributes and BRESP field obligations");
    for(const auto& id:p.at("request_payload"))if(!payload_inputs.erase(id.get<S>()))bad("AW payload differs from explicit four AXI attributes");
    if(!payload_inputs.empty())bad("missing AW payload role");
    for(auto key:{"request_valid","request_ready","request_id","response_valid","response_ready","response_id"}){
        const auto id=str(p,key);if(!unique.insert(id).second)bad("burst role overlaps AW/B primary wire");
        auto& pin=port(doc,"id",id);out.pins[key]=str(pin,"name");
        out.widths[key]=pin.at("width").at("bits").get<unsigned>();
    }
    out.id_width=out.widths.at("request_id");out.address_width=out.widths.at("aw_address");
    out.data_width=out.widths.at("w_data");unsigned bytes=out.data_width/8;
    if(out.address_width<12||out.address_width>64||!bytes||out.data_width%8||
       (bytes&(bytes-1))||bytes>128||out.widths.at("w_strb")!=bytes)bad("aligned AXI byte-address/power-of-two data width and exact WSTRB lanes required");
    out.max_beats=number(cfg,"max_beats",1,256);out.wait_w_ready=number(cfg,"wait_w_ready",0,1000000);out.wait_w_offer=number(cfg,"wait_w_offer",1,1000000);
    auto& bs=cfg.at("bursts");if(!bs.is_array()||bs.empty()||bs.size()>128)bad("bounded reviewed 1..128 bursts required");
    U total=0;
    for(const auto& item:bs){
        keys(item,{"id_bits","address_hex","beats","data_bits","strobe_bits","aw_gap","w_gap","b_stall"});
        PlannedBurst b;b.id_bits=raw_bits(item.at("id_bits"),out.id_width);b.address_hex=str(item,"address_hex");
        U addr=address(b.address_hex,out.address_width);b.beats=number(item,"beats",1,out.max_beats);U n=U(bytes)*b.beats;
        if(addr%bytes)bad("unaligned start address");if(n-1>addr_mask(out.address_width)||addr>addr_mask(out.address_width)-(n-1))bad("burst address overflow");
        if((addr&4095)+n>4096)bad("burst crosses 4 KiB boundary at zero-based beat "+std::to_string((4096-(addr&4095))/bytes)+" ID "+b.id_bits);
        b.address_bits=binary(addr,out.address_width);b.length_bits=binary(b.beats-1,8);b.size_bits=binary(size_exponent(bytes),3);
        b.aw_gap=number(item,"aw_gap",0,1000000);b.w_gap=number(item,"w_gap",0,out.wait_w_offer);
        b.b_stall=number(item,"b_stall",0,p.at("wait_consume").get<U>());
        if((total+=b.beats)>4096)bad("reviewed plan exceeds 4096 physical W beats");
        const auto& ds=item.at("data_bits");const auto& ms=item.at("strobe_bits");
        if(!ds.is_array()||!ms.is_array()||ds.size()!=b.beats||ms.size()!=b.beats)bad("exact one W data/strobe row per declared beat");
        for(unsigned i=0;i<b.beats;i++)b.words.push_back({raw_bits(ds[i],out.data_width),raw_bits(ms[i],bytes)});
        out.bursts.push_back(std::move(b));
    }
    return out;
}
J wire_row(const PlannedBurst& b){
    J data=J::array(),strb=J::array();for(const auto& w:b.words){data.push_back(w.data);strb.push_back(w.strobe);}
    return {{"id_bits",b.id_bits},{"address_bits",b.address_bits},{"length_bits",b.length_bits},{"size_bits",b.size_bits},
        {"burst_bits","01"},{"data_bits",std::move(data)},{"strobe_bits",std::move(strb)}};
}
}
bool enabled(const J& doc){return doc.at("extensions").contains(S(extension));}
void configure(J& doc,const J& raw){
    keys(raw,{"schema","kind","roles","max_beats","wait_w_ready","wait_w_offer","plan_seed","bursts"});
    auto cfg=raw;cfg["id"]=stable(doc);
    for(const auto& role:roles)cfg["roles"][S(role.name)]=port(doc,"name",str(raw.at("roles"),role.name)).at("id");
    cfg["plan_sha256"]=sha256(material(cfg).dump());(void)parse(doc,cfg);
    doc["extensions"][S(extension)]=std::move(cfg);
}
void validate(const J& doc,V source){
    if(!enabled(doc))return;
    try{(void)parse(doc,doc.at("extensions").at(S(extension)));}catch(const std::exception& e){bad(S(source)+": "+e.what());}
}
void bind(DutInfo& dut,const J& doc){
    if(!enabled(doc))return;
    auto b=std::make_shared<BurstPlan>(parse(doc,doc.at("extensions").at(S(extension))));
    for(const auto& role:roles)if(role.auxiliary)claim_auxiliary(dut,b->pins.at(S(role.name)),b->id);
    dut.burst_plan=std::move(b);
}
J identity(const J& doc){
    if(!enabled(doc))return nullptr;auto b=doc.at("extensions").at(S(extension));b.erase("source_id");return b;
}
void describe(J& doc){
    if(!enabled(doc))return;
    for(const auto& row:doc.at("sources"))if(row.at("path")=="tb/env/dut_monitor.sv"){
        doc["extensions"][S(extension)]["source_id"]=row.at("id");break;
    }
}
J expected_scope(const J& doc){
    if(!enabled(doc))return nullptr;auto b=parse(doc,doc.at("extensions").at(S(extension)));
    J scope={{"id",b.id},{"plan_sha256",b.plan_sha256},{"plan_seed",b.plan_seed},{"domain",b.domain},{"channel",b.channel},
       {"address_width",b.address_width},{"data_width",b.data_width},{"id_width",b.id_width},{"max_beats",b.max_beats},{"b_resp_field",b.pins.at("b_resp")},
       {"wait_w_ready",b.wait_w_ready},{"wait_w_offer",b.wait_w_offer}};
    J wire=J::array(),plan=J::array();for(const auto& x:b.bursts){
        auto r=wire_row(x);wire.push_back(r);r["aw_gap"]=x.aw_gap;r["w_gap"]=x.w_gap;r["b_stall"]=x.b_stall;plan.push_back(std::move(r));
    }
    J out={{"scope",std::move(scope)},{"wire_sha256",sha256(wire.dump())},{"plan",std::move(plan)}};
    if(out.dump().size()>1024*1024)bad("burst expected scope exceeds 1 MiB evidence budget");
    return out;
}
}
