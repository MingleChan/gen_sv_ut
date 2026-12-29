#include "sim/mini_wave.hpp"
#include "sim/mini_wave_vcd.hpp"
#include "sim/event_timeline.hpp"
#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

namespace svut::mini_wave {
namespace {
using std::string;
void stop(const events::Cancel& cancel){if(cancel&&cancel())throw std::runtime_error("micro wave cancelled");}
string number(const std::optional<std::uint64_t>& value){return value?std::to_string(*value):"未采集";}
string identity(const events::Event& e){
    return e.run+" / "+e.task+" / "+(e.domain.empty()?"未采集":e.domain)+" / epoch "+number(e.epoch)+
        " / "+(e.channel.empty()?"未采集":e.channel)+" / input "+number(e.input_seq)+
        " / beat "+number(e.beat)+" / "+(e.field.empty()?"未采集":e.field);
}
struct Key{
    TrackKind kind;
    string channel,field;
    std::optional<std::uint64_t> input,beat,orphan;
    bool operator<(const Key& k)const{return std::tie(kind,channel,field,input,beat,orphan)<std::tie(k.kind,k.channel,k.field,k.input,k.beat,k.orphan);}
    bool operator==(const Key&)const=default;
};
Key key(const events::Event& e,TrackKind kind){
    // SAMPLE without transaction identity is a physical signal sample,
    // not a guessed request. Other unlinked events remain individual rows.
    const bool isolated=e.kind!="SAMPLE"&&(!e.input_seq||e.channel.empty());
    return {kind,e.channel,e.field,e.input_seq,e.beat,isolated?std::optional(e.seq):std::nullopt};
}
bool roleMatches(const Track& t,const SignalHint& h){
    if(!t.fixed)return false;
    if(!h.path.empty()&&t.kind==TrackKind::wave)return t.path==h.path;
    return t.name==h.name||(!h.role.empty()&&t.role==h.role);
}
bool sameScope(const events::Event& a,const events::Event& b){
    return a.run==b.run&&a.task==b.task&&a.domain==b.domain&&a.epoch==b.epoch;
}
}
const Slot* Model::at(std::uint64_t tick)const{
    if(sampleSlots.empty()||tick<first_tick||tick>last_tick)return nullptr;
    return &sampleSlots[static_cast<std::size_t>(tick-first_tick)];
}
HotSlice Model::hot(std::uint64_t lo,std::uint64_t hi,unsigned signalLimit)const{
    if(signalLimit>max_signals||lo>hi||(!sampleSlots.empty()&&(lo<first_tick||hi>last_tick)))
        throw std::invalid_argument("micro wave request outside bounded window");
    HotSlice out;out.first_tick=lo;out.last_tick=hi;
    for(const auto& slot:sampleSlots)if(slot.tick>=lo&&slot.tick<=hi&&slot.time_fs){
        if(!out.from_fs)out.from_fs=slot.time_fs;
        out.to_fs=slot.time_fs;
    }
    // Fixed clock/reset/handshake and selected evidence rows always remain
    // visible; extra-signal tier counts only nonfixed rows.
    unsigned n=0;
    for(const auto& t:tracks){
        if(!t.fixed&&n>=signalLimit)continue;
        if(!t.fixed)++n;
        out.tracks.push_back(&t);
        TrackSlice clip;clip.track=&t;
        if(out.from_fs&&out.to_fs&&*out.from_fs<=*out.to_fs){
            auto a=std::lower_bound(t.spans.begin(),t.spans.end(),*out.from_fs,[](const Span& s,auto time){return s.to_fs<time;});
            auto b=std::upper_bound(a,t.spans.end(),*out.to_fs,[](auto time,const Span& s){return time<s.from_fs;});
            clip.spans=std::span<const Span>(a,b);
        }
        auto untimed=std::partition_point(t.points.begin(),t.points.end(),[](const events::Event* e){return e->tick.has_value();});
        auto a=std::lower_bound(t.points.begin(),untimed,lo,[](const events::Event* e,auto tick){return *e->tick<tick;});
        auto b=std::upper_bound(a,untimed,hi,[](auto tick,const events::Event* e){return tick<*e->tick;});
        clip.points=std::span<const events::Event* const>(a,b);
        clip.untimed=std::span<const events::Event* const>(untimed,t.points.end());
        out.visible.push_back(clip);
    }
    return out;
}
Delta Model::delta(std::uint64_t a,std::uint64_t b)const{
    Delta d{a>b?a-b:b-a,{}};
    auto x=at(a),y=at(b);
    if(x&&y&&x->time_fs&&y->time_fs)
        d.time_fs=*x->time_fs>*y->time_fs?*x->time_fs-*y->time_fs:*y->time_fs-*x->time_fs;
    return d;
}
std::shared_ptr<Model> build(std::shared_ptr<const events::Index> source,std::uint64_t center_seq,
                             const Context& context,const events::Cancel& cancelled){
    stop(cancelled);
    auto out=std::make_shared<Model>();out->source=std::move(source);
    if(!out->source||!out->source->summary.began)throw std::invalid_argument("no V2 evidence for micro wave");
    timeline::Model retained(out->source,timeline::Scope::deep);
    auto at=retained.find(center_seq);if(!at)throw std::invalid_argument("selected event is not in the retained evidence");
    const auto center=out->center=retained.at(*at);
    const bool timed=!center->domain.empty()&&center->epoch&&center->tick;
    std::vector<const events::Event*> scoped{center};
    if(timed){
        out->first_tick=*center->tick>events::radius?*center->tick-events::radius:0;
        out->last_tick=*center->tick>std::numeric_limits<std::uint64_t>::max()-events::radius?
            std::numeric_limits<std::uint64_t>::max():*center->tick+events::radius;
        for(auto tick=out->first_tick;;tick++){
            out->sampleSlots.push_back({tick,{},false});if(tick==out->last_tick)break;
        }
        for(std::size_t i=0;i<retained.size();++i){
            stop(cancelled);auto e=retained.at(i);
            if(e==center||!sameScope(*e,*center))continue;
            if(e->tick&&(*e->tick<out->first_tick||*e->tick>out->last_tick))continue;
            // Untimed records are still attributed only within the exact
            // selected scope; no fabricated position on a time axis.
            scoped.push_back(e);
        }
        for(auto e:scoped)if(timeline::sample_time(*e)){
            auto& slot=out->sampleSlots[static_cast<std::size_t>(*e->tick-out->first_tick)];
            if(slot.conflict)continue;
            if(slot.time_fs&&slot.time_fs!=e->time_fs){slot.conflict=true;slot.time_fs.reset();}
            else slot.time_fs=e->time_fs;
        }
    }
    out->level=Level::transactions;
    out->limited=retained.limited()||!timed;
    std::vector<SignalHint> bindings;
    // A domain name is an actual recorded clock identity. Without an
    // explicit reset/handshake binding, keep a clear unavailable fixed row.
    unsigned hints=0;
    for(const auto& h:context.hints){
        if(++hints>max_signals+max_fixed)break;
        if(h.name.size()<=1024&&h.path.size()<=1024&&h.role.size()<=256&&(!h.name.empty()||!h.path.empty()))
            bindings.push_back(h);
    }
    if(!center->domain.empty()&&std::none_of(bindings.begin(),bindings.end(),[&](const auto& h){return h.fixed&&h.name==center->domain;}))
        bindings.insert(bindings.begin(),{center->domain,{},"时钟",true});
    if(!center->field.empty()){
        auto selected=std::find_if(bindings.begin(),bindings.end(),[&](const auto& h){return h.name==center->field;});
        if(selected==bindings.end())bindings.insert(bindings.begin(),{center->field,{},"选中字段",false});
        else if(!selected->fixed){auto hint=*selected;bindings.erase(selected);bindings.insert(bindings.begin(),std::move(hint));}
    }
    std::vector<Track> facts;
    std::map<Key,std::size_t> map;
    unsigned factFixed=0,normalFacts=0;
    auto append=[&](const events::Event& e,TrackKind kind,bool fixed){
        auto k=key(e,kind);
        auto found=map.find(k);
        if(found==map.end()){
            if((fixed&&factFixed>=max_fixed)||(!fixed&&normalFacts>=max_signals)){out->limited=true;return;}
            Track t;t.kind=kind;t.name=e.field.empty()?e.kind:e.field;t.identity=identity(e);t.fixed=fixed;
            if(e.width&&*e.width<=16384)t.width=static_cast<unsigned>(*e.width);
            if(kind==TrackKind::sample)for(const auto& h:bindings)if(h.fixed&&h.name==e.field){t.role=h.role;break;}
            const auto n=facts.size();facts.push_back(std::move(t));map.emplace(std::move(k),n);found=map.find(key(e,kind));
            if(fixed)++factFixed;else ++normalFacts;
        }
        auto& t=facts[found->second];
        t.points.push_back(&e);
    };
    auto centerKey=[&](const events::Event& e,TrackKind kind){return key(e,kind)==key(*center,kind);};
    // Put the selected event's exact expected/actual evidence first, even
    // if a dense window exhausts the extra-track budget. No fake absent bit.
    for(auto e:scoped){
        stop(cancelled);
        auto sample=e->kind=="SAMPLE";
        if(e->expected||(e==center&&e->kind=="COMPARE"))
            append(*e,TrackKind::expected,centerKey(*e,TrackKind::expected));
        if(e->actual||(e==center&&e->kind=="COMPARE")){
            const auto kind=sample?TrackKind::sample:TrackKind::actual;
            bool fixed=centerKey(*e,kind);
            if(sample)for(const auto& h:bindings)if(h.fixed&&h.name==e->field)fixed=true;
            if(fixed&&factFixed>=max_fixed)fixed=false;
            append(*e,kind,fixed);
        }
        if(!sample)append(*e,TrackKind::lifecycle,centerKey(*e,TrackKind::lifecycle));
    }
    for(auto& t:facts){
        std::sort(t.points.begin(),t.points.end(),[](auto a,auto b){
            return std::tuple(!a->tick,a->tick.value_or(0),a->seq)<std::tuple(!b->tick,b->tick.value_or(0),b->seq);
        });
        if(t.kind!=TrackKind::sample)continue;
        const events::Event* previous=nullptr;
        for(std::size_t i=0;i<t.points.size();){
            const auto e=t.points[i];std::size_t end=i+1;while(end<t.points.size()&&t.points[end]->tick==e->tick)++end;
            auto slot=e->tick?out->at(*e->tick):nullptr;
            if(end-i!=1||!e->actual||!slot||!slot->time_fs){previous=nullptr;i=end;continue;}
            if(previous&&previous->tick&&*previous->tick<std::numeric_limits<std::uint64_t>::max()&&
                *previous->tick+1==*e->tick&&previous->width==e->width)t.continuous=true;
            previous=e;i=end;
        }
        if(t.continuous)out->level=Level::samples;
    }
    std::optional<std::uint64_t> lo,hi;bool monotonic=true;
    for(const auto& s:out->sampleSlots)if(s.time_fs){
        if(!lo)lo=s.time_fs;if(hi&&*s.time_fs<*hi)monotonic=false;hi=s.time_fs;
    }
    std::vector<Track> wave;
    out->reason=context.reason.empty()?"未绑定可核验原始波形，按实际事件降级":context.reason;
    if(context.wave){
        auto& w=*context.wave;
        if(w.run!=center->run||w.task!=center->task||w.event_sha256!=out->source->source.digest)
            out->reason="波形与所选 run/task 或原始事件 SHA 不匹配";
        else if(!timed||!timeline::sample_time(*center)||!out->at(*center->tick)||
            out->at(*center->tick)->time_fs!=center->time_fs||!lo||!hi||!monotonic)
            out->reason="缺少可靠同域/epoch 实测采样时刻，不能绑定真实波形";
        else try{
            auto v=detail::vcd(w,bindings,*lo,*hi,cancelled);wave=std::move(v.tracks);
            out->wave_path=w.path;out->wave_identity=std::move(v.identity);out->wave_sha256=std::move(v.digest);
            out->level=Level::waveform;
            out->reason=v.reason.empty()?"原始全 SHA 验证 VCD；事件采样与 VCD 变化时刻分别显示":v.reason;
            out->limited|=v.limited;
        }catch(const std::exception& e){stop(cancelled);out->reason="真实波形不可用："+string(e.what());}
    }
    // Compose fixed raw VCD signalLimit, captured fixed sample/selected values,
    // and explicit missing fixed controls before bounded extra tracks.
    unsigned fixed=0,added=0;
    auto moveFixed=[&](std::vector<Track>& src){
        for(auto& t:src)if(t.fixed&&fixed<max_fixed){out->tracks.push_back(std::move(t));++fixed;t.kind=TrackKind::unavailable;t.fixed=false;}
    };
    moveFixed(wave);moveFixed(facts);
    auto placeholder=[&](string name,string role){
        if(fixed>=max_fixed)return;
        Track t;t.name=std::move(name);t.role=std::move(role);t.fixed=true;t.kind=TrackKind::unavailable;
        out->tracks.push_back(std::move(t));++fixed;
    };
    for(const auto& h:bindings)if(h.fixed&&std::none_of(out->tracks.begin(),out->tracks.end(),[&](const auto& t){return roleMatches(t,h);}))
        placeholder(h.name.empty()?h.path:h.name,h.role.empty()?"固定轨未采集":h.role);
    for(auto control:{std::pair{"复位","复位未绑定"},std::pair{"握手","握手未绑定"}})
        if(std::none_of(out->tracks.begin(),out->tracks.end(),[&](const auto& t){
            if(!t.fixed)return false;
            if(t.role.find(control.first)!=string::npos)return true;
            const bool reset=string(control.first)=="复位";
            return reset?t.role.find("reset")!=string::npos:
                (t.role.find("handshake")!=string::npos||t.role.find("valid")!=string::npos||t.role.find("ready")!=string::npos);
        }))placeholder(control.second,control.first);
    // Keep captured waveform extra tracks ahead of incidental event fields.
    auto moveNormal=[&](std::vector<Track>& src){
        for(auto& t:src)if(t.kind!=TrackKind::unavailable&&!t.fixed){
            if(added>=max_signals){out->limited=true;break;}
            out->tracks.push_back(std::move(t));++added;
        }
    };
    moveNormal(wave);moveNormal(facts);
    // A missing first-time/identity still owns the original event. No
    // cursor time or continuous signal level is inferred from its sequence.
    if(out->level!=Level::waveform)out->reason+=out->level==Level::samples?
        "；仅相邻真实 SAMPLE 采样，不代表其间真实电平":"；仅原始事务事件点，未采集连续电平";
    stop(cancelled);return out;
}
}
