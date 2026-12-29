#include "core/scenario_events.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>

namespace svut::scenarios::event_plan {
using V=std::string_view;using std::string;
namespace {
[[noreturn]] void bad(unsigned line,unsigned column,const string& msg){
    throw std::invalid_argument("line "+std::to_string(line)+", column "+std::to_string(column)+": "+msg);
}
struct Token{V name,value;unsigned column;};
std::vector<Token> tokenize(V src,unsigned line){
    auto text=src.substr(0,src.find('#'));std::vector<Token> out;auto raw=text;
    while(!(text=sv::trim(text)).empty()){
        auto column=unsigned(text.data()-raw.data()+1);
        auto tok=text.substr(0,text.find_first_of(sv::spaces));
        if(tok.size()>4096||column>65535)bad(line,column,"instruction/token exceeds bound");
        auto equal=tok.find('=');Token parsed{tok,{},column};
        if(equal!=V::npos){if(equal==0||equal+1==tok.size()||tok.find('=',equal+1)!=V::npos)bad(line,column,"expected key=value");
            parsed.name=tok.substr(0,equal);parsed.value=tok.substr(equal+1);}
        out.push_back(parsed);if(out.size()>1024)bad(line,column,"too many instruction fields");
        text.remove_prefix(tok.size());
    }return out;
}
unsigned num(const Token& t,unsigned line,unsigned max){
    unsigned n=0;auto r=std::from_chars(t.value.data(),t.value.data()+t.value.size(),n);
    if(t.value.empty()||r.ec!=std::errc{}||r.ptr!=t.value.data()+t.value.size()||n>max)
        bad(line,t.column,"expected decimal "+string(t.name)+" <= "+std::to_string(max));return n;
}
Stage stage(V label){if(label=="drive")return Stage::Drive;if(label=="accept")return Stage::Accept;if(label=="complete")return Stage::Complete;return Stage::None;}
bool pin(const Binding& b,V name){return std::any_of(b.inputs.begin(),b.inputs.end(),[&](const auto& f){return f.name==name;});}
string scalar(const Binding& b,const char* key){auto it=b.layout.at("handshake").find(key);return it!=b.layout.at("handshake").end()&&it->is_string()?it->get<string>():string{};}
std::string hex(unsigned long long n,unsigned digits){
    string r(digits,'0');for(unsigned i=0;i<digits;++i)r[digits-i-1]="0123456789abcdef"[(n>>(i*4))&15];return r;
}
unsigned read(V raw){
    unsigned v=0;auto r=std::from_chars(raw.data(),raw.data()+raw.size(),v,16);
    if(r.ec!=std::errc{}||r.ptr!=raw.data()+raw.size()||
       !std::all_of(raw.begin(),raw.end(),[](char c){return(c>='0'&&c<='9')||(c>='a'&&c<='f');}))
        throw std::invalid_argument("invalid event program word");return v;
}
}
bool selected(V source){
    while(!source.empty()){
        auto end=source.find('\n');auto raw=source.substr(0,end);source=end==V::npos?V{}:source.substr(end+1);
        auto line=sv::trim(raw.substr(0,raw.find('#')));if(line.empty())continue;
        return line.starts_with("events=");
    }return false;
}
V name(Stage s){switch(s){case Stage::Drive:return "drive";case Stage::Accept:return "accept";case Stage::Complete:return "complete";default:return "none";}}
V name(Op o){switch(o){case Op::Set:return "set";case Op::Send:return "send";case Op::Await:return "await";case Op::Delay:return "delay";case Op::Override:return "override";case Op::Cover:return "cover";
case Op::Resource:return "resource";case Op::Fork:return "parallel";case Op::Lane:return "lane";case Op::Join:return "join";case Op::Acquire:return "acquire";case Op::Release:return "release";default:return "unknown";}}
namespace {
struct SourceLine { V text;unsigned line; };
std::vector<SourceLine> expandedBlock(const std::vector<SourceLine>& input,std::size_t& pos,unsigned depth,bool& hasRepeat){
    std::vector<SourceLine> result;
    while(pos<input.size()){
        const auto line=input[pos];auto t=tokenize(line.text,line.line);++pos;
        if(t[0].name=="end"&&t[0].value.empty()){
            if(!depth||t.size()!=1)bad(line.line,t[0].column,"unmatched repeat end");
            return result;
        }
        if(t[0].name=="repeat"&&t[0].value.empty()){
            hasRepeat=true;
            if(depth>=max_repeat_depth||t.size()!=2||t[1].name!="count")bad(line.line,t[0].column,"expected bounded repeat count=N; max depth 8");
            auto n=num(t[1],line.line,max_cycles);
            if(!n)bad(line.line,t[1].column,"positive repeat count required");
            auto block=expandedBlock(input,pos,depth+1,hasRepeat);
            if(block.empty()||block.size()>(max_cycles-result.size())/n)bad(line.line,t[0].column,"expanded instruction budget exceeded");
            for(unsigned i=0;i<n;++i)result.insert(result.end(),block.begin(),block.end());
        }else{
            if(result.size()>=max_cycles)bad(line.line,t[0].column,"expanded instruction budget exceeded");
            result.push_back(line);
        }
    }
    if(depth)bad(input.empty()?1:input.back().line,1,"unterminated repeat block");
    return result;
}
std::vector<SourceLine> expand(V source,bool& hasRepeat){
    std::vector<SourceLine> input;
    for(unsigned line=1;!source.empty();++line){
        auto end=source.find('\n');auto raw=source.substr(0,end);source=end==V::npos?V{}:source.substr(end+1);
        if(!sv::trim(raw.substr(0,raw.find('#'))).empty())input.push_back({raw,line});
    }
    std::size_t pos=0;return expandedBlock(input,pos,0,hasRepeat);
}
bool identifier(V s){return !s.empty()&&s.size()<=64&&std::all_of(s.begin(),s.end(),[](char c){return sv::word(c);});}
bool hasSample(const std::vector<Instruction>& instructions,unsigned begin,unsigned end){
    for(unsigned i=begin;i<end;++i)if(instructions[i].op==Op::Send||instructions[i].op==Op::Delay)return true;
    return false;
}
void checkSetTail(const std::vector<Instruction>& instructions,unsigned begin,unsigned end){
    bool laterSample=false;
    while(end>begin){
        const auto& i=instructions[--end];
        if(i.op==Op::Join){
            laterSample|=hasSample(instructions,i.target+1,end);
            end=i.target; // Skip the separately checked parallel lane bodies.
        }else if(i.op==Op::Send||i.op==Op::Delay)laterSample=true;
        if(i.op==Op::Set&&!laterSample)bad(i.line,i.column,"set has no later guaranteed physical sample; append delay ticks=1");
    }
}
}
std::string expanded_source(V source){
    bool repeat=false;std::string out;for(const auto& line:expand(source,repeat)){
        auto text=line.text;if(text.ends_with('\r'))text.remove_suffix(1);
        if(text.size()+1>(1u<<20)-out.size())throw std::invalid_argument("expanded event source exceeds 1 MiB");
        out+=text;out+='\n';
    }return out;
}
Plan parse(V source,const Binding& b){
    if(b.layout.at("handshake").at("mode")=="fixed_latency")bad(1,1,"event plan requires actual single-channel P08 handshake");
    const auto valid=scalar(b,"request_valid");
    std::set<string> request,payload,protectedPins{valid,scalar(b,"flush"),scalar(b,"kill"),scalar(b,"kill_epoch"),scalar(b,"kill_seq")};
    for(const auto& f:b.layout.at("handshake").at("request_payload"))payload.insert(f.get<string>());
    request=payload;for(const auto* key:{"request_epoch","request_seq"}){auto f=scalar(b,key);if(!f.empty())request.insert(f);}
    protectedPins.insert(request.begin(),request.end());protectedPins.insert(b.cancellation_pins.begin(),b.cancellation_pins.end());
    Plan p;bool header=false,executionSeen=false;std::set<std::tuple<Stage,unsigned,string>> overrides;
    std::set<std::pair<Stage,unsigned>> covers;
    auto expanded=expand(source,p.parallel);
    std::map<string,unsigned> resourceIds;
    std::optional<unsigned> forkAt,laneAt;
    std::set<string> laneNames;unsigned lanes=0;
    std::map<unsigned,unsigned> held;
    struct Writer{unsigned lane,line,column;};
    std::map<string,Writer> writers;
    auto closeLane=[&](unsigned end,unsigned line,unsigned col){
        if(!laneAt||*laneAt+1==end)bad(line,col,"parallel lane must contain instructions");
        for(auto [r,n]:held)if(n)bad(line,col,"resource not released by lane: "+p.resources.at(r-1).first);
        p.instructions.at(*laneAt).target=end;
        checkSetTail(p.instructions,*laneAt+1,end);
        held.clear();laneAt.reset();
    };
    auto claim=[&](const string& name,unsigned line,unsigned col){
        if(!forkAt)return;
        auto [it,ok]=writers.emplace(name,Writer{lanes-1,line,col});
        if(!ok&&it->second.lane!=lanes-1)
            bad(line,col,"concurrent physical writer "+name+" conflicts with line "+std::to_string(it->second.line)+", column "+std::to_string(it->second.column));
    };
    for(const auto& src:expanded){
        auto line=src.line;auto t=tokenize(src.text,line);
        if(!header){
            if(t.size()!=2||t[0].name!="events"||t[0].value!="1"||t[1].name!="budget")
                bad(line,t[0].column,"expected events=1 budget=N");
            p.budget=num(t[1],line,max_cycles);if(!p.budget)bad(line,t[1].column,"positive tick budget required");
            header=true;continue;
        }
        Instruction i;i.line=line;i.column=t[0].column;
        if(!t[0].value.empty())bad(line,i.column,"expected event instruction");
        auto op=t[0].name;
        auto append=[&](){if(p.instructions.size()>=max_cycles)bad(line,i.column,"instruction budget exceeded");p.instructions.push_back(i);};
        if(op=="resource"){
            p.parallel=true;
            if(executionSeen||forkAt||t.size()!=3||t[1].name!="name"||!identifier(t[1].value)||t[2].name!="capacity")
                bad(line,i.column,"resource name=ID capacity=N must precede executable steps");
            i.op=Op::Resource;i.target=num(t[2],line,65535);
            if(!i.target||p.resources.size()>=max_resources)bad(line,i.column,"positive bounded resource capacity/count required");
            i.index=unsigned(p.resources.size()+1);
            if(!resourceIds.emplace(string(t[1].value),i.index).second)bad(line,t[1].column,"duplicate resource");
            p.resources.emplace_back(string(t[1].value),i.target);append();continue;
        }
        if(op=="parallel"){
            p.parallel=true;executionSeen=true;
            if(forkAt||t.size()!=1)bad(line,i.column,"parallel groups cannot nest; expected parallel");
            i.op=Op::Fork;forkAt=unsigned(p.instructions.size());lanes=0;laneNames.clear();writers.clear();append();continue;
        }
        if(op=="lane"){
            p.parallel=true;
            if(!forkAt||t.size()!=2||t[1].name!="name"||!identifier(t[1].value)||lanes>=max_lanes)
                bad(line,i.column,"lane name=ID requires parallel group with at most 16 lanes");
            if(laneAt)closeLane(unsigned(p.instructions.size()),line,i.column);
            if(!laneNames.emplace(t[1].value).second)bad(line,t[1].column,"duplicate parallel lane name");
            i.op=Op::Lane;i.index=lanes++;laneAt=unsigned(p.instructions.size());append();continue;
        }
        if(op=="join"){
            p.parallel=true;
            if(!forkAt||!laneAt||lanes<2||t.size()!=1)bad(line,i.column,"join requires at least two nonempty parallel lanes");
            auto end=unsigned(p.instructions.size());closeLane(end,line,i.column);
            p.instructions.at(*forkAt).target=end;p.instructions.at(*forkAt).index=lanes;
            i.op=Op::Join;i.target=*forkAt;append();forkAt.reset();continue;
        }
        if(forkAt&&!laneAt)bad(line,i.column,"parallel instruction requires lane name=ID");
        executionSeen=true;
        if(op=="acquire"||op=="release"){
            p.parallel=true;
            bool acquire=op=="acquire";
            if(!laneAt||t.size()!=(acquire?4u:3u)||t[1].name!="resource"||t[2].name!="units"||
                (acquire&&t[3].name!="timeout"))bad(line,i.column,"resource acquire/release requires named parallel lane");
            auto r=resourceIds.find(string(t[1].value));if(r==resourceIds.end())bad(line,t[1].column,"unknown resource");
            i.index=r->second;i.target=num(t[2],line,p.resources.at(i.index-1).second);
            if(!i.target)bad(line,t[2].column,"resource units must be positive");
            if(acquire){
                i.op=Op::Acquire;i.bound=num(t[3],line,65535);
                if(held[i.index]>p.resources.at(i.index-1).second-i.target)bad(line,t[2].column,"resource acquisition exceeds declared capacity");
                held[i.index]+=i.target;
            }else{
                i.op=Op::Release;
                if(held[i.index]<i.target)bad(line,t[2].column,"release exceeds owned resource units");
                held[i.index]-=i.target;
            }
            append();continue;
        }
        if(op=="set")i.op=Op::Set;
        else if(op=="send"){i.op=Op::Send;++p.sends;}
        else if(op=="await")i.op=Op::Await;
        else if(op=="delay")i.op=Op::Delay;
        else if(op=="override")i.op=Op::Override;
        else if(op=="cover")i.op=Op::Cover;
        else bad(line,i.column,"unknown event instruction "+string(op));
        bool timeout=false,ticks=false;std::set<string> written;
        for(unsigned j=1;j<t.size();++j){
            const auto& k=t[j];if(k.value.empty())bad(line,k.column,"expected key=value");
            if(k.name=="timeout"&&(i.op==Op::Send||i.op==Op::Await)){
                if(timeout)bad(line,k.column,"duplicate timeout");timeout=true;
                i.bound=num(k,line,i.op==Op::Send?std::min(65535u,b.layout.at("handshake").at("wait_ready").get<unsigned>()):65535u);continue;
            }
            if(k.name=="ticks"&&i.op==Op::Delay){
                if(ticks)bad(line,k.column,"duplicate ticks");ticks=true;i.bound=num(k,line,65535);
                if(!i.bound)bad(line,k.column,"positive delay required");continue;
            }
            auto st=stage(k.name);
            if(st!=Stage::None&&(i.op==Op::Await||i.op==Op::Override||i.op==Op::Cover)){
                if(i.stage!=Stage::None)bad(line,k.column,"one event stage required");
                i.stage=st;i.target=num(k,line,max_cycles);if(!i.target)bad(line,k.column,"event ordinal is one-based");
                if(i.op==Op::Override&&st==Stage::Complete)bad(line,k.column,"cannot overwrite a physically completed transaction");
                continue;
            }
            if(!k.name.starts_with("pin.")||
                (i.op!=Op::Set&&i.op!=Op::Send&&i.op!=Op::Override))
                bad(line,k.column,"unknown instruction operand "+string(k.name));
            auto field=string(k.name.substr(4));
            if(!pin(b,field))bad(line,k.column,"unknown or non-input signal "+field);
            if(!written.insert(field).second)bad(line,k.column,"duplicate pin "+field);
            if(i.op==Op::Send&&!request.contains(field))bad(line,k.column,"send owns only request payload/tag; request_valid is automatic");
            if(i.op==Op::Set&&protectedPins.contains(field))bad(line,k.column,"set cannot own request or cancellation control "+field);
            if(i.op==Op::Override&&!payload.contains(field))bad(line,k.column,"override owns only request payload, never tags/valid");
            i.writes.push_back({std::move(field),string(k.value),k.column});
        }
        if(i.op==Op::Send&&(!timeout||written!=request))bad(line,i.column,"send must declare timeout and every request payload/tag exactly once");
        if(i.op==Op::Set&&i.writes.empty())bad(line,i.column,"set requires input pin");
        if(i.op==Op::Await&&(!timeout||i.stage==Stage::None))bad(line,i.column,"await needs event ordinal and timeout");
        if(i.op==Op::Delay&&!ticks)bad(line,i.column,"delay requires ticks");
        if(i.op==Op::Override){
            if(forkAt)bad(line,i.column,"override declarations must be outside parallel lanes");
            if(i.stage==Stage::None||i.writes.empty())bad(line,i.column,"override needs event ordinal and payload");
            for(const auto& w:i.writes)
                if(!overrides.emplace(i.stage,i.target,w.name).second||
                   overrides.contains({i.stage==Stage::Drive?Stage::Accept:Stage::Drive,i.target,w.name}))
                    bad(line,w.column,"conflicting drive/accept override");
        }
        if(i.op==Op::Cover&&(forkAt||i.stage==Stage::None||!covers.emplace(i.stage,i.target).second))bad(line,i.column,"one unique global cover event ordinal required");
        if(i.op==Op::Set||i.op==Op::Send)for(const auto& w:i.writes)claim(w.name,line,w.column);
        if(i.op==Op::Send)claim(valid,line,i.column);
        append();
    }
    if(forkAt)bad(p.instructions.at(*forkAt).line,p.instructions.at(*forkAt).column,"parallel group missing join");
    if(!header||!p.sends)bad(1,1,"event plan needs a physical send");
    checkSetTail(p.instructions,0,unsigned(p.instructions.size()));
    for(const auto& i:p.instructions)if(i.op==Op::Override&&i.target>p.sends)
        bad(i.line,i.column,"override references unreachable send ordinal");
    return p;
}
string word(const Instruction& i){
    return hex(unsigned(i.op),2)+hex(unsigned(i.stage),2)+hex(i.bound,4)+hex(i.index,4)+hex(i.target,8)+hex(i.line,8)+hex(i.column,4);
}
Instruction decode(V s){
    if(s.size()!=word_digits)throw std::invalid_argument("event program word width mismatch");
    Instruction i;i.op=Op(read(s.substr(0,2)));i.stage=Stage(read(s.substr(2,2)));i.bound=read(s.substr(4,4));
    i.index=read(s.substr(8,4));i.target=read(s.substr(12,8));i.line=read(s.substr(20,8));i.column=read(s.substr(28,4));
    if(unsigned(i.op)<1||unsigned(i.op)>12||unsigned(i.stage)>3||!i.line||!i.column)
        throw std::invalid_argument("event program instruction invalid");
    return i;
}
string fnv(V program){
    std::uint64_t h=14695981039346656037ULL;
    while(!program.empty()){
        auto n=program.find('\n');if(n!=word_digits)throw std::invalid_argument("event program line width mismatch");
        auto row=program.substr(0,n);program.remove_prefix(n+1);(void)decode(row);
        for(unsigned off=word_digits;off;off-=2){h^=read(row.substr(off-2,2));h*=1099511628211ULL;}
    }
    return hex(h,16);
}
}
