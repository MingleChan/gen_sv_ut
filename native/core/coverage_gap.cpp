#include "core/coverage_gap.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include "core/project.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace svut::coverage_gap {
namespace {
using J=Json;using S=std::string;using V=std::string_view;namespace fs=std::filesystem;
struct Blocked:std::runtime_error{using std::runtime_error::runtime_error;};
struct Unsat:std::runtime_error{using std::runtime_error::runtime_error;};
[[noreturn]] void block(V t){throw Blocked(S(t));}
[[noreturn]] void unsat(V t){throw Unsat(S(t));}
bool id(V s){return !s.empty()&&s.size()<=128&&sv::alpha(s.front())&&std::all_of(s.begin(),s.end(),sv::word);}
bool binary(V s,unsigned w){return s.size()==w&&s.find_first_not_of("01")==V::npos;}
void keys(const J& j,std::initializer_list<V> required,std::initializer_list<V> optional={}){
    if(!j.is_object())block("expected reviewed option object");
    std::set<S> names;for(auto n:required){names.emplace(n);if(!j.contains(S(n)))block("missing "+S(n));}
    for(auto n:optional)names.emplace(n);
    for(auto it=j.begin();it!=j.end();++it)if(!names.contains(it.key()))block("unexpected "+it.key());
}
using Interval=std::pair<S,S>;using Domain=std::vector<Interval>;
struct Solver {
    const scenarios::Binding& binding;
    std::map<S,Domain> domains;
    explicit Solver(const scenarios::Binding& b):binding(b){}
    const scenarios::Field& field(V name)const{
        auto it=std::find_if(binding.inputs.begin(),binding.inputs.end(),[&](const auto& f){return f.name==name;});
        if(it==binding.inputs.end())block("input not exclusively controllable: "+S(name));return *it;
    }
    void intersect(V name,Domain required,V provenance){
        auto& pin=field(name);
        auto zero=S(pin.width,'0'),ones=S(pin.width,'1');
        auto [it,inserted]=domains.emplace(pin.name,Domain{{zero,ones}});
        for(auto& range:required)if(!binary(range.first,pin.width)||!binary(range.second,pin.width)||range.first>range.second)
            block("malformed exact-width restriction: "+pin.name);
        Domain next;for(auto& a:it->second)for(auto& b:required){
            auto l=std::max(a.first,b.first),h=std::min(a.second,b.second);
            if(l<=h)next.emplace_back(l,h);
        }
        if(next.empty())unsat("conflicting exact constraints for pin."+pin.name+" ("+S(provenance)+")");
        std::sort(next.begin(),next.end());next.erase(std::unique(next.begin(),next.end()),next.end());
        it->second=std::move(next);
    }
    void exact(V name,V bits,V provenance){intersect(name,{{S(bits),S(bits)}},provenance);}
    void predicate(const J& p){
        auto kind=p.at("kind").get<S>();
        if(kind=="cross"){for(auto& t:p.at("terms"))predicate(t);return;}
        if(kind=="reset"||kind=="stall"||kind=="sequence")
            block("predicate "+kind+" requires explicitly proven scheduling/physical control, not a guessed input assignment");
        auto name=p.at("port").get<S>();auto& f=field(name);
        if(p.at("port_id")!=f.port_id||p.at("width")!=f.width||
           p.at("physical_signed")!=f.signed_value)block("physical port identity/width/signedness changed");
        if(kind=="value"){exact(name,p.at("bits").get<S>(),"value bin");return;}
        if(kind=="range"){
            auto lo=p.at("low_bits").get<S>(),hi=p.at("high_bits").get<S>();
            if(!binary(lo,f.width)||!binary(hi,f.width))block("wrong range width");
            if(p.at("signed")==true&&lo.front()=='1'&&hi.front()=='0')
                intersect(name,{{S(f.width,'0'),hi},{lo,S(f.width,'1')}},"signed range bin");
            else intersect(name,{{lo,hi}},"range bin");
            return;
        }
        if(kind=="boundary"){
            auto edge=p.at("edge").get<S>();
            S b(f.width,edge=="ones"||edge=="max"?'1':'0');
            if(f.signed_value&&(edge=="min"||edge=="max"))b[0]=edge=="min"?'1':'0';
            exact(name,b,"boundary bin");return;
        }
        block("unsupported typed predicate "+kind);
    }
    void add_pins(const J& pins){
        if(!pins.is_object())block("pin constraints must be object");
        for(auto& [name,bits]:pins.items()){
            if(!bits.is_string())block("pin constraints require exact binary text");
            exact(name,bits.get<S>(),"reviewed pin restriction");
        }
    }
    S value(const S& name)const{
        auto it=domains.find(name);return it==domains.end()?S(field(name).width,'0'):it->second.front().first;
    }
    J values()const{
        J out=J::object();for(auto& f:binding.inputs)out[f.name]=value(f.name);return out;
    }
};
S assignment(const J& pins,const std::set<S>& skip={}){
    S s;for(auto& [name,b]:pins.items())if(!skip.contains(name))s+=" pin."+name+"=0b"+b.get<S>();
    return s;
}
Candidate rejected(V state,V reason){
    Candidate c;c.status=state;c.conflicts.push_back({{"kind",state},{"reason",reason}});return c;
}
S bit(const J& obj,V key){return obj.at(S(key)).get<S>();}
unsigned bounded(const J& value,unsigned lo,unsigned hi){
    if(!value.is_number_unsigned()||value.get<std::uint64_t>()<lo||value.get<std::uint64_t>()>hi)block("candidate size exceeds bounded planning scope");
    return value.get<unsigned>();
}
S extract_bits(V word,unsigned offset,unsigned width){
    S bits(width,'0');for(unsigned i=0;i<width;i++){
        const unsigned n=offset+i,idx=n/4;
        if(idx>=word.size())block("compiled scenario row width mismatch");
        char c=word[word.size()-idx-1];
        unsigned v=c>='0'&&c<='9'?unsigned(c-'0'):c>='a'&&c<='f'?unsigned(c-'a'+10):c>='A'&&c<='F'?unsigned(c-'A'+10):16u;
        if(v>15)block("non-hex concrete scenario row");
        bits[width-i-1]=((v>>(n%4))&1)?'1':'0';
    }return bits;
}
// Build exactly one non-parameterized DUT in the same direct hierarchy.
// Drive concrete, canonical compiled row bits on the non-sampling edge,
// then sample one actual cycle; no fake response or counter contents.
S companion(const J& doc,const scenarios::Bundle& bundle,V top,V instance){
    if(!id(top)||!id(instance)||top==doc.at("dut").at("module").get<S>()||
       !doc.at("parameters").empty())block("direct simple nonparameterized DUT hierarchy required");
    const auto& l=bundle.layout;
    if(l.at("schema_minor")!=0||l.at("handshake").at("mode")!="fixed_latency")block("code companion supports explicit absolute fixed rows only");
    const auto clk=l.at("clock").at("name").get<S>(),rst=l.at("reset").at("name").get<S>();
    if(!id(clk)||!id(rst)||l.at("clock").at("virtual")==true||l.at("reset").at("virtual")==true)
        block("real physical clock/reset required");
    const bool pos=l.at("clock").at("edge")=="posedge",low=l.at("reset").at("polarity")=="low";
    if(!pos&&l.at("clock").at("edge")!="negedge")block("unresolved clock edge");
    const auto module=doc.at("dut").at("module").get<S>();if(!id(module))block("unsafe DUT module identifier");
    S h="// C03 reviewed light code coverage companion; no RM or formal sign-off.\n";
    h+="// Exact canonical S13 layout "+l.at("layout_sha256").get<S>()+"; raw rows "+l.at("memh_sha256").get<S>()+".\n";
    h+="module "+S(top)+";\n    timeunit 1ns; timeprecision 1ps;\n";
    std::map<S,S> variables;unsigned portIndex=0;
    for(const auto& p:doc.at("ports")){
        auto name=p.at("name").get<S>(),direction=p.at("direction").get<S>(),decl=p.at("declaration").get<S>();
        auto w=bounded(p.at("width").at("bits"),1,256);
        if(!id(name)||(direction!="input"&&direction!="output")||decl.find('[')!=S::npos&&
           !sv::trim(V(decl).substr(decl.rfind(name)+name.size())).empty())block("nonpacked/unsupported code companion port");
        const auto var="gap_p"+std::to_string(portIndex++);variables[name]=var;
        h+="    logic "+(w==1?S{}:"["+std::to_string(w-1)+":0] ")+var;
        if(name==clk)h+=" = "+S(pos?"1'b0":"1'b1");
        else if(name==rst)h+=" = "+S(low?"1'b0":"1'b1");
        else if(direction=="input")h+=" = '0";
        h+=";\n";
    }
    h+="    always #5 "+variables.at(clk)+" = ~"+variables.at(clk)+";\n";
    h+="    "+module+" "+S(instance)+"(";
    bool first=true;for(const auto& p:doc.at("ports")){
        auto n=p.at("name").get<S>();if(!first)h+=", ";first=false;h+="."+n+"("+variables.at(n)+")";
    }
    h+=");\n    initial begin\n";
    const auto wait_edge=S(pos?"negedge":"posedge");
    unsigned rows=0;std::istringstream memh(bundle.memh);S word;
    while(std::getline(memh,word)){
        if(word.empty())continue;if(++rows>128)block("code companion exceeds bounded 128-row scope");
        h+="        @("+wait_edge+" "+variables.at(clk)+");\n";
        for(auto& f:l.at("fields")){
            const auto role=f.at("role").get<S>();auto width=f.at("width").get<unsigned>();
            auto bits=extract_bits(word,f.at("offset").get<unsigned>(),width);
            if(role=="wait_limit"&&bits.find('1')!=S::npos)block("static code companion cannot model conditional waiting");
            if(role=="reset_active")h+="        "+variables.at(rst)+" = 1'b"+S(bits=="1"?(low?"0":"1"):(low?"1":"0"))+";\n";
            else if(role=="data")h+="        "+variables.at(f.at("name").get<S>())+" = "+std::to_string(width)+"'b"+bits+";\n";
        }
    }
    h+="        @("+wait_edge+" "+variables.at(clk)+");\n        $finish;\n    end\nendmodule\n";
    return h;
}
}
Candidate functional(const fs::path& project,const J& point,const J& constraints,const S& seed)try{
    if(point.at("disposition")!="normal")return rejected("BLOCKED","excluded, illegal, ignored or waived point is not a normal target");
    auto b=scenarios::binding(project);
    auto mode=b.layout.at("handshake").at("mode").get<S>();
    if(mode!="ordered_untagged"&&mode!="fixed_latency")block("tagged or unsupported handshake requires explicit identity mapping");
    const auto minHits=bounded(point.at("min_hits"),1,128);
    const auto& predicate=point.at("predicate");
    std::vector<J> terms;
    if(predicate.at("kind")=="sequence"){for(auto& t:predicate.at("terms"))terms.push_back(t);}
    else terms.push_back(predicate);
    if(minHits*terms.size()>128)block("minimum-hit sequence exceeds bounded 128-request draft");
    J pins=J::object();if(!constraints.is_null()){
       keys(constraints,{"schema","pins"});
       if(constraints.at("schema")!="svut.coverage.gap.constraints.v1")block("unknown reviewed constraint schema");
       pins=constraints.at("pins");
    }
    auto& h=b.layout.at("handshake");
    const auto valid=mode=="ordered_untagged"?h.at("request_valid").get<S>():S{};
    const auto ready=mode=="ordered_untagged"?h.at("response_ready").get<S>():S{};
    Candidate c;c.status="READY";
    S source;
    if(mode=="ordered_untagged"){
       // Use a bounded actual SEND/await program. Never drive request-ready
       // or claim any acceptance; only the DUT/monitor may observe it.
       if(b.layout.at("clock").at("virtual")==true||b.layout.at("reset").at("virtual")==true)
           block("dynamic physical gap requires real clock and reset");
       const auto wait=h.at("wait_ready").get<unsigned>();
       if(!wait||wait>65535)block("no supported bound for actual request ready");
       const unsigned budget=std::min<unsigned>(65535,16+minHits*terms.size()*(wait+128));
       source="events=1 budget="+std::to_string(budget)+"\nset pin."+ready+"=1\n";
       unsigned req=0;
       for(unsigned n=0;n<minHits;n++)for(auto& term:terms){
           Solver s(b);s.add_pins(pins);s.predicate(term);
           s.exact(valid,"1","physical request valid");s.exact(ready,"1","response drain readiness");
           auto values=s.values();
           // SEND only controls request payload; other physical inputs
           // require a separate SET before the request, per S05 owner.
           std::set<S> payload;for(auto& p:h.at("request_payload"))payload.insert(p.get<S>());
           S set="set",send="send timeout="+std::to_string(wait);
           for(auto& [name,bits]:values.items()){
               if(name==valid||name==ready)continue;
               auto token=" pin."+name+"=0b"+bits.get<S>();
               if(payload.contains(name))send+=token;else set+=token;
           }
           if(set!="set")source+=set+"\n";
           source+=send+"\nawait complete="+std::to_string(++req)+" timeout=128\n";
           c.assignments.push_back(std::move(values));
       }
       source+="delay ticks=2\n";
    }else{
       if(point.at("phase")=="drive")block("fixed DRIVE phase unproven");
       source="reset=1 active=0\nidle=1\n";
       for(unsigned n=0;n<minHits;n++)for(auto& term:terms){
          Solver s(b);s.add_pins(pins);s.predicate(term);
          // Fixed active-slot replay alone cannot determine an arbitrary
          // custom input predicate. Explicit actual input constraints remain
          // visible and the new run alone decides closure.
          auto values=s.values();
          if(values.contains("in_valid")&&values.at("in_valid")!="1"&&!s.domains.contains("in_valid"))
              s.exact("in_valid","1","explicit conventional active request hypothesis");
          values=s.values();source+="active=1"+assignment(values)+"\nidle=4\n";
          c.assignments.push_back(std::move(values));
       }
    }
    c.bundle=scenarios::compile(project,source,seed);return c;
}catch(const Unsat& e){return rejected("UNSAT",e.what());}
catch(const std::exception& e){return rejected("BLOCKED",e.what());}
Candidate code(const fs::path& project,const J& hypothesis,const S& seed,const S& top,const S& instance)try{
    keys(hypothesis,{"schema","pins"},{"hold_ticks","reason"});
    if(hypothesis.at("schema")!="svut.coverage.gap.hypothesis.v1")block("explicit reviewed code-gap hypothesis required");
    auto doc=ir::load(project);auto binding=scenarios::binding(project);
    if(binding.layout.at("handshake").at("mode")!="fixed_latency")block("code companion requires absolute static fixed inputs");
    Solver s(binding);s.add_pins(hypothesis.at("pins"));
    if(s.domains.size()!=binding.inputs.size())block("explicit hypothesis must specify every physical non-clock/reset input");
    auto values=s.values();const auto hold=hypothesis.contains("hold_ticks")?bounded(hypothesis.at("hold_ticks"),1,64):1u;
    S source="reset=1 active=0\nidle=1\n";
    for(unsigned i=0;i<hold;++i)source+="active=1"+assignment(values)+"\n";
    source+="idle=4\n";
    Candidate out;out.status="READY";out.assignments.push_back(values);
    out.bundle=scenarios::compile(project,source,seed);
    out.code_probe=companion(doc,*out.bundle,top,instance);
    return out;
}catch(const Unsat& e){return rejected("UNSAT",e.what());}
catch(const std::exception& e){return rejected("BLOCKED",e.what());}
}
