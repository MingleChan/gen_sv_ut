#include "core/csr_protocol.hpp"
#include "core/generator.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <set>
#include <iomanip>
#include <sstream>
#include <stdexcept>
namespace svut::csr {
namespace {
using J=nlohmann::json;using std::string;using V=std::string_view;
[[noreturn]] void bad(V what){throw std::invalid_argument("P09 control_plane: "+string(what));}
struct Role {const char* name;const char* dir;unsigned width;bool optional=false;};
constexpr Role apb[]={{"psel","input",1},{"penable","input",1},{"pwrite","input",1},
    {"paddr","input",0},{"pwdata","input",0},{"pstrb","input",0},{"pready","output",1},
    {"prdata","output",0},{"pslverr","output",1},{"pprot","input",3,true}};
constexpr Role axi[]={{"awvalid","input",1},{"awready","output",1},{"awaddr","input",0},
    {"wvalid","input",1},{"wready","output",1},{"wdata","input",0},{"wstrb","input",0},
    {"bvalid","output",1},{"bready","input",1},{"bresp","output",2},
    {"arvalid","input",1},{"arready","output",1},{"araddr","input",0},
    {"rvalid","output",1},{"rready","input",1},{"rdata","output",0},{"rresp","output",2},
    {"awprot","input",3,true},{"arprot","input",3,true}};
bool simple(V s){
    return !s.empty()&&s.size()<=64&&sv::alpha(s.front())&&
        std::all_of(s.begin()+1,s.end(),[](auto c){return sv::id_char(c);});
}
void keys(const J& row,std::initializer_list<const char*> required,std::initializer_list<const char*> optional={}){
    if(!row.is_object())bad("expected object");
    std::set<string> allowed;
    for(auto k:required){if(!row.contains(k))bad("missing "+string(k));allowed.insert(k);}
    for(auto k:optional)allowed.insert(k);
    for(const auto& [k,v]:row.items())if(!allowed.contains(k))bad("unknown "+k);
}
string value(const J& row,const char* key){
    if(!row.at(key).is_string())bad("expected string: "+string(key));return row.at(key).get<string>();
}
unsigned num(const J& row,const char* key,unsigned lo,unsigned hi){
    const auto& v=row.at(key);
    if(!v.is_number_unsigned()||v.get<std::uint64_t>()<lo||v.get<std::uint64_t>()>hi)bad("invalid bounded integer: "+string(key));
    return v.get<unsigned>();
}
std::uint64_t mask(unsigned width){return width==64?~std::uint64_t{}:(std::uint64_t(1)<<width)-1;}
std::uint64_t hex(const J& row,const char* key,unsigned width){
    auto text=value(row,key);
    if(!text.starts_with("0x")||text.size()<3||text.size()>18)bad("expected exact hexadecimal string: "+string(key));
    std::uint64_t n=0;const auto r=std::from_chars(text.data()+2,text.data()+text.size(),n,16);
    if(r.ec!=std::errc{}||r.ptr!=text.data()+text.size()||(n&~mask(width)))bad("hex value outside declared width: "+string(key));
    return n;
}
const J& port(const J& doc,V id){
    for(const auto& p:doc.at("ports"))if(p.at("id")==J(string(id)))return p;
    bad("unknown stable port identity "+string(id));
}
const J& named(const J& doc,V name){
    for(const auto& p:doc.at("ports"))if(p.at("name")==J(string(name)))return p;
    bad("unknown physical port "+string(name));
}
bool token(V text,V tag){
    for(auto p=text.find(tag);p!=V::npos;p=text.find(tag,p+1)){
        auto end=p+tag.size();
        if((!p||!sv::id_char(text[p-1]))&&(end==text.size()||!sv::id_char(text[end])))return true;
    }
    return false;
}
unsigned bits(const J& p,V dir,unsigned max){
    const auto name=value(p,"name"),decl=value(p,"declaration");
    const auto& w=p.at("width").at("bits");
    auto end=decl.rfind(name);
    if(p.at("direction")!=J(string(dir))||!w.is_number_unsigned()||!w.get<unsigned>()||w.get<unsigned>()>max||
       !simple(name)||end==V::npos||!sv::trim(V(decl).substr(end+name.size())).empty()||
       !(token(decl,"logic")||token(decl,"wire")||token(decl,"reg")||
         token(decl,"bit")||token(decl,"byte")||token(decl,"int")||token(decl,"shortint")||token(decl,"longint")||token(decl,"integer")))
        bad("unsupported/wrong-direction non-packed port "+name);
    return w.get<unsigned>();
}
string stable_id(const J& doc){return "p09_"+sha256(J::array({doc.at("project_id"),"control_plane","csr"}).dump()).substr(0,24);}
const J& extension(const J& doc){return doc.at("extensions").at("control_plane");}
string hex_text(std::uint64_t n,unsigned width=0){
    std::ostringstream s;s<<std::hex<<std::setfill('0')<<std::setw((width+3)/4)<<n;return s.str();
}
string raw_hex(std::uint64_t n){return "0x"+hex_text(n);}
string response_bits(unsigned v,unsigned width){
    string s(width,'0');for(unsigned i=0;i<width;i++)if(v&(1u<<i))s[width-i-1]='1';return s;
}
// The single canonical, bounded template tail is derived exclusively from
// the same validated P09 register fields that drive the runtime shadow.
// Ordinary manually-declared phases are never replaced or rewritten.
J behavior_phase(const CsrControl& out,const J& spec,const std::map<string,unsigned>& index,
                 const std::set<std::uint64_t>& addresses){
    keys(spec,{"schema","registers","illegal","data","base_phase_count"});
    if(spec.at("schema")!="svut.csr.behavior.v1")bad("S11 unsupported behavior schema");
    const auto& selected=spec.at("registers");
    const auto& invalid=spec.at("illegal");
    if(!selected.is_array()||selected.empty()||selected.size()>out.registers.size()||
        !invalid.is_array()||invalid.empty()||invalid.size()>64)
        bad("S11 bounded nonempty register and explicit illegal access lists required");
    J rows=J::array();unsigned write_no=0;
    const auto all_bits=mask(out.data_width),all_bytes=mask(out.data_width/8);
    auto add=[&](J row,bool write){
        if(rows.size()>=256)bad("S11 generated operation limit (256)");
        unsigned aw=0,w=0,stall=0;
        if(!out.apb()){
            // Exercise independent AW/W order (AW first, W first, same
            // edge) and actual B/R backpressure, never outside timeout.
            if(write){const auto d=std::min(3u,out.timeout-1);if(write_no%3==0)w=d;else if(write_no%3==1)aw=d;++write_no;}
            stall=std::min(write?2u:3u,out.timeout-1);
        }
        row["aw_delay"]=aw;row["w_delay"]=w;row["response_stall"]=stall;
        rows.push_back(std::move(row));
    };
    auto read=[&](const Register& r){add({{"op","read"},{"reg",r.name}},false);};
    auto write=[&](const Register& r,std::uint64_t data,std::uint64_t strobe){
        add({{"op","write"},{"reg",r.name},{"data",raw_hex(data)},{"strobe",raw_hex(strobe)}},true);
    };
    std::set<string> unique;
    for(const auto& name:selected){
        if(!name.is_string()||!index.contains(name.get<string>())||!unique.insert(name.get<string>()).second)
            bad("S11 duplicate or undeclared behavior register");
        const auto& r=out.registers.at(index.at(name.get<string>()));
        // No write-to-clear bit is seeded by a fake readback. RC must have
        // a declared observable nonzero reset (each RC field checked below).
        read(r);read(r);
        write(r,r.reset&r.rw_mask,all_bytes);read(r);
        for(unsigned b=0;b<out.data_width/8;b++){
            write(r,all_bits&~r.w1c_mask,std::uint64_t(1)<<b);read(r);
        }
        write(r,0,0);read(r);
        write(r,r.rw_mask|r.w1c_mask,all_bytes);read(r);
    }
    std::set<std::pair<string,std::uint64_t>> seen;
    bool saw_read=false,saw_write=false;
    for(const auto& raw:invalid){
        const auto op=value(raw,"op");const bool write_op=op=="write";
        if(!write_op&&op!="read")bad("S11 illegal operation must be read/write");
        if(write_op)keys(raw,{"op","address","response","data","strobe"});
        else keys(raw,{"op","address","response"});
        const auto address=hex(raw,"address",out.address_width),response=hex(raw,"response",out.apb()?1:2);
        if(addresses.contains(address)||!seen.emplace(op,address).second||
            (out.apb()?response!=1:response<2||response>3))
            bad("S11 illegal access must have distinct unmapped address/op and exact bus error response");
        J row={{"op",op},{"address",raw_hex(address)},{"expected_response",raw_hex(response)}};
        if(write_op){row["data"]=raw_hex(hex(raw,"data",out.data_width));row["strobe"]=raw_hex(hex(raw,"strobe",out.data_width/8));saw_write=true;}
        else saw_read=true;
        add(std::move(row),write_op);
        // Verify no mapped selected register changed after an expected bus
        // error; an illegal write that aliases state must not appear healthy.
        for(const auto& name:selected)read(out.registers.at(index.at(name.get<string>())));
    }
    if(!saw_read||!saw_write)bad("S11 explicit illegal read and write cases both required");
    return {{"reset_before",true},{"commands",rows},{"data",spec.at("data")}};
}
CsrControl parse(const J& doc,const J& cfg,J* materialized=nullptr){
    keys(cfg,{"schema","id","clock_id","reset_id","protocol","ports","timeout","effect_delay","registers","phases","models"},{"source_id","behavior_template"});
    if(cfg.at("schema")!="svut.csr.v1"||cfg.at("id")!=stable_id(doc))bad("unsupported schema or control identity");
    if(doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1||doc.at("channels").size()!=1||
       doc.at("clock_domains")[0].at("virtual")==true||doc.at("resets")[0].at("virtual")==true||
       !doc.at("channels")[0].contains("protocol"))bad("one physical domain/reset and canonical P08 data plane required");
    const auto& channel=doc.at("channels")[0];
    if(cfg.at("clock_id")!=channel.at("clock_id")||cfg.at("reset_id")!=channel.at("reset_id"))
        bad("control and data clock/reset must match");
    CsrControl out;out.id=value(cfg,"id");out.protocol=value(cfg,"protocol");
    out.behavior_template=cfg.contains("behavior_template");
    if(out.protocol!="apb4"&&out.protocol!="axi4_lite")bad("only APB4 or AXI4-Lite");
    out.timeout=num(cfg,"timeout",1,100000);out.effect_delay=num(cfg,"effect_delay",0,out.timeout);
    const auto& roles=cfg.at("ports");if(!roles.is_object())bad("port roles object required");
    std::set<string> used,known;auto bind=[&](const Role& role){
        known.insert(role.name);
        if(!roles.contains(role.name)){if(!role.optional)bad("missing role "+string(role.name));return;}
        const auto id=value(roles,role.name);auto& p=port(doc,id);
        auto width=bits(p,role.dir,64);
        if(role.width&&role.width!=width)bad("wrong protocol width: "+string(role.name));
        if(!used.insert(id).second||p.at("id")==doc.at("clock_domains")[0].at("port_id")||p.at("id")==doc.at("resets")[0].at("port_id"))
            bad("duplicate/clock/reset binding");
        for(const auto& [k,v]:channel.at("protocol").items()){
            if(v.is_string()&&v.get<string>()==id)bad("control role overlaps P08");
            if(v.is_array()&&std::find(v.begin(),v.end(),J(id))!=v.end())bad("control role overlaps P08 payload");
        }
        out.pins[role.name]=value(p,"name");out.widths[role.name]=width;
    };
    if(out.apb())for(const auto& r:apb)bind(r);else for(const auto& r:axi)bind(r);
    for(const auto& [k,v]:roles.items())if(!known.contains(k))bad("unknown protocol role "+k);
    auto width=[&](const char* key){return out.widths.at(key);};
    out.address_width=width(out.apb()?"paddr":"awaddr");
    out.data_width=width(out.apb()?"pwdata":"wdata");
    if(out.apb()){
        if((out.data_width!=8&&out.data_width!=16&&out.data_width!=32)||
           width("prdata")!=out.data_width||width("pstrb")!=out.data_width/8)bad("APB4 data/strobe width mismatch");
    }else if((out.data_width!=32&&out.data_width!=64)||width("rdata")!=out.data_width||
        width("araddr")!=out.address_width||width("wstrb")!=out.data_width/8)bad("AXI-Lite data/address/strobe width mismatch");
    if(cfg.contains("source_id")){
        bool found=false;
        for(const auto& s:doc.at("sources"))if(s.at("id")==cfg.at("source_id")&&s.at("path")=="tb/env/dut_csr_agent.sv"&&
            doc.at("ownership").at(s.at("id").get<string>()).at("kind")=="managed")found=true;
        if(!found)bad("control agent source binding stale");
    }
    const auto& regs=cfg.at("registers");
    if(!regs.is_array()||regs.empty()||regs.size()>64)bad("register count bound 1..64");
    std::set<std::uint64_t> addresses;std::map<string,unsigned> index;
    for(const auto& reg:regs){
        keys(reg,{"name","address","fields"});
        Register r;r.name=value(reg,"name");r.address=hex(reg,"address",out.address_width);
        if(!simple(r.name)||!index.emplace(r.name,unsigned(out.registers.size())).second||
           !addresses.insert(r.address).second||r.address%(out.data_width/8))bad("duplicate/unaligned register");
        const auto& fs=reg.at("fields");if(!fs.is_array()||fs.empty()||fs.size()>out.data_width)bad("invalid register field count");
        std::set<string> names;std::uint64_t covered=0;
        for(const auto& f:fs){
            keys(f,{"name","lsb","width","access","reset"});
            auto name=value(f,"name"),access=value(f,"access");
            const auto lsb=num(f,"lsb",0,out.data_width-1),w=num(f,"width",1,out.data_width-lsb);
            auto m=mask(w)<<lsb;
            if(!simple(name)||!names.insert(name).second||(covered&m))bad("duplicate/overlapping register field");
            const auto reset=hex(f,"reset",w);covered|=m;r.reset|=reset<<lsb;
            if(access=="RW")r.rw_mask|=m;
            else if(access=="W1C")r.w1c_mask|=m;
            else if(access=="RC"&&out.behavior_template){
                r.rc_mask|=m;
                const auto& selected=cfg.at("behavior_template").at("registers");
                if(std::find(selected.begin(),selected.end(),J(r.name))!=selected.end()&&!reset)
                    bad("S11 selected RC field needs observable nonzero reset; cannot automatically prime read-only RC");
            }else if(access!="RO"&&!(access=="RESERVED"&&out.behavior_template))
                bad("unsupported register access (P09 RW/RO/W1C; RC/RESERVED require explicit S11 behavior)");
        }
        out.registers.push_back(std::move(r));
    }
    std::map<string,unsigned> data_in,data_out;
    for(auto field:{"request_payload","response_payload"})for(const auto& ref:channel.at("protocol").at(field)){
        const auto& p=port(doc,ref.get<string>());const bool in=V(field)=="request_payload";
        (in?data_in:data_out).emplace(ref.get<string>(),bits(p,in?"input":"output",64));
    }
    auto phases=cfg.at("phases");
    if(!phases.is_array()||phases.empty()||phases.size()>64)bad("phase count bound 1..64");
    unsigned behavior_index=0;
    if(out.behavior_template){
        const auto& spec=cfg.at("behavior_template");keys(spec,{"schema","registers","illegal","data","base_phase_count"});
        behavior_index=num(spec,"base_phase_count",1,63);
        auto tail=behavior_phase(out,spec,index,addresses);
        if(materialized){
            if(phases.size()!=behavior_index)bad("S11 input base phase count mismatch");
            phases.push_back(tail);*materialized=std::move(tail);
        }else if(phases.size()!=behavior_index+1||phases.back()!=tail)
            bad("S11 canonical generated phase differs from shared register declaration");
    }
    size_t total_cmd=0,total_data=0;
    for(const auto& phase:phases){
        keys(phase,{"reset_before","commands","data"});
        if(!phase.at("reset_before").is_boolean())bad("reset_before must be explicit boolean");
        Phase p;p.reset_before=phase.at("reset_before").get<bool>();
        const auto& commands=phase.at("commands"),rows=phase.at("data");
        if(!commands.is_array()||commands.empty()||!rows.is_array()||rows.empty()||
           (total_cmd+=commands.size())>256||(total_data+=rows.size())>4096)bad("bounded nonempty command/data phases required");
        for(const auto& command:commands){
            const auto op=value(command,"op");
            Command c;c.write=op=="write";
            if(!c.write&&op!="read")bad("unknown CSR command");
            c.illegal=command.contains("address");
            if(c.illegal){
                if(!out.behavior_template||out.phases.size()!=behavior_index)bad("S11 illegal operation only in canonical generated template");
                if(c.write)keys(command,{"op","address","expected_response","data","strobe","aw_delay","w_delay","response_stall"});
                else keys(command,{"op","address","expected_response","aw_delay","w_delay","response_stall"});
                c.address=hex(command,"address",out.address_width);
                c.expected_response=unsigned(hex(command,"expected_response",out.apb()?1:2));
            }else{
                if(c.write)keys(command,{"op","reg","data","strobe","aw_delay","w_delay","response_stall"});
                else keys(command,{"op","reg","aw_delay","w_delay","response_stall"});
                const auto name=value(command,"reg");if(!index.contains(name))bad("command register not declared");
                c.reg=index.at(name);c.address=out.registers.at(c.reg).address;
            }
            c.aw_delay=num(command,"aw_delay",0,out.timeout-1);
            c.w_delay=num(command,"w_delay",0,out.timeout-1);c.response_stall=num(command,"response_stall",0,out.timeout-1);
            if(out.apb()&&(c.aw_delay||c.w_delay||c.response_stall))bad("independent AXI channel delays are not APB knobs");
            if(!c.write&&(c.aw_delay||c.w_delay))bad("AW/W delay is only meaningful on writes");
            if(c.write){c.data=hex(command,"data",out.data_width);c.strobe=hex(command,"strobe",out.data_width/8);}
            p.commands.push_back(c);
        }
        for(const auto& row:rows){
            if(!row.is_object()||row.size()!=data_in.size())bad("data phase requires exact P08 payload set");
            std::map<string,std::uint64_t> d;
            for(const auto& [id,w]:data_in){
                if(!row.contains(id))bad("missing data payload");
                d[value(port(doc,id),"name")]=hex(row,id.c_str(),w);
            }
            p.data.push_back(std::move(d));
        }
        out.phases.push_back(std::move(p));
    }
    const auto& models=cfg.at("models");if(!models.is_array()||models.size()!=data_out.size())bad("independent model per response payload required");
    std::set<string> computed;
    for(const auto& m:models){
        keys(m,{"output","input","register","op"});
        const auto in=value(m,"input"),output=value(m,"output"),reg=value(m,"register"),op=value(m,"op");
        if(!data_in.contains(in)||!data_out.contains(output)||data_in.at(in)!=data_out.at(output)||
           !index.contains(reg)||!computed.insert(output).second||(op!="add"&&op!="xor"))bad("unsupported or incomplete declared data RM adapter");
        out.models.push_back({value(port(doc,output),"name"),value(port(doc,in),"name"),op,index.at(reg),data_out.at(output)});
    }
    return out;
}
}
bool enabled(const J& doc){return doc.contains("extensions")&&doc.at("extensions").contains("control_plane");}
void configure(J& doc,const J& cfg){
    if(enabled(doc))bad("duplicate control plane");
    keys(cfg,{"schema","protocol","ports","timeout","effect_delay","registers","phases","models"},{"behavior_template"});
    if(!cfg.at("ports").is_object())bad("ports object required");
    if(doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1)bad("physical domain required");
    J canonical=cfg;
    canonical["id"]=stable_id(doc);canonical["clock_id"]=doc.at("clock_domains")[0].at("id");canonical["reset_id"]=doc.at("resets")[0].at("id");
    for(auto& [k,v]:canonical["ports"].items())v=named(doc,v.get<string>()).at("id");
    auto normalize_data=[&](J& data){
        if(!data.is_array())bad("data rows must be an array");
        for(auto& row:data){
            if(!row.is_object())bad("data rows must be objects");
            J stable=J::object();
            for(const auto& [k,v]:row.items())stable[named(doc,k).at("id").get<string>()]=v;
            row=std::move(stable);
        }
    };
    for(auto& phase:canonical["phases"])normalize_data(phase["data"]);
    if(canonical.contains("behavior_template")){
        auto& behavior=canonical["behavior_template"];
        keys(behavior,{"schema","registers","illegal","data"});
        normalize_data(behavior["data"]);
        behavior["base_phase_count"]=canonical["phases"].size();
    }
    for(auto& m:canonical["models"]){
        m["input"]=named(doc,value(m,"input")).at("id");m["output"]=named(doc,value(m,"output")).at("id");
    }
    if(canonical.contains("behavior_template")){
        J tail;(void)parse(doc,canonical,&tail);
        canonical["phases"].push_back(std::move(tail));
    }else (void)parse(doc,canonical);
    doc["extensions"]["control_plane"]=std::move(canonical);
}
void validate(const J& doc,V source){if(enabled(doc)){(void)source;(void)parse(doc,extension(doc));}}
void bind(DutInfo& dut,const J& doc){
    if(!enabled(doc))return;
    auto c=std::make_shared<CsrControl>(parse(doc,extension(doc)));
    for(const auto& [role,pin]:c->pins)claim_auxiliary(dut,pin,c->id);
    dut.csr_control=std::move(c);
}
J identity(const J& doc){return enabled(doc)?extension(doc):J::object();}
J behavior_manifest(const J& doc){
    if(!enabled(doc)||!extension(doc).contains("behavior_template"))return J::object();
    const auto c=parse(doc,extension(doc));
    J phases=J::array();
    std::vector<std::uint64_t> shadow;
    auto reset=[&]{shadow.clear();for(const auto& reg:c.registers)shadow.push_back(reg.reset);};
    reset();
    for(const auto& phase:c.phases){
        if(phase.reset_before)reset();
        J rows=J::array();
        for(const auto& op:phase.commands){
            J read=nullptr;
            if(op.write)read=hex_text(0,c.data_width);
            else if(!op.illegal)read=hex_text(shadow.at(op.reg),c.data_width);
            rows.push_back({{"op",op.write?"WRITE":"READ"},{"addr",hex_text(op.address,c.address_width)},
                {"strobe",hex_text(op.strobe,c.data_width/8)},{"data",hex_text(op.data,c.data_width)},
                {"resp",response_bits(op.expected_response,c.apb()?1:2)},{"read",read}});
            if(op.illegal)continue; // Expected error is never a shadow update.
            const auto& r=c.registers.at(op.reg);auto& reg=shadow.at(op.reg);
            if(op.write){
                std::uint64_t selected=0;
                for(unsigned b=0;b<c.data_width/8;b++)if(op.strobe&(std::uint64_t(1)<<b))selected|=std::uint64_t(0xff)<<(8*b);
                const auto rw=r.rw_mask&selected,w1c=r.w1c_mask&selected;
                reg=((reg&~rw)|(op.data&rw))&~(op.data&w1c);
            }else reg&=~r.rc_mask;
        }
        phases.push_back({{"reset_before",phase.reset_before},{"commands",rows}});
    }
    return {{"schema","svut.csr.behavior.manifest.v1"},{"id",c.id},{"protocol",c.protocol},
        {"address_width",c.address_width},{"data_width",c.data_width},{"phases",phases}};
}
void describe(J& doc){
    if(!enabled(doc))return;
    // The generated agent is a separate managed source; inventory binding
    // is checked by E06 rather than an ambient filesystem lookup.
    for(const auto& s:doc.at("sources"))if(s.at("path")=="tb/env/dut_csr_agent.sv"){
        doc["extensions"]["control_plane"]["source_id"]=s.at("id");return;
    }
    bad("generated control agent missing from owned source inventory");
}
}
