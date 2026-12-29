#include "core/sva_rules.hpp"
#include "core/project.hpp"
#include "core/elastic_protocol.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <set>
#include <sstream>
#include <limits>
#include <stdexcept>

namespace svut::sva {
namespace {
using J=ir::Json; using std::string; using V=std::string_view;
const std::set<string> kinds={"RV_VALID_HOLD","DATA_STABLE","CTRL_KNOWN","DATA_KNOWN",
    "RESET_CONTROL","RESET_RELEASE","RESPONSE_BOUND","NO_SPURIOUS_RESPONSE","FIFO_LEVEL_RANGE"};
[[noreturn]] void fail(V src,V path,V detail){
    throw std::runtime_error(string(src)+":/assertions/"+string(path)+": "+string(detail));
}
bool elastic_kind(V k){return k=="RV_VALID_HOLD"||k=="DATA_STABLE"||k=="CTRL_KNOWN"||
    k=="DATA_KNOWN"||k=="RESPONSE_BOUND"||k=="NO_SPURIOUS_RESPONSE";}
bool value_kind(V k){return k=="RESET_CONTROL"||k=="RESET_RELEASE";}
bool port_kind(V k){return value_kind(k)||k=="FIFO_LEVEL_RANGE";}
string str(const J& row,const char* field,V src,V at){
    if(!row.contains(field)||!row.at(field).is_string()||row.at(field).get_ref<const string&>().empty())
        fail(src,at,string("missing or invalid ")+field);
    return row.at(field).get<string>();
}
std::uint64_t integer(const J& row,const char* field,V src,V at){
    if(!row.contains(field)||!row.at(field).is_number_unsigned())
        fail(src,at,string("expected unsigned integer ")+field);
    return row.at(field).get<std::uint64_t>();
}
const J& pin(const J& doc,const string& value,const char* field,V src,V at) {
    for(auto& p:doc.at("ports"))if(p.at(field)==value)return p;
    fail(src,at,"unknown port "+value);
}
unsigned pin_width(const J& doc,const J& p,V src,V at){
    const auto& bits=p.at("width").at("bits");
    auto name=p.at("name").get<string>();
    if(!bits.is_number_unsigned()||bits==0||bits>64||
       name.empty()||!sv::alpha(name.front())||!std::all_of(name.begin()+1,name.end(),sv::id_char)||
       p.at("direction")!="output")fail(src,at,"expected resolved simple 1..64 bit output port");
    for(auto key:{"clock_domains","resets"})for(auto& m:doc.at(key))
        if(m.at("port_id")==p.at("id"))fail(src,at,"control port cannot be an expected output");
    return bits.get<unsigned>();
}
std::uint64_t largest(unsigned n){return n==64?std::numeric_limits<std::uint64_t>::max():((std::uint64_t{1}<<n)-1);}
string rule_id(const J& doc,const string& kind,const string& port){
    return "assertion-"+sha256(J::array({doc.at("project_id"),"F10",kind,port}).dump()).substr(0,24);
}
const J& channel(const J& doc,V src,V at){
    if(!elastic::enabled(doc)||doc.at("channels").size()!=1||!doc.at("channels")[0].contains("protocol"))
        fail(src,at,"rule requires a declared P08 ready/valid channel");
    return doc.at("channels")[0];
}
void check_row(const J& doc,const J& row,V src,V at) {
    auto k=str(row,"kind",src,at);
    if(!kinds.contains(k))fail(src,at,"unknown F10 rule "+k);
    if(!row.contains("enabled")||!row.at("enabled").is_boolean())
        fail(src,at,"enabled must be boolean");
    if(row.value("opaque",true)||row.value("derived",true))
        fail(src,at,"F10 rules must be explicit managed declarations, not opaque or derived");
    std::set<string> allowed={"id","kind","enabled","managed_rule","opaque","derived","clock_id","reset_id","source_id"};
    if(elastic_kind(k))allowed.insert("channel_id");
    if(port_kind(k))allowed.insert("port_id");
    if(value_kind(k))allowed.insert("value");
    if(k=="FIFO_LEVEL_RANGE"){allowed.insert("min");allowed.insert("max");}
    if(k=="RESPONSE_BOUND")allowed.insert("max_cycles");
    for(auto& [field,value]:row.items()){(void)value;if(!allowed.contains(field))fail(src,at,"unexpected field "+field);}
    if(doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1||
       doc.at("clock_domains")[0].value("virtual",true)||doc.at("resets")[0].value("virtual",true))
        fail(src,at,"F10 needs a physical single clock and reset");
    if(row.at("clock_id")!=doc.at("clock_domains")[0].at("id")||row.at("reset_id")!=doc.at("resets")[0].at("id"))
        fail(src,at,"rule bound to different domain/reset");
    if(elastic_kind(k)){
        const auto& ch=channel(doc,src,at);
        if(row.at("channel_id")!=ch.at("id"))fail(src,at,"rule binds incorrect protocol channel");
        if(k=="RESPONSE_BOUND"&&integer(row,"max_cycles",src,at)>ch.at("protocol").at("wait_available").get<unsigned>())
            fail(src,at,"max_cycles outside bound (must not weaken P08 wait_available)");
    }
    string port;
    if(port_kind(k)){
        port=str(row,"port_id",src,at);
        auto width=pin_width(doc,pin(doc,port,"id",src,at),src,at);
        if(value_kind(k)&&integer(row,"value",src,at)>largest(width))
            fail(src,at,"reset value outside output width");
        if(k=="FIFO_LEVEL_RANGE"&&(integer(row,"min",src,at)>integer(row,"max",src,at)||
           integer(row,"max",src,at)>largest(width)))fail(src,at,"invalid FIFO level range");
    }
    if(row.at("id")!=rule_id(doc,k,port))fail(src,at,"unstable rule identity");
    const bool has_generated_source=std::any_of(doc.at("sources").begin(),doc.at("sources").end(),[](const J& s){
        return s.at("path")=="tb/sva/dut_sva.sv"&&s.at("kind")=="project_file";
    });
    if(has_generated_source&&!row.contains("source_id"))fail(src,at,"persisted F10 rule requires managed assertion source");
    if(row.contains("source_id")){
        bool matched=false;
        for(auto& s:doc.at("sources"))if(s.at("id")==row.at("source_id")&&s.at("path")=="tb/sva/dut_sva.sv"){
            if(doc.at("ownership").at(s.at("id").get<string>()).at("kind")!="managed")
                fail(src,at,"F10 source is not managed");
            matched=true;
        }
        if(!matched)fail(src,at,"invalid F10 source");
    }
}
void append(string& out,const string& line){out+=line+"\n";}
string literal(unsigned width,std::uint64_t value){return std::to_string(width)+"'d"+std::to_string(value);}
struct Check {string kind,label,app,ok;};
string join(const std::vector<string>& items,V sep) {
    string out;for(auto& s:items){if(!out.empty())out+=sep;out+=s;}return out;
}
}
bool managed(const J& row){return row.value("managed_rule","")=="F10";}
J identity(const J& doc){
    J result=J::array();
    for(auto row:doc.at("assertions"))if(managed(row)){row.erase("source_id");result.push_back(std::move(row));}
    return result;
}
void validate(const J& doc,V src){
    std::set<string> ids;size_t n=0;
    for(auto& row:doc.at("assertions")){
        auto at=std::to_string(n++);
        const auto kind=row.value("kind","");
        if(!managed(row)){
            if(kinds.contains(kind))fail(src,at,"F10 declaration must carry managed_rule=F10");
            continue;
        }
        check_row(doc,row,src,at);
        if(!ids.insert(row.at("id").get<string>()).second)fail(src,at,"duplicate rule");
    }
    if(ids.size()>256)fail(src,"/","too many F10 rules");
}
void configure(J& doc,const J& config){
    if(!config.is_object()||config.size()!=2||config.value("schema","")!="svut.sva.v1"||
       !config.contains("rules")||!config.at("rules").is_array()||config.at("rules").size()>256)
        fail("assertion config","/","expected svut.sva.v1 bounded rules array");
    J rows=J::array();for(auto r:doc.at("assertions"))if(!managed(r))rows.push_back(std::move(r));
    size_t n=0;
    for(auto& r:config.at("rules")){
        auto at=std::to_string(n++);
        if(!r.is_object())fail("assertion config",at,"expected rule object");
        auto kind=str(r,"kind","assertion config",at);
        if(!kinds.contains(kind))fail("assertion config",at,"unknown F10 rule");
        std::set<string> allowed={"kind","enabled"};
        if(port_kind(kind))allowed.insert("port");
        if(value_kind(kind))allowed.insert("value");
        if(kind=="FIFO_LEVEL_RANGE"){allowed.insert("min");allowed.insert("max");}
        if(kind=="RESPONSE_BOUND")allowed.insert("max_cycles");
        for(auto& [key,val]:r.items()){(void)val;if(!allowed.contains(key))fail("assertion config",at,"unexpected field "+key);}
        J row={{"kind",kind},{"managed_rule","F10"},{"enabled",r.at("enabled")},{"opaque",false},{"derived",false},
               {"clock_id",doc.at("clock_domains")[0].at("id")},{"reset_id",doc.at("resets")[0].at("id")}};
        string p;
        if(port_kind(kind)){
            auto name=str(r,"port","assertion config",at);p=pin(doc,name,"name","assertion config",at).at("id").get<string>();row["port_id"]=p;
        }
        if(elastic_kind(kind))row["channel_id"]=channel(doc,"assertion config",at).at("id");
        if(value_kind(kind))row["value"]=r.at("value");
        if(kind=="FIFO_LEVEL_RANGE"){row["min"]=r.value("min",J(0u));row["max"]=r.at("max");}
        if(kind=="RESPONSE_BOUND")row["max_cycles"]=r.value("max_cycles",channel(doc,"assertion config",at).at("protocol").at("wait_available"));
        row["id"]=rule_id(doc,kind,p);rows.push_back(std::move(row));
    }
    doc["assertions"]=std::move(rows);describe(doc);validate(doc,"assertion config");
}
void bind(DutInfo& dut,const J& doc){
    validate(doc,"svut.project.json");
    for(auto& row:doc.at("assertions"))if(managed(row)){
        SvaRule r;r.kind=row.at("kind").get<string>();r.enabled=row.at("enabled").get<bool>();
        if(row.contains("port_id")){
            auto& p=pin(doc,row.at("port_id").get<string>(),"id","svut.project.json",r.kind);
            r.port=p.at("name").get<string>();
            r.width=pin_width(doc,p,"svut.project.json",r.kind);
            // Irregular packed/user types aren't accepted as integer fields.
            const auto it=std::find_if(dut.ports.begin(),dut.ports.end(),[&](const PortInfo& p0){return p0.name==r.port;});
            if(it==dut.ports.end()||it->has_unpacked()||it->is_custom_type())
                fail("svut.project.json",r.kind,"asserted value port must be an integer packed output");
        }
        if(value_kind(r.kind))r.value=row.at("value").get<std::uint64_t>();
        if(r.kind=="FIFO_LEVEL_RANGE"){r.lo=row.at("min").get<std::uint64_t>();r.hi=row.at("max").get<std::uint64_t>();}
        if(r.enabled&&(r.kind=="DATA_STABLE"||r.kind=="DATA_KNOWN"||r.kind=="RV_VALID_HOLD")){
            for(const auto& name_list:{dut.elastic.request_payload,dut.elastic.response_payload})
                for(const auto& name:name_list){
                    const auto it=std::find_if(dut.ports.begin(),dut.ports.end(),[&](const PortInfo& p0){return p0.name==name;});
                    if(it==dut.ports.end()||it->has_unpacked()||it->is_custom_type())
                        fail("svut.project.json",r.kind,"F10 payload assertions need resolved packed ports");
                }
        }
        if(r.kind=="RESPONSE_BOUND")r.hi=row.at("max_cycles").get<std::uint64_t>();
        dut.sva_rules.push_back(std::move(r));
    }
}
void describe(J& doc){
    const bool active=std::any_of(doc.at("assertions").begin(),doc.at("assertions").end(),[](const J& r){
        return managed(r)&&r.value("enabled",false);});
    for(auto& source:doc.at("sources"))if(source.at("path")=="tb/sva/dut_sva.sv")
        for(auto& row:doc.at("assertions")){
            if(managed(row))row["source_id"]=source.at("id");
            else if(row.value("kind","")=="output_known"&&row.value("derived",false))
                row["activation"]=active?"UT_ENABLE_SVA_OR_F10":"UT_ENABLE_SVA";
        }
}
void context(Context& c,const DutInfo& d) {
    std::vector<const SvaRule*> enabled;
    for(auto& r:d.sva_rules)if(r.enabled)enabled.push_back(&r);
    if(enabled.empty())return;
    c["F10_ACTIVE"]="1";
    auto& declarations=c["F10_DECLARATIONS"];
    auto& package=c["F10_PACKAGE"];
    std::vector<Check> checks;
    const auto active=d.rst_pol=="low"?"1'b0":"1'b1";
    const auto released=d.rst_pol=="low"?"1'b1":"1'b0";
    const string reset_active="("+d.rst_name+" === "+active+")";
    const string running="("+d.rst_name+" === "+released+")";
    const auto tick="@("+d.clk_edge+" "+d.clk_name+")";
    const auto& ep=d.elastic;
    auto on=[&](V kind){return std::any_of(enabled.begin(),enabled.end(),[&](auto r){return r->kind==kind;});};
    auto role=[&](const char* key){return ep.ports.at(key);};
    auto tag_names=[&](bool req){
        std::vector<string> out=req?ep.request_payload:ep.response_payload;
        if(ep.tagged()){out.push_back(role(req?"request_epoch":"response_epoch"));out.push_back(role(req?"request_seq":"response_seq"));}
        return out;
    };
    auto known=[&](const std::vector<string>& pp){
        std::vector<string> expressions;
        for(auto& p:pp)expressions.push_back("!$isunknown("+p+")");
        return "("+join(expressions," && ")+")";
    };
    string req_valid,req_ready,rsp_valid,rsp_ready,cancel_rsp="1'b0",cancel_all="1'b0";
    if(ep.enabled()){
        req_valid=role("request_valid");req_ready=role("request_ready");
        rsp_valid=role("response_valid");rsp_ready=role("response_ready");
        if(ep.ports.contains("flush"))cancel_all="("+role("flush")+" === 1'b1)";
        cancel_rsp=cancel_all;
    }
    bool use_hold=on("RV_VALID_HOLD")||on("DATA_STABLE");
    if(use_hold){
        append(declarations,"    bit f10_req_held=0, f10_rsp_held=0;");
        auto req=tag_names(true),rsp=tag_names(false);
        std::vector<string> all=req;all.insert(all.end(),rsp.begin(),rsp.end());
        if(ep.tagged()&&ep.ports.contains("kill")){
            cancel_rsp="("+cancel_all+" || (("+role("kill")+" === 1'b1) && "+
               "!$isunknown("+role("kill_epoch")+") && !$isunknown("+role("kill_seq")+") && "+
               role("kill_epoch")+" === f10_previous_"+role("response_epoch")+" && "+
               role("kill_seq")+" === f10_previous_"+role("response_seq")+"))";
        }
        // Explicit previous-sample state; nonblocking writes avoid racing SVA
        // sampling on the DUT edge. No invented transaction identity.
        for(auto& name:all){
            const auto it=std::find_if(d.ports.begin(),d.ports.end(),[&](const PortInfo& p){return p.name==name;});
            if(it==d.ports.end()||it->has_unpacked()||it->is_custom_type())
                throw std::runtime_error("F10 hold state requires an explicitly bound packed port: "+name);
            // Preserve the exact resolved packed port type. $bits(input)
            // in a declaration range is mis-elaborated by Icarus 12.
            append(declarations,"    "+it->sv_var_type()+" f10_previous_"+name+";");
        }
        append(declarations,"    always "+tick+" begin");
        append(declarations,"        f10_req_held <= "+running+" && "+req_valid+" === 1'b1 && "+req_ready+" !== 1'b1;");
        append(declarations,"        f10_rsp_held <= "+running+" && "+rsp_valid+" === 1'b1 && "+rsp_ready+" !== 1'b1;");
        for(auto& name:all)append(declarations,"        f10_previous_"+name+" <= "+name+";");
        append(declarations,"    end");
    }
    if(on("RESET_RELEASE")){
        append(declarations,"    bit f10_sampled_reset=0;");
        append(declarations,"    always "+tick+" f10_sampled_reset <= "+reset_active+";");
    }
    if(on("RESPONSE_BOUND")||on("NO_SPURIOUS_RESPONSE")){
        unsigned bound=ep.wait_available;
        for(auto* r:enabled)if(r->kind=="RESPONSE_BOUND")bound=static_cast<unsigned>(r->hi);
        const auto limit=std::to_string(ep.capacity);
        const auto deadline=std::to_string(bound);
        // Fixed-size bounded independent FIFO of ACCEPTs, tracking the first
        // AVAILABLE separately from consumption. The transient capacity+1
        // entry permits full-queue accept+consume in the same sample.
        std::ostringstream t;
        t<<"    localparam int F10_CAPACITY="<<limit<<", F10_BOUND="<<deadline<<";\n"
         <<"    int unsigned f10_pending=0,f10_pending_next;\n"
         // Packed storage retains exact width/entry indexing and avoids
         // simulator-specific unpacked-array event scheduling bugs.
         <<"    logic [F10_CAPACITY:0][31:0] f10_age, f10_age_next;\n"
         <<"    bit [F10_CAPACITY:0] f10_available,f10_available_next;\n";
        if(ep.tagged())t<<"    logic [F10_CAPACITY:0][63:0] f10_epoch, f10_epoch_next,\n"
                         <<"                 f10_seq, f10_seq_next;\n";
        t<<"    logic f10_bound_ok,f10_spurious_ok,f10_bound_app,f10_spurious_app;\n"
         <<"    always_comb begin : f10_next_state\n"
         <<"        int kill_index; bit matched;\n"
         <<"        kill_index=-1; matched=0;\n"
         <<"        f10_bound_ok=1; f10_spurious_ok=1; f10_bound_app=0; f10_spurious_app=0;\n"
         <<"        f10_pending_next=f10_pending;\n"
         <<"        for (int i=0;i<=F10_CAPACITY;i++) begin\n"
         <<"            f10_age_next[i]=f10_age[i]; f10_available_next[i]=f10_available[i];\n";
        if(ep.tagged())t<<"            f10_epoch_next[i]=f10_epoch[i]; f10_seq_next[i]=f10_seq[i];\n";
        t<<"            if (i<f10_pending && !f10_available[i] && f10_age[i]<=F10_BOUND) f10_age_next[i]=f10_age[i]+1;\n"
         <<"        end\n"
         <<"        if (!"<<running<<") f10_pending_next=0;\n"
         <<"        else begin\n"
         <<"            if ("<<cancel_all<<") f10_pending_next=0;\n";
        auto shift=[&](const string& index){
            t<<"                for(int i="<<index<<"; i+1<f10_pending_next; i++) begin\n"
             <<"                    f10_age_next[i]=f10_age_next[i+1]; f10_available_next[i]=f10_available_next[i+1];\n";
            if(ep.tagged())t<<"                    f10_epoch_next[i]=f10_epoch_next[i+1]; f10_seq_next[i]=f10_seq_next[i+1];\n";
            t<<"                end\n                f10_pending_next--;\n";
        };
        if(ep.tagged()&&ep.ports.contains("kill")){
            t<<"            else if ("<<role("kill")<<" === 1'b1 && !$isunknown("<<role("kill_epoch")<<") && !$isunknown("<<role("kill_seq")<<")) begin\n"
             <<"                for(int i=0;i<f10_pending_next;i++) if (f10_epoch_next[i] === 64'("<<role("kill_epoch")<<") && f10_seq_next[i] === 64'("<<role("kill_seq")<<")) kill_index=i;\n"
             <<"                if (kill_index>=0) begin\n";
            shift("kill_index");
            t<<"                end\n            end\n";
        }
        t<<"            if ("<<req_valid<<" === 1'b1 && "<<req_ready<<" === 1'b1) begin\n"
         <<"                if (f10_pending_next>F10_CAPACITY) begin f10_bound_ok=0; f10_spurious_ok=0; end\n"
         <<"                else begin\n"
         <<"                    f10_age_next[f10_pending_next]=0; f10_available_next[f10_pending_next]=0;\n";
        if(ep.tagged())t<<"                    f10_epoch_next[f10_pending_next]=64'("<<role("request_epoch")<<"); f10_seq_next[f10_pending_next]=64'("<<role("request_seq")<<");\n";
        t<<"                    f10_pending_next++;\n                end\n            end\n"
         <<"            f10_bound_app=(f10_pending_next!=0);\n"
         <<"            if ("<<rsp_valid<<" === 1'b1) begin\n"
         <<"                f10_spurious_app=1;\n"
         <<"                matched=f10_pending_next!=0;\n";
        if(ep.tagged())t<<"                matched &= !$isunknown("<<role("response_epoch")<<") && !$isunknown("<<role("response_seq")<<")\n"
                         <<"                    && f10_epoch_next[0] === 64'("<<role("response_epoch")<<") && f10_seq_next[0] === 64'("<<role("response_seq")<<");\n";
        t<<"                if (!matched) f10_spurious_ok=0;\n"
         <<"                else begin\n"
         <<"                    if (!f10_available_next[0] && f10_age_next[0]>F10_BOUND) f10_bound_ok=0;\n"
         <<"                    f10_available_next[0]=1;\n"
         <<"                    if ("<<rsp_ready<<" === 1'b1) begin\n";
        shift("0");
        t<<"                    end\n                end\n            end\n"
         <<"            for(int i=0;i<f10_pending_next;i++) if (!f10_available_next[i] && f10_age_next[i]>F10_BOUND) f10_bound_ok=0;\n"
         <<"            if (f10_pending_next>F10_CAPACITY) begin f10_bound_ok=0; f10_spurious_ok=0; end\n"
         <<"        end\n    end\n"
         <<"    always "<<tick<<" begin\n"
         <<"        f10_pending <= f10_pending_next;\n"
         <<"        for(int i=0;i<=F10_CAPACITY;i++) begin\n"
         <<"            f10_age[i]<=f10_age_next[i]; f10_available[i]<=f10_available_next[i];\n";
        if(ep.tagged())t<<"            f10_epoch[i]<=f10_epoch_next[i]; f10_seq[i]<=f10_seq_next[i];\n";
        t<<"        end\n    end\n";
        declarations+=t.str();
    }
    for(auto* r:enabled){
        const auto& kind=r->kind;
        if(kind=="RV_VALID_HOLD"||kind=="DATA_STABLE"){
            for(bool request:{true,false}){
                string app=running+" && "+(request?"f10_req_held":"f10_rsp_held && !("+cancel_rsp+")");
                string ok;
                if(kind=="RV_VALID_HOLD")ok=(request?req_valid:rsp_valid)+" === 1'b1";
                else {
                    std::vector<string> equal;
                    for(auto& p:tag_names(request))equal.push_back("("+p+" === f10_previous_"+p+")");
                    ok=join(equal," && ");
                }
                checks.push_back({kind,request?"request":"response",app,ok});
            }
        }else if(kind=="CTRL_KNOWN"){
            std::vector<string> controls={req_valid,req_ready,rsp_valid,rsp_ready};
            for(auto k:{"flush","kill"})if(ep.ports.contains(k))controls.push_back(role(k));
            // Reset validity must not be masked by an unknown reset.
            checks.push_back({kind,"reset","1'b1","!$isunknown("+d.rst_name+")"});
            auto control_ok=known(controls);
            if(ep.tagged()&&ep.ports.contains("kill"))
                control_ok+=" && ("+role("kill")+" !== 1'b1 || "+known({role("kill_epoch"),role("kill_seq")})+")";
            checks.push_back({kind,"handshake",running,control_ok});
        }else if(kind=="DATA_KNOWN"){
            checks.push_back({kind,"request",running+" && "+req_valid+" === 1'b1",known(tag_names(true))});
            checks.push_back({kind,"response",running+" && "+rsp_valid+" === 1'b1",known(tag_names(false))});
        }else if(value_kind(kind)){
            const auto condition=kind=="RESET_CONTROL"?reset_active:running+" && f10_sampled_reset";
            checks.push_back({kind,r->port,condition,r->port+" === "+literal(r->width,r->value)});
        }else if(kind=="RESPONSE_BOUND"){
            checks.push_back({kind,"accept_to_first_available","f10_bound_app","f10_bound_ok"});
        }else if(kind=="NO_SPURIOUS_RESPONSE"){
            checks.push_back({kind,"physical_response","f10_spurious_app || !f10_spurious_ok","f10_spurious_ok"});
        }else if(kind=="FIFO_LEVEL_RANGE"){
            checks.push_back({kind,r->port,running,"!$isunknown("+r->port+") && $unsigned("+r->port+") >= "+literal(r->width,r->lo)+
                " && $unsigned("+r->port+") <= "+literal(r->width,r->hi)});
        }
    }
    // Each active property has a real action receipt (not a cover statement
    // generated log). Unknown gate/condition is fail closed. Exercise receipt
    // is independent of action receipt: vacuous samples do not count as an
    // exercised rule. A missing action prevents the formal terminal PASS.
    const auto count=std::to_string(checks.size());
    append(package,"    bit ["+count+"-1:0] svut_f10_actions='0, svut_f10_exercised='0;");
    append(package,"    function automatic void svut_f10_mark(int index,bit exercised);");
    append(package,"        svut_f10_actions[index]=1; if(exercised) svut_f10_exercised[index]=1;");
    append(package,"    endfunction");
    // Old output-X/Z and new DATA/CTRL_KNOWN can legitimately detect the
    // same physical sample. Share a single per-kind/time error source.
    append(package,"    bit svut_f10_data_reported=0, svut_f10_ctrl_reported=0;");
    append(package,"    realtime svut_f10_data_time, svut_f10_ctrl_time;");
    append(package,"    function automatic void svut_f10_report_once(string kind,string label);");
    append(package,"        if (kind==\"DATA_KNOWN\" && label==\"response\") begin");
    append(package,"            if (svut_f10_data_reported && svut_f10_data_time==$realtime) return;");
    append(package,"            svut_f10_data_reported=1; svut_f10_data_time=$realtime;");
    append(package,"        end else if (kind==\"CTRL_KNOWN\" && label==\"handshake\") begin");
    append(package,"            if (svut_f10_ctrl_reported && svut_f10_ctrl_time==$realtime) return;");
    append(package,"            svut_f10_ctrl_reported=1; svut_f10_ctrl_time=$realtime;");
    append(package,"        end");
    // Emit a canonical E01 issue line independent of simulator-specific
    // $error prefix formatting. The top-level gate owns the failing exit.
    append(package,"        g_sva_err_cnt++;");
    append(package,"        $display(\"[SVA][%s] %s\",kind,label);");
    append(package,"    endfunction");
    append(package,"    function automatic bit svut_f10_finish();");
    append(package,"        bit ok=1;");
    for(size_t i=0;i<checks.size();++i){
        const auto n=std::to_string(i);const auto& q=checks[i];
        append(package,"        if (!svut_f10_actions["+n+"]) begin");
        append(package,"            $display(\"[SVUT_SVA_V1] KIND="+q.kind+" CHECK="+q.label+" STATE=NOT_EXECUTED\"); $display(\"[SVA][F10_NOT_EXECUTED] "+q.kind+" "+q.label+"\"); ok=0;");
        append(package,"        end else if (!svut_f10_exercised["+n+"]) begin");
        append(package,"            $display(\"[SVUT_SVA_V1] KIND="+q.kind+" CHECK="+q.label+" STATE=UNREACHED\"); $display(\"[SVA][F10_UNREACHED] "+q.kind+" "+q.label+"\"); ok=0;");
        append(package,"        end else $display(\"[SVUT_SVA_V1] KIND="+q.kind+" CHECK="+q.label+" STATE=EXERCISED\");");
        const auto name="f10_p"+n;
        append(declarations,"    // F10_RULE "+q.kind+" "+q.label);
        append(declarations,"    wire "+name+"_app = ("+q.app+");");
        append(declarations,"    wire "+name+"_ok = ("+name+"_app === 1'b0) || (("+q.ok+") === 1'b1);");
        append(declarations,"    a_"+name+": assert property ("+tick+" "+name+"_ok)");
        append(declarations,"        svut_f10_mark("+n+", $sampled("+name+"_app) === 1'b1);");
        append(declarations,"    else begin");
        append(declarations,"        svut_f10_mark("+n+", 1'b1);");
        append(declarations,"        svut_f10_report_once(\""+q.kind+"\", \""+q.label+"\");");
        append(declarations,"    end");
    }
    for(auto& r:d.sva_rules)if(!r.enabled)
        append(package,"        $display(\"[SVUT_SVA_V1] KIND="+r.kind+
            (r.port.empty()?string{}:" CHECK="+r.port)+" STATE=DISABLED\");");
    append(package,"        return ok && g_sva_err_cnt==0;");
    append(package,"    endfunction");
    c["F10_FINISH_EDGE"]=d.clk_edge=="posedge"?"negedge":"posedge";
}
} // namespace svut::sva
