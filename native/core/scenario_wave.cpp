#include "core/scenario_wave.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace svut::scenarios::wave {
using V=std::string_view;using std::string;using Word=scenario::Word;using Op=event_plan::Op;
namespace {
[[noreturn]] void bad(const char* why){throw std::invalid_argument(why);}
constexpr V hex="0123456789abcdef";
constexpr unsigned source_limit=1u<<20;
bool bit(V row,unsigned offset){
    auto n=hex.find(row.at(row.size()-1-offset/4));
    if(n==V::npos)bad("invalid compiled hex");return (n>>(offset%4))&1u;
}
void bit(string& row,unsigned offset,bool value){
    auto p=row.size()-1-offset/4;auto n=hex.find(row.at(p));
    if(n==V::npos)bad("invalid compiled hex");
    row[p]=hex[(n&~(1u<<(offset%4)))|(unsigned(value)<<(offset%4))];
}
V row(const View& v,unsigned slot){
    if(slot>=v.slot_count)bad("slot outside compiled rows");
    return V(v.product->memh).substr(std::size_t(slot)*(v.digits+1),v.digits);
}
string packed(V line,unsigned offset,unsigned width){
    string s((width+3)/4,'0');for(unsigned i=0;i<width;++i)if(bit(line,offset+i)){
        auto& c=s[s.size()-1-i/4];c=hex[hex.find(c)|(1u<<(i%4))];}
    return "0x"+s;
}
string literal(const Track& t,V value,bool reset_low){
    if(t.kind==Kind::Reset||t.kind==Kind::Active||t.width==1){
        if(value!="0"&&value!="1")bad("one-bit wave drawing accepts only 0 or 1");
        return t.kind==Kind::Reset&&reset_low?(value=="1"?"0":"1"):string(value);
    }
    // Reuse the authoritative numeric/pattern parser, never use narrow
    // integer conversion for a 65/129/256-bit bus.
    auto w=literal_bits(value,{t.name,t.id,"data",t.width,t.offset,t.signed_value});
    string result((t.width+3)/4,'0');
    for(unsigned i=0;i<t.width;++i)if(w[i]){auto& c=result[result.size()-1-i/4];c=hex[hex.find(c)|(1u<<(i%4))];}
    return "0x"+result;
}
void apply(string& r,const Track& t,V value){
    if(value=="0"||value=="1"){bit(r,t.offset,value=="1");return;}
    value.remove_prefix(2);
    for(unsigned i=0;i<t.width;++i){auto n=hex.find(value[value.size()-1-i/4]);bit(r,t.offset+i,(n>>(i%4))&1u);}
}
bool same_identity(const Bundle& a,const Bundle& b){
    for(auto k:{"ir_sha256","compile_identity","parameter_identity","source_inventory_sha256","word_bits","seed"})
        if(a.layout.at(k)!=b.layout.at(k))return false;
    return true;
}
std::vector<string> lines(V source){
    std::vector<string> out;while(!source.empty()){
        auto n=source.find('\n');auto len=n==V::npos?source.size():n+1;out.emplace_back(source.substr(0,len));source.remove_prefix(len);
    }return out;
}
string newline(V s){return s.ends_with("\r\n")?"\r\n":"\n";}
void bounded_append(string& dst,V line){
    if(line.size()>source_limit-dst.size())bad("wave expansion exceeds 1 MiB; entire edit rejected");
    dst+=line;
}
string join(const std::vector<string>& ls){string out;for(const auto& l:ls)bounded_append(out,l);return out;}
string patch_line(string line,const Track& t,V value){
    const string key=t.kind==Kind::Input?"pin."+t.name:t.kind==Kind::Reset?"reset":"active";
    const V raw(line);const auto comment=raw.find('#');auto body=raw.substr(0,comment);
    while(!(body=sv::trim(body)).empty()){
        auto token=body.substr(0,body.find_first_of(sv::spaces));
        auto eq=token.find('=');auto name=token.substr(0,eq);
        if(name==key||(t.kind==Kind::Input&&name==t.name)){
            line.replace(token.data()-raw.data()+eq+1,token.size()-eq-1,value);return line;
        }
        body.remove_prefix(token.size());
    }
    auto insert=raw.substr(0,comment).find_last_not_of(sv::spaces);
    if(insert==V::npos)bad("wave source origin has no statement");
    line.insert(insert+1," "+key+"="+string(value));return line;
}
string render_row(const View& v,V r,unsigned repeat){
    string s;if(repeat>1)s="repeat="+std::to_string(repeat)+" ";
    for(const auto& t:v.tracks){
        if(t.kind==Kind::Input){
            // Include every tag even when zero, because explicit tagged input
            // is mandatory in the canonical compiler.
            auto x=packed(r,t.offset,t.width);
            s+="pin."+t.name+"="+x+" ";
        }
    }
    const unsigned n=[&]{unsigned x=0;for(unsigned i=0;i<16;++i)if(bit(r,v.wait_offset+i))x|=1u<<i;return x;}();
    s+="reset="+std::to_string(bit(r,v.wait_offset+16))+" active="+std::to_string(bit(r,v.wait_offset+17));
    if(n)s+=" wait="+std::to_string(n);
    return s;
}
const Track* ready_track(const View& v){
    auto it=std::find_if(v.tracks.begin(),v.tracks.end(),[](const Track& t){return t.response_ready;});
    return it==v.tracks.end()?nullptr:&*it;
}
bool sets_ready(const View& v,const event_plan::Instruction& i,const Track& t){
    return i.op==Op::Set&&bit(row(v,i.index+1),t.offset);
}
void annotate_segments(View& v){
    auto t=ready_track(v);if(!t)return;
    std::map<unsigned,unsigned> occurrence;
    for(auto& s:v.segments)++occurrence[s.instruction.line];
    for(auto& s:v.segments)s.repeated=occurrence[s.instruction.line]>1;
    // VM initializes a zero current vector, but only an explicit known set
    // is editable here. No inferred pin level in an unreviewed lane.
    std::optional<bool> current;
    auto walk=[&](unsigned from,unsigned to,std::optional<bool> ready,bool owner){
        for(unsigned p=from;p<to;++p){
            auto& s=v.segments[p];const auto& i=s.instruction;
            if(sets_ready(v,i,*t))ready=bit(row(v,i.index),t->offset);
            if(i.op==Op::Delay){s.ready=ready;s.editable=owner&&ready.has_value();}
        }
        return ready;
    };
    for(unsigned p=0;p<v.segments.size();){
        auto& s=v.segments[p];const auto& i=s.instruction;
        if(i.op!=Op::Fork){current=walk(p,p+1,current,true);++p;continue;}
        const unsigned end=i.target;
        if(end>=v.segments.size()||v.segments[end].instruction.op!=Op::Join)bad("invalid compiled lane group");
        std::vector<std::pair<unsigned,unsigned>> ranges;std::optional<unsigned> writer;
        for(unsigned q=p+1;q<end;){
            const auto& lane=v.segments[q].instruction;
            if(lane.op!=Op::Lane||lane.target<=q||lane.target>end)bad("invalid compiled lane");
            auto pos=unsigned(ranges.size());ranges.emplace_back(q+1,lane.target);
            for(unsigned k=q+1;k<lane.target;++k)if(sets_ready(v,v.segments[k].instruction,*t)){
                if(writer&&*writer!=pos)bad("compiled concurrent ready owners");writer=pos;
            }
            q=lane.target;
        }
        auto before=current;
        for(unsigned k=0;k<ranges.size();++k){
            const auto [a,b]=ranges[k];bool owner=!writer||*writer==k;
            auto after=walk(a,b,owner?before:std::nullopt,owner);
            if(writer&&*writer==k)current=after;
        }
        p=end+1;
    }
}
}
unsigned View::extent(unsigned segment)const{
    if(!dynamic)return slot_count;
    if(segment>=segments.size())return 0;
    return segments[segment].instruction.op==Op::Delay?segments[segment].instruction.bound:0;
}
unsigned View::wait(unsigned slot)const{
    if(dynamic)return 0;unsigned n=0;auto r=row(*this,slot);
    for(unsigned i=0;i<16;++i)if(bit(r,wait_offset+i))n|=1u<<i;return n;
}
std::optional<string> View::level(unsigned track,unsigned slot,unsigned segment)const{
    if(track>=tracks.size()||slot>=extent(segment))return std::nullopt;
    const auto& t=tracks[track];if(t.kind==Kind::Clock||t.kind==Kind::Output)return std::nullopt;
    if(dynamic){
        if(!t.response_ready||!segments[segment].ready.has_value())return std::nullopt;
        return *segments[segment].ready?"1":"0";
    }
    auto r=row(*this,slot);if(t.width==1){bool b=bit(r,t.offset);if(t.kind==Kind::Reset&&reset_low)b=!b;return b?"1":"0";}
    return packed(r,t.offset,t.width);
}
View project(std::shared_ptr<const Bundle> product){
    if(!product)bad("missing compiled scenario");
    View v;v.product=std::move(product);const auto& b=*v.product;
    v.dynamic=b.layout.value("schema_minor",0u)==1;v.word_bits=b.layout.at("word_bits").get<unsigned>();v.digits=(v.word_bits+3)/4;
    v.slot_count=b.layout.at("total_cycles").get<unsigned>();
    if(v.slot_count>max_cycles||v.word_bits>max_word_bits||b.memh.size()!=std::size_t(v.slot_count)*(v.digits+1))bad("invalid compiled wave extent");
    v.reset_low=b.layout.at("reset").at("polarity")=="low";
    const auto& fields=b.layout.at("fields");const auto& h=b.layout.at("handshake");
    auto matches=[&](const char* label,const string& name){return h.contains(label)&&h.at(label)==name;};
    for(const auto& p:b.ports){
        Track t;t.id=p.id;t.name=p.name;t.width=p.width;
        if(b.layout.at("clock").at("port_id")==p.id)t.kind=Kind::Clock;
        else if(b.layout.at("reset").at("port_id")==p.id)t.kind=Kind::Reset;
        else if(p.direction!="input")t.kind=Kind::Output;
        else t.kind=Kind::Input;
        for(const auto& f:fields)if(f.at("port_id")==p.id){
            t.width=f.at("width").get<unsigned>();t.offset=f.at("offset").get<unsigned>();t.signed_value=f.at("signed").get<bool>();break;
        }
        t.held_request=matches("request_valid",p.name)||matches("request_seq",p.name)||matches("request_epoch",p.name);
        if(h.contains("request_payload"))for(const auto& n:h.at("request_payload"))if(n==p.name)t.held_request=true;
        t.response_ready=t.kind==Kind::Input&&t.width==1&&matches("response_ready",p.name);
        v.tracks.push_back(std::move(t));
    }
    for(const auto& f:fields){
        if(f.at("role")=="wait_limit")v.wait_offset=f.at("offset").get<unsigned>();
        if(f.at("role")=="drive_slot")v.tracks.push_back({"control:drive_slot","active (TB)",Kind::Active,1,f.at("offset").get<unsigned>()});
    }
    if(v.dynamic){
        if(b.program.size()%(event_plan::word_digits+1))bad("invalid compiled event program");
        for(std::size_t n=0;n<b.program.size();n+=event_plan::word_digits+1){
            auto i=event_plan::decode(V(b.program).substr(n,event_plan::word_digits));
            v.segments.push_back({i});
        }
        annotate_segments(v);
    }else{
        unsigned covered=0;for(auto o:b.origins){if(o.first!=covered||o.count>v.slot_count-covered)bad("invalid compiled origin");covered+=o.count;}
        if(covered!=v.slot_count)bad("missing compiled slot origins");
    }
    return v;
}
Edit draw(const std::filesystem::path& root,const View& v,unsigned track,unsigned segment,unsigned first,unsigned last,V text){
    if(track>=v.tracks.size()||first>last||last>=v.extent(segment))bad("wave range outside authored slots");
    const auto& t=v.tracks[track];
    if(t.kind==Kind::Output||t.kind==Kind::Clock)bad("DUT outputs and managed clock are read-only");
    if(!t.width)bad("unresolved track width");
    auto value=literal(t,text,v.reset_low);
    Edit result;auto original=v.product;
    if(v.dynamic){
        const auto& seg=v.segments.at(segment);
        if(!t.response_ready||seg.instruction.op!=Op::Delay||!seg.editable||!seg.ready.has_value())
            bad("dynamic drawing limited to individually known TB-owned response-ready delay; send/await time is not known");
        if(text==(*seg.ready?"1":"0"))return {original->source,original,{}};
        auto source=original->source;unsigned line=seg.instruction.line;
        if(seg.repeated){
            source=event_plan::expanded_source(source);line=segment+2;
            if(original->source.find("\r\n")!=string::npos){string cr;for(char c:source){if(c=='\n')cr+='\r';cr+=c;}source=std::move(cr);}
            result.confirmation="重复事件将按当前已编译操作展开；未来修改重复次数不再联动，物理握手时刻仍未知。";
        }
        auto ls=lines(source);if(!line||line>ls.size())bad("missing dynamic source origin");
        auto& old=ls[line-1];auto nl=newline(old);string replacement;
        if(auto at=old.find('#');at!=string::npos){replacement+=old.substr(at);if(!replacement.ends_with('\n'))replacement+=nl;}
        if(first)replacement+="delay ticks="+std::to_string(first)+nl;
        replacement+="set pin."+t.name+"="+value+nl+"delay ticks="+std::to_string(last-first+1)+nl;
        // A final sequential delay has no subsequent authored sample; a
        // restoration there would be a dangling SET. At a lane end, other
        // lanes may continue to sample, so never elide the restore.
        const bool finalSequential=segment+1==v.segments.size()&&last+1==seg.instruction.bound;
        if(!finalSequential)replacement+="set pin."+t.name+"="+(*seg.ready?"1":"0")+nl;
        if(last+1<seg.instruction.bound)replacement+="delay ticks="+std::to_string(seg.instruction.bound-last-1)+nl;
        // A lane-tail restoration without a following sample is rejected by
        // the shared event parser rather than leaking a write across lanes.
        old=std::move(replacement);result.source=join(ls);
        auto next=std::make_shared<Bundle>(compile(root,result.source,original->layout.at("seed").get<string>()));
        if(!same_identity(*original,*next))bad("project/parameter/seed changed; revalidate before drawing");
        // Independent invariant: all pre-existing payload/mask pairs occur in
        // original order, and new pairs affect exactly one real ready bit.
        const auto newView=project(next);unsigned oldrow=0,newrow=0;
        while(newrow<newView.slot_count){
            if(oldrow<v.slot_count&&row(v,oldrow)==row(newView,newrow)&&row(v,oldrow+1)==row(newView,newrow+1)){oldrow+=2;newrow+=2;continue;}
            string expected(v.digits,'0');bit(expected,v.word_bits-1,true);bit(expected,t.offset,true);
            if(row(newView,newrow+1)!=expected)bad("dynamic drawing changed another payload or mask");
            if(row(newView,newrow)!=expected){bit(expected,t.offset,false);if(row(newView,newrow)!=expected)bad("dynamic drawing changed another payload");}
            newrow+=2;
        }
        if(oldrow!=v.slot_count||newView.slot_count!=v.slot_count+(finalSequential?2u:4u))bad("dynamic drawing changed original payload sequence");
        result.product=std::move(next);return result;
    }
    bool changed=false,expand=false;
    for(unsigned i=first;i<=last;++i){
        auto r=row(v,i);string modified(r);apply(modified,t,value);
        if(modified!=r){changed=true;if(t.held_request&&v.wait(i))bad("protected request valid/payload/tag during bounded ready wait");}
    }
    if(!changed)return {original->source,original,{}};
    auto source=lines(original->source);
    for(auto o:original->origins)if(o.first<=last&&o.first+o.count>first){
        if(o.expanded)expand=true;
    }
    if(!expand){
        for(auto o:original->origins)if(o.first>=first&&o.first<=last){
            if(o.count!=1||!o.line||o.line>source.size())bad("invalid simple source origin");
            source[o.line-1]=patch_line(source[o.line-1],t,value);
        }
        result.source=join(source);
    }else{
        result.confirmation="当前种子下的随机/步进/重复/空拍全部固化为已编译字面值；未来改种子或重复次数不会联动。原始其他位不变。";
        string rewritten;const string nl=original->source.find("\r\n")!=string::npos?"\r\n":"\n";
        bounded_append(rewritten,"# Wave materialized from seed "+original->layout.at("seed").get<string>()+nl);
        unsigned previousLine=0;
        for(const auto& origin:original->origins){
            while(previousLine+1<origin.line){bounded_append(rewritten,source.at(previousLine++));}
            const auto& old=source.at(origin.line-1);previousLine=origin.line;
            if(auto c=old.find('#');c!=string::npos){bounded_append(rewritten,V(old).substr(c));if(!old.ends_with('\n'))bounded_append(rewritten,nl);}
            auto edited=[&](unsigned n){string r(row(v,n));if(n>=first&&n<=last)apply(r,t,value);return r;};
            for(unsigned n=origin.first;n<origin.first+origin.count;){
                auto packedrow=edited(n);unsigned count=1;
                while(n+count<origin.first+origin.count&&edited(n+count)==packedrow)++count;
                bounded_append(rewritten,render_row(v,packedrow,count)+nl);n+=count;
            }
        }
        while(previousLine<source.size())bounded_append(rewritten,source[previousLine++]);
        result.source=std::move(rewritten);
    }
    auto next=std::make_shared<Bundle>(compile(root,result.source,original->layout.at("seed").get<string>()));
    if(!same_identity(*original,*next)||next->layout.at("total_cycles")!=original->layout.at("total_cycles")||
        next->layout.at("maximum_runtime_ticks")!=original->layout.at("maximum_runtime_ticks"))
        bad("project/parameter/seed or authored timing changed; revalidate before drawing");
    auto nextView=project(next);
    for(unsigned i=0;i<v.slot_count;++i){
        string expected(row(v,i));if(i>=first&&i<=last)apply(expected,t,value);
        if(row(nextView,i)!=expected)bad("wave candidate changed an unedited packed bit or timing");
    }
    result.product=std::move(next);return result;
}
}
