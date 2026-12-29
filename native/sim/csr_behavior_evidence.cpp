#include "sim/csr_behavior_evidence.hpp"
#include <algorithm>
#include <charconv>
#include <stdexcept>

namespace svut::csr_behavior {
namespace {
using V=std::string_view;
using J=nlohmann::json;
constexpr std::size_t max_rows=256,max_line=512;
constexpr V tag="[SVUT_S11_OP_V1] ";
bool hex_char(char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');}
bool four_char(char c){return hex_char(c)||c=='x'||c=='X'||c=='z'||c=='Z';}
bool valid_id(V s){
    return s.size()==28&&s.starts_with("p09_")&&
        std::all_of(s.begin()+4,s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});
}
bool raw_hex(V s){return !s.empty()&&s.size()<=16&&std::all_of(s.begin(),s.end(),four_char);}
bool raw_resp(V s){return !s.empty()&&s.size()<=2&&std::all_of(s.begin(),s.end(),[](char c){
    return c=='0'||c=='1'||c=='x'||c=='X'||c=='z'||c=='Z';});}
V field(V& row,V key){
    if(!row.starts_with(key))return {};
    row.remove_prefix(key.size());const auto n=row.find(' ');
    const auto got=row.substr(0,n);
    if(n==V::npos)row={};else row.remove_prefix(n+1);
    return got;
}
bool uint(V s,std::uint64_t& out){
    if(s.empty()||s.size()>20||(s.size()>1&&s.front()=='0'))return false;
    auto r=std::from_chars(s.data(),s.data()+s.size(),out);
    return r.ec==std::errc{}&&r.ptr==s.data()+s.size();
}
char lower(char c){return c>='A'&&c<='Z'?char(c-'A'+'a'):c;}
bool equal_raw(V a,V b){
    return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin(),[](char x,char y){return lower(x)==lower(y);});
}
std::size_t digits(unsigned width){return (width+3)/4;}
bool num_hex_width(V s,unsigned width,bool unknown){
    if(s.size()!=digits(width)||!raw_hex(s))return false;
    for(char c:s)if(!hex_char(c)&&!unknown)return false;
    // A partial top nibble must not carry numerical bits outside the
    // declared width. Undefined error-read X/Z may occupy that nibble.
    if(width%4&&hex_char(s.front())){
        const char c=lower(s.front());auto n=c<='9'?unsigned(c-'0'):unsigned(c-'a'+10);
        if(n>=(1u<<(width%4)))return false;
    }
    return true;
}
J row_json(const Operation& a){
    return {{"id",a.id},{"epoch",std::to_string(a.epoch)},{"phase",a.phase},
        {"ordinal",a.ordinal},{"tick",std::to_string(a.tick)},{"op",a.op},{"addr",a.addr},
        {"strobe",a.strobe},{"data",a.data},{"resp",a.resp},{"read",a.read}};
}
}
bool Evidence::feed(V input){
    if(!input.starts_with("[SVUT_S11"))return false;
    seen=true;
    auto fail=[&](const char* msg){if(!invalid)reason=msg;invalid=true;};
    if(invalid)return true;
    if(input.size()>max_line||!input.starts_with(tag)||input.back()==' '){
        fail("malformed or unsupported S11 physical operation record");return true;
    }
    if(rows.size()>=max_rows){fail("S11 physical operation record limit exceeded");return true;}
    input.remove_prefix(tag.size());
    Operation row;
    const auto id=field(input,"ID="),epoch=field(input,"EPOCH="),phase=field(input,"PHASE="),
        ordinal=field(input,"ORD="),tick=field(input,"TICK="),op=field(input,"OP="),
        addr=field(input,"ADDR="),strobe=field(input,"STROBE="),data=field(input,"DATA="),
        resp=field(input,"RESP="),read=field(input,"READ=");
    if(!input.empty()||!valid_id(id)||(op!="READ"&&op!="WRITE")||
        !uint(epoch,row.epoch)||!uint(phase,row.phase)||!uint(ordinal,row.ordinal)||!uint(tick,row.tick)||
        row.phase>=64||row.ordinal>=256||!row.tick||!raw_hex(addr)||!raw_hex(strobe)||!raw_hex(data)||!raw_resp(resp)||!raw_hex(read)){
        fail("invalid S11 physical operation fields");return true;
    }
    row.id=id;row.op=op;row.addr=addr;row.strobe=strobe;row.data=data;row.resp=resp;row.read=read;
    rows.push_back(std::move(row));
    return true;
}
J json(const Evidence& e){
    J rows=J::array();for(const auto& row:e.rows)rows.push_back(row_json(row));
    return {{"schema","svut.csr.behavior.evidence.v1"},{"seen",e.seen},{"invalid",e.invalid},{"reason",e.reason},{"operations",std::move(rows)}};
}
bool verify(const Evidence& e,const J& manifest,std::string& reason){
    reason.clear();
    auto fail=[&](std::string why){reason=std::move(why);return false;};
    if(e.invalid)return fail(e.reason.empty()?"invalid S11 evidence":e.reason);
    if(!e.seen||e.rows.empty())return fail("missing S11 accepted operation evidence");
    try{
        if(!manifest.is_object()||manifest.at("schema")!="svut.csr.behavior.manifest.v1")
            return fail("missing or unsupported frozen S11 behavior manifest");
        const auto id=manifest.at("id").get<std::string>(),protocol=manifest.at("protocol").get<std::string>();
        const auto addr_width=manifest.at("address_width").get<unsigned>(),data_width=manifest.at("data_width").get<unsigned>();
        if(!valid_id(id)||!addr_width||addr_width>64||
            (protocol=="apb4"?(data_width!=8&&data_width!=16&&data_width!=32):
             protocol!="axi4_lite"||(data_width!=32&&data_width!=64)))
            return fail("invalid frozen S11 bus declaration");
        const unsigned response_width=protocol=="apb4"?1:2;
        const auto& phases=manifest.at("phases");
        if(!phases.is_array()||phases.empty()||phases.size()>64)return fail("invalid S11 manifest phase count");
        std::size_t i=0;std::uint64_t last_tick=0,last_epoch=0;
        for(std::size_t p=0;p<phases.size();p++){
            const auto& phase=phases[p];const auto reset=phase.at("reset_before").get<bool>();
            const auto& cmds=phase.at("commands");
            if(!cmds.is_array()||cmds.empty()||cmds.size()>max_rows-i)
                return fail("invalid S11 manifest operation bound");
            std::uint64_t epoch=0;
            for(std::size_t o=0;o<cmds.size();o++,i++){
                if(i>=e.rows.size())return fail("missing S11 physical operation at phase "+std::to_string(p)+" ordinal "+std::to_string(o));
                const auto& row=e.rows[i];const auto& expected=cmds[o];
                if(row.id!=id||row.phase!=p||row.ordinal!=o||row.tick<=last_tick)
                    return fail("S11 physical operation ID/order/tick mismatch");
                if(o==0){
                    epoch=row.epoch;
                    if(p&&(reset?epoch<=last_epoch:epoch!=last_epoch))
                        return fail("S11 physical reset epoch mismatch");
                }else if(row.epoch!=epoch)return fail("S11 mixed epoch within declared phase");
                last_tick=row.tick;
                const auto op=expected.at("op").get<std::string>(),addr=expected.at("addr").get<std::string>(),
                    strobe=expected.at("strobe").get<std::string>(),data=expected.at("data").get<std::string>(),
                    resp=expected.at("resp").get<std::string>();
                if((op!="READ"&&op!="WRITE")||row.op!=op||
                    !num_hex_width(row.addr,addr_width,false)||!equal_raw(row.addr,addr)||
                    !num_hex_width(row.strobe,data_width/8,false)||!equal_raw(row.strobe,strobe)||
                    !num_hex_width(row.data,data_width,false)||!equal_raw(row.data,data)||
                    row.resp.size()!=response_width||row.resp.find_first_not_of("01")!=std::string::npos||row.resp!=resp)
                    return fail("S11 physical operation address/data/strobe/response mismatch");
                const auto& read=expected.at("read");
                if(read.is_null()){
                    // Architectural read data has no meaning on an exact
                    // matching error. Keep all raw bits; never update shadow.
                    const bool valid_error=protocol=="apb4"?resp=="1":resp=="10"||resp=="11";
                    if(op!="READ"||!valid_error||!num_hex_width(row.read,data_width,true))
                        return fail("invalid S11 undefined error-read evidence");
                }else if(!num_hex_width(row.read,data_width,false)||
                    !equal_raw(row.read,read.get<std::string>()))
                    return fail("S11 physical read/preclear value mismatch");
            }
            last_epoch=epoch;
        }
        if(i!=e.rows.size())return fail("extra S11 physical operation evidence");
        return true;
    }catch(const std::exception&){return fail("malformed frozen S11 behavior manifest");}
}
}
