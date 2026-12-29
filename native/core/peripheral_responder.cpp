#include "core/peripheral_responder.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace svut::responders {
namespace {
using J=ir::Json;using std::string;using V=std::string_view;
constexpr auto schema="svut.responders.v1";
constexpr auto key="p10_responders";
constexpr auto library="tb/peripheral/svut_responders.sv";
constexpr std::size_t max_storage_bits=8u*1024u*1024u;
[[noreturn]]void bad(V src,V field,V why){throw std::runtime_error(string(src)+":/extensions/p10_responders/"+string(field)+": "+string(why));}
bool one(V v,std::initializer_list<V> options){return std::find(options.begin(),options.end(),v)!=options.end();}
bool ident(V s){return !s.empty()&&s.size()<=128&&sv::alpha(s.front())&&std::all_of(s.begin()+1,s.end(),sv::id_char);}
string str(const J& row,const char* field,V src){
    if(!row.contains(field)||!row.at(field).is_string()||row.at(field).get_ref<const string&>().empty())bad(src,field,"expected nonempty string");
    return row.at(field).get<string>();
}
string choice(const J& row,const char* field,V src,std::initializer_list<V> allowed){
    const auto s=str(row,field,src);if(!one(s,allowed))bad(src,field,"unsupported choice");return s;
}
unsigned integer(const J& row,const char* field,unsigned lo,unsigned hi,V src){
    if(!row.contains(field)||!row.at(field).is_number_unsigned())bad(src,field,"expected unsigned integer");
    auto v=row.at(field).get<std::uint64_t>();if(v<lo||v>hi)bad(src,field,"outside supported bound");
    return static_cast<unsigned>(v);
}
bool boolean(const J& row,const char* field,bool d,V src){
    if(!row.contains(field))return d;if(!row.at(field).is_boolean())bad(src,field,"expected boolean");
    return row.at(field).get<bool>();
}
void fields(const J& row,const std::set<string>& allowed,V src){
    if(!row.is_object())bad(src,"config","expected object");
    for(auto& [name,value]:row.items()){(void)value;if(!allowed.contains(name))bad(src,name,"unsupported key");}
}
string seed64(const J& row,V src){
    auto s=str(row,"seed",src);std::uint64_t n=0;
    auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||s.size()>32)bad(src,"seed","expected exact decimal uint64 string");
    return s; // retain spelling, no JSON floating conversions
}
string bits(string s,unsigned width,bool allow_x,V src){
    if(s.size()!=width||s.find_first_not_of(allow_x?"01xXzZ":"01")!=string::npos)
        bad(src,"bits","exact declared bit width required");
    for(auto& c:s)if(c=='X'||c=='Z')c=static_cast<char>(c-'A'+'a');
    return s;
}
const J& pin(const J& doc,V value,V lookup,V src){
    for(auto& p:doc.at("ports"))if(p.at(string(lookup))==J(string(value)))return p;
    bad(src,"port","unknown physical port "+string(value));
}
unsigned width(const J& p,V dir,unsigned max,V src){
    if(p.at("direction")!=J(string(dir))||!ident(p.at("name").get<string>()))bad(src,"port","wrong direction or unsupported name");
    const auto& w=p.at("width");
    if(!one(w.at("state").get<string>(),{"RESOLVED","SYMBOLIC"})||!w.at("bits").is_number_unsigned())
        bad(src,"port","unresolved/unsupported width");
    auto n=w.at("bits").get<std::uint64_t>();if(!n||n>max)bad(src,"port","unsupported width");
    return static_cast<unsigned>(n);
}
string id_for(const J& doc,V name,V kind){
    return "p10_"+sha256(J::array({doc.at("project_id"),"P10",name,kind}).dump()).substr(0,24);
}
std::set<string> forbidden(const J& doc){
    std::set<string> used;
    for(auto k:{"clock_domains","resets"})for(auto& x:doc.at(k))
        if(x.at("port_id").is_string())used.insert(x.at("port_id").get<string>());
    // P08 canonical protocol uses stable physical port IDs. No responder
    // owns a wire already consumed by the primary protocol.
    for(auto& ch:doc.at("channels"))if(ch.contains("protocol"))
        for(auto& [k,v]:ch.at("protocol").items()){
            if(v.is_string()){
                auto s=v.get<string>();for(auto& p:doc.at("ports"))if(p.at("id")==s)used.insert(s);
            }else if(v.is_array())for(auto& a:v)if(a.is_string())
                for(auto& p:doc.at("ports"))if(p.at("id")==a)used.insert(a.get<string>());
        }
    return used;
}
struct Decoder{
    const J& doc;V src;bool canonical;std::set<string> used;
    J port(const J& row,const char* role,V dir,unsigned max,unsigned exact,Port& out){
        auto name=str(row,role,src);auto& p=pin(doc,name,canonical?"id":"name",src);
        out={p.at("name").get<string>(),width(p,dir,max,src)};
        if(exact&&out.width!=exact)bad(src,role,"physical port width mismatch");
        auto id=p.at("id").get<string>();if(!used.insert(id).second)bad(src,role,"clock/reset/primary/auxiliary port overlap");
        return id;
    }
};
string hex_word(V word,unsigned w,V src){
    if(word.size()!=(w+3)/4)bad(src,"init.file","one exact-width hexadecimal word per line");
    string s;
    for(char c:word){
        if(c=='x'||c=='X')s+="xxxx";
        else if(c=='z'||c=='Z')s+="zzzz";
        else{
            unsigned n=0;
            if(c>='0'&&c<='9')n=c-'0';
            else if(c>='a'&&c<='f')n=c-'a'+10;
            else if(c>='A'&&c<='F')n=c-'A'+10;
            else bad(src,"init.file","invalid hex word");
            for(int i=3;i>=0;--i)s+=((n>>i)&1)?'1':'0';
        }
    }
    if(s.size()>w&&s.substr(0,s.size()-w).find_first_not_of('0')!=string::npos)
        bad(src,"init.file","high bits outside data width");
    return s.substr(s.size()-w);
}
J file_image(const J& init,unsigned w,unsigned depth,V src){
    fields(init,{"mode","path","encoding"},src);
    auto path=sv::path_from_utf8(str(init,"path",src));
    auto encoding=choice(init,"encoding",src,{"bits","hex"});
    if(!std::filesystem::is_regular_file(path)||std::filesystem::file_size(path)>16u*1024u*1024u)
        bad(src,"init.file","missing regular file or exceeds cap");
    std::ifstream f(path,std::ios::binary);if(!f)bad(src,"init.file","cannot read");
    string raw((std::istreambuf_iterator<char>(f)),{});if(f.bad()||raw.size()>16u*1024u*1024u)bad(src,"init.file","read failed");
    auto words=J::array();std::istringstream in(raw);
    for(string line;std::getline(in,line);){
        auto word=sv::trim(line);
        if(word.empty())continue;
        if(words.size()>=depth)bad(src,"init.file","too many initialization words");
        words.push_back(encoding=="bits"?bits(string(word),w,true,src):hex_word(word,w,src));
    }
    if(words.size()!=depth)bad(src,"init.file","exactly depth words required");
    return {{"mode","file"},{"words",words},{"sha256",sha256(words.dump())}};
}
struct Parsed {J normalized;std::shared_ptr<PeripheralResponders> typed;};
Parsed decode(const J& doc,const J& config,bool canonical,V src){
    fields(config,{"schema","responders"},src);
    if(config.value("schema","")!=schema||!config.contains("responders")||
       !config.at("responders").is_array()||config.at("responders").empty()||config.at("responders").size()>16)
        bad(src,"responders","expected 1..16 responder declarations");
    if(doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1||
       doc.at("clock_domains")[0].value("virtual",true)||doc.at("resets")[0].value("virtual",true))
        bad(src,"clock/reset","physical single clock/reset required");
    auto& clock=doc.at("clock_domains")[0];auto& rst=doc.at("resets")[0];
    if(!one(clock.at("edge").get<string>(),{"posedge","negedge"})||!one(rst.at("polarity").get<string>(),{"low","high"}))
        bad(src,"clock/reset","explicit sampling edge and reset polarity required");
    Decoder d{doc,src,canonical,forbidden(doc)};std::set<string> names;
    auto normalized=J{{"schema",schema},{"responders",J::array()}};
    auto typed=std::make_shared<PeripheralResponders>();std::size_t memory=0;
    for(const auto& cfg:config.at("responders")){
        Peripheral p;p.name=str(cfg,"name",src);p.kind=choice(cfg,"kind",src,{"sram","req_ack","sink"});
        if(!ident(p.name)||!names.insert(p.name).second)bad(src,"name","invalid or duplicate responder name");
        p.id=id_for(doc,p.name,p.kind);p.trace=boolean(cfg,"trace",false,src);
        std::set<string> allowed={"name","kind","trace"};
        if(canonical){allowed.insert("id");allowed.insert("clock_id");allowed.insert("reset_id");allowed.insert("source_id");}
        auto row=J{{"name",p.name},{"kind",p.kind},{"trace",p.trace},{"id",p.id},
            {"clock_id",clock.at("id")},{"reset_id",rst.at("id")}};
        auto bind=[&](const char* role,V dir,unsigned max,unsigned exact){
            return d.port(cfg,role,dir,max,exact,p.pins[role]);
        };
        if(p.kind=="sram"){
            for(auto k:{"depth","address_unit","read_latency","collision","dual_write","mask_mode","init","reset","ports"})allowed.insert(k);
            fields(cfg,allowed,src);
            p.depth=integer(cfg,"depth",1,65536,src);p.address_unit=choice(cfg,"address_unit",src,{"word","byte"});
            p.latency=integer(cfg,"read_latency",0,1024,src);
            p.collision=choice(cfg,"collision",src,{"read_first","write_first","no_change","illegal"});
            if(!p.latency&&!one(p.collision,{"write_first","illegal"}))bad(src,"collision","combinational read only supports write_first/illegal");
            p.dual_write=choice(cfg,"dual_write",src,{"error","a_wins","b_wins","merge_disjoint"});
            p.mask_mode=choice(cfg,"mask_mode",src,{"word","byte","bit"});
            if(!cfg.contains("ports")||!cfg.at("ports").is_array()||cfg.at("ports").empty()||cfg.at("ports").size()>2)
                bad(src,"ports","one or two SRAM ports required");
            auto ports=J::array();unsigned aw=0,dw=0;
            for(auto& pp:cfg.at("ports")){
                fields(pp,{"address","read","write","wdata","rdata","mask"},src);
                auto& b=p.sram_ports.emplace_back();J r=J::object();
                r["address"]=d.port(pp,"address","output",64,aw,b["address"]);aw=b["address"].width;
                r["read"]=d.port(pp,"read","output",1,1,b["read"]);
                r["write"]=d.port(pp,"write","output",1,1,b["write"]);
                r["wdata"]=d.port(pp,"wdata","output",1024,dw,b["wdata"]);dw=b["wdata"].width;
                r["rdata"]=d.port(pp,"rdata","input",1024,dw,b["rdata"]);
                if((p.mask_mode=="byte"||p.address_unit=="byte")&&dw%8)bad(src,"mask/address","byte mode requires whole bytes");
                const auto mw=p.mask_mode=="byte"?dw/8:p.mask_mode=="bit"?dw:1u;
                if(pp.contains("mask"))r["mask"]=d.port(pp,"mask","output",1024,mw,b["mask"]);
                else if(p.mask_mode!="word")bad(src,"mask","explicit byte/bit mask port required");
                ports.push_back(std::move(r));
            }
            auto last=std::uint64_t(p.depth-1)*(p.address_unit=="byte"?dw/8:1u);
            if(aw<64&&last>=(std::uint64_t{1}<<aw))bad(src,"depth/address","physical address cannot represent last word");
            const auto storage=std::size_t(p.depth)*dw+std::size_t(p.latency)*dw*p.sram_ports.size();
            if(storage>max_storage_bits-memory)bad(src,"depth","aggregate storage cap exceeded");
            memory+=storage;
            if(!cfg.contains("init")||!cfg.at("init").is_object()||!cfg.contains("reset")||!cfg.at("reset").is_object())
                bad(src,"init/reset","explicit initialization and reset required");
            auto init=cfg.at("init");p.init_mode=choice(init,"mode",src,{"zero","fixed","file","uninitialized"});
            if(p.init_mode=="fixed"){
                fields(init,{"mode","bits"},src);p.init_bits=bits(str(init,"bits",src),dw,false,src);init["bits"]=p.init_bits;
            }else if(p.init_mode=="file"){
                if(!canonical)init=file_image(init,dw,p.depth,src);
                fields(init,{"mode","words","sha256"},src);
                if(!init.contains("words")||!init.at("words").is_array()||init.at("words").size()!=p.depth||
                   init.value("sha256",string{})!=sha256(init.at("words").dump()))bad(src,"init.file","invalid imported snapshot");
                for(auto& w:init.at("words")){if(!w.is_string())bad(src,"init.file","invalid word");p.init_words.push_back(bits(w.get<string>(),dw,true,src));}
            }else fields(init,{"mode"},src);
            auto reset=cfg.at("reset");fields(reset,{"memory","output_bits"},src);
            p.reset_memory=choice(reset,"memory",src,{"retain","zero","reinitialize"});
            p.reset_bits=bits(str(reset,"output_bits",src),dw,false,src);
            row.update(J{{"depth",p.depth},{"address_unit",p.address_unit},{"read_latency",p.latency},{"collision",p.collision},
                {"dual_write",p.dual_write},{"mask_mode",p.mask_mode},{"ports",ports},{"init",init},
                {"reset",{{"memory",p.reset_memory},{"output_bits",p.reset_bits}}}});
        }else if(p.kind=="req_ack"){
            for(auto k:{"req","ack","cancel","mode","latency","timeout"})allowed.insert(k);
            fields(cfg,allowed,src);
            row["req"]=bind("req","output",1,1);row["ack"]=bind("ack","input",1,1);
            if(cfg.contains("cancel"))row["cancel"]=bind("cancel","output",1,1);
            p.mode=choice(cfg,"mode",src,{"level","pulse"});p.latency=integer(cfg,"latency",1,1024,src);
            p.timeout=integer(cfg,"timeout",p.latency,1000000,src);
            row.update(J{{"mode",p.mode},{"latency",p.latency},{"timeout",p.timeout}});
        }else{
            for(auto k:{"valid","ready","payload","seed","stall_ppm","max_stall","reset_rng"})allowed.insert(k);
            fields(cfg,allowed,src);
            row["valid"]=bind("valid","output",1,1);row["ready"]=bind("ready","input",1,1);
            if(!cfg.contains("payload")||!cfg.at("payload").is_array()||cfg.at("payload").empty()||cfg.at("payload").size()>16)
                bad(src,"payload","one to sixteen payload ports required");
            J payload=J::array();unsigned total=0;
            for(auto& val:cfg.at("payload")){
                if(!val.is_string())bad(src,"payload","port reference must be string");
                auto& b=p.payload.emplace_back();J tmp={{"payload",val}};
                payload.push_back(d.port(tmp,"payload","output",1024,0,b));
                total+=b.width;if(total>4096)bad(src,"payload","total width exceeds cap");
            }
            p.seed=seed64(cfg,src);p.stall_ppm=integer(cfg,"stall_ppm",0,1000000,src);
            p.max_stall=integer(cfg,"max_stall",0,1000000,src);p.reset_rng=choice(cfg,"reset_rng",src,{"restart","retain"});
            row.update(J{{"payload",payload},{"seed",p.seed},{"stall_ppm",p.stall_ppm},{"max_stall",p.max_stall},{"reset_rng",p.reset_rng}});
        }
        if(canonical&&cfg.contains("source_id")){
            const auto sid=str(cfg,"source_id",src);bool found=false;
            for(auto& source:doc.at("sources"))if(source.at("id")==sid&&source.at("path")==library&&
                doc.at("ownership").at(sid).at("kind")=="managed")found=true;
            if(!found)bad(src,"source_id","responder library source must be managed");
            row["source_id"]=sid;
        }
        if(canonical&&cfg!=row)bad(src,"responders","noncanonical or inconsistent declaration for "+p.name);
        normalized["responders"].push_back(std::move(row));typed->values.push_back(std::move(p));
    }
    return {std::move(normalized),std::move(typed)};
}
const J* declarations(const J& doc){
    const auto& ext=doc.at("extensions");if(!ext.contains(key))return nullptr;return &ext.at(key);
}
string literal(V bits){return std::to_string(bits.size())+"'b"+string(bits);}
string pin_expr(const Port& p){return "dut_if_inst."+p.name;}
string bool_sv(bool b){return b?"1":"0";}
void add(string& text,V row){text+=string(row)+"\n";}
string params(const std::vector<std::pair<string,string>>& items){
    string out="#(";bool first=true;for(auto& [k,v]:items){if(!first)out+=", ";first=false;out+="."+k+"("+v+")";}return out+")";
}
string wires(const std::vector<std::pair<string,string>>& items){
    string out="(";bool first=true;for(auto& [k,v]:items){if(!first)out+=", ";first=false;out+="."+k+"("+v+")";}return out+");";
}
}
void configure(J& doc,const J& config){doc["extensions"][key]=decode(doc,config,false,"responders config").normalized;describe(doc);}
void validate(const J& doc,V source){if(auto* config=declarations(doc))(void)decode(doc,*config,true,source);}
void bind(DutInfo& dut,const J& doc){
    if(auto* config=declarations(doc)){
        auto parsed=decode(doc,*config,true,"svut.project.json");
        for(auto& p:parsed.typed->values){
            for(auto& pp:p.sram_ports)for(auto& [role,port]:pp){(void)role;claim_auxiliary(dut,port.name,p.id);}
            for(auto& [role,port]:p.pins){(void)role;claim_auxiliary(dut,port.name,p.id);}
            for(auto& port:p.payload)claim_auxiliary(dut,port.name,p.id);
        }
        dut.peripheral_responders=std::move(parsed.typed);
    }
}
J identity(const J& doc){if(auto* config=declarations(doc)){auto v=*config;for(auto& r:v["responders"])r.erase("source_id");return v;}return J::object();}
void describe(J& doc){
    if(!declarations(doc))return;
    for(auto& source:doc.at("sources"))if(source.at("path")==library)
        for(auto& r:doc["extensions"][key]["responders"])r["source_id"]=source.at("id");
}
void context(Context& c,const DutInfo& dut){
    if(!dut.peripheral_responders)return;
    c["P10_ACTIVE"]="1";auto& out=c["P10_INSTANTIATIONS"];std::vector<string> instances;
    for(const auto& p:dut.peripheral_responders->values){
        const auto inst="u_"+p.id;instances.push_back(inst);
        std::vector<std::pair<string,string>> par={{"ID","\""+p.id+"\""},{"NEG_EDGE",bool_sv(dut.clk_edge=="negedge")},
            {"ACTIVE_LOW",bool_sv(dut.rst_pol=="low")},{"TRACE",bool_sv(p.trace)}};
        std::vector<std::pair<string,string>> io={{"clk",dut.clk_name},{"rst",dut.rst_name}};
        string module;
        if(p.kind=="sram"){
            module="svut_p10_sram";
            const auto& a=p.sram_ports.at(0);
            const auto dw=a.at("wdata").width,aw=a.at("address").width;
            const auto mw=p.mask_mode=="bit"?dw:p.mask_mode=="byte"?dw/8:1u;
            const auto mode=p.init_mode=="uninitialized"?0:p.init_mode=="zero"?1:p.init_mode=="fixed"?2:3;
            string image="'0";if(mode==3){string data;for(auto i=p.init_words.rbegin();i!=p.init_words.rend();++i)data+=*i;image=literal(data);}
            par.insert(par.end(),{{"DW",std::to_string(dw)},{"AW",std::to_string(aw)},{"MW",std::to_string(mw)},
                {"DEPTH",std::to_string(p.depth)},{"PORTS",std::to_string(p.sram_ports.size())},{"READ_LATENCY",std::to_string(p.latency)},
                {"BYTE_ADDR",bool_sv(p.address_unit=="byte")},{"MASK_BITS",std::to_string(dw/mw)},
                {"RD_COLLISION",p.collision=="read_first"?"0":p.collision=="write_first"?"1":p.collision=="no_change"?"2":"3"},
                {"WR_COLLISION",p.dual_write=="error"?"0":p.dual_write=="a_wins"?"1":p.dual_write=="b_wins"?"2":"3"},
                {"INIT_MODE",std::to_string(mode)},{"INIT_VALUE",p.init_bits.empty()?"'0":literal(p.init_bits)},
                {"INIT_IMAGE",image},{"RESET_MEM",p.reset_memory=="retain"?"0":p.reset_memory=="zero"?"1":"2"},
                {"RESET_VALUE",literal(p.reset_bits)}});
            for(unsigned port=0;port<2;++port){
                const string prefix=port?"b_":"a_";
                if(port<p.sram_ports.size()){
                    const auto& b=p.sram_ports[port];
                    for(auto role:{"address","read","write","wdata","rdata"})io.emplace_back(prefix+role,pin_expr(b.at(role)));
                    io.emplace_back(prefix+"mask",b.contains("mask")?pin_expr(b.at("mask")):"'1");
                }else{
                    for(auto role:{"address","read","write","wdata","mask"})io.emplace_back(prefix+role,"'0");
                    io.emplace_back(prefix+"rdata","");
                }
            }
        }else if(p.kind=="req_ack"){
            module="svut_p10_req_ack";
            par.insert(par.end(),{{"PULSE",bool_sv(p.mode=="pulse")},{"LATENCY",std::to_string(p.latency)},{"TIMEOUT",std::to_string(p.timeout)}});
            for(auto role:{"req","ack"})io.emplace_back(role,pin_expr(p.pins.at(role)));
            io.emplace_back("cancel",p.pins.contains("cancel")?pin_expr(p.pins.at("cancel")):"1'b0");
        }else{
            module="svut_p10_sink";unsigned total=0;string payload="{";
            for(auto& b:p.payload){if(payload.size()>1)payload+=", ";payload+=pin_expr(b);total+=b.width;}payload+="}";
            // Keep the original exact decimal seed in IR; explicit width
            // ensures nonzero high bits are never subject to default int size.
            std::uint64_t n=0;std::from_chars(p.seed.data(),p.seed.data()+p.seed.size(),n);
            par.insert(par.end(),{{"DW",std::to_string(total)},{"SEED","64'd"+std::to_string(n)},
                {"STALL_PPM",std::to_string(p.stall_ppm)},{"MAX_STALL",std::to_string(p.max_stall)},
                {"RESTART_RNG",bool_sv(p.reset_rng=="restart")}});
            io.emplace_back("valid",pin_expr(p.pins.at("valid")));io.emplace_back("ready",pin_expr(p.pins.at("ready")));
            io.emplace_back("payload",payload);
        }
        add(out,"    "+module+" "+params(par)+" "+inst+" "+wires(io));
    }
    add(out,"    function automatic bit svut_p10_finish();");
    add(out,"        bit ok=1;");
    for(auto& inst:instances)add(out,"        ok &= "+inst+".finish();");
    add(out,"        return ok;");
    add(out,"    endfunction");
    c["P10_FINISH"]="        if (!svut_p10_finish()) pass_flag=0;\n";
}
}
