#include "core/scenario_coverage.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace svut::coverage {
namespace {
using J=Json;using std::string;using V=std::string_view;
[[noreturn]] void bad(V s){throw std::invalid_argument("scenario coverage: "+string(s));}
bool safe(V s){return !s.empty()&&s.size()<=128&&sv::alpha(s[0])&&
 std::all_of(s.begin()+1,s.end(),[](char c){return sv::id_char(c);});}
bool token(V x,V t){for(auto p=x.find(t);p!=V::npos;p=x.find(t,p+1)){
 if((!p||!sv::id_char(x[p-1]))&&(p+t.size()==x.size()||!sv::id_char(x[p+t.size()])))return true;}return false;}
bool sign(V d){return !token(d,"unsigned")&&(token(d,"signed")||token(d,"byte")||
 token(d,"shortint")||token(d,"int")||token(d,"integer")||token(d,"longint"));}
void keys(const J& j,std::initializer_list<V> required,std::initializer_list<V> optional={}){
 if(!j.is_object())bad("expected object");std::set<string> valid;
 for(auto k:required){valid.insert(string(k));if(!j.contains(string(k)))bad("missing "+string(k));}
 for(auto k:optional)valid.insert(string(k));
 for(auto it=j.begin();it!=j.end();++it)if(!valid.contains(it.key()))bad("unexpected "+it.key());
}
string str(const J& j,V k){if(!j.at(string(k)).is_string())bad("text "+string(k));return j.at(string(k)).get<string>();}
unsigned num(const J& j,V k,unsigned lo,unsigned hi){auto& v=j.at(string(k));
 if(!v.is_number_unsigned()||v.get<std::uint64_t>()<lo||v.get<std::uint64_t>()>hi)bad("out of bounds "+string(k));
 return v.get<unsigned>();}
const J& port(const J& doc,V id,bool canonical){for(auto& p:doc.at("ports"))
 if(p.at(canonical?"id":"name")==string(id))return p;bad("unknown physical port "+string(id));}
Port physical(const J& doc,const J& p){
 Port out;out.id=str(p,"id");out.name=str(p,"name");out.direction=str(p,"direction");
 auto decl=str(p,"declaration");auto pos=decl.rfind(out.name);
 auto& width=p.at("width").at("bits");
 if(!safe(out.name)||pos==string::npos||!sv::trim(V(decl).substr(pos+out.name.size())).empty()||
    !width.is_number_unsigned()||!width.get<std::uint64_t>()||width.get<std::uint64_t>()>1024||
    !(token(decl,"logic")||token(decl,"wire")||token(decl,"reg")||token(decl,"bit")||
      token(decl,"byte")||token(decl,"int")||token(decl,"integer")||token(decl,"shortint")||token(decl,"longint")))
    bad("unsupported non-packed or unresolved port "+out.name);
 if(out.direction!="input"&&out.direction!="output")bad("inout/custom source not supported");
 for(auto col:{"clock_domains","resets"})for(const auto& a:doc.at(col))
    if(a.at("port_id")==out.id)bad("clock/reset cannot be value coverage port");
 out.width=width.get<unsigned>();out.is_signed=sign(decl);return out;
}
bool exact_bits(V b,unsigned width){return b.size()==width&&std::all_of(b.begin(),b.end(),[](char c){return c=='0'||c=='1';});}
int cmp(V a,V b,bool is_signed){
 if(is_signed&&a.front()!=b.front())return a.front()=='1'?-1:1;
 return a==b?0:a<b?-1:1;
}
string active_version(const J& doc){
 for(auto& p:doc.at("parameter_sets"))if(p.at("id")==doc.at("dut").at("parameter_set_id"))
    return sha256(p.dump());
 bad("missing active parameter set");
}
J predicate(const J& doc,const J& raw,bool canonical,V phase,V mode,
            std::map<string,Port>& ports,unsigned depth=0){
 if(depth>4||!raw.is_object()||!raw.contains("kind"))bad("predicate nesting/shape");
 auto k=str(raw,"kind");J j=raw;
 if(k=="cross"||k=="sequence"){
    keys(raw,{"kind","terms"});const auto& terms=raw.at("terms");
    if(!terms.is_array()||terms.size()<2||terms.size()>32||(k=="sequence"&&depth!=0))bad("bounded cross or sequence");
    j["terms"]=J::array();for(auto& term:terms)
      j["terms"].push_back(predicate(doc,term,canonical,phase,mode,ports,depth+1));
    return j;
 }
 if(k=="reset"){keys(raw,{"kind"});if(phase!="accept")bad("reset bin samples first ACCEPT after observed reset");return j;}
 if(k=="stall"){
    keys(raw,{"kind","min_cycles","max_cycles"});
    if(mode=="fixed_latency"||phase!="accept")bad("stall bin requires physical P08 ACCEPT");
    auto lo=num(raw,"min_cycles",0,1000000);(void)num(raw,"max_cycles",lo,1000000);return j;
 }
 if(k!="value"&&k!="range"&&k!="boundary")bad("unknown predicate kind "+k);
 if(k=="value")keys(raw,{"kind","port","bits"},canonical?std::initializer_list<V>{"port_id","width","physical_signed"}:std::initializer_list<V>{});
 if(k=="range")keys(raw,{"kind","port","low_bits","high_bits","signed"},canonical?std::initializer_list<V>{"port_id","width","physical_signed"}:std::initializer_list<V>{});
 if(k=="boundary")keys(raw,{"kind","port","edge"},canonical?std::initializer_list<V>{"port_id","width","physical_signed"}:std::initializer_list<V>{});
 auto p=physical(doc,port(doc,str(raw,canonical?"port_id":"port"),canonical));
 if(p.direction=="output"&&phase!="complete")bad("output value only physically observed at COMPLETE");
 if(canonical&&(raw.at("port")!=p.name||raw.at("width")!=p.width||raw.at("physical_signed")!=p.is_signed))
    bad("stale port name/width/signed declaration");
 if(k=="value"&&!exact_bits(str(raw,"bits"),p.width))bad("value must be exact known-width binary");
 if(k=="range"){
   auto a=str(raw,"low_bits"),b=str(raw,"high_bits");
   if(!raw.at("signed").is_boolean()||!exact_bits(a,p.width)||!exact_bits(b,p.width)||
      cmp(a,b,raw.at("signed").get<bool>())>0)bad("invalid exact signed/unsigned range");
 }
 if(k=="boundary"){
   auto edge=str(raw,"edge");
   if(edge!="min"&&edge!="max"&&edge!="zero"&&edge!="ones")bad("boundary edge min/max/zero/ones");
 }
 ports.emplace(p.id,p);
 j["port_id"]=p.id;j["port"]=p.name;j["width"]=p.width;j["physical_signed"]=p.is_signed;
 return j;
}
Plan plan(const J& doc,const J& input,bool canonical){
 if(canonical)keys(input,{"schema","project_id","parameter_set_id","parameter_version","points"});
 else keys(input,{"schema","points"});
 if(input.at("schema")!="svut.coverage.plan.v1")bad("unsupported declaration schema");
 if(doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1||doc.at("channels").size()>1||
    doc.at("clock_domains")[0].at("virtual")==true||doc.at("resets")[0].at("virtual")==true)
    bad("requires exactly one real clock, reset and data channel");
 Plan out;out.project_id=str(doc,"project_id");out.parameter_set_id=str(doc.at("dut"),"parameter_set_id");
 out.parameter_version=active_version(doc);out.mode=doc.at("channels").empty()?"fixed_latency":str(doc.at("channels")[0],"mode");
 if(out.mode!="fixed_latency"&&out.mode!="ordered_untagged"&&out.mode!="ordered_tagged")bad("unverified data channel");
 out.domain=str(port(doc,str(doc.at("clock_domains")[0],"port_id"),true),"name");
 if(canonical&&(input.at("project_id")!=out.project_id||input.at("parameter_set_id")!=out.parameter_set_id||
                input.at("parameter_version")!=out.parameter_version))bad("project/parameter version changed; review plan");
 const auto& points=input.at("points");if(!points.is_array()||points.size()>256)bad("bounded 0..256 coverage points");
 out.canonical={{"schema","svut.coverage.plan.v1"},{"project_id",out.project_id},
    {"parameter_set_id",out.parameter_set_id},{"parameter_version",out.parameter_version},{"points",J::array()}};
 std::set<string> names;
 for(auto& point:points){
    keys(point,{"id","phase","predicate","disposition","min_hits","reason"});
    auto id=str(point,"id"),phase=str(point,"phase"),type=str(point,"disposition"),reason=str(point,"reason");
    if(!safe(id)||!names.insert(id).second)bad("duplicate/invalid bin id");
    if(phase!="drive"&&phase!="accept"&&phase!="complete")bad("unsupported physical sampling stage");
    if(phase=="drive"&&out.mode=="fixed_latency")bad("fixed-mode physical DRIVE not established");
    if(type!="normal"&&type!="ignore"&&type!="illegal"&&type!="waiver")bad("invalid disposition");
    if(reason.size()>1024||(type!="normal"&&reason.empty()))bad("waiver/ignore/illegal requires reviewed reason");
    (void)num(point,"min_hits",1,1000000);J row=point;
    row["predicate"]=predicate(doc,point.at("predicate"),canonical,phase,out.mode,out.ports);
    out.canonical["points"].push_back(std::move(row));
 }
 std::size_t width=0;for(auto& [id,p]:out.ports)width+=p.width+id.size()+8;
 if(width>16000)bad("captured input/output snapshot exceeds bounded record width");
 out.digest=sha256(out.canonical.dump());return out;
}
}
bool enabled(const Json& doc){return doc.at("extensions").contains("scenario_coverage");}
void configure(Json& doc,const Json& raw){
 if(enabled(doc))bad("coverage plan already exists; reviewed replacement required");
 doc["extensions"]["scenario_coverage"]=plan(doc,raw,false).canonical;
}
Plan load_plan(const Json& doc){
 if(!enabled(doc))bad("no canonical scenario coverage plan");
 return plan(doc,doc.at("extensions").at("scenario_coverage"),true);
}
void validate(const Json& doc,V source){
 (void)source;if(!enabled(doc))return;(void)load_plan(doc);
 // A declaration-only private create/variant may not have generated bytes
 // yet. A materialized project cannot drop or relax protected producer paths.
 bool generated=false;std::set<string> observed;
 for(const auto& s:doc.at("sources"))if(doc.at("ownership").at(s.at("id").get<string>()).at("kind")!="external"){
    generated=true;auto path=str(s,"path");
    if(path!="tb/env/dut_txn.sv"&&path!="tb/env/dut_scb.sv"&&path!="tb/env/dut_monitor.sv"&&path!="tb/env/dut_stim_lib.sv"&&path!="tb/env/dut_scenario_events.svh")continue;
    const auto& owner=doc.at("ownership").at(s.at("id").get<string>());
    auto hash=owner.value("auxiliary_skeleton_sha256",string{});
    if(owner.at("kind")!="managed"||owner.value("opaque",true)||hash.size()!=64||
       !std::all_of(hash.begin(),hash.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}))
       bad("coverage producer not protected: "+path);
    if(path!="tb/env/dut_scenario_events.svh")observed.insert(path);
 }
 if(generated&&observed.size()!=4)bad("missing managed coverage producer");
}
void bind(DutInfo& dut,const Json& doc){
 if(!enabled(doc))return;
 auto p=std::make_shared<Plan>(load_plan(doc));
 for(auto& [id,port]:p->ports){
    if(dut.auxiliary_owner.contains(port.name))bad("auxiliary-owned port is not a data coverage sample");
    auto it=std::find_if(dut.ports.begin(),dut.ports.end(),[&](const auto& x){return x.name==port.name;});
    if(it==dut.ports.end()||it->is_custom_type()||it->has_unpacked())bad("capture port missing/unsupported after elaboration");
 }
 dut.scenario_coverage=std::move(p);
}
Json identity(const Json& doc){return enabled(doc)?load_plan(doc).canonical:Json::object();}
void describe(Json& doc){if(enabled(doc))(void)load_plan(doc);}
}
