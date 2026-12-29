#include "core/multiclock.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <set>
#include <sstream>
#include <stdexcept>

namespace svut::multiclock {
namespace {
using J=ir::Json;using S=std::string;using V=std::string_view;
constexpr auto schema="svut.multiclock.v1";
constexpr std::uint64_t max_time=1000000000000ULL;
[[noreturn]]void bad(V field,V reason){throw std::invalid_argument("P07 /"+S(field)+": "+S(reason));}
void fields(const J& v,const std::set<S>& allowed,V at){
    if(!v.is_object())bad(at,"expected object");
    for(auto& [k,x]:v.items()){(void)x;if(!allowed.contains(k))bad(at,"unsupported key "+k);}
}
S str(const J& v,const char* k){
    if(!v.contains(k)||!v.at(k).is_string()||v.at(k).get_ref<const S&>().empty())bad(k,"expected nonempty string");
    return v.at(k).get<S>();
}
std::uint64_t exact(V v,V field){
    std::uint64_t n=0;auto r=std::from_chars(v.data(),v.data()+v.size(),n);
    if(v.empty()||(v.size()>1&&v.front()=='0')||r.ec!=std::errc{}||r.ptr!=v.data()+v.size()||n>max_time)
        bad(field,"expected canonical exact decimal femtoseconds within 0..1000000000000");
    return n;
}
bool ident(V v){return !v.empty()&&v.size()<=128&&sv::alpha(v.front())&&std::all_of(v.begin()+1,v.end(),sv::id_char);}
S unit(std::uint64_t q){
    switch(q){case 1:return "1fs";case 10:return "10fs";case 100:return "100fs";
    case 1000:return "1ps";case 10000:return "10ps";case 100000:return "100ps";
    case 1000000:return "1ns";default:bad("precision_fs","unsupported legal simulation quantum (1fs..1ns)");}
}
const J& find(const J& rows,V field,V value,V kind){
    for(auto& row:rows)if(row.at(S(field))==J(S(value)))return row;
    bad(kind,"unknown "+S(value));
}
Pin pin(const J& doc,V value,bool by_id,V direction,unsigned exact_width=0){
    auto& p=find(doc.at("ports"),by_id?"id":"name",value,"port");
    auto name=str(p,"name");if(!ident(name)||str(p,"direction")!=direction)bad(value,"unsupported port name/direction");
    const auto& w=p.at("width");auto state=str(w,"state");
    if((state!="RESOLVED"&&state!="SYMBOLIC")||!w.at("bits").is_number_unsigned())bad(value,"port width unresolved");
    auto width=w.at("bits").get<std::uint64_t>();if(!width||width>64||(exact_width&&width!=exact_width))bad(value,"unsupported port width");
    return {str(p,"id"),name,static_cast<unsigned>(width)};
}
S stable(const J& doc,V category,V port){
    return "p07_"+S(category)+"_"+sha256(J::array({doc.at("project_id"),"P07",category,port}).dump()).substr(0,24);
}
bool overlap(const J& doc,V id){
    for(const auto& channel:doc.at("channels"))if(channel.contains("protocol"))
        for(const auto& [role,val]:channel.at("protocol").items()){
            (void)role;
            if(val.is_string()&&val==J(S(id)))return true;
            if(val.is_array()&&std::find(val.begin(),val.end(),J(id))!=val.end())return true;
        }
    return false;
}
void limits(const J& doc){
    const auto& ext=doc.at("extensions");
    for(auto k:{"control_plane","p10_responders","scenario_coverage"})if(ext.contains(k))bad(k,"P07 cannot safely compose this auxiliary/replay owner");
    for(const auto& rule:doc.at("assertions"))if(rule.value("managed_rule","")=="F10"&&rule.value("enabled",false))
        bad("assertions","P07 independent observer currently excludes opt-in F10 rules");
    if(doc.at("channels").size()!=1||!doc.at("channels")[0].contains("protocol")||doc.at("channels")[0].value("opaque",true))
        bad("primary","P07 requires one canonical active P08 channel");
    const auto mode=doc.at("channels")[0].value("mode","");
    if(mode!="ordered_untagged"&&mode!="ordered_tagged")bad("primary","unsupported P08 mode for passive multi-clock observation");
}
struct Result { J canonical,clocks,resets;std::shared_ptr<MultiClock> typed; };
Result build(const J& doc,const J& cfg,bool canonical){
    fields(cfg,canonical?std::set<S>{"schema","precision_fs","primary","observers","links","source_id"}:
                  std::set<S>{"schema","precision_fs","primary","observers","links"},"config");
    if(str(cfg,"schema")!=schema)bad("schema","expected svut.multiclock.v1");
    limits(doc);
    auto precision=exact(str(cfg,"precision_fs"),"precision_fs");
    auto typed=std::make_shared<MultiClock>();typed->precision=precision;typed->precision_sv=unit(precision);
    if(!cfg.at("observers").is_array()||cfg.at("observers").empty()||cfg.at("observers").size()>7)bad("observers","expected 1..7 passive domains");
    if(!cfg.at("links").is_array()||cfg.at("links").empty()||cfg.at("links").size()>7)bad("links","expected 1..7 explicit directed links");
    if(doc.at("clock_domains").empty()||doc.at("resets").empty())bad("primary","missing physical binding");
    auto clock0=doc.at("clock_domains")[0],reset0=doc.at("resets")[0];
    if(clock0.value("virtual",true)||reset0.value("virtual",true))bad("primary","physical clock/reset required");
    Result out{J{{"schema",schema},{"precision_fs",std::to_string(precision)},{"observers",J::array()},{"links",J::array()}},J::array(),J::array(),typed};
    if(canonical&&cfg.contains("source_id"))out.canonical["source_id"]=str(cfg,"source_id");
    std::set<S> owned;
    auto claim=[&](const Pin& p){
        if(!owned.insert(p.id).second||overlap(doc,p.id))bad(p.name,"duplicate/primary-owned physical pin");
    };
    auto row=[&](const J& v,bool primary)->J{
        auto allowed=canonical?std::set<S>{"clock_id","reset_id","period_fs","phase_fs","gate_port_ids","token_port_id"}:
            std::set<S>{"clock","reset","edge","polarity","period_fs","phase_fs","gate","token"};
        if(!primary)allowed.insert("reset_windows_fs");
        fields(v,allowed,primary?"primary":"observer");
        Domain d;
        J clock,reset;
        if(canonical){
            clock=find(doc.at("clock_domains"),"id",str(v,"clock_id"),"clock_id");
            reset=find(doc.at("resets"),"id",str(v,"reset_id"),"reset_id");
            d.clock=pin(doc,str(clock,"port_id"),true,"input",1);
            d.reset=pin(doc,str(reset,"port_id"),true,"input",1);
        }else{
            d.clock=pin(doc,str(v,"clock"),false,"input",1);d.reset=pin(doc,str(v,"reset"),false,"input",1);
            if(primary){clock=clock0;reset=reset0;}
            else{
                clock={{"id",stable(doc,"clock",d.clock.id)},{"name",d.clock.name},{"port_id",d.clock.id},
                    {"virtual",false},{"edge",str(v,"edge")},{"source","p07_explicit"}};
                reset={{"id",stable(doc,"reset",d.reset.id)},{"name",d.reset.name},{"port_id",d.reset.id},
                    {"virtual",false},{"polarity",str(v,"polarity")}};
            }
        }
        d.clock_id=str(clock,"id");d.reset_id=str(reset,"id");d.edge=str(clock,"edge");d.polarity=str(reset,"polarity");
        if(clock.value("virtual",true)||reset.value("virtual",true)||str(clock,"name")!=d.clock.name||str(reset,"name")!=d.reset.name||
           str(clock,"port_id")!=d.clock.id||str(reset,"port_id")!=d.reset.id||
           (d.edge!="posedge"&&d.edge!="negedge")||(d.polarity!="low"&&d.polarity!="high"))
            bad("clock/reset","invalid physical domain binding");
        if(primary){
            if(d.clock_id!=str(clock0,"id")||d.reset_id!=str(reset0,"id")||
               (!canonical&&(str(v,"edge")!=d.edge||str(v,"polarity")!=d.polarity)))bad("primary","does not match active primary binding");
            owned.insert(d.clock.id);if(!owned.insert(d.reset.id).second)bad("reset","primary clock/reset overlap");
            const auto& ch=doc.at("channels")[0];if(str(ch,"clock_id")!=d.clock_id||str(ch,"reset_id")!=d.reset_id)
                bad("primary","P08 channel's original physical clock/reset differs");
        }else{
            claim(d.clock);claim(d.reset);
            if(d.clock_id!=stable(doc,"clock",d.clock.id)||d.reset_id!=stable(doc,"reset",d.reset.id)||clock.at("source")!="p07_explicit")
                bad("observer","unstable secondary domain identity");
        }
        d.period=exact(str(v,"period_fs"),"period_fs");d.phase=exact(str(v,"phase_fs"),"phase_fs");
        if(d.period<4*precision||d.period%(2*precision)||!d.phase||d.phase>=d.period||d.phase%precision)
            bad("period/phase","period half and first sample phase must be exactly aligned to configured precision");
        clock["period_fs"]=std::to_string(d.period);clock["phase_fs"]=std::to_string(d.phase);
        const auto& gates=v.at(canonical?"gate_port_ids":"gate");
        if(!gates.is_array()||gates.empty()||gates.size()>8)bad("gate","expected 1..8 distinct scalar physical gates");
        J gate_ids=J::array();std::set<S> local;
        const auto& proto=doc.at("channels")[0].at("protocol");
        for(const auto& g:gates){
            if(!g.is_string())bad("gate","expected exact port reference");
            Pin p;
            if(primary){
                const auto& physical=find(doc.at("ports"),canonical?"id":"name",g.get<S>(),"gate");
                const auto dir=str(physical,"direction");
                p=pin(doc,g.get<S>(),canonical,dir,1);
                if(p.id!=str(proto,"request_valid")&&p.id!=str(proto,"request_ready"))
                    bad("gate","primary observation only reads actual P08 request handshake gates");
            }else{p=pin(doc,g.get<S>(),canonical,"output",1);claim(p);}
            if(!local.insert(p.id).second)bad("gate","duplicate physical gate");
            d.gates.push_back(p);gate_ids.push_back(p.id);
        }
        if(primary&&(gate_ids.size()!=2||!local.contains(proto.at("request_valid").get<S>())||!local.contains(proto.at("request_ready").get<S>())))
            bad("gate","primary gate must be exact request_valid and request_ready");
        d.token=pin(doc,str(v,canonical?"token_port_id":"token"),canonical,primary?"input":"output");
        if(local.contains(d.token.id))bad("token","overlaps gate");
        if(primary){
            const auto& payload=proto.at("request_payload");
            if(std::find(payload.begin(),payload.end(),J(d.token.id))==payload.end())bad("token","primary token must be an actual P08 request payload");
        }else{claim(d.token);if(d.token.width!=typed->domains.front().token.width)bad("token","source/target token width mismatch");}
        J normalized={{"clock_id",d.clock_id},{"reset_id",d.reset_id},{"period_fs",std::to_string(d.period)},{"phase_fs",std::to_string(d.phase)},
            {"gate_port_ids",gate_ids},{"token_port_id",d.token.id}};
        if(!primary){
            auto& windows=v.at("reset_windows_fs");
            if(!windows.is_array()||windows.empty()||windows.size()>32)bad("reset_windows_fs","expected 1..32 explicit reset intervals");
            J ww=J::array();std::uint64_t previous=0;bool first=true;
            auto sample_edge=[&](std::uint64_t t){return t>=d.phase&&(t-d.phase)%d.period==0;};
            for(auto& w:windows){
                fields(w,{"start","end"},"reset_window");
                Window r{exact(str(w,"start"),"reset start"),exact(str(w,"end"),"reset end")};
                if((first&&r.start!=0)||(!first&&r.start<=previous)||r.start>=r.end||
                   r.start%precision||r.end%precision||sample_edge(r.start)||sample_edge(r.end))
                    bad("reset_windows_fs","must begin active at t0, sorted non-touching aligned positive intervals, not coincident with sampling edge");
                previous=r.end;first=false;d.windows.push_back(r);
                ww.push_back({{"start",std::to_string(r.start)},{"end",std::to_string(r.end)}});
            }
            reset["windows_fs"]=ww;normalized["reset_windows_fs"]=ww;
        }
        out.clocks.push_back(clock);out.resets.push_back(reset);typed->domains.push_back(d);
        return normalized;
    };
    out.canonical["primary"]=row(cfg.at("primary"),true);
    for(auto& v:cfg.at("observers"))out.canonical["observers"].push_back(row(v,false));
    std::set<S> targets;
    for(auto& l:cfg.at("links")){
        fields(l,canonical?std::set<S>{"source_clock_id","target_clock_id"}:std::set<S>{"source","target"},"link");
        auto source=str(l,canonical?"source_clock_id":"source"),target=str(l,canonical?"target_clock_id":"target");
        auto by=[&](const S& key)->const Domain&{
            for(auto& d:typed->domains)if((canonical?d.clock_id:d.clock.name)==key)return d;
            bad("links","unknown declared domain");
        };
        const auto& a=by(source);const auto& b=by(target);
        if(a.clock_id!=typed->domains[0].clock_id||a.clock_id==b.clock_id||!targets.insert(b.clock_id).second)
            bad("links","only unique primary-to-passive observations supported");
        typed->links.push_back({a.clock_id,b.clock_id});
        out.canonical["links"].push_back({{"source_clock_id",a.clock_id},{"target_clock_id",b.clock_id}});
    }
    if(targets.size()!=typed->domains.size()-1)bad("links","every passive domain requires one explicit primary relation");
    if(canonical&&(out.clocks!=doc.at("clock_domains")||out.resets!=doc.at("resets")||out.canonical!=cfg))
        bad("canonical","domain/reset/observation inventory differs from exact canonical declaration");
    auto declaration=out.canonical;declaration.erase("source_id");
    std::set<S> physical;
    for(const auto& d:typed->domains){
        physical.insert(d.clock.id);physical.insert(d.reset.id);physical.insert(d.token.id);
        for(const auto& g:d.gates)physical.insert(g.id);
    }
    J port_identity=J::array();
    for(const auto& id:physical){
        const auto& p=find(doc.at("ports"),"id",id,"physical identity");
        port_identity.push_back({{"id",p.at("id")},{"name",p.at("name")},{"direction",p.at("direction")},
            {"declaration",p.at("declaration")},{"width",p.at("width")}});
    }
    // Stable references alone do not identify a physical sample: an edge,
    // reset polarity or width change can preserve the port/domain IDs.
    const J material={{"project_id",doc.at("project_id")},{"declaration",declaration},
        {"clock_domains",out.clocks},{"resets",out.resets},{"physical_ports",port_identity}};
    typed->plan_sha=sha256(material.dump());
    return out;
}
S delay(std::uint64_t fs){return std::to_string(fs)+"fs";}
S wire(const Pin& p){return "dut_if_inst."+p.name;}
S bit(char c){return S("1'b")+c;}
}
bool enabled(const J& doc){return doc.contains("extensions")&&doc.at("extensions").contains(key);}
void configure(J& doc,const J& cfg){
    auto result=build(doc,cfg,false);
    // Preserve existing stable managed source binding across reviewed edits.
    if(enabled(doc)&&doc.at("extensions").at(key).contains("source_id"))
        result.canonical["source_id"]=doc.at("extensions").at(key).at("source_id");
    doc["clock_domains"]=std::move(result.clocks);doc["resets"]=std::move(result.resets);doc["extensions"][key]=std::move(result.canonical);
}
void validate(const J& doc,V source){
    (void)source;
    if(!enabled(doc))return;
    (void)build(doc,doc.at("extensions").at(key),true);
}
std::shared_ptr<const MultiClock> decode(const J& doc){
    if(!enabled(doc))return {};
    return build(doc,doc.at("extensions").at(key),true).typed;
}
void bind(DutInfo& dut,const J& doc){
    auto plan=decode(doc);if(!plan)return;
    if(dut.clk_name!=plan->domains[0].clock.name||dut.rst_name!=plan->domains[0].reset.name||
        dut.clk_edge!=plan->domains[0].edge||dut.rst_pol!=plan->domains[0].polarity)bad("primary","elaboration binding differs");
    for(std::size_t i=1;i<plan->domains.size();++i){
        auto& d=plan->domains[i];auto owner="P07:"+d.clock_id;
        claim_auxiliary(dut,d.clock.name,owner);claim_auxiliary(dut,d.reset.name,owner);
        for(auto& g:d.gates)claim_auxiliary(dut,g.name,owner);
        claim_auxiliary(dut,d.token.name,owner);
    }
    dut.multiclock=std::move(plan);
}
J identity(const J& doc){
    if(!enabled(doc))return J::object();
    auto row=doc.at("extensions").at(key);row.erase("source_id");return row;
}
void describe(J& doc){
    if(!enabled(doc))return;
    for(auto& source:doc.at("sources"))if(source.at("path")==library)
        doc["extensions"][key]["source_id"]=source.at("id");
}
void context(Context& c,const DutInfo& dut){
    c["P07_ACTIVE"]="";c["P07_PRECISION"]="1ps";
    c["P07_CLOCKS"]="";c["P07_OBSERVERS"]="";c["P07_START"]="";c["P07_FINISH"]="";
    if(!dut.multiclock)return;
    const auto& m=*dut.multiclock;c["P07_ACTIVE"]="1";c["P07_PRECISION"]=m.precision_sv;
    std::ostringstream clock,obs,start,finish;
    clock<<"    // SVUT_P07_BEGIN: clocks\n    bit svut_p07_armed=0;\n";
    obs<<"    // SVUT_P07_BEGIN: observers\n";
    start<<"        // SVUT_P07_BEGIN: start\n";
    finish<<"        // SVUT_P07_BEGIN: finish\n        #"<<delay(m.precision)<<";\n        svut_p07_armed=0;\n";
    for(std::size_t i=0;i<m.domains.size();++i){
        const auto& d=m.domains[i];auto n=std::to_string(i),instance="svut_p07_domain_"+n;
        auto clk=i?"svut_p07_clock_"+n:d.clock.name;
        auto rst=i?"svut_p07_reset_"+n:d.reset.name;
        clock<<"    logic "<<clk<<" = "<<bit(d.edge=="posedge"?'0':'1')<<";\n";
        if(!i)clock<<"    wire "<<rst<<";\n";
        clock<<"    initial begin #"<<delay(d.phase)<<"; "<<clk<<"=~"<<clk<<"; forever #"<<delay(d.period/2)<<" "<<clk<<"=~"<<clk<<"; end\n";
        if(i){
            const auto active=d.polarity=="low"?'0':'1';
            const auto inactive=active=='0'?'1':'0';
            clock<<"    logic "<<rst<<" = "<<bit(active)<<";\n    initial begin\n";
            std::uint64_t t=0;
            for(const auto& w:d.windows){
                if(w.start){clock<<"        #"<<delay(w.start-t)<<"; "<<rst<<"="<<bit(active)<<";\n";}
                clock<<"        #"<<delay(w.end-w.start)<<"; "<<rst<<"="<<bit(inactive)<<";\n";t=w.end;
            }
            clock<<"    end\n";
            obs<<"    assign dut_if_inst."<<d.clock.name<<" = "<<clk<<";\n"
               <<"    assign dut_if_inst."<<d.reset.name<<" = "<<rst<<";\n";
        }
        obs<<"    svut_p07_observer #(.NEG_EDGE("<<(d.edge=="negedge"?1:0)<<"),.RESET_ACTIVE("<<bit(d.polarity=="low"?'0':'1')
           <<"),.GATE_WIDTH("<<d.gates.size()<<"),.TOKEN_WIDTH("<<d.token.width<<")) "<<instance
           <<" (.clk("<<clk<<"),.reset_pin("<<rst<<"),.armed(svut_p07_armed),.gates({";
        for(std::size_t j=d.gates.size();j-->0;){if(j+1!=d.gates.size())obs<<",";obs<<wire(d.gates[j]);}
        obs<<"}),.token("<<wire(d.token)<<"));\n";
        obs<<"    always @("<<instance<<".reset_revision) if("<<instance<<".reset_revision!=0) begin\n"
           <<"        dut_scb::p07_emit(\""<<d.clock.name<<"\",\"reset:"<<d.reset.name<<"\",\"p07_reset_transition\","
           <<instance<<".reset_epoch,"<<instance<<".reset_tick,"<<instance<<".reset_time_fs,1,$sformatf(\"%b\","<<instance<<".reset_value));\n    end\n";
        obs<<"    always @("<<instance<<".sample_revision) if("<<instance<<".sample_revision!=0) begin\n"
           <<"        if("<<instance<<".sample_kind==1) begin\n"
           <<"            dut_scb::p07_emit(\""<<d.clock.name<<"\",\"token:"<<d.token.name<<"\",\"p07_clocking_1step\","
           <<instance<<".sample_epoch,"<<instance<<".sample_tick,"<<instance<<".sample_time_fs,"<<d.token.width
           <<",$sformatf(\"%b\","<<instance<<".sample_token));\n        end else begin\n";
        for(std::size_t j=0;j<d.gates.size();++j){
            obs<<"            if("<<instance<<".sample_gates["<<j<<"]!==1'b0 && "<<instance<<".sample_gates["<<j<<"]!==1'b1)\n"
               <<"                dut_scb::p07_emit(\""<<d.clock.name<<"\",\"gate:"<<d.gates[j].name<<"\",\"p07_clocking_1step\","
               <<instance<<".sample_epoch,"<<instance<<".sample_tick,"<<instance<<".sample_time_fs,1,$sformatf(\"%b\","<<instance<<".sample_gates["<<j<<"]));\n";
        }
        obs<<"        end\n    end\n";
        start<<"        $display(\"[SVUT_P07_BEGIN_V1] DOMAIN="<<d.clock.name<<" PLAN="<<m.plan_sha<<"\");\n";
        finish<<"        $display(\"[SVUT_P07_END_V1] DOMAIN="<<d.clock.name<<" PLAN="<<m.plan_sha
              <<" TIME_FS=%0d SAMPLES=%0d RESETS=%0d TICKS=%0d UNKNOWN=%0d OVERFLOW=%0d\","
              <<"longint'(($realtime/1ns)*1000000.0),"<<instance<<".samples,"<<instance<<".resets,"<<instance<<".ticks_total,"
              <<instance<<".unknown_rows,"<<instance<<".overflow);\n";
    }
    start<<"        svut_p07_armed<=1;\n        // SVUT_P07_END: start\n";
    clock<<"    // SVUT_P07_END: clocks\n";obs<<"    // SVUT_P07_END: observers\n";finish<<"        // SVUT_P07_END: finish\n";
    c["P07_CLOCKS"]=clock.str();c["P07_OBSERVERS"]=obs.str();c["P07_START"]=start.str();c["P07_FINISH"]=finish.str();
}
}
