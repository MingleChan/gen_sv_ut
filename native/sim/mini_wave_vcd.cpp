#include "sim/mini_wave_vcd.hpp"
#include "core/sv_text.hpp"
#include "third_party/picosha2.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <limits>

namespace svut::mini_wave::detail {
namespace {
namespace fs=std::filesystem;
using std::string;
[[noreturn]] void bad(const char* why){throw std::runtime_error(why);}
void stop(const events::Cancel& cancel){if(cancel&&cancel())bad("micro wave cancelled");}
class Tokens {
    std::ifstream input;
    std::array<char,65536> buf{};
    std::size_t at=0,end=0;
    picosha2::hash256_one_by_one hash;
    events::Cancel cancel;
    int nextChar(){
        if(at==end){
            stop(cancel);input.read(buf.data(),buf.size());auto got=input.gcount();
            if(input.bad()||(!got&&!input.eof()))bad("VCD read failed");
            if(!got)return -1;
            hash.process(buf.data(),buf.data()+got);at=0;end=static_cast<std::size_t>(got);
        }
        return static_cast<unsigned char>(buf[at++]);
    }
public:
    Tokens(const fs::path& path,events::Cancel c):input(path,std::ios::binary),cancel(std::move(c)){if(!input)bad("cannot open VCD");}
    std::optional<string> next(){
        int c;do{c=nextChar();if(c<0)return {};}while(std::isspace(c));
        string token;
        do{
            if(c==0||token.size()>=65536)bad("oversized or NUL VCD token");
            token+=static_cast<char>(c);c=nextChar();
        }while(c>=0&&!std::isspace(c));
        return token;
    }
    string require(){auto t=next();if(!t)bad("unexpected VCD EOF");return *t;}
    void skipBlock(){for(unsigned n=0;n<100000;++n)if(require()=="$end")return;bad("VCD directive too large");}
    std::vector<string> fields(){
        std::vector<string> out;
        for(unsigned n=0;n<64;++n){auto t=require();if(t=="$end")return out;out.push_back(std::move(t));}
        bad("VCD declaration too large");
    }
    string digest(){hash.finish();return picosha2::get_hash_hex_string(hash);}
};
std::uint64_t integer(std::string_view s){
    std::uint64_t out=0;auto r=std::from_chars(s.data(),s.data()+s.size(),out);
    if(s.empty()||r.ec!=std::errc{}||r.ptr!=s.data()+s.size())bad("invalid VCD integer");
    return out;
}
std::uint64_t scale(const std::vector<string>& words){
    if(words.empty()||words.size()>2)bad("invalid VCD timescale");
    string s;for(const auto& w:words)s+=w;
    auto pos=s.find_first_not_of("0123456789");
    if(pos==string::npos||pos==0)bad("invalid VCD timescale");
    auto mult=integer(std::string_view(s).substr(0,pos));if(mult!=1&&mult!=10&&mult!=100)bad("unsupported VCD timescale multiplier");
    auto unit=s.substr(pos);
    static const std::map<string,std::uint64_t> units={{"fs",1},{"ps",1000},{"ns",1000000},{"us",1000000000ull},{"ms",1000000000000ull},{"s",1000000000000000ull}};
    auto it=units.find(unit);if(it==units.end())bad("unsupported VCD time unit");return mult*it->second;
}
struct Var{string id,path,leaf;unsigned width=0;bool bitvector=false;};
struct Selected{Track track;string id;std::optional<string> value;std::uint64_t since=0;};
bool validHash(const string& s){return s.size()==64&&s.find_first_not_of("0123456789abcdef")==string::npos;}
bool vectorType(const string& s){
    return s=="wire"||s=="reg"||s=="logic"||s=="integer"||s=="parameter"||
        s=="wand"||s=="wor"||s=="tri"||s=="tri0"||s=="tri1"||s=="triand"||
        s=="trior"||s=="trireg"||s=="supply0"||s=="supply1"||s=="time";
}
}
Capture vcd(const WaveSource& source,const std::vector<SignalHint>& bindings,
            std::uint64_t lo,std::uint64_t hi,const events::Cancel& cancel){
    if(lo>hi||!validHash(source.sha256))bad("VCD requires full SHA-256 and known sampling bounds");
    auto path=sv::path_from_utf8(source.path);
    auto ext=sv::utf8(path.extension());for(auto& c:ext)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if(ext!=".vcd")bad("unsupported waveform format: only verified VCD slicing is available");
    if(!fs::is_regular_file(fs::symlink_status(path))||fs::canonical(path)!=path)bad("VCD is not an exact canonical regular file");
    if(fs::file_size(path)>16*1024*1024)bad("VCD exceeds verified 16 MiB local slice source budget");
    Capture result;result.identity=events::file_identity(source.path);
    Tokens tokens(path,cancel);std::vector<string> scopes;std::vector<Var> vars;
    std::map<string,unsigned> widths;std::set<string> paths;
    std::uint64_t unit=0;std::size_t headerBytes=0;
    for(unsigned directives=0;;directives++){
        if(directives>=30000)bad("VCD header exceeds directive budget");
        auto directive=tokens.require();
        if(directive=="$date"||directive=="$version"||directive=="$comment"){tokens.skipBlock();continue;}
        auto args=tokens.fields();
        if(directive=="$timescale"){
            if(unit)bad("duplicate VCD timescale");unit=scale(args);
        } else if(directive=="$scope"){
            if(args.size()!=2||scopes.size()>=64||args[1].size()>256)bad("invalid VCD scope");
            scopes.push_back(args[1]);
        } else if(directive=="$upscope"){
            if(!args.empty()||scopes.empty())bad("unbalanced VCD scope");scopes.pop_back();
        } else if(directive=="$var"){
            if(args.size()<4||args.size()>8||vars.size()>=8192||args[2].size()>128||args[3].size()>256)bad("VCD variable budget or syntax");
            auto w=integer(args[1]);if(!w||w>16384)bad("VCD variable width out of bound");
            string name;for(const auto& s:scopes){name+=s;name+='.';}name+=args[3];
            if(name.size()>1024||!paths.insert(name).second)bad("ambiguous duplicate VCD path");
            auto [it,fresh]=widths.emplace(args[2],static_cast<unsigned>(w));
            if(!fresh&&it->second!=w)bad("VCD alias width mismatch");
            headerBytes+=name.size()+args[2].size()+args[3].size()+128;
            if(headerBytes>4*1024*1024)bad("VCD declarations exceed 4 MiB budget");
            vars.push_back({args[2],std::move(name),args[3],static_cast<unsigned>(w),vectorType(args[0])&&w<=1024});
        } else if(directive=="$enddefinitions"){
            if(!args.empty()||!scopes.empty()||!unit)bad("incomplete VCD header");break;
        } else bad("unsupported/malformed VCD header directive");
    }
    std::vector<Selected> chosen;std::map<string,std::size_t> lookup;unsigned fixed=0,normal=0;
    auto add=[&](const Var& v,string role,bool isFixed){
        if(!v.bitvector)return;
        if(auto it=lookup.find(v.id);it!=lookup.end()){
            auto& track=chosen[it->second].track;
            if(isFixed&&!track.fixed&&fixed<max_fixed){track.fixed=true;++fixed;--normal;}
            if(!role.empty())track.role=std::move(role);
            return;
        }
        if((isFixed&&fixed>=max_fixed)||(!isFixed&&normal>=max_signals))return;
        auto pos=chosen.size();lookup.emplace(v.id,pos);
        Track track;track.name=v.leaf;track.path=v.path;track.role=std::move(role);track.kind=TrackKind::wave;
        track.fixed=isFixed;track.width=v.width;
        chosen.push_back({std::move(track),v.id,{},0});if(isFixed)++fixed;else ++normal;
    };
    auto resolve=[&](const SignalHint& hint)->const Var*{
        const Var* candidate=nullptr;
        for(const auto& v:vars)if(!hint.path.empty()?v.path==hint.path:(v.path==hint.name||v.leaf==hint.name)){
            if(candidate&&candidate->id!=v.id)return nullptr;
            if(!candidate)candidate=&v;
        }
        return candidate;
    };
    for(const auto& hint:bindings)if(hint.fixed)if(auto v=resolve(hint))add(*v,hint.role,true);
    for(const auto& hint:bindings)if(!hint.fixed)if(auto v=resolve(hint))add(*v,hint.role,false);
    for(const auto& v:vars)add(v,{},false);
    if(chosen.empty())bad("no supported VCD digital signals");
    std::size_t valueBytes=0,spans=0;
    auto close=[&](Selected& s,std::uint64_t until){
        if(!s.value||s.track.truncated||until<s.since)return;
        auto from=std::max(lo,s.since),to=std::min(hi,until);
        if(from>to||(from==to&&lo!=hi))return;
        auto cost=s.value->size()+sizeof(Span)+80;
        if(valueBytes+cost>8*1024*1024||spans>=65536||s.track.spans.size()>=4096){
            s.track.truncated=true;result.limited=true;return;
        }
        s.track.spans.push_back({from,to,*s.value});valueBytes+=cost;++spans;
    };
    auto change=[&](Selected& s,std::uint64_t at,std::optional<string> value){
        if(s.value==value)return;
        close(s,at);s.value=std::move(value);s.since=at;
    };
    std::uint64_t now=0;bool dumping=true;
    while(auto token=tokens.next()){
        auto& t=*token;if(t.empty())bad("invalid VCD token");
        if(t.front()=='#'){
            auto raw=integer(std::string_view(t).substr(1));
            if(raw>std::numeric_limits<std::uint64_t>::max()/unit)bad("VCD femtosecond time overflow");
            auto next=raw*unit;if(next<now)bad("nonmonotonic VCD timestamp");now=next;continue;
        }
        if(t=="$comment"){tokens.skipBlock();continue;}
        if(t=="$dumpoff"){dumping=false;for(auto& track:chosen)change(track,now,{});continue;}
        if(t=="$dumpon"){dumping=true;continue;}
        if(t=="$dumpvars"||t=="$dumpall"||t=="$end")continue;
        string id,value;
        auto type=static_cast<char>(std::tolower(static_cast<unsigned char>(t.front())));
        if(type=='b'){
            value=t.substr(1);id=tokens.require();
        }else if(type=='r'||type=='s'){
            id=tokens.require();if(!widths.contains(id))bad("undeclared VCD value id");continue;
        }else if(type=='0'||type=='1'||type=='x'||type=='z'){
            id=t.substr(1);value=type;
        }else bad("unsupported VCD value or directive");
        auto width=widths.find(id);
        if(width==widths.end()||value.empty()||value.size()>width->second)bad("invalid VCD signal value width/id");
        for(auto& c:value){c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));if(c!='0'&&c!='1'&&c!='x'&&c!='z')bad("invalid four-state VCD digit");}
        auto found=lookup.find(id);
        if(found==lookup.end()||!dumping||now>hi)continue;
        // Standard VCD shorthand extends leading X/Z as that known state,
        // and otherwise zero-extends vector values to their declared width.
        if(value.size()<width->second)value.insert(value.begin(),width->second-value.size(),
            value.front()=='x'||value.front()=='z'?value.front():'0');
        change(chosen[found->second],now,std::move(value));
    }
    stop(cancel);result.digest=tokens.digest();
    if(result.digest!=source.sha256||events::file_identity(source.path)!=result.identity)
        bad("VCD changed or does not match original full SHA-256");
    // Do not extend a state beyond the recorded waveform end. A later dump
    // disable also terminated all selected tracks at its actual timestamp.
    if(now<lo)bad("VCD recording ends before selected window");
    if(now<hi){result.limited=true;result.reason="VCD ends inside selected sampling window";}
    for(auto& s:chosen){
        close(s,std::min(now,hi));
        // Missing leading/middle/trailing coverage stays blank and explicitly
        // limited; no assumed constant level over a disabled or missing dump.
        auto covered=lo;
        for(const auto& span:s.track.spans){
            if(span.from_fs>covered)result.limited=true;
            covered=std::max(covered,span.to_fs);
        }
        if(covered<hi)result.limited=true;
        result.tracks.push_back(std::move(s.track));
    }
    if(result.limited&&result.reason.empty())result.reason="VCD contains uncaptured or bounded-truncated intervals";
    if(std::none_of(result.tracks.begin(),result.tracks.end(),[](const Track& t){return !t.spans.empty();}))
        bad("VCD has no captured digital state in this window");
    return result;
}
}
