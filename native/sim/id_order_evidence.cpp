#include "sim/id_order_evidence.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <limits>
#include <set>
#include <stdexcept>
namespace svut::id_order_evidence {
namespace {
using J=ir::Json;using S=std::string;using V=std::string_view;using U=std::uint64_t;
constexpr V begin_tag="[SVUT_P06_BEGIN_V1] ",op_tag="[SVUT_P06_OP_V1] ",end_tag="[SVUT_P06_END_V1] ";
constexpr V flow_tag="[FLOW_ISSUE] KIND=",cancel_tag="[P08_CANCEL] REASON=";
[[noreturn]] void bad(V why){throw std::invalid_argument(S(why));}
void keys(const J& j,std::initializer_list<V> names){
    if(!j.is_object()||j.size()!=names.size())bad("P06 exact record keys required");
    for(auto n:names)if(!j.contains(S(n)))bad("P06 missing record key");
}
U number(const J& j,V k,U lo=0,U hi=std::numeric_limits<U>::max()){
    const auto& v=j.at(S(k));if(!v.is_number_unsigned())bad("P06 exact unsigned integer required");
    const auto n=v.get<U>();if(n<lo||n>hi)bad("P06 unsigned integer outside bound");return n;
}
S token(const J& j,V k){
    const auto& v=j.at(S(k));if(!v.is_string())bad("P06 exact token required");
    const auto s=v.get<S>();if(s.empty()||s.size()>256||std::any_of(s.begin(),s.end(),[](unsigned char c){return c<0x21||c>0x7e||c=='"'||c=='\\';}))bad("P06 invalid token");
    return s;
}
bool match_optional(const J& j,V k,const std::optional<U>& v){
    const auto& x=j.at(S(k));return v?(x.is_number_unsigned()&&x.get<U>()==*v):x.is_null();
}
S bits(const J& j,V k,U width,bool unknown=false){
    auto s=token(j,k);
    if(s.size()!=width||s.find_first_not_of(unknown?"01xz":"01")!=S::npos)bad("P06 invalid physical wire bits");
    return s;
}
U binary(V v){U n=0;for(char c:v)n=(n<<1)|U(c=='1');return n;}
void inc(U& count){if(count==std::numeric_limits<U>::max())bad("P06 count overflow");++count;}
J parse(V line,V prefix){return ir::parse(line.substr(prefix.size()),"P06 runtime");}
bool physical_phase(const events::Event& e){
    return e.kind=="ACCEPT"||e.kind=="AVAILABLE"||e.kind=="COMPLETE"||
           (e.kind=="CANCEL"&&(e.input_seq.has_value()||e.field!="OFFER_RESET"));
}
}
ir::Json expected_scope(const J& doc){
    for(const auto& c:doc.at("channels")){
        if(c.value("mode",S{})!="id_ordered")continue;
        const auto& p=c.at("protocol");
        auto port=[&](V key)->const J&{for(const auto& pin:doc.at("ports"))if(pin.at("id")==p.at(S(key)))return pin;bad("P06 dangling physical ID binding");};
        auto width=[&](V key){return port(key).at("width").at("bits");};
        S domain;
        for(const auto& d:doc.at("clock_domains"))if(d.at("id")==c.at("clock_id")){
            for(const auto& pin:doc.at("ports"))if(pin.at("id")==d.at("port_id"))domain=pin.at("name").get<S>();
        }
        if(domain.empty())bad("P06 missing physical sampling domain");
        const bool w=p.contains("request_seq");
        return {{"domain",domain},{"channel","default"},{"id_width",width("request_id")},
            {"same_id_depth",p.at("same_id_depth")},{"capacity",p.at("capacity")},{"reuse",p.at("reuse")},
            {"witness",w},{"epoch_width",w?width("request_epoch"):J(nullptr)},{"seq_width",w?width("request_seq"):J(nullptr)}};
    }
    return nullptr;
}
void Collector::fail(S why){if(!invalid)reason=std::move(why);invalid=true;pending_event.reset();flow.clear();cancel.clear();}
void Collector::begin(const J& j){
    if(began||closed)bad("P06 duplicate or late BEGIN");
    keys(j,{"run_id","task_id","domain","channel","id_width","same_id_depth","capacity","reuse","witness","epoch_width","seq_width"});
    run=token(j,"run_id");task=token(j,"task_id");(void)token(j,"domain");(void)token(j,"channel");
    (void)number(j,"id_width",1,64);
    U cap=number(j,"capacity",1,4096),depth=number(j,"same_id_depth",1,cap);
    auto reuse=token(j,"reuse");if(reuse!="ordered_reuse"&&reuse!="exclusive")bad("P06 unknown reuse policy");
    if(reuse=="exclusive"&&depth!=1)bad("P06 exclusive policy depth must be one");
    if(!j.at("witness").is_boolean())bad("P06 witness boolean required");
    if(j.at("witness")==true){(void)number(j,"epoch_width",1,64);(void)number(j,"seq_width",1,64);}
    else if(!j.at("epoch_width").is_null()||!j.at("seq_width").is_null())bad("P06 absent witness cannot declare widths");
    scope=j;scope.erase("run_id");scope.erase("task_id");began=true;
}
void Collector::flush_edge(){
    if(!edge_tick)return;
    max_pending=std::max(max_pending,outstanding);
    for(const auto& [id,slots]:active){(void)id;max_same_id=std::max(max_same_id,U(slots.size()));}
    if(outstanding>scope.at("capacity").get<U>()||max_same_id>scope.at("same_id_depth").get<U>())
        bad("P06 actual post-edge ID/global depth violation");
    edge_tick.reset();edge_epoch.reset();edge_phase=0;
}
void Collector::op(const J& j){
    if(!began||closed||!pending_event)bad("P06 OP has no adjacent E03 event");
    keys(j,{"op","event_seq","epoch","tick","input_seq","id_bits","ordinal",
        "request_epoch_bits","request_seq_bits","response_epoch_bits","response_seq_bits","reason"});
    const auto e=*pending_event;pending_event.reset();inc(ops);
    if(number(j,"event_seq",1)!=e.seq||!match_optional(j,"epoch",e.epoch)||!match_optional(j,"tick",e.tick)||!match_optional(j,"input_seq",e.input_seq))
        bad("P06 OP identity differs from actual E03 event");
    const auto kind=token(j,"op");const U wid=scope.at("id_width").get<U>();
    const bool witness=scope.at("witness").get<bool>();
    const U ew=witness?scope.at("epoch_width").get<U>():0,sw=witness?scope.at("seq_width").get<U>():0;
    auto nullable_bits=[&](V key,U w)->S{
        if(j.at(S(key)).is_null())return {};
        if(!w)bad("P06 no witness declared");
        return bits(j,key,w,true);
    };
    const auto qe=nullable_bits("request_epoch_bits",ew),qs=nullable_bits("request_seq_bits",sw),
        re=nullable_bits("response_epoch_bits",ew),rs=nullable_bits("response_seq_bits",sw);
    if(kind=="ISSUE"){
        if(flow.empty()||(e.kind!="ISSUE"&&e.kind!="TIMEOUT")||token(j,"reason")!=flow||!events::is_failure(e.result))
            bad("P06 ISSUE differs from actual flow failure");
        flow.clear();inc(errors);
        if(!j.at("ordinal").is_null()&&!e.input_seq)bad("P06 issue forged request allocation");
        if(!j.at("id_bits").is_null()){
            auto id=bits(j,"id_bits",wid,true);
            // The producer records an available raw ID (and when available
            // a full raw witness) as the same E03 failure payload.
            auto request=id+qe+qs,response=id+re+rs;
            if(!e.actual||(*e.actual!=id&&*e.actual!=request&&*e.actual!=response))
                bad("P06 issue raw ID differs from E03");
        }
        return;
    }
    if(!flow.empty()||kind!=e.kind||!e.epoch||!e.input_seq||e.field!="P06_WIRE_ID"||e.result!="OK")
        bad("P06 phase lacks actual attributed wire evidence");
    const auto id=bits(j,"id_bits",wid);const U ordinal=number(j,"ordinal");
    const bool request=kind=="ACCEPT"||kind=="CANCEL";
    S raw=id;
    if(witness){
        if(qe.size()!=ew||qs.size()!=sw||(!request&&(re.size()!=ew||rs.size()!=sw))||
           (request&&(!re.empty()||!rs.empty()))||qe.find_first_not_of("01")!=S::npos||qs.find_first_not_of("01")!=S::npos||
           re.find_first_not_of("01")!=S::npos||rs.find_first_not_of("01")!=S::npos)
            bad("P06 witness not physically known/matched");
        raw+=request?qe+qs:re+rs;
    }else if(!qe.empty()||!qs.empty()||!re.empty()||!rs.empty())bad("P06 unexpected witness");
    if(!e.actual||*e.actual!=raw||!e.width||*e.width!=raw.size())bad("P06 raw wire bits differ from E03");
    if(kind=="CANCEL"){
        if(cancel.empty()||token(j,"reason")!=cancel)bad("P06 cancel reason differs from physical cancellation");
        cancel.clear();
    }else if(!j.at("reason").is_null())bad("P06 normal phase invented reason");
    if(!current_epoch||*current_epoch!=*e.epoch){
        if(current_epoch&&(*e.epoch<*current_epoch||outstanding))bad("P06 epoch changed with active old work");
        flush_edge();next.clear();current_epoch=e.epoch;last_accept_tick.reset();epoch_accepts=0;
    }
    if(e.tick){
        if(edge_tick&&edge_epoch==e.epoch&&*e.tick<*edge_tick)bad("P06 physical tick went backwards");
        if(edge_epoch!=e.epoch||edge_tick!=e.tick){flush_edge();edge_tick=e.tick;edge_epoch=e.epoch;}
        unsigned phase=kind=="CANCEL"?0:kind=="ACCEPT"?1:2;
        if(phase<edge_phase)bad("P06 cancel/accept/response order violated");edge_phase=phase;
    }else{
        if(kind!="CANCEL")bad("P06 phase lacks physical sampling tick");
        flush_edge(); // asynchronous reset has no invented edge
    }
    if(kind=="ACCEPT"){
        if(!e.tick||*e.input_seq!=*e.tick||(last_accept_tick&&*e.tick<=*last_accept_tick))bad("P06 duplicate/nonphysical accepted key");
        last_accept_tick=e.tick;
        if(!next.contains(id)&&next.size()>=distinct_id_limit)bad("P06 distinct ID epoch capacity exceeded");
        auto& expected=next[id];if(ordinal!=expected)bad("P06 accepted per-ID ordinal mismatch");inc(expected);
        if(witness&&(binary(qe)!=*e.epoch||binary(qs)!=epoch_accepts))bad("P06 accepted witness does not match epoch/sequence");
        inc(epoch_accepts);inc(accepted);
        if(outstanding>=4097)bad("P06 active receipt capacity exceeded");inc(outstanding);
        active[id].push_back({*e.epoch,*e.input_seq,ordinal,qe,qs,false});return;
    }
    auto it=active.find(id);
    if(it==active.end()||it->second.empty())bad("P06 response/cancel for unknown physical ID");
    auto& slot=it->second.front();
    if(slot.epoch!=*e.epoch||slot.input!=*e.input_seq||slot.ordinal!=ordinal||slot.req_epoch!=qe||slot.req_seq!=qs)
        bad("P06 response/cancel does not refer to same-ID oldest accepted key");
    if(witness&&!request&&(qe!=re||qs!=rs))bad("P06 same-ID witness order mismatch");
    if(kind=="AVAILABLE"){if(slot.available)bad("P06 duplicate AVAILABLE");slot.available=true;inc(available);return;}
    if(kind=="COMPLETE"){if(!slot.available)bad("P06 COMPLETE before AVAILABLE");inc(completed);}
    else if(kind=="CANCEL")inc(cancelled);
    else bad("P06 unknown physical phase");
    it->second.pop_front();if(it->second.empty())active.erase(it);--outstanding;
}
Collector::J Collector::counts() const {
    return {{"ops",ops},{"accepted",accepted},{"available",available},{"completed",completed},{"cancelled",cancelled},
        {"pending",outstanding},{"errors",errors},{"max_pending",max_pending},{"max_same_id",max_same_id}};
}
void Collector::end(const J& j){
    if(!began||closed||pending_event||!flow.empty()||!cancel.empty())bad("P06 premature or duplicate END");
    flush_edge();keys(j,{"ops","accepted","available","completed","cancelled","pending","errors","max_pending","max_same_id"});
    for(auto it=j.begin();it!=j.end();++it)(void)number(j,it.key());
    if(j!=counts())bad("P06 terminal counters disagree with actual ID ledger");
    summary=counts();closed=true;
}
void Collector::feed_line(V line)try{
    line=sv::trim(line);
    const bool typed=line.starts_with("[SVUT_P06_");
    if(typed)present=true;
    if(invalid)return;
    if(pending_event&&!line.starts_with(op_tag))bad("P06 missing adjacent typed OP");
    if(typed){
        if(line.starts_with(begin_tag))begin(parse(line,begin_tag));
        else if(line.starts_with(op_tag))op(parse(line,op_tag));
        else if(line.starts_with(end_tag))end(parse(line,end_tag));
        else bad("P06 unknown typed receipt");
    }else if(began&&!closed){
        if(line.starts_with(flow_tag)){
            if(!flow.empty())bad("P06 overlapping flow issue");
            auto rest=line.substr(flow_tag.size());flow=S(rest.substr(0,rest.find(' ')));
            if(flow.empty())bad("P06 flow issue reason missing");
        }else if(line.starts_with(cancel_tag)){
            if(!cancel.empty())bad("P06 overlapping cancellation");
            auto rest=line.substr(cancel_tag.size());cancel=S(rest.substr(0,rest.find(' ')));
            if(cancel.empty())bad("P06 cancel reason missing");
        }
    }
}catch(const std::exception& e){fail(e.what());}
void Collector::observe_event(const events::Event& e)try{
    if(!began||invalid)return;
    const bool flow_event=!flow.empty()&&(e.kind=="ISSUE"||e.kind=="TIMEOUT");
    const bool phase=physical_phase(e);
    if(!phase&&!flow_event)return;
    if(closed||pending_event)bad("P06 physical event outside open ledger");
    if(e.run!=run||e.task!=task||e.channel!=scope.at("channel").get<S>()||
       (phase&&e.domain!=scope.at("domain").get<S>()))bad("P06 E03 run/task/domain/channel mismatch");
    pending_event=e;
}catch(const std::exception& err){fail(err.what());}
Collector::J Collector::finish(){
    if(began&&(!closed||pending_event||!flow.empty()||!cancel.empty()))fail("P06 incomplete typed receipt");
    return {{"present",present},{"valid",present&&began&&closed&&!invalid},{"closed",closed},
       {"reason",reason},{"scope",scope},{"run_id",run},{"task_id",task},{"summary",summary}};
}
}
