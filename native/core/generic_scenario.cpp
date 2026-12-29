#include "core/generic_scenario.hpp"
#include "core/scenario_events.hpp"
#include "core/auxiliary_ir.hpp"
#include "core/scenario.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "core/transaction.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <stdexcept>

namespace svut::scenarios {
namespace fs=std::filesystem;
using V=std::string_view;
using std::string;
using J=ir::Json;
using Word=scenario::Word;
namespace {
constexpr std::size_t source_limit=1<<20;
constexpr std::size_t memh_limit=(max_word_bits/4+1)*std::size_t(max_cycles);
constexpr V hex_digits="0123456789abcdef";
[[noreturn]] void bad(const string& reason){throw std::invalid_argument(reason);}
std::uint64_t decimal(V s,V field,std::uint64_t limit){
    std::uint64_t n=0;auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||n>limit)bad(string(field)+" must be unsigned decimal <= "+std::to_string(limit));
    return n;
}
string load_bytes(const fs::path& p,std::size_t limit){
    if(!fs::is_regular_file(p))bad("missing regular file: "+sv::utf8(p));
    std::ifstream f(p,std::ios::binary);if(!f)bad("cannot read "+sv::utf8(p));
    if(fs::file_size(p)>limit)bad("file too large: "+sv::utf8(p));
    string s((std::istreambuf_iterator<char>(f)),{});if(f.bad()||s.size()>limit)bad("incomplete/oversized read: "+sv::utf8(p));return s;
}
Word mask(unsigned w){return ~Word{}>>(scenario::max_width-w);}
Word value(V text,const Field& field)try{
    if(text.empty())bad("empty operand: "+field.name);
    bool neg=text.starts_with('-');if(neg){if(!field.signed_value)bad("negative value on unsigned input "+field.name);text.remove_prefix(1);}
    unsigned base=10;
    if(text.starts_with("0x")||text.starts_with("0X")){base=16;text.remove_prefix(2);}
    else if(text.starts_with("0b")||text.starts_with("0B")){base=2;text.remove_prefix(2);}
    if(!neg&&base==10&&!text.empty()&&!(text[0]>='0'&&text[0]<='9'))return scenario::pattern(field.width,text);
    if(text.empty()||text.size()>256)bad("invalid operand digits: "+field.name);
    std::array<unsigned,32> bytes{};const auto count=(field.width+7)/8;
    for(char c:text){unsigned carry;
        if(c>='0'&&c<='9')carry=c-'0';else if(c>='a'&&c<='f')carry=c-'a'+10;else if(c>='A'&&c<='F')carry=c-'A'+10;else bad("invalid operand digit: "+field.name);
        if(carry>=base)bad("digit outside operand base: "+field.name);
        for(unsigned i=0;i<count;++i){auto next=bytes[i]*base+carry;bytes[i]=next&255;carry=next>>8;}
        if(carry)bad("operand exceeds width: "+field.name);
    }
    Word n;for(unsigned i=0;i<count;++i)n|=Word(bytes[i])<<(8*i);
    if((n&~mask(field.width)).any())bad("operand exceeds width: "+field.name);
    if(field.signed_value&&(base==10||neg)&&n[field.width-1]&&(!neg||n.count()!=1))bad("signed value out of range: "+field.name);
    if(neg&&n.any()){bool first=false;for(unsigned i=0;i<field.width;++i){if(first)n.flip(i);else first=n[i];}}
    return n;
}catch(const std::invalid_argument& e){throw FieldLiteralError(e.what(),field);}
Word sample(V operand,const Field& f,unsigned i,std::mt19937_64& rng){
    if(operand=="rand"){Word n;for(unsigned bit=0;bit<f.width;bit+=64)n|=Word(rng())<<bit;return n&mask(f.width);}
    if(operand=="walk1"||operand=="walk0")return scenario::pattern(f.width,operand,i%f.width);
    return value(operand,f);
}
bool signed_decl(V decl){
    auto token=[&](V tag){auto at=decl.find(tag);while(at!=V::npos){auto end=at+tag.size();if((!at||!sv::word(decl[at-1]))&&(end==decl.size()||!sv::word(decl[end])))return true;at=decl.find(tag,at+1);}return false;};
    if(token("unsigned"))return false;if(token("signed"))return true;
    return token("byte")||token("shortint")||token("int")||token("integer")||token("longint");
}
string field_key(V name){return "pin."+string(name);}
J row_for(const Field& f,V clock){return {{"name",f.name},{"key",f.role=="data"?field_key(f.name):"control."+f.name},
    {"field_id",f.role=="data"?"port:"+f.port_id:"control:"+f.role},{"port_id",f.port_id.empty()?J(nullptr):J(f.port_id)},
    {"direction","input"},{"role",f.role},{"offset",f.offset},{"width",f.width},{"signed",f.signed_value},{"clock_id",clock}};}
string fnv_hex(std::uint64_t hash){string s(16,'0');for(unsigned i=0;i<16;++i)s[15-i]=hex_digits[(hash>>(4*i))&15];return s;}
void emit(string& out,unsigned width,const std::vector<bool>& bits,std::uint64_t& hash){
    for(unsigned nib=(width+3)/4;nib;--nib){unsigned x=0;for(unsigned b=0;b<4;++b){const auto off=(nib-1)*4+b;if(off<width&&bits[off])x|=1u<<b;}out+=hex_digits[x];}
    out+='\n';for(unsigned b=0;b<width;b+=8){unsigned x=0;for(unsigned i=0;i<8&&b+i<width;++i)if(bits[b+i])x|=1u<<i;hash^=x;hash*=1099511628211ULL;}
}
const Field* find_field(const Binding& binding,V name){
    if(name.starts_with("pin."))name.remove_prefix(4);
    for(const auto& f:binding.inputs)if(f.name==name)return &f;return nullptr;
}
bool table_control(V name){return name=="clock"||name=="reset"||name=="active"||name=="wait";}
const Field* table_field(const Binding& b,V name){return table_control(name)?nullptr:find_field(b,name);}
constexpr unsigned control_bits=19;
void put(std::vector<bool>& bits,unsigned offset,unsigned width,const Word& w){for(unsigned i=0;i<width;++i)bits[offset+i]=w[i];}
struct Statement {std::map<string,string> fields;};
Statement parse_statement(V line,const Binding& b){
    Statement p;
    while(!line.empty()){
        const auto token=line.substr(0,line.find_first_of(sv::spaces));auto eq=token.find('=');
        if(eq==V::npos||eq==0||eq+1==token.size()||token.find('=',eq+1)!=V::npos)bad("expected key=value");
        auto key=token.substr(0,eq);string canonical(key);
        if(key!="repeat"&&key!="idle"&&key!="reset"&&key!="active"&&key!="wait"){
            auto f=find_field(b,key);if(!f)bad("unknown or non-input signal: "+string(key));canonical=field_key(f->name);
        }
        if(!p.fields.emplace(canonical,string(token.substr(eq+1))).second)bad("duplicate field/mapping: "+canonical);
        line=sv::trim(line.substr(token.size()));
    }return p;
}
std::vector<string> split(V line,bool csv,unsigned row){
    std::vector<string> out;
    while(true){
        if(out.size()>=128)bad("line "+std::to_string(row)+", column 129: too many columns");
        string cell;
        if(!csv){auto n=line.find_first_of(" \t");cell=string(line.substr(0,n));line=n==V::npos?V{}:sv::trim(line.substr(n));out.push_back(cell);if(line.empty())break;continue;}
        line=sv::trim(line);if(line.starts_with('"')){
            line.remove_prefix(1);bool closed=false;while(!line.empty()){char c=line.front();line.remove_prefix(1);
                if(c=='"'){if(line.starts_with('"')){cell+='"';line.remove_prefix(1);}else{closed=true;break;}}else cell+=c;}
            if(!closed)bad("line "+std::to_string(row)+", column "+std::to_string(out.size()+1)+": unclosed quote");
            line=sv::trim(line);if(!line.empty()&&!line.starts_with(','))bad("line "+std::to_string(row)+", column "+std::to_string(out.size()+1)+": unexpected content after quote");
        }else{auto n=line.find(',');cell=string(sv::trim(line.substr(0,n)));line=n==V::npos?V{}:line.substr(n);if(cell.find('"')!=string::npos)bad("line "+std::to_string(row)+", column "+std::to_string(out.size()+1)+": unexpected quote");}
        out.push_back(cell);if(line.empty())break;line.remove_prefix(1);
    }return out;
}
}
scenario::Word literal_bits(V literal,const Field& field){return value(literal,field);}
Binding binding(const fs::path& project){
    ProjectTree tree(project);auto raw=tree.bytes(ir::filename);if(!raw)bad("reviewed canonical svut.project.json required");
    auto doc=ir::parse(*raw,ir::filename);ir::validate(doc,ir::filename);ir::check_editor_sources(tree,doc,false);
    if(doc.at("schema_minor")!=0)bad("unsupported IR minor for scenario");
    if(aux_ir::active(doc))bad("S13 replay cannot own independently configured auxiliary ports");
    if(doc.at("dut").at("compile_identity").get<string>()!=ir::compile_fingerprint(doc))bad("IR compilation identity mismatch");
    if(doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1)bad("single clock/reset domain required");
    auto clock=doc.at("clock_domains")[0],rst=doc.at("resets")[0];
    const auto cid=clock.at("id").get<string>();
    if(clock.at("edge")!="posedge"&&clock.at("edge")!="negedge")bad("unresolved clock edge");
    if(rst.at("polarity")!="low"&&rst.at("polarity")!="high")bad("unresolved reset polarity");
    Binding b;unsigned offset=0;J fields=J::array();
    for(const auto& p:doc.at("ports")){
        const auto id=p.at("id").get<string>();
        const auto& physical=p.at("width");unsigned pw=0;
        if(physical.contains("bits")&&physical["bits"].is_number_unsigned()&&physical["bits"].get<std::uint64_t>()<=UINT32_MAX)
            pw=physical["bits"].get<unsigned>();
        b.ports.push_back({id,p.at("name").get<string>(),p.at("direction").get<string>(),pw});
        if(J(id)==clock.at("port_id")||J(id)==rst.at("port_id"))continue;
        if(p.at("direction")=="inout")bad("inout replay ownership unsupported: "+p.at("name").get<string>());
        if(p.at("direction")!="input")continue;
        const auto& w=p.at("width");if((w.at("state")!="RESOLVED"&&w.at("state")!="SYMBOLIC")||!w.at("bits").is_number_unsigned())bad("unresolved input width: "+p.at("name").get<string>());
        auto n=w.at("bits").get<std::uint64_t>();if(!n||n>scenario::max_width||offset+n+control_bits>max_word_bits)bad("input/total vector width exceeds bound");
        Field f{p.at("name").get<string>(),id,"data",static_cast<unsigned>(n),offset,signed_decl(p.at("declaration").get<string>())};
        fields.push_back(row_for(f,cid));b.inputs.push_back(std::move(f));offset+=static_cast<unsigned>(n);
    }
    const auto& ext=doc.at("extensions");
    if(ext.value("legacy",J::object()).value("stim_unparsed",false))bad("cannot establish exclusive scenario ownership: opaque random stimulus");
    for(const auto& row:ext.value("managed_stimulus",J::array())){
        if(find_field(b,row.value("sig",string{})))bad("random/directed ownership conflict: "+row.value("sig",string{}));
    }
    J protocol=J::object();for(const auto& channel:doc.at("channels"))if(channel.contains("protocol")){
        if(!protocol.empty())bad("multiple elastic channels not supported by scenario v1");protocol=channel.at("protocol");
    }
    auto names=[&](V key)->J{auto it=protocol.find(string(key));if(it==protocol.end()||it->is_null())return nullptr;for(const auto& p:doc.at("ports"))if(p.at("id")==*it)return p.at("name");bad("dangling scenario protocol port "+string(key));};
    if(protocol.value("mode",string{})=="id_ordered")
        bad("existing S13/S05 replay has no approved ID-ordered ownership contract");
    J handshake={{"mode",protocol.value("mode",string("fixed_latency"))}};
    if(!protocol.empty()){
        for(auto key:{"request_valid","request_ready","response_ready","request_epoch","request_seq","flush","kill"})handshake[key]=names(key);
        J req=J::array();for(const auto& id:protocol.value("request_payload",J::array()))for(const auto& f:b.inputs)if(J(f.port_id)==id)req.push_back(f.name);
        handshake["request_payload"]=req;handshake["wait_ready"]=protocol.value("wait_ready",0u);
        auto response=names("response_valid");if(response.is_string())b.response_valid=response.get<string>();
        for(const auto* key:{"flush","kill","kill_epoch","kill_seq"}){auto k=names(key);if(k.is_string())b.cancellation_pins.push_back(k.get<string>());}
    }
    fields.push_back(row_for({"wait","","wait_limit",16,offset,false},cid));offset+=16;
    fields.push_back(row_for({"reset",rst.at("port_id").is_string()?rst.at("port_id").get<string>():string{},"reset_active",1,offset++,false},cid));
    fields.push_back(row_for({"active","","drive_slot",1,offset++,false},cid));
    fields.push_back(row_for({"marker","","row_present",1,offset++,false},cid));
    b.width=offset;
    J signature_ports=J::array(),signature_sources=J::array();
    for(const auto& port:doc.at("ports"))signature_ports.push_back({port.at("name"),port.at("direction"),port.at("declaration")});
    if(!doc.at("dut").contains("source_order"))bad("scenario requires canonical ordered RTL");
    for(const auto& source_id:doc.at("dut").at("source_order"))for(const auto& source:doc.at("sources"))
        if(source.at("id")==source_id)signature_sources.push_back(source.at("sha256"));
    const auto interface_id=sha256(J({{"module",doc.at("dut").at("module")},{"ports",signature_ports},
        {"parameters",doc.at("parameters")},{"rtl",signature_sources},{"clock",clock.at("name")},{"edge",clock.at("edge")},
        {"reset",rst.at("name")},{"polarity",rst.at("polarity")}}).dump());
    b.layout={{"schema","svut.scenario.layout.v1"},{"compiled_interface_sha256",interface_id},{"schema_minor",0u},{"project_id",doc.at("project_id")},
        {"ir_sha256",sha256(*raw)},{"compile_identity",doc.at("dut").at("compile_identity")},{"dut_module",doc.at("dut").at("module")},
        {"dut_source_id",doc.at("dut").at("source_id")},{"parameter_identity",sha256(doc.at("parameter_sets").dump())},
        {"source_inventory_sha256",sha256(doc.at("sources").dump())},{"clock",clock},{"reset",rst},
        {"word_bits",b.width},{"fields",fields},{"timing_modes",J::array({"absolute_tick","bounded_wait_ready"})},{"wait_unit","elapsed_sample_ticks_inclusive"},{"handshake",handshake},
        {"owner","scenario_exclusive"}};
    tree.verify();return b;
}
Bundle compile(const fs::path& project,V source,V seed){
    auto b=binding(project);if(source.empty()||source.size()>source_limit||source.find('\0')!=V::npos)bad("scenario must be 1..1048576 bytes without NUL");
    sv::check_utf8(source,"scenario.stim");std::mt19937_64 rng(decimal(seed,"seed",UINT64_MAX));
    Bundle result;result.source=source;result.ports=b.ports;unsigned cycles=0,tick_budget=0;bool previous_reset=false;std::uint64_t hash=14695981039346656037ULL;
    if(event_plan::selected(source)){
        auto plan=event_plan::parse(source,b);
        J cover=J::array();unsigned writtenRows=0;
        unsigned writeOrdinal=0;
        const auto control=b.width-control_bits;
        for(auto& instruction:plan.instructions){
            if(instruction.op==event_plan::Op::Cover){
                if(cover.size()>=4096)bad("event cover declaration budget exceeded");
                cover.push_back({{"stage",event_plan::name(instruction.stage)},{"ordinal",instruction.target},{"line",instruction.line},{"column",instruction.column}});
            }
            if(!instruction.writes.empty()){
                if(writtenRows>max_cycles-2)bad("event payload/mask row budget exceeded");
                instruction.index=writtenRows;
                std::vector<bool> data(b.width),selected(b.width);data.back()=selected.back()=true;
                if(instruction.op==event_plan::Op::Send){
                    data[control+17]=selected[control+17]=true;
                    const auto* valid=find_field(b,b.layout.at("handshake").at("request_valid").get<string>());
                    if(!valid)bad("request_valid absent");
                    data[valid->offset]=selected[valid->offset]=true;
                    ++writeOrdinal;
                }
                // Stable input-order PRNG so reordering key=value tokens does
                // not silently change random assignments for other ports.
                for(const auto& field:b.inputs){
                    auto w=std::find_if(instruction.writes.begin(),instruction.writes.end(),[&](const auto& x){return field.name==x.name;});
                    if(w==instruction.writes.end())continue;
                    try{put(data,field.offset,field.width,sample(w->value,field,writeOrdinal?writeOrdinal-1:0,rng));}
                    catch(const std::exception& e){bad("line "+std::to_string(instruction.line)+", column "+std::to_string(w->column)+": "+e.what());}
                    for(unsigned bit=0;bit<field.width;++bit)selected[field.offset+bit]=true;
                }
                emit(result.memh,b.width,data,hash);emit(result.memh,b.width,selected,hash);writtenRows+=2;
            }
            result.program+=event_plan::word(instruction)+'\n';
        }
        result.layout=std::move(b.layout);result.layout["schema_minor"]=1u;
        result.layout["handshake"]["response_valid"]=b.response_valid;
        result.layout["timing_modes"]=J::array({"handshake_events"});
        result.layout["wait_unit"]="elapsed_sample_ticks_inclusive";
        result.layout["vector_semantics"]="payload_and_write_masks_not_absolute_ticks";
        result.layout["total_cycles"]=writtenRows;result.layout["maximum_runtime_ticks"]=plan.budget;result.layout["seed"]=seed;
        result.layout["source_sha256"]=sha256(result.source);result.layout["memh_sha256"]=sha256(result.memh);result.layout["runtime_fnv64"]=fnv_hex(hash);
        result.layout["program"]={{"schema",event_plan::schema},{"format",event_plan::format},{"words",plan.instructions.size()},
            {"planned_sends",plan.sends},{"program_sha256",sha256(result.program)},{"runtime_fnv64",event_plan::fnv(result.program)},{"cover",cover}};
        if(plan.parallel){
            result.layout["program"]["parallel"]=true;result.layout["program"]["resources"]=J::array();
            unsigned id=0;for(const auto& [name,capacity]:plan.resources)result.layout["program"]["resources"].push_back({{"id",++id},{"name",name},{"capacity",capacity}});
        }
        result.layout["layout_sha256"]=sha256(result.layout.dump());
        if(result.layout.dump(2).size()>source_limit)bad("event layout exceeds bound");
        return result;
    }
    const auto payload=b.width-control_bits;
    auto emit_idle=[&](){std::vector<bool> bits(b.width);bits.back()=true;emit(result.memh,b.width,bits,hash);++cycles;++tick_budget;previous_reset=false;};
    for(unsigned row=1;!source.empty();++row){auto end=source.find('\n');auto raw=source.substr(0,end);source=end==V::npos?V{}:source.substr(end+1);auto line=sv::trim(raw.substr(0,raw.find('#')));if(line.empty())continue;
        try{
            if(line.size()>4096)bad("statement exceeds 4096 bytes");auto p=parse_statement(line,b);
            auto get=[&](V key,V fallback)->V{auto it=p.fields.find(string(key));return it==p.fields.end()?fallback:V(it->second);};
            auto control=[&](V key,V fallback,std::uint64_t maximum){
                try {return decimal(get(key,fallback),key,maximum);}
                catch(const std::invalid_argument& e){
                    throw FieldLiteralError(e.what(),Field{string(key),{},"control",0,0,false},0,maximum);
                }
            };
            auto repeat=control("repeat","1",max_cycles),idle=control("idle","0",max_cycles);
            bool pause=p.fields.size()==1&&p.fields.contains("idle");
            if(!repeat)throw FieldLiteralError("invalid repeat/idle statement",Field{"repeat",{},"control",0,0,false},0,max_cycles);
            if((pause&&!idle)||(p.fields.contains("repeat")&&p.fields.size()==1+p.fields.count("idle")))bad("invalid repeat/idle statement");
            auto reset=control("reset","0",1),active=control("active",reset||pause?"0":"1",1),wait=control("wait","0",65535);
            if(reset&&(active||wait))bad("reset cannot own active or wait cycle");
            if(wait&&(b.layout.at("handshake").at("mode")=="fixed_latency"||!active||reset))bad("wait needs an active elastic request");
            if(wait&&wait>b.layout.at("handshake").value("wait_ready",0u))bad("wait exceeds protocol timeout");
            const auto total=pause?idle:repeat*(1+idle);if(total>max_cycles-cycles)bad("scenario exceeds 65536 rows");
            const auto physical=pause?idle:repeat*((wait+1)+idle);
            if(physical>max_cycles-tick_budget)bad("scenario exceeds 65536 maximum runtime ticks");
            bool expanded=repeat>1||idle>0;
            for(const auto& [key,operand]:p.fields)if(key.starts_with("pin.")&&(operand=="rand"||operand=="walk1"||operand=="walk0"))expanded=true;
            result.origins.push_back({row,cycles,static_cast<unsigned>(total),expanded});
            if(pause){for(unsigned i=0;i<idle;++i)emit_idle();continue;}
            for(unsigned i=0;i<repeat;++i){if(previous_reset&&!reset&&active)bad("reset release requires one explicit inactive recovery row");std::vector<bool> bits(b.width);bits.back()=true;bits[payload+16]=reset;bits[payload+17]=active;put(bits,payload,16,Word(wait));
                for(const auto& f:b.inputs){auto data=sample(get(field_key(f.name),"0"),f,i,rng);if(reset&&data.any())bad("payload nonzero during reset: "+f.name);put(bits,f.offset,f.width,data);}
                if(wait){const auto valid=b.layout.at("handshake").at("request_valid");const auto f=valid.is_string()?find_field(b,valid.get<string>()):nullptr;if(!f||!bits[f->offset])bad("wait row must drive actual request_valid=1");}
                if(active && b.layout.at("handshake").at("mode")=="ordered_tagged"){
                    auto valid=b.layout.at("handshake").at("request_valid");auto f=valid.is_string()?find_field(b,valid.get<string>()):nullptr;
                    if(f&&bits[f->offset])for(auto tag:{"request_epoch","request_seq"}){auto actual=b.layout.at("handshake").at(tag);if(!actual.is_string()||!p.fields.contains(field_key(actual.get<string>())))bad("tagged request must explicitly supply epoch and seq");}
                }
                emit(result.memh,b.width,bits,hash);++cycles;tick_budget+=static_cast<unsigned>((wait+1));previous_reset=reset;for(unsigned j=0;j<idle;++j)emit_idle();}
        }catch(const FieldLiteralError& e){
            throw FieldLiteralError("line "+std::to_string(row)+": "+e.what(),e.field,row,e.decimalMaximum);
        }catch(const std::invalid_argument& e){bad("line "+std::to_string(row)+": "+e.what());}
    }
    if(!cycles)bad("empty scenario");result.layout=std::move(b.layout);
    result.layout["total_cycles"]=cycles;result.layout["maximum_runtime_ticks"]=tick_budget;result.layout["seed"]=seed;result.layout["source_sha256"]=sha256(result.source);
    result.layout["memh_sha256"]=sha256(result.memh);result.layout["runtime_fnv64"]=fnv_hex(hash);
    result.layout["layout_sha256"]=sha256(result.layout.dump());return result;
}
Bundle import_table(const fs::path& project,V input,bool csv,V mapping,V seed){
    auto b=binding(project);if(input.empty()||input.size()>source_limit||input.find('\0')!=V::npos)bad("invalid table size");
    std::map<string,string> mapped;std::set<string> used_columns;
    while(!mapping.empty()){auto comma=mapping.find(',');auto item=mapping.substr(0,comma);auto eq=item.find('=');if(eq==V::npos||!eq||eq+1==item.size())bad("expected --map field=column");
        auto key=item.substr(0,eq);auto field=table_field(b,key);string name=field?field_key(field->name):string(key);
        if(!field&&key!="clock"&&key!="active"&&key!="reset"&&key!="wait")bad("unknown field mapping "+string(key));
        const auto col=string(item.substr(eq+1));if(!mapped.emplace(name,col).second||!used_columns.insert(col).second)bad("duplicate field mapping");mapping=comma==V::npos?V{}:mapping.substr(comma+1);}
    std::vector<string> columns;unsigned last=0;bool any=false;string normalized;std::set<string> seen;
    for(unsigned row=1;!input.empty();++row){auto n=input.find('\n');auto line=sv::trim(input.substr(0,n));input=n==V::npos?V{}:input.substr(n+1);if(line.empty()||(!csv&&line.starts_with('#')))continue;
        auto cells=split(line,csv,row);if(columns.empty()){
            for(unsigned i=0;i<cells.size();++i){auto name=cells[i];for(const auto& [key,val]:mapped)if(val==name){name=key;break;}
                auto f=table_field(b,name);if(f)name=field_key(f->name);
                if(!f&&name!="clock"&&name!="reset"&&name!="active"&&name!="wait")bad("line "+std::to_string(row)+", column "+std::to_string(i+1)+": unknown header "+name);
                if(!seen.insert(name).second)bad("line "+std::to_string(row)+", column "+std::to_string(i+1)+": duplicate mapping");columns.push_back(name);}
            if(!seen.contains("clock"))bad("line "+std::to_string(row)+": missing clock column");
            for(const auto& f:b.inputs)if(!seen.contains(field_key(f.name)))bad("line "+std::to_string(row)+": missing input column "+f.name);continue;
        }
        if(cells.size()!=columns.size())bad("line "+std::to_string(row)+", column "+std::to_string(std::min(cells.size(),columns.size())+1)+": column count mismatch");
        string statement;unsigned tick=0;for(unsigned i=0;i<columns.size();++i)try{
            const auto& key=columns[i];const auto& val=cells[i];if(key=="clock")tick=static_cast<unsigned>(decimal(val,"clock",max_cycles-1));
            else{if(auto f=table_field(b,key))value(val,*f);else decimal(val,key,key=="wait"?65535:1);if(!statement.empty())statement+=' ';statement+=key+'='+val;}
        }catch(const std::exception& e){bad("line "+std::to_string(row)+", column "+std::to_string(i+1)+": "+e.what());}
        if(any&&tick<last)bad("line "+std::to_string(row)+": clock must strictly increase");if(tick>last)normalized+="idle="+std::to_string(tick-last)+'\n';
        normalized+=statement+'\n';last=tick+1;any=true;
    }
    if(!any)bad("empty vector table");return compile(project,normalized,seed);
}
void publish(const fs::path& dir,const Bundle& product){
    if(fs::exists(dir))bad("new bundle directory required (no overwrite)");ProjectTree tree(dir);
    tree.set(source_name,product.source);tree.set(memh_name,product.memh);if(!product.program.empty())tree.set(program_name,product.program);tree.set(layout_name,product.layout.dump(2)+"\n");tree.commit(false);
}
Bundle verify(const fs::path& project,const fs::path& dir){
    auto raw=load_bytes(dir/layout_name,source_limit);auto layout=ir::parse(raw,layout_name);
    if(layout.value("schema",string{})!="svut.scenario.layout.v1"||layout.value("schema_minor",99u)>1)bad("unsupported scenario layout version");
    auto source=load_bytes(dir/source_name,source_limit),memh=load_bytes(dir/memh_name,memh_limit);
    if(layout.value("source_sha256",string{})!=sha256(source)||layout.value("memh_sha256",string{})!=sha256(memh))bad("scenario source/MEMH digest mismatch");
    auto expected=compile(project,source,layout.at("seed").get<string>());
    if(expected.layout!=layout||expected.memh!=memh)bad("scenario layout, current IR identity or vector rows differ from compiled source");
    if(layout.at("schema_minor")==1){
        auto actual=load_bytes(dir/program_name,event_plan::program_limit);
        if(expected.program!=actual||sha256(actual)!=layout.at("program").at("program_sha256").get<string>())
            bad("event program differs from exact compiled source");
    }
    return expected;
}
int cli(const std::vector<string>& args){
    try{
        if(args.size()==4&&args[0]=="scenario"&&args[1]=="verify"){std::cout<<verify(sv::path_from_utf8(args[2]),sv::path_from_utf8(args[3])).layout.dump(2)<<'\n';return 0;}
        bool table=args[0]=="vectors";size_t first=table?2:1;
        if(table&&(args.size()<3||args[1]!="import"))bad("generic vectors supports import only");
        if(args.size()<=first)bad("scenario INPUT --project PROJECT (-o NEW_DIR | --preview) [--seed N]");
        fs::path file=sv::path_from_utf8(args[first]),project,output;string seed="1",format,mapping;bool preview=false;std::set<string> seen;
        for(size_t i=first+1;i<args.size();++i){auto key=args[i];if(!seen.insert(key).second)bad("duplicate option "+key);if(key=="--preview"){preview=true;continue;}if(++i==args.size())bad("missing argument for "+key);auto val=args[i];
            if(key=="--project")project=sv::path_from_utf8(val);else if(key=="-o")output=sv::path_from_utf8(val);else if(key=="--seed")seed=val;
            else if(table&&key=="--format")format=val;else if(table&&key=="--map")mapping=val;else bad("unknown option "+key);}
        if(project.empty()||preview==!output.empty())bad("choose --project and exactly one of --preview or -o NEW_DIR");
        auto source=load_bytes(file,source_limit);if(table&&format.empty())format=file.extension()==".csv"?"csv":"txt";
        if(table&&format!="csv"&&format!="txt")bad("format must be csv or txt");
        auto product=table?import_table(project,source,format=="csv",mapping,seed):compile(project,source,seed);
        if(preview){J previewData={{"layout",product.layout},{"memh",product.memh}};if(!product.program.empty())previewData["program"]=product.program;std::cout<<previewData.dump(2)<<'\n';}else{publish(output,product);std::cout<<product.layout.dump(2)<<'\n';}return 0;
    }catch(const std::invalid_argument& e){std::cerr<<"[ERROR] scenario: "<<e.what()<<'\n';return 2;}catch(const std::exception& e){std::cerr<<"[ERROR] scenario: "<<e.what()<<'\n';return 1;}
}
}
