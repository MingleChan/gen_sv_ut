#include "sim/burst_evidence.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
namespace svut::burst_evidence {
namespace {
using J=ir::Json;using S=std::string;using V=std::string_view;using U=std::uint64_t;
constexpr V begin_tag="[SVUT_S12_BEGIN_V1] ",op_tag="[SVUT_S12_OP_V1] ",end_tag="[SVUT_S12_END_V1] ";
[[noreturn]] void bad(V why){throw std::invalid_argument(S(why));}
void keys(const J& j,std::initializer_list<V> names){
    if(!j.is_object()||j.size()!=names.size())bad("S12 exact receipt keys required");
    for(auto n:names)if(!j.contains(S(n)))bad("S12 missing receipt key");
}
U number(const J& j,V k,U lo=0,U hi=std::numeric_limits<U>::max()){
    const auto& v=j.at(S(k));if(!v.is_number_unsigned())bad("S12 exact unsigned number required");
    auto n=v.get<U>();if(n<lo||n>hi)bad("S12 receipt outside numeric bound");return n;
}
S token(const J& j,V k){
    const auto& v=j.at(S(k));if(!v.is_string())bad("S12 exact token required");auto s=v.get<S>();
    if(s.empty()||s.size()>16384||std::any_of(s.begin(),s.end(),[](unsigned char c){return c<0x21||c>0x7e||c=='"'||c=='\\';}))bad("S12 invalid token");
    return s;
}
S bits(const J& j,V k,U width,bool unknown=false){
    auto s=token(j,k);if(!width||s.size()!=width||s.find_first_not_of(unknown?"01xz":"01")!=S::npos)bad("S12 raw wire bit length/state mismatch");return s;
}
U binary(V s){U n=0;for(char c:s)n=(n<<1)|U(c=='1');return n;}
bool hex(V s){return s.size()==64&&s.find_first_not_of("0123456789abcdef")==V::npos;}
bool match(const J& j,V k,const std::optional<U>& v){
    auto& x=j.at(S(k));return v?(x.is_number_unsigned()&&x.get<U>()==*v):x.is_null();
}
bool issue(V f){
    for(auto x:{"AW_UNKNOWN","AW_SIZE","AW_BURST","AW_LENGTH","AW_ALIGNMENT","AW_OVERFLOW","BOUNDARY_4K",
        "W_CONTROL_UNKNOWN","W_NO_AW","WAIT_W_OFFER","W_UNSTABLE","WAIT_W_READY","W_UNKNOWN","MISSING_LAST",
        "EARLY_LAST","B_BEFORE_W","B_INVALID_BURST"})if(f==x)return true;
    return false;
}
bool p06_wire(const events::Event& e){return e.field=="P06_WIRE_ID";}
bool s12_wire(const events::Event& e){return e.kind=="SAMPLE"&&
    (e.field=="S12_WIRE_AW"||e.field=="S12_WIRE_W"||e.field=="S12_WIRE_B"||e.field=="S12_WIRE_CANCEL");}
std::pair<U,U> key(const events::Event& e){if(!e.epoch||!e.input_seq)bad("S12 missing accepted AW key");return {*e.epoch,*e.input_seq};}
bool same_anchor(const events::Event& a,const events::Event& b){
    return a.run==b.run&&a.task==b.task&&a.domain==b.domain&&a.channel==b.channel&&a.epoch==b.epoch&&a.input_seq==b.input_seq&&a.tick==b.tick&&a.time_fs==b.time_fs&&a.region==b.region;
}
void none(const J& j,std::initializer_list<V> names){for(auto n:names)if(!j.at(S(n)).is_null())bad("S12 nonapplicable field must be null");}
J parsed(V text,V prefix){return ir::parse(text.substr(prefix.size()),"S12 typed evidence");}
void inc(U& n){if(n==std::numeric_limits<U>::max())bad("S12 counter overflow");++n;}
}
void Collector::fail(S why){if(!invalid)reason=std::move(why);invalid=true;pending_event.reset();anchor.reset();}
void Collector::begin(const J& j){
    if(began||closed)bad("S12 duplicate/late BEGIN");
    keys(j,{"id","plan_sha256","plan_seed","run_id","task_id","domain","channel","address_width","data_width",
        "id_width","max_beats","b_resp_field","wait_w_ready","wait_w_offer"});
    if(!hex(token(j,"plan_sha256"))||!token(j,"id").starts_with("s12_"))bad("S12 invalid reviewed identity");
    auto seed=token(j,"plan_seed");if(seed.find_first_not_of("0123456789")!=S::npos)bad("S12 invalid plan seed text");
    (void)number(j,"address_width",12,64);(void)number(j,"id_width",1,64);
    U data=number(j,"data_width",8,1024);if(data%8||((data/8)&(data/8-1)))bad("S12 data width not whole power-of-two bytes");
    (void)number(j,"max_beats",1,256);(void)number(j,"wait_w_ready",0,1000000);(void)number(j,"wait_w_offer",1,1000000);
    run=token(j,"run_id");task=token(j,"task_id");(void)token(j,"domain");(void)token(j,"channel");(void)token(j,"b_resp_field");
    scope=j;scope.erase("run_id");scope.erase("task_id");began=true;
}
void Collector::line(V text)try{
    const auto original=text;text=sv::trim(text);
    if(text.starts_with("[SVUT_S12")){present=true;if(text.size()!=original.size()&&original.substr(0,text.size())!=text)bad("S12 indented reserved receipt");}
    if(invalid)return;
    if(pending_event&&!text.starts_with(op_tag))bad("S12 physical E03 sample lacks adjacent typed OP");
    if(text.starts_with(begin_tag))begin(parsed(text,begin_tag));
    else if(text.starts_with(op_tag))op(parsed(text,op_tag));
    else if(text.starts_with(end_tag))end(parsed(text,end_tag));
    else if(text.starts_with("[SVUT_S12"))bad("S12 unknown typed receipt");
}catch(const std::exception& error){fail(error.what());}

void Collector::event(const events::Event& e)try{
    if(!began||invalid)return;
    if(pending_event)bad("S12 missing physical sample OP");
    if(anchor&&!s12_wire(e))bad("S12 missing physical AW/B/cancel sample anchored to P06");
    if(e.run!=run||e.task!=task)bad("S12 original E03 run/task changed");
    const bool physical=s12_wire(e)||(e.kind=="ISSUE"&&issue(e.field));
    if(physical){
        if(closed||e.channel!=scope.at("channel").get<S>()||
           (!e.domain.empty()&&e.domain!=scope.at("domain").get<S>()))bad("S12 sample outside declared physical scope");
        pending_event=e;return;
    }
    // The original F06 COMPARE can occur after the actual S12/P06 B
    // sample and even after the observer summary, but its sample identity
    // must still be exactly the original physical B (not a later clock).
    if(e.kind=="COMPARE"&&e.field==scope.at("b_resp_field").get<S>()){
        if(e.channel!=scope.at("channel").get<S>()||e.domain!=scope.at("domain").get<S>()||!e.epoch||!e.input_seq)
            bad("S12 B field comparison has no original physical source");
        auto k=key(e);auto trace=std::find_if(traces.begin(),traces.end(),[&](const auto& t){return t.key==k;});
        if(trace==traces.end()||trace->cancelled||!trace->b_tick||trace->b_compare_seen||!e.beat||*e.beat!=0||
           e.tick!=trace->b_tick||e.time_fs!=trace->b_time||e.region!=trace->b_region||!e.width||*e.width!=2||
           !e.actual||*e.actual!=trace->b_resp||!e.mask||*e.mask!="11")
            bad("S12 raw physical BRESP differs from original full-mask F06 comparison");
        trace->b_compare_seen=true;
        trace->b_compare_match=e.result=="MATCH"&&e.mask&&*e.mask=="11"&&e.expected&&*e.expected==trace->b_resp;
        return;
    }
    if(closed)return;
    if(e.kind=="OFFER"&&e.channel==scope.at("channel").get<S>()){
        if(current_offer||!e.epoch||!e.tick)bad("S12 duplicate/unknown physical AW offer");
        current_offer=e;return;
    }
    if(e.kind=="CANCEL"&&e.field=="OFFER_RESET"){current_offer.reset();return;}
    if(!p06_wire(e))return;
    if(e.kind=="ACCEPT"){
        if(!current_offer||current_offer->epoch!=e.epoch||!e.tick||!current_offer->tick||*current_offer->tick>*e.tick)
            bad("S12 AW acceptance without original physical OFFER");
        anchor=e;anchor_offer=current_offer;current_offer.reset();return;
    }
    if(e.kind=="AVAILABLE"){
        auto it=active.find(key(e));if(it==active.end()||!e.tick)bad("S12 B availability without original AW");
        auto& t=traces[it->second];
        if(t.b_available||t.seen!=t.expected||!t.last)bad("S12 physical B became available before all W/LAST");
        t.b_available=e.tick;return;
    }
    if(e.kind=="COMPLETE"||e.kind=="CANCEL"){anchor=e;return;}
}catch(const std::exception& error){fail(error.what());}

void Collector::op(const J& j){
    if(!began||closed||!pending_event)bad("S12 OP has no adjacent actual E03 sample");
    keys(j,{"op","event_seq","epoch","tick","input_seq","id_bits","beat","address_bits","length_bits","size_bits",
        "burst_bits","data_bits","strobe_bits","last","bresp_bits","reason"});
    const auto e=*pending_event;pending_event.reset();inc(ops);
    if(number(j,"event_seq",1)!=e.seq||!match(j,"epoch",e.epoch)||!match(j,"tick",e.tick)||
       !match(j,"input_seq",e.input_seq)||!match(j,"beat",e.beat))bad("S12 OP differs from actual E03 key");
    const auto op=token(j,"op");
    const U idw=scope.at("id_width").get<U>(),addrw=scope.at("address_width").get<U>(),
      dw=scope.at("data_width").get<U>(),bytes=dw/8;
    auto raw_match=[&](V field,const S& raw){
        if(e.field!=field||!e.actual||*e.actual!=raw||!e.width||*e.width!=raw.size())bad("S12 actual raw wire bits differ from E03");
    };
    if(op=="ISSUE"){
        if(e.kind!="ISSUE"||e.result!="FAIL"||token(j,"reason")!=e.field||!issue(e.field))bad("S12 issue is not an actual protocol failure");
        inc(errors);
        if(!e.input_seq){if(!j.at("id_bits").is_null()||e.beat)bad("S12 issue invented unmatched source");}
        else{
            auto it=active.find(key(e));if(it==active.end())bad("S12 issue references nonexistent accepted AW");
            if(bits(j,"id_bits",idw,true)!=traces[it->second].wire.at("id_bits").get<S>())bad("S12 issue source ID mismatch");
        }
        S raw;
        if(!j.at("address_bits").is_null()){
            raw=bits(j,"address_bits",addrw,true)+bits(j,"length_bits",8,true)+bits(j,"size_bits",3,true)+bits(j,"burst_bits",2,true);
        }else if(!j.at("data_bits").is_null()){
            raw=bits(j,"data_bits",dw,true)+bits(j,"strobe_bits",bytes,true)+bits(j,"last",1,true);
        }else if(!j.at("bresp_bits").is_null()){
            raw=bits(j,"id_bits",idw,true)+bits(j,"bresp_bits",2,true);
        }
        if(!raw.empty()&&(!e.actual||*e.actual!=raw||!e.width||*e.width!=raw.size()))bad("S12 issue raw payload mismatch");
        return;
    }
    if(e.kind!="SAMPLE"||e.result!="OK"||!e.epoch||!e.input_seq||!e.beat)bad("S12 attributed physical sample required");
    if(op!="CANCEL"&&!e.tick)bad("S12 sample has no physical tick");
    if(op!="CANCEL"&&!j.at("reason").is_null())bad("S12 normal phase must not invent reason");
    auto id=bits(j,"id_bits",idw);
    auto k=key(e);
    if(op=="AW"){
        if(!anchor||anchor->kind!="ACCEPT"||!same_anchor(*anchor,e)||!anchor->actual||*anchor->actual!=id||!anchor_offer||*e.beat!=0)
            bad("S12 AW does not anchor exact original P06 acceptance/ID");
        auto addr=bits(j,"address_bits",addrw),len=bits(j,"length_bits",8),size=bits(j,"size_bits",3),burst=bits(j,"burst_bits",2);
        none(j,{"data_bits","strobe_bits","last","bresp_bits"});raw_match("S12_WIRE_AW",addr+len+size+burst);
        U count=binary(len)+1,mem=binary(addr),span=count*bytes,limit=addrw==64?~U(0):(U(1)<<addrw)-1;
        if(count>scope.at("max_beats").get<U>()||(U(1)<<binary(size))!=bytes||burst!="01"||mem%bytes||
           span-1>limit||mem>limit-(span-1)||((mem&4095)+span)>4096)bad("S12 actual invalid AW address/size/length/4KiB");
        if(traces.size()>=128||active.contains(k))bad("S12 burst ledger bound or duplicate AW");
        if(!anchor_offer->tick)bad("S12 AW offer tick missing");
        Trace t;t.wire={{"id_bits",id},{"address_bits",addr},{"length_bits",len},{"size_bits",size},{"burst_bits",burst},
            {"data_bits",J::array()},{"strobe_bits",J::array()}};
        t.key=k;t.aw_offer=*anchor_offer->tick;t.aw_tick=t.progress=*e.tick;t.expected=count;
        active[k]=traces.size();write_queue.push_back(traces.size());traces.push_back(std::move(t));
        anchor.reset();anchor_offer.reset();inc(aw);return;
    }
    auto it=active.find(k);if(it==active.end())bad("S12 physical sample does not belong to active AW");
    const auto idx=it->second;auto& trace=traces[idx];
    if(trace.wire.at("id_bits")!=id)bad("S12 sample ID differs from original AW");
    if(op=="W_OFFER"||op=="W"){
        if(anchor||write_queue.empty()||write_queue.front()!=idx||*e.beat!=trace.seen||trace.seen>=trace.expected)
            bad("S12 W not global oldest accepted burst/actual next beat");
        none(j,{"address_bits","length_bits","size_bits","burst_bits","bresp_bits"});
        auto data=bits(j,"data_bits",dw),strb=bits(j,"strobe_bits",bytes),last=bits(j,"last",1);
        auto raw=data+strb+last;raw_match("S12_WIRE_W",raw);
        if(op=="W_OFFER"){
            if(held||*e.tick<trace.progress||*e.tick-trace.progress>scope.at("wait_w_offer").get<U>())
                bad("S12 missing/duplicate/late W offer");
            auto elapsed=*e.tick-trace.progress,gap=elapsed?elapsed-1:0;
            trace.min_gap=trace.min_gap?std::min(*trace.min_gap,gap):gap;
            held=idx;held_raw=raw;offer_tick=*e.tick;inc(w_offers);return;
        }
        if(held!=idx||held_raw!=raw||*e.tick<offer_tick||*e.tick-offer_tick>scope.at("wait_w_ready").get<U>())
            bad("S12 W acceptance missing stable actual offer or exceeded ready wait");
        const bool final=trace.seen+1==trace.expected;
        if((last=="1")!=final)bad("S12 actual LAST differs from expected zero-based beat");
        if(w_beats>=4096||wire_bytes+data.size()+strb.size()>900*1024)bad("S12 bounded physical W evidence overflow");
        wire_bytes+=data.size()+strb.size();
        trace.wire["data_bits"].push_back(std::move(data));trace.wire["strobe_bits"].push_back(std::move(strb));
        held.reset();held_raw.clear();trace.last=final;trace.progress=*e.tick;inc(trace.seen);inc(w_beats);
        if(final)write_queue.pop_front();
        return;
    }
    if(op=="B"){
        if(!anchor||anchor->kind!="COMPLETE"||!same_anchor(*anchor,e)||!anchor->actual||*anchor->actual!=id||
           !trace.b_available||*trace.b_available>*e.tick||trace.seen!=trace.expected||!trace.last||*e.beat!=0)
            bad("S12 B lacks original physical P06 COMPLETE, preceding data/LAST or availability");
        none(j,{"address_bits","length_bits","size_bits","burst_bits","data_bits","strobe_bits","last"});
        trace.b_resp=bits(j,"bresp_bits",2);raw_match("S12_WIRE_B",id+trace.b_resp);
        trace.b_tick=e.tick;trace.b_time=e.time_fs;trace.b_region=e.region;
        active.erase(it);anchor.reset();inc(b);return;
    }
    if(op=="CANCEL"){
        if(!anchor||anchor->kind!="CANCEL"||!same_anchor(*anchor,e)||!anchor->actual||*anchor->actual!=id||
           *e.beat!=trace.seen||token(j,"reason")!="RESET")bad("S12 cancellation lacks actual P06 reset evidence");
        none(j,{"address_bits","length_bits","size_bits","burst_bits","data_bits","strobe_bits","last","bresp_bits"});
        raw_match("S12_WIRE_CANCEL",id);
        trace.cancelled=true;active.erase(it);anchor.reset();inc(cancelled);
        write_queue.erase(std::remove(write_queue.begin(),write_queue.end(),idx),write_queue.end());
        if(held==idx){held.reset();held_raw.clear();}
        return;
    }
    bad("S12 unknown physical phase");
}
Collector::J Collector::counts()const{
    return {{"ops",ops},{"aw",aw},{"w_offers",w_offers},{"w_beats",w_beats},{"b",b},
       {"cancelled",cancelled},{"pending",active.size()},{"errors",errors}};
}
void Collector::end(const J& j){
    if(!began||closed||pending_event||anchor||current_offer)bad("S12 incomplete/duplicate terminal receipt");
    keys(j,{"ops","aw","w_offers","w_beats","b","cancelled","pending","errors"});
    for(auto it=j.begin();it!=j.end();++it)(void)number(j,it.key());
    if(j!=counts())bad("S12 terminal summary differs from physical evidence");
    summary=counts();closed=true;
}
Collector::J Collector::finish(){
    if(began&&(!closed||pending_event||anchor))fail("S12 incomplete typed receipt");
    if(began&&closed&&errors==0)
        for(const auto& t:traces)
            if(t.b_tick&&!t.b_compare_seen)fail("S12 completed B has no original F06 comparison");
    J wire=J::array(),timing=J::array();
    for(const auto& t:traces){
        wire.push_back(t.wire);
        timing.push_back({{"id_bits",t.wire.at("id_bits")},{"epoch",t.key.first},{"input_seq",t.key.second},
            {"aw_offer_tick",t.aw_offer},{"aw_tick",t.aw_tick},{"b_available_tick",t.b_available?J(*t.b_available):J(nullptr)},
            {"b_tick",t.b_tick?J(*t.b_tick):J(nullptr)},{"min_w_gap",t.min_gap?J(*t.min_gap):J(nullptr)},{"cancelled",t.cancelled},
            {"b_compare_seen",t.b_compare_seen},{"b_compare_match",t.b_compare_match}});
    }
    return {{"present",present},{"valid",present&&began&&closed&&!invalid},{"closed",closed},{"reason",reason},{"scope",scope},
        {"run_id",run},{"task_id",task},{"summary",summary},{"wire_sha256",sha256(wire.dump())},{"timing",std::move(timing)}};
}

bool verify(const J& raw,const J& frozen,S& why)try{
    if(!raw.value("present",false)||!raw.value("valid",false)||!raw.value("closed",false)||
       raw.at("scope")!=frozen.at("scope")||raw.at("wire_sha256")!=frozen.at("wire_sha256"))bad("S12 actual wire plan/manifest differs from reviewed declaration");
    const auto& summary=raw.at("summary");const auto& plan=frozen.at("plan");const auto& timing=raw.at("timing");
    if(!plan.is_array()||plan.empty()||plan.size()>128||!timing.is_array()||timing.size()!=plan.size()||
       number(summary,"aw")!=plan.size()||number(summary,"b")!=plan.size()||
       number(summary,"errors")||number(summary,"pending")||number(summary,"cancelled"))bad("S12 actual reviewed plan did not finish every burst");
    U beats=0;std::optional<U> last_b,epoch;
    for(std::size_t i=0;i<plan.size();i++){
        auto& p=plan[i];auto& t=timing[i];beats+=p.at("data_bits").size();
        auto offer=number(t,"aw_offer_tick"),aw_tick=number(t,"aw_tick"),ba=number(t,"b_available_tick"),bt=number(t,"b_tick");
        if(aw_tick<offer||ba<aw_tick||bt<ba||t.at("id_bits")!=p.at("id_bits")||t.at("cancelled")==true||
           t.at("b_compare_seen")!=true||t.at("b_compare_match")!=true||
           (epoch&&*epoch!=number(t,"epoch"))||number(t,"min_w_gap")<number(p,"w_gap")||bt-ba<number(p,"b_stall"))
            bad("S12 actual burst scope/physical independent stall receipt differs");
        if(last_b){
            if(offer<=*last_b||offer-*last_b-1<number(p,"aw_gap"))bad("S12 actual AW gap shorter than reviewed plan");
        }else if(offer<number(p,"aw_gap"))bad("S12 actual initial AW gap shorter than reviewed plan");
        last_b=bt;epoch=number(t,"epoch");
    }
    if(number(summary,"w_beats")!=beats||number(summary,"w_offers")!=beats)bad("S12 actual physical W count differs from reviewed plan");
    why.clear();return true;
}catch(const std::exception& error){why=error.what();return false;}
}
