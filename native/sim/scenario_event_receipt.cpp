#include "sim/scenario_event_receipt.hpp"
#include "core/scenario_events.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <array>
#include <deque>
#include <charconv>
#include <istream>
#include <map>
#include <set>
#include <stdexcept>

namespace svut::sim::scenario_receipt {
namespace ep=scenarios::event_plan;
using J=nlohmann::json;using V=std::string_view;using std::string;using U=std::uint64_t;
namespace {
[[noreturn]] void bad(V msg){throw std::invalid_argument(string(msg));}
U decimal(V text){
    U n=0;auto r=std::from_chars(text.data(),text.data()+text.size(),n);
    if(text.empty()||r.ec!=std::errc{}||r.ptr!=text.data()+text.size())bad("nondecimal physical counter");
    return n;
}
int nibble(char x){if(x>='0'&&x<='9')return x-'0';if(x>='a'&&x<='f')return x-'a'+10;bad("invalid actual hex pins");}
void set_bit(string& s,unsigned offset){
    auto p=s.size()-1-offset/4;s[p]="0123456789abcdef"[nibble(s[p])|(1u<<(offset%4))];
}
bool bit(V s,unsigned off){return (nibble(s[s.size()-1-off/4])>>(off%4))&1;}
unsigned pin_offset(const J& l,const J& name){
    for(const auto& f:l.at("fields"))if(f.at("role")=="data"&&f.at("name")==name&&f.at("width")==1)return f.at("offset").get<unsigned>();
    bad("missing one-bit physical pin");
}
struct Counts {
    U drive=0,accept=0,complete=0,cancel=0;
    bool operator==(const Counts&)const=default;
    U get(ep::Stage s)const {
        switch(s){case ep::Stage::Drive:return drive;case ep::Stage::Accept:return accept;case ep::Stage::Complete:return complete;default:bad("invalid event stage");}
    }
};
struct Sample {
    U n=0,epoch=0,tick=0,line=0,column=0;
    Counts c;
    bool rv=false,rr=false,ov=false,ready=false;
    string pins;
};
Sample sample(V line,unsigned digits){
    constexpr V prefix="[S05_TICK_V1] ";if(!line.starts_with(prefix))bad("wrong tick grammar");
    line.remove_prefix(prefix.size());
    auto value=[&](V key){
        if(!line.starts_with(key))bad("tick field missing or unordered");
        line.remove_prefix(key.size());auto sep=line.find(' ');auto val=line.substr(0,sep);
        line=sep==V::npos?V{}:line.substr(sep+1);if(val.empty())bad("empty tick field");return val;
    };
    auto b=[&](V key){auto s=value(key);if(s!="0"&&s!="1")bad("unknown sampled handshake");return s=="1";};
    Sample s;s.n=decimal(value("N="));s.epoch=decimal(value("EPOCH="));s.tick=decimal(value("TICK="));
    s.line=decimal(value("LINE="));s.column=decimal(value("COL="));s.c.drive=decimal(value("DRIVE="));s.c.accept=decimal(value("ACCEPT="));
    s.c.complete=decimal(value("COMPLETE="));s.c.cancel=decimal(value("CANCEL="));s.rv=b("RV=");s.rr=b("RR=");s.ov=b("OV=");s.ready=b("OR=");
    auto pins=value("PINS=");if(!line.empty()||pins.size()!=digits||pins.find_first_not_of("0123456789abcdef")!=V::npos)bad("invalid tick pins width/state");
    s.pins=pins;return s;
}
struct Vm {
    const J& layout;
    std::vector<ep::Instruction> instructions;
    std::vector<V> rows;
    std::map<std::pair<ep::Stage,U>,std::vector<unsigned>> overrideRows;
    struct Lane {
        unsigned pc=0,end=0,elapsed=0;
        std::optional<ep::Op> wait;
        U beforeDrive=0,beforeAccept=0;
        std::array<unsigned,ep::max_resources+1> held{};
    };
    std::vector<Lane> lanes;
    std::array<unsigned,ep::max_resources+1> capacity{},used{};
    std::deque<string> resourceProof;
    unsigned joinPc=0,groupSteps=0,resourceTransitions=0;
    string current,requestMask;
    Counts count;
    unsigned width,digits,budget,validOff,readyOff,activeOff,markerOff;
    unsigned pc=0,elapsed=0;
    U ticks=0,beforeDrive=0,beforeAccept=0;
    unsigned sourceLine=0,column=0,planned=0;
    bool waiting=false;
    string stop;
    explicit Vm(const scenarios::Bundle& b):layout(b.layout),
        width(layout.at("word_bits").get<unsigned>()),digits((width+3)/4),budget(layout.at("maximum_runtime_ticks").get<unsigned>()),
        validOff(pin_offset(layout,layout.at("handshake").at("request_valid"))),
        readyOff(pin_offset(layout,layout.at("handshake").at("response_ready"))),
        activeOff(width-2),markerOff(width-1){
        current.assign(digits,'0');requestMask=current;set_bit(current,markerOff);
        std::set<string> owned;
        for(const auto* k:{"request_valid","request_epoch","request_seq"}){
            auto v=layout.at("handshake").find(k);if(v!=layout.at("handshake").end()&&v->is_string())owned.insert(v->get<string>());
        }
        for(const auto& n:layout.at("handshake").at("request_payload"))owned.insert(n.get<string>());
        for(const auto& f:layout.at("fields"))if(f.at("role")=="data"&&owned.contains(f.at("name").get<string>())){
            auto off=f.at("offset").get<unsigned>();for(unsigned i=0;i<f.at("width").get<unsigned>();++i)set_bit(requestMask,off+i);
        }
        V vector=b.memh;
        while(!vector.empty()){auto n=vector.find('\n');if(n!=digits)bad("invalid reviewed payload width");rows.push_back(vector.substr(0,n));vector.remove_prefix(n+1);}
        V source=b.program;
        while(!source.empty()){auto n=source.find('\n');if(n!=ep::word_digits)bad("invalid reviewed program row");
            auto i=ep::decode(source.substr(0,n));instructions.push_back(i);source.remove_prefix(n+1);
            if(i.op==ep::Op::Send)++planned;
            if(i.op==ep::Op::Override)overrideRows[{i.stage,i.target}].push_back(i.index);
            if(i.op==ep::Op::Resource){
                if(!i.index||i.index>ep::max_resources||!i.target||i.target>65535||capacity[i.index])bad("invalid reviewed resource");
                capacity[i.index]=i.target;
            }
        }
        if(planned!=layout.at("program").at("planned_sends").get<unsigned>())bad("invalid reviewed send count");
        seek();
    }
    void apply(unsigned index){
        if(index+1>=rows.size())bad("invalid reviewed write mask");
        auto val=rows[index],mask=rows[index+1];
        for(unsigned i=0;i<digits;++i)current[i]="0123456789abcdef"[(nibble(current[i])&~nibble(mask[i]))|(nibble(val[i])&nibble(mask[i]))];
    }
    void clear_request(){
        for(unsigned i=0;i<digits;++i)current[i]="0123456789abcdef"[nibble(current[i])&~nibble(requestMask[i])];
        auto p=digits-1-activeOff/4;current[p]="0123456789abcdef"[nibble(current[p])&~(1u<<(activeOff%4))];
    }
    void offer(const ep::Instruction& i,U drive,U accept){
        beforeDrive=drive;beforeAccept=accept;apply(i.index);
        for(auto [stage,ordinal]:{std::pair{ep::Stage::Drive,drive+1},std::pair{ep::Stage::Accept,accept+1}})
            if(auto it=overrideRows.find({stage,ordinal});it!=overrideRows.end())for(auto ref:it->second)apply(ref);
    }
    void location(const ep::Instruction& i){sourceLine=i.line;column=i.column;}
    string waitReason(ep::Stage stage){
        switch(stage){case ep::Stage::Drive:return "WAIT_DRIVE_TIMEOUT";case ep::Stage::Accept:return "WAIT_ACCEPT_TIMEOUT";
        case ep::Stage::Complete:return "WAIT_COMPLETE_TIMEOUT";default:bad("invalid wait stage");}
    }
    void resource(unsigned lane,const ep::Instruction& i,bool acquire){
        // Expected independent transition order. The actual VM must also
        // emit this exact resource receipt; a missing row cannot pass.
        resourceProof.push_back("[S07_RESOURCE_V1] N="+std::to_string(ticks)+" LANE="+std::to_string(lane)+
            " ID="+std::to_string(i.index)+" ACTION="+(acquire?"ACQUIRE":"RELEASE")+" UNITS="+std::to_string(i.target)+
            " USED="+std::to_string(used[i.index])+" LINE="+std::to_string(i.line)+" COL="+std::to_string(i.column));
    }
    void witness_resource(V line){
        if(resourceProof.empty()||resourceProof.front()!=line)bad("actual resource trace contradicts reviewed occupancy/order");
        resourceProof.pop_front();++resourceTransitions;
    }
    void startGroup(const ep::Instruction& i){
        if(!lanes.empty()||i.index<2||i.index>ep::max_lanes||i.target<=pc||i.target>=instructions.size())bad("reviewed fork range invalid");
        for(auto n:used)if(n)bad("reviewed resource leak before fork");
        joinPc=i.target;auto cursor=pc+1;groupSteps=0;
        for(unsigned lane=0;lane<i.index;++lane){
            if(cursor>=joinPc)bad("reviewed lane range missing");
            const auto& mark=instructions[cursor];
            if(mark.op!=ep::Op::Lane||mark.index!=lane||mark.target<=cursor+1||mark.target>joinPc)bad("reviewed lane range invalid");
            Lane state;state.pc=cursor+1;state.end=mark.target;lanes.push_back(state);cursor=mark.target;
        }
        if(cursor!=joinPc||instructions[joinPc].op!=ep::Op::Join||instructions[joinPc].target!=pc)bad("reviewed join identity invalid");
    }
    bool settleGroup(){
        bool progress=true;
        while(progress&&stop.empty()){
            progress=false;
            for(unsigned lane=0;lane<lanes.size()&&stop.empty();++lane){
                auto& l=lanes[lane];
                if(l.pc>=l.end||(l.wait&&*l.wait!=ep::Op::Acquire))continue;
                const auto& i=instructions.at(l.pc);location(i);
                if(!l.wait){l.elapsed=0;if(++groupSteps>2*instructions.size()){stop="ACTION_BUDGET";break;}}
                switch(i.op){
                case ep::Op::Set:apply(i.index);++l.pc;progress=true;break;
                case ep::Op::Send:
                    l.beforeDrive=count.drive;l.beforeAccept=count.accept;offer(i,count.drive,count.accept);
                    l.wait=ep::Op::Send;progress=true;break;
                case ep::Op::Await:
                    if(count.get(i.stage)>=i.target)++l.pc;else l.wait=ep::Op::Await;
                    progress=true;break;
                case ep::Op::Delay:l.wait=ep::Op::Delay;progress=true;break;
                case ep::Op::Acquire:
                    if(!i.index||i.index>ep::max_resources||!i.target||i.target>capacity[i.index])bad("invalid reviewed acquisition");
                    if(used[i.index]<=capacity[i.index]-i.target){
                        l.held[i.index]+=i.target;used[i.index]+=i.target;resource(lane,i,true);
                        l.wait.reset();++l.pc;progress=true;
                    }else l.wait=ep::Op::Acquire;
                    break;
                case ep::Op::Release:
                    if(!i.index||i.index>ep::max_resources||!i.target||i.target>l.held[i.index]||i.target>used[i.index])bad("invalid reviewed release");
                    l.held[i.index]-=i.target;used[i.index]-=i.target;resource(lane,i,false);++l.pc;progress=true;break;
                default:bad("invalid reviewed lane opcode");
                }
            }
        }
        if(!stop.empty())return false;
        auto primary=lanes.size();bool resourcesOnly=true;
        for(unsigned lane=0;lane<lanes.size();++lane)if(lanes[lane].pc<lanes[lane].end){
            if(primary==lanes.size())primary=lane;
            if(lanes[lane].wait!=ep::Op::Acquire)resourcesOnly=false;
        }
        if(primary==lanes.size()){
            for(auto n:used)if(n)bad("reviewed resource leak at join");
            location(instructions[joinPc]);pc=joinPc+1;lanes.clear();waiting=false;return true;
        }
        location(instructions[lanes[primary].pc]);
        if(resourcesOnly){stop="RESOURCE_DEADLOCK";return false;}
        for(auto& l:lanes)if(l.wait==ep::Op::Acquire){
            const auto& i=instructions.at(l.pc);
            if(l.elapsed>=i.bound){location(i);stop="RESOURCE_TIMEOUT";return false;}
        }
        waiting=true;if(ticks>=budget)stop="BUDGET";
        return false;
    }
    void finishGroupTick(){
        for(auto& l:lanes){
            if(!l.wait||!stop.empty())continue;
            const auto& i=instructions.at(l.pc);bool done=false;
            switch(*l.wait){
            case ep::Op::Send:
                done=count.accept==l.beforeAccept+1;
                if(done){if(count.drive!=l.beforeDrive+1)bad("group physical OFFER mismatch");clear_request();}
                else if(l.elapsed>=i.bound){location(i);stop="WAIT_READY_TIMEOUT";}
                break;
            case ep::Op::Await:
                done=count.get(i.stage)>=i.target;
                if(!done&&l.elapsed>=i.bound){location(i);stop=waitReason(i.stage);}
                break;
            case ep::Op::Delay:done=l.elapsed+1>=i.bound;break;
            case ep::Op::Acquire:break;
            default:bad("invalid reviewed lane wait");
            }
            if(done){++l.pc;l.wait.reset();l.elapsed=0;}else ++l.elapsed;
        }
        if(stop.empty()&&settleGroup())seek();
    }
    void seek(){
        waiting=false;elapsed=0;
        while(pc<instructions.size()){
            const auto& i=instructions[pc];sourceLine=i.line;column=i.column;
            switch(i.op){
            case ep::Op::Set:apply(i.index);break;
            case ep::Op::Override:case ep::Op::Cover:case ep::Op::Resource:break;
            case ep::Op::Send:
                offer(i,count.drive,count.accept);waiting=true;break;
            case ep::Op::Await:waiting=count.get(i.stage)<i.target;break;
            case ep::Op::Delay:waiting=i.bound!=0;break;
            case ep::Op::Fork:startGroup(i);if(!settleGroup())return;continue;
            default:bad("lane-only operation outside reviewed group");
            }
            if(waiting){if(ticks>=budget)stop="BUDGET";return;}
            ++pc;
        }
        if(count.accept>count.complete+count.cancel){
            waiting=true;if(ticks>=budget)stop="BUDGET";
        }else stop=(count.drive==planned&&count.accept==planned&&count.accept==count.complete+count.cancel)?"OK":"PLAN_INCOMPLETE";
    }
    void observe(const Sample& s,const Counts& actual){
        if(!resourceProof.empty())bad("missing resource transition before physical sample");
        if(!stop.empty()||!waiting||s.n!=ticks+1||s.n>budget||s.line!=sourceLine||s.column!=column||
           s.pins!=current||actual!=s.c||s.rv!=bit(s.pins,validOff)||s.ready!=bit(s.pins,readyOff)||
           s.c.drive<count.drive||s.c.drive>count.drive+1||s.c.accept!=count.accept+U(s.rv&&s.rr)||
           s.c.complete!=count.complete+U(s.ov&&s.ready)||s.c.cancel<count.cancel||
           s.c.complete+s.c.cancel>s.c.accept)bad("actual tick contradicts reviewed program or P08/E03 counters");
        count=s.c;++ticks;
        if(!lanes.empty()){finishGroupTick();return;}
        if(pc>=instructions.size()){seek();return;}
        const auto& i=instructions[pc];
        bool done=false;
        if(i.op==ep::Op::Send){
            done=count.accept==beforeAccept+1;
            if(done){
                if(count.drive!=beforeDrive+1)bad("physical drive ordinal mismatch");
                clear_request();
            }else if(elapsed>=i.bound)stop="WAIT_READY_TIMEOUT";
        }else if(i.op==ep::Op::Await){
            done=count.get(i.stage)>=i.target;
            if(!done&&elapsed>=i.bound)stop=waitReason(i.stage);
        }else if(i.op==ep::Op::Delay)done=elapsed+1>=i.bound;
        else bad("unexpected non-timed instruction");
        ++elapsed;
        if(!stop.empty())return;
        if(done){++pc;seek();}
        else if(ticks>=budget)stop="BUDGET";
    }
};
bool same_numeric(const J& j,const char* key,U n){
    auto it=j.find(key);return it!=j.end()&&it->is_number_unsigned()&&it->get<U>()==n;
}
J event_key(const events::Event& e){
    return {{"event_seq",e.seq},{"epoch",e.epoch?J(*e.epoch):J(nullptr)},
        {"tick",e.tick?J(*e.tick):J(nullptr)},{"input_seq",e.input_seq?J(*e.input_seq):J(nullptr)}};
}
}
Result review(const scenarios::Bundle& product,std::istream& log,const J& actual,const audit::Result& raw,const string& run,const string& task){
    const auto& l=product.layout;
    Result out;J cover=l.at("program").at("cover");
    for(auto& x:cover){x["hit"]=false;x["physical_event"]=nullptr;}
    Counts c,verifiedPrefix;U ticks=0,traceRows=0;unsigned transitions=0;string traceError;
    try{
        Vm vm(product);
        std::map<std::pair<string,U>,std::size_t> coverIndex;
        for(std::size_t i=0;i<cover.size();++i)coverIndex[{cover[i].at("stage").get<string>(),cover[i].at("ordinal").get<U>()}]=i;
        std::set<std::pair<U,U>> pending;
        std::optional<std::pair<U,U>> lastCoord,edgeEvents;
        bool stopped=false;
        for(string line;std::getline(log,line);){
            if(line.ends_with('\r'))line.pop_back();
            if(line.size()>events::max_line)bad("oversized raw trace line");
            if(line.starts_with("[SVUT_EVENT_V2] ")){
                auto e=events::parse(line);if(!e)bad("invalid original E03 row");
                ep::Stage stage=ep::Stage::None;
                if(e->kind=="OFFER"){++c.drive;stage=ep::Stage::Drive;}
                else if(e->kind=="ACCEPT"){++c.accept;stage=ep::Stage::Accept;
                    if(!e->epoch||!e->input_seq||!pending.emplace(*e->epoch,*e->input_seq).second)bad("duplicate or absent ACCEPT identity");
                }else if(e->kind=="COMPLETE"){++c.complete;stage=ep::Stage::Complete;
                    if(!e->epoch||!e->input_seq||pending.erase({*e->epoch,*e->input_seq})!=1)bad("COMPLETE without matching ACCEPT");
                }else if(e->kind=="CANCEL"&&e->input_seq){
                    ++c.cancel;if(!e->epoch||pending.erase({*e->epoch,*e->input_seq})!=1)bad("CANCEL without matching ACCEPT");
                }else continue;
                if(stopped||e->run!=run||e->task!=task||e->domain!=l.at("clock").at("name").get<string>()||
                   e->channel!="default"||!e->epoch||!e->tick)bad("physical event scope mismatch");
                auto coord=std::pair{*e->epoch,*e->tick};
                if(edgeEvents&&*edgeEvents!=coord)bad("missing same-sample handshake trace");
                edgeEvents=coord;
                if(stage!=ep::Stage::None){
                    if(c.get(stage)>scenarios::max_cycles)bad("physical event budget exceeded");
                    if(auto target=coverIndex.find({string(ep::name(stage)),c.get(stage)});target!=coverIndex.end()){
                        cover[target->second]["hit"]=true;cover[target->second]["physical_event"]=event_key(*e);
                    }
                }
            }else if(line.starts_with("[S07_RESOURCE_V1] ")){
                if(stopped)bad("resource transition after explicit stop");
                vm.witness_resource(line);transitions=vm.resourceTransitions;
            }else if(line.starts_with("[S05_TICK_V1] ")){
                if(stopped)bad("tick after explicit stop");
                auto s=sample(line,vm.digits);++traceRows;
                auto coord=std::pair{s.epoch,s.tick};
                if(lastCoord&&(coord.first!=lastCoord->first||coord.second!=lastCoord->second+1))bad("physical sample skipped or stale");
                if(edgeEvents&&*edgeEvents!=coord)bad("P08 event/tick sample mismatch");
                vm.observe(s,c);edgeEvents.reset();lastCoord=coord;ticks=vm.ticks;verifiedPrefix=vm.count;
            }else if(line.starts_with("[SVUT_S05_STOP_V1] ")){
                if(stopped||edgeEvents)bad("incomplete physical tick at stop");
                stopped=true;
            }
        }
        if(log.bad()||!stopped||edgeEvents||vm.stop.empty()||!vm.resourceProof.empty()||!raw.scenario_event||!raw.scenario_event->closed)
            bad("missing complete original schedule-stop proof");
        const auto& e=*raw.scenario_event;
        if(e.layout!=l.at("layout_sha256").get<string>()||e.program!=l.at("program").at("program_sha256").get<string>()||
            actual.at("schema")!="svut.scenario.run.v2"||actual.at("layout_sha256")!=l.at("layout_sha256")||
            actual.at("program_sha256")!=l.at("program").at("program_sha256")||
            actual.at("runtime_fnv64")!=l.at("runtime_fnv64")||actual.at("program_fnv64")!=l.at("program").at("runtime_fnv64")||
            actual.at("rows")!=l.at("total_cycles")||e.state!=actual.at("state").get<string>()||e.reason!=actual.at("reason").get<string>()||
            e.reason!=vm.stop||e.ticks!=vm.ticks||e.line!=vm.sourceLine||e.column!=vm.column||
            Counts{e.drive,e.accepted,e.completed,e.cancelled}!=vm.count||
            !same_numeric(actual,"ticks",e.ticks)||!same_numeric(actual,"drive",e.drive)||!same_numeric(actual,"accepted",e.accepted)||
            !same_numeric(actual,"completed",e.completed)||!same_numeric(actual,"cancelled",e.cancelled)||
            !same_numeric(actual,"line",e.line)||!same_numeric(actual,"column",e.column))
            bad("scenario plan, wire trace, raw stop and separate simulator receipt disagree");
        if(!raw.elastic||!raw.events.complete()||!raw.saw_terminal||raw.events.run!=run||raw.events.task!=task||
            Counts{raw.elastic->offered,raw.elastic->accepted,raw.elastic->completed,raw.elastic->cancelled}!=vm.count)
            bad("original E03/P08 physical receipt incomplete or inconsistent");
        out.verified=true;out.complete=e.state=="COMPLETE"&&e.reason=="OK"&&vm.stop=="OK";
    }catch(const std::exception& ex){traceError=ex.what();}
    // Only a fully verified prefix permits exact ordinal coverage claims.
    // Raw evidence remains linked even if the producer aborted before STOP.
    if(!out.verified)for(auto& x:cover){x["hit"]=false;x["physical_event"]=nullptr;}
    const auto status=out.verified?(out.complete?"COMPLETE":"FAIL"):"UNVERIFIED";
    const string reason=out.verified?actual.at("reason").get<string>():"PHYSICAL_PROOF_UNVERIFIED";
    out.report={{"status",status},{"reason",reason},{"prefix_verified",out.verified},{"trace_error",traceError},
        {"ticks",ticks},{"trace_rows",traceRows},{"drive",verifiedPrefix.drive},{"accept",verifiedPrefix.accept},
        {"complete",verifiedPrefix.complete},{"cancel",verifiedPrefix.cancel},{"cover",cover}};
    if(l.at("program").value("parallel",false))out.report["parallel"]={{"actual_resource_transitions",transitions},{"proof_verified",out.verified}};
    return out;
}
}
