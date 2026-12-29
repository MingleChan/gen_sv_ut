#include "core/elastic_protocol.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace svut::elastic {
namespace {
using J=ir::Json;
using std::string;
using V=std::string_view;
[[noreturn]] void fail(V src,V field,V why) {
    throw std::runtime_error(string(src)+":/channels/elastic/"+string(field)+": "+string(why));
}
struct Role {const char* name; const char* direction; unsigned max_width; bool tagged;};
constexpr Role roles[]={
    {"request_valid","input",1,false},{"request_ready","output",1,false},
    {"response_valid","output",1,false},{"response_ready","input",1,false},
    {"request_id","input",64,false},{"response_id","output",64,false},
    {"request_epoch","input",64,true},{"request_seq","input",64,true},
    {"response_epoch","output",64,true},{"response_seq","output",64,true},
    {"flush","input",1,false},{"kill","input",1,false},
    {"kill_epoch","input",64,true},{"kill_seq","input",64,true}
};
bool base_role(V role){return role=="request_valid"||role=="request_ready"||role=="response_valid"||role=="response_ready";}
bool tag_role(V role){return role=="request_epoch"||role=="request_seq"||role=="response_epoch"||role=="response_seq";}
bool packed_integer(const J& p){
    const auto name=p.at("name").get<string>(),decl=p.at("declaration").get<string>();
    const auto end=decl.rfind(name);
    if(end==string::npos||!sv::trim(V(decl).substr(end+name.size())).empty())return false;
    auto token=[&](V text){
        for(auto pos=decl.find(text);pos!=string::npos;pos=decl.find(text,pos+1)){
            const auto last=pos+text.size();
            if((!pos||!sv::id_char(decl[pos-1]))&&(last==decl.size()||!sv::id_char(decl[last])))return true;
        }
        return false;
    };
    return token("logic")||token("wire")||token("reg")||token("bit")||token("byte")||token("int")||
           token("shortint")||token("longint")||token("integer");
}
bool simple(V s){
    if(s.empty()||!sv::alpha(s.front())) return false;
    return std::all_of(s.begin()+1,s.end(),[](char c){return sv::id_char(c);});
}
const J& port(const J& doc,V key,V value,V src,V field) {
    for(const auto& p:doc.at("ports"))
        if(p.at(string(key))==J(string(value)))return p;
    fail(src,field,"unknown port '"+string(value)+"'");
}
string svalue(const J& obj,V key,V src){
    if(!obj.contains(string(key))||!obj.at(string(key)).is_string()||obj.at(string(key)).get_ref<const string&>().empty())
        fail(src,key,"expected nonempty string");
    return obj.at(string(key)).get<string>();
}
unsigned uint_bound(const J& obj,V key,unsigned lo,unsigned hi,V src){
    if(!obj.contains(string(key))||!obj.at(string(key)).is_number_unsigned())
        fail(src,key,"expected bounded nonnegative integer");
    auto n=obj.at(string(key)).get<std::uint64_t>();
    if(n<lo||n>hi)fail(src,key,"outside permitted bounds");
    return static_cast<unsigned>(n);
}
unsigned bits(const J& doc,const J& p,V dir,unsigned max,V src,V field){
    const auto& w=p.at("width");
    if(p.at("direction")!=J(string(dir))||!w.at("bits").is_number_unsigned()||
       w.at("bits")==0||w.at("bits")>max||!simple(p.at("name").get<string>()))
        fail(src,field,"wrong direction, unsupported width or non-simple port");
    for(const auto& domain:doc.at("clock_domains"))
        if(domain.at("port_id")==p.at("id"))fail(src,field,"clock cannot be protocol payload/control");
    for(const auto& reset:doc.at("resets"))
        if(reset.at("port_id")==p.at("id"))fail(src,field,"reset cannot be protocol payload/control");
    return w.at("bits").get<unsigned>();
}
bool id_role(V r){return r=="request_id"||r=="response_id";}
bool mode(V m){return m=="ordered_untagged"||m=="ordered_tagged"||m=="id_ordered";}
std::set<string> fields() {
    std::set<string> result={"mode","request_payload","response_payload","capacity","wait_ready","wait_available","wait_consume","same_id_depth","reuse"};
    for(const auto& r:roles)result.insert(r.name);
    return result;
}
void strict(const J& doc,const J& config,V key,V src) {
    if(!config.is_object())fail(src,"protocol","expected object");
    const auto allowed=fields();
    for(const auto& [name,value]:config.items()){
        (void)value;if(!allowed.contains(name))fail(src,name,"unknown elastic field");
    }
    auto m=svalue(config,"mode",src);if(!mode(m))fail(src,"mode","expected ordered_untagged, ordered_tagged or id_ordered");
    const bool ids=m=="id_ordered", tagged=m=="ordered_tagged";
    const auto cap=uint_bound(config,"capacity",1,4096,src);
    const bool any_witness=config.contains("request_epoch")||config.contains("request_seq")||
        config.contains("response_epoch")||config.contains("response_seq");
    const bool wire_tagged=tagged||(ids&&any_witness);
    if(ids){
        auto depth=uint_bound(config,"same_id_depth",1,cap,src);
        auto reuse=svalue(config,"reuse",src);
        if(reuse!="exclusive"&&reuse!="ordered_reuse")fail(src,"reuse","expected exclusive or ordered_reuse");
        if(reuse=="exclusive"&&depth!=1)fail(src,"same_id_depth","exclusive reuse requires depth 1");
    }else if(config.contains("same_id_depth")||config.contains("reuse"))
        fail(src,"mode","same-ID policy requires id_ordered");
    for(auto k:{"wait_ready","wait_available","wait_consume"})
        (void)uint_bound(config,k,0,1000000,src);
    if((doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1)&&
       !doc.at("extensions").contains("p07_multiclock"))
        fail(src,"mode","only one primary declared domain and physical reset is supported by P08 without a validated P07 observer");
    if(doc.at("clock_domains")[0].at("virtual")==true||doc.at("resets")[0].at("virtual")==true)
        fail(src,"mode","physical sampling clock/reset is required");
    std::set<string> used;std::map<string,unsigned> widths;
    auto bind_port=[&](V value,V role,V dir,unsigned max) {
        auto& p=port(doc,key,value,src,role);
        auto n=bits(doc,p,dir,max,src,role);
        if(ids&&!packed_integer(p))fail(src,role,"ID-order protocol requires resolved packed integral ports");
        if(!used.insert(p.at("id").get<string>()).second)
            fail(src,role,"port is bound more than once");
        return n;
    };
    for(const auto& r:roles){
        if(base_role(r.name)||(wire_tagged&&tag_role(r.name))||(ids&&id_role(r.name))||
          (config.contains("kill")&&(V(r.name)=="kill_epoch"||V(r.name)=="kill_seq"))) {
            if(!config.contains(r.name))fail(src,r.name,"required signal binding");
        }
        if(!config.contains(r.name))continue;
        if(id_role(r.name)&&!ids)fail(src,r.name,"ID roles require id_ordered");
        if(r.tagged&&!wire_tagged)fail(src,r.name,"wire witness requires explicit tagged declaration");
        if((V(r.name)=="kill_epoch"||V(r.name)=="kill_seq")&&!tagged)fail(src,r.name,"identity-based kill requires ordered_tagged");
        if((V(r.name)=="kill_epoch"||V(r.name)=="kill_seq")&&!config.contains("kill"))
            fail(src,r.name,"kill identity requires kill signal");
        if(V(r.name)=="kill"&&!tagged)fail(src,r.name,"identity-based kill is unavailable for untagged requests");
        auto width=bind_port(svalue(config,r.name,src),r.name,r.direction,r.max_width);
        if(r.max_width==1&&width!=1)fail(src,r.name,"control must be exactly one bit");
        widths[r.name]=width;
    }
    if(ids&&widths["request_id"]!=widths["response_id"])fail(src,"mode","request/response ID widths must match");
    if(wire_tagged&&(widths["request_epoch"]!=widths["response_epoch"]||widths["request_seq"]!=widths["response_seq"]))
        fail(src,"mode","request/response tag widths must match");
    if(config.contains("kill")&&(widths["kill_epoch"]!=widths["request_epoch"]||widths["kill_seq"]!=widths["request_seq"]))
        fail(src,"kill","kill tag widths must match corresponding request tags");
    for(auto field:{"request_payload","response_payload"}){
        if(!config.contains(field)||!config.at(field).is_array()||config.at(field).empty())
            fail(src,field,"expected a nonempty payload port array");
        const auto dir=V(field)=="request_payload"?"input":"output";
        for(auto& item:config.at(field)){
            if(!item.is_string())fail(src,field,"payload port references must be strings");
            bind_port(item.get<string>(),field,dir,V(field)=="response_payload"?1024:16384);
        }
    }
}
}
bool enabled(const J& doc) {
    for(const auto& row:doc.at("channels"))if(row.contains("protocol"))return true;
    return false;
}
J identity(const J& doc){
    J result=J::array();
    for(const auto& row:doc.at("channels")) if(row.contains("protocol"))
        result.push_back({row.at("mode"),row.at("protocol")});
    return result;
}
J declaration(const J& doc,const J& config){
    strict(doc,config,"name","elastic config");
    J protocol=config;
    auto id=[&](V name,V role){return port(doc,"name",name,"elastic config",role).at("id");};
    for(auto& role:roles)if(config.contains(role.name))protocol[role.name]=id(config.at(role.name).get<string>(),role.name);
    for(auto name:{"request_payload","response_payload"}) {
        protocol[name]=J::array();
        for(auto& p:config.at(name))protocol[name].push_back(id(p.get<string>(),name));
    }
    const auto project=doc.at("project_id").get<string>();
    const auto stable="channel-"+sha256(J::array({project,"channel","tb/env/dut_protocol.sv"}).dump()).substr(0,24);
    return {{"id",stable},{"mode",config.at("mode")},{"opaque",false},{"protocol",protocol},
        {"clock_id",doc.at("clock_domains")[0].at("id")},{"reset_id",doc.at("resets")[0].at("id")},
        {"input_condition",""},{"instruction_ids",J::array()},
        {"output_predicate",{{"kind","elastic_wire_handshake"},{"opaque",false}}}};
}
void validate(const J& doc,V src) {
    size_t count=0;
    for(const auto& row:doc.at("channels")){
        auto m=row.value("mode","fixed_latency");const auto has=row.contains("protocol");
        if(has||mode(m)) {
            ++count;
            if(!has||!mode(m)||row.value("opaque",true)) fail(src,"mode","elastic channel must be explicit and nonopaque");
            strict(doc,row.at("protocol"),"id",src);
            if(row.at("protocol").at("mode")!=m)fail(src,"mode","channel and protocol mode disagree");
            if(m=="id_ordered"&&doc.contains("assertions"))for(const auto& rule:doc.at("assertions"))
                if(rule.value("managed_rule",string{})=="F10"&&rule.value("enabled",false))
                    fail(src,"mode","managed F10 ordered-global assertions require an ID-aware rule profile; P06 physical checks remain active");
            if(row.at("clock_id")!=doc.at("clock_domains")[0].at("id")||row.at("reset_id")!=doc.at("resets")[0].at("id"))
                fail(src,"clock_id","channel must use declared physical domain/reset");
        }
    }
    if(count&&(count!=1||doc.at("channels").size()!=1))
        fail(src,"mode","P08 supports exactly one elastic request/response channel");
}
void bind(DutInfo& dut,const J& doc){
    if(!enabled(doc))return;
    validate(doc,"svut.project.json");
    const auto& p=doc.at("channels")[0].at("protocol");
    auto& out=dut.elastic;out.mode=p.at("mode").get<string>();
    auto pname=[&](V k){return port(doc,"id",k,"svut.project.json","binding").at("name").get<string>();};
    for(auto& r:roles)if(p.contains(r.name)) {
        auto& pin=port(doc,"id",p.at(r.name).get<string>(),"svut.project.json",r.name);
        out.ports[r.name]=pin.at("name").get<string>();
        out.widths[r.name]=pin.at("width").at("bits").get<unsigned>();
    }
    for(auto& x:p.at("request_payload"))out.request_payload.push_back(pname(x.get<string>()));
    for(auto& x:p.at("response_payload"))out.response_payload.push_back(pname(x.get<string>()));
    if(out.id_ordered()){
        out.same_id_depth=p.at("same_id_depth").get<unsigned>();out.id_reuse=p.at("reuse").get<string>();
    }
    out.capacity=p.at("capacity").get<unsigned>();out.wait_ready=p.at("wait_ready").get<unsigned>();
    out.wait_available=p.at("wait_available").get<unsigned>();out.wait_consume=p.at("wait_consume").get<unsigned>();
}
J presentation(const J& doc) {
    if(!enabled(doc))return J::object();
    auto out=doc.at("channels")[0].at("protocol");
    auto name=[&](const J& id) {
        return port(doc,"id",id.get<string>(),"svut.project.json","binding").at("name");
    };
    for(auto& role:roles)if(out.contains(role.name))out[role.name]=name(out.at(role.name));
    for(auto field:{"request_payload","response_payload"})for(auto& id:out[field])id=name(id);
    return out;
}
void describe(J& doc) {
    if(!enabled(doc))return;
    const auto& ch=doc.at("channels")[0];
    const auto project=doc.at("project_id").get<string>();
    auto source=[&](V path)->J{for(auto& s:doc.at("sources"))if(s.at("path")==J(string(path)))return s.at("id");return nullptr;};
    auto scb=source("tb/env/dut_scb.sv");
    auto monitor=source("tb/env/dut_monitor.sv");
    auto identity_id=[&](V role,V id){return string(role)+"-"+sha256(J::array({project,role,id}).dump()).substr(0,24);};
    doc["obligations"]=J::array();
    for(const auto& p:ch.at("protocol").at("response_payload")){
        const auto id=p.get<string>();
        doc["obligations"].push_back({{"id",identity_id("obligation","elastic:"+id)},{"source_id",scb},{"port_id",p},
            {"channel_id",ch.at("id")},{"kind","elastic_accept_output"},{"independent_obligations",true},
            {"beat",0u},{"opaque",false},{"derived",true}});
    }
    // The generated monitor is the authority for phase counts/stability/timeout.
    doc["coverage"].push_back({{"id",identity_id("coverage","elastic-phases")},{"source_id",monitor},
        {"channel_id",ch.at("id")},{"kind","elastic_handshake_phases"},{"opaque",false},{"derived",true}});
}
}
