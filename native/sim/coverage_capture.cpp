#include "sim/coverage_capture.hpp"
#include "core/scenario_coverage.hpp"
#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "sim/judge.hpp"
#include "sim/trust_identity.hpp"
#include "third_party/picosha2.h"
#include <array>
#include <algorithm>
#include <charconv>
#include <deque>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>
namespace svut::coverage {
namespace {
using J=nlohmann::json;using U=std::uint64_t;using S=std::string;using V=std::string_view;
namespace fs=std::filesystem;
constexpr V begin="[SVUT_COVERAGE_BEGIN_V1] ",row="[SVUT_COVERAGE_ROW_V1] ",end="[SVUT_COVERAGE_END_V1] COUNT=";
constexpr U max_bytes=512ULL*1024*1024, max_rows=1000000, max_keys=150000, max_material=64ULL*1024*1024;
[[noreturn]] void bad(V text){throw std::invalid_argument(S(text));}
bool regular(const fs::path& path){std::error_code ec;return fs::is_regular_file(fs::symlink_status(path,ec))&&!ec;}
bool hex(V s){return s.size()==64&&std::all_of(s.begin(),s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});}
std::optional<U> optnum(const J& j){if(j.is_null())return {};if(!j.is_number_unsigned())bad("invalid nonnegative numeric coverage key");return j.get<U>();}
S opttext(const J& j){if(j.is_null())return {};if(!j.is_string())bad("invalid coverage token");auto s=j.get<S>();if(s.empty()||s.size()>1024)return {};return s;}
bool bits(V s,unsigned width){return s.size()==width&&std::all_of(s.begin(),s.end(),[](char c){return c=='0'||c=='1'||c=='x'||c=='z';});}
bool known(V s){return s.find_first_not_of("01")==V::npos;}
J num(const std::optional<U>& v){return v?J(*v):J(nullptr);}
J txt(V s){return s.empty()?J(nullptr):J(s);}
void exact_keys(const J& j,std::initializer_list<V> names){
    if(!j.is_object()||j.size()!=names.size())bad("unexpected coverage fields");
    for(auto k:names)if(!j.contains(S(k)))bad("missing coverage field "+S(k));
}
J bounded_json(const fs::path& p,U limit=8*1024*1024){
 if(!regular(p)||fs::file_size(p)>limit)bad("missing/oversized evidence JSON");
 auto before=sha256_file(p);std::ifstream in(p,std::ios::binary);S bytes{std::istreambuf_iterator<char>(in),{}};
 if(in.bad()||bytes.size()>limit||sha256(bytes)!=before||sha256_file(p)!=before)bad("evidence JSON changed while reading");
 return ir::parse(bytes,sv::utf8(p));
}
struct Key {
 S domain,channel;U epoch=0,input=0;
 auto operator<=>(const Key&)const=default;
};
struct Beat {
 Key key;U beat=0;
 auto operator<=>(const Beat&)const=default;
};
struct Field {
 Beat beat;S field;
 auto operator<=>(const Field&)const=default;
};
struct Regulation {
 S state,result;bool diff=false;S mask;
};
struct Sample {
 S phase,domain,channel;U event=0,epoch=0,tick=0;
 std::optional<U> input,beat,stall;
 bool reset=false;
 std::optional<Key> key;
 std::map<S,S> values;
};
struct Aggregate {
 U required=0,checked=0,missed=0,unknown=0,diff=0,waived=0,unreached=0;
};
using Rule=std::tuple<S,U,S>;
std::optional<Key> key(const events::Event& e){
 if(!e.epoch||!e.input_seq||e.domain.empty()||e.channel.empty())return {};
 return Key{e.domain,e.channel,*e.epoch,*e.input_seq};
}
S mask_hex(V binary){
 S out;unsigned nib=0,p=0;
 for(auto i=binary.rbegin();i!=binary.rend();++i){if(*i=='1')nib|=1u<<p;if(++p==4){out.push_back("0123456789abcdef"[nib]);nib=p=0;}}
 if(p)out.push_back("0123456789abcdef"[nib]);
 std::reverse(out.begin(),out.end());auto n=out.find_first_not_of('0');return n==S::npos?"0":out.substr(n);
}
S normalize_hex(S value){for(auto& c:value)if(c>='A'&&c<='F')c=char(c-'A'+'a');auto p=value.find_first_not_of('0');return p==S::npos?"0":value.substr(p);}
struct Analysis {
 const Plan& plan;
 bool began=false,closed=false,gen_seen=false,reset_seen=false,unmatched_original=false,obligation_end=false;
 U records=0,generated=0,offers=0,offer_aborted=0,available=0,material=0;
 std::optional<std::size_t> held;
 std::optional<events::Event> pending;
 std::set<Key> accepted,accepted_cancelled,faults;
 std::set<Beat> planned,expected_beats,completed,cancelled;
 std::map<Field,Regulation> regs;
 std::vector<Sample> samples;
 std::map<Key,std::size_t> accept_samples;
 bool unlinked_failure=false;
 explicit Analysis(const Plan& p):plan(p){}
 bool elastic()const{return plan.mode!="fixed_latency";}
 static bool correlated(V kind){return kind=="OFFER"||kind=="ACCEPT"||kind=="COMPLETE"||kind=="CANCEL"||kind=="COMPARE"||
   kind=="EXPECT"||kind=="AVAILABLE"||kind=="TIMEOUT"||kind=="ISSUE";}
 void account(U bytes){if(bytes>max_material||material>max_material-bytes)bad("coverage sample storage budget exceeded");material+=bytes;}
 void check_size()const{if(samples.size()>max_keys*3||accepted.size()>max_keys||planned.size()>max_keys*4||regs.size()>max_keys*4)bad("coverage identity budget exceeded");}
 void raw_event(events::Event e){
    if(pending)bad("missing corresponding coverage capture record");
    if(correlated(e.kind)){
       if(began&&!closed){e.wire.clear();pending=std::move(e);}
       else unmatched_original=true;
    }
 }
 void values(Sample& s,const J& j){
    if(!j.is_object())bad("missing physical values");
    for(auto& [id,v]:j.items()){
       auto p=plan.ports.find(id);if(p==plan.ports.end()||!v.is_string())bad("undeclared sampled port");
       auto data=v.get<S>();if(!bits(data,p->second.width))bad("sampled physical width/four-state mismatch");
       if(p->second.direction=="output"&&s.phase!="complete")bad("output sampled outside physical completion");
       account(id.size()+data.size()+96);s.values.emplace(id,std::move(data));
    }
    for(auto& [id,p]:plan.ports)if((p.direction=="input"||s.phase=="complete")&&!s.values.contains(id))
       bad("missing physical sampled port "+id);
 }
 Sample sample(const events::Event& e,V phase,const J& v){
    if(e.domain!=plan.domain||!e.epoch||!e.tick||e.channel.empty()||e.result!="OK")bad("invalid physical sampled stage");
    Sample s;s.phase=phase;s.domain=e.domain;s.channel=e.channel;s.event=e.seq;s.epoch=*e.epoch;s.tick=*e.tick;
    s.input=e.input_seq;s.beat=e.beat;s.key=key(e);account(s.domain.size()+s.channel.size()+192);values(s,v);
    return s;
 }
 void consume_event(const J& j){
    if(!pending)bad("capture has no adjacent original E03 event");
    auto e=std::move(*pending);pending.reset();
    if(j.at("event_seq")!=e.seq||j.at("kind")!=e.kind||j.at("state")!=e.result||j.at("domain")!=txt(e.domain)||
       j.at("channel")!=txt(e.channel)||j.at("epoch")!=num(e.epoch)||j.at("tick")!=num(e.tick)||
       j.at("input_seq")!=num(e.input_seq)||j.at("beat")!=num(e.beat)||j.at("field")!=txt(e.field))
        bad("coverage capture/raw E03 identity differs");
    auto k=key(e);
    if(e.kind=="OFFER"){
       if(!elastic()||k||held)bad("duplicate or invalid physical offer");
       auto s=sample(e,"drive",j.at("values"));
       held=samples.size();samples.push_back(std::move(s));++offers;
    }else if(e.kind=="ACCEPT"){
       if(!k||!accepted.insert(*k).second)bad("duplicate or missing ACCEPT key");
       auto s=sample(e,"accept",j.at("values"));s.reset=reset_seen;reset_seen=false;
       if(elastic()){
          if(!held)bad("ACCEPT missing corresponding physical OFFER");
          auto& offer=samples.at(*held);
          if(offer.domain!=s.domain||offer.channel!=s.channel||offer.epoch!=s.epoch||offer.tick>s.tick)
              bad("OFFER/ACCEPT timing/identity mismatch");
          offer.key=*k; // original OFFER input_seq remains null; association is separate
          s.stall=s.tick-offer.tick;
          held.reset();
       }
       accept_samples.emplace(*k,samples.size());samples.push_back(std::move(s));
    }else if(e.kind=="COMPLETE"){
       if(!k||!e.beat||!accepted.contains(*k))bad("completion missing physical input");
       Beat b{*k,*e.beat};
       if(!planned.contains(b)||cancelled.contains(b)||!completed.insert(b).second)bad("duplicate/cancelled/unplanned completion");
       auto s=sample(e,"complete",j.at("values"));
       auto& in=samples.at(accept_samples.at(*k));
       if(s.tick<in.tick)bad("completion preceding actual ACCEPT");
       // COMPLETE samples the accepted origin input, current physical output.
       for(auto& [id,p]:plan.ports)if(p.direction=="input"&&s.values.at(id)!=in.values.at(id))
          bad("COMPLETE input snapshot contradicts physical ACCEPT");
       samples.push_back(std::move(s));
    }else{
       if(!j.at("values").is_object()||!j.at("values").empty())bad("nonsampling row supplied invented physical values");
       if(e.kind=="AVAILABLE"){if(!k||!accepted.contains(*k))bad("availability without ACCEPT");++available;}
       if(e.kind=="EXPECT"){
          if(!k||!e.beat||!planned.contains(Beat{*k,*e.beat})||
             !expected_beats.insert(Beat{*k,*e.beat}).second||
             (e.field!="F08_SCHEDULED_BEAT"&&e.field!="COVERAGE_SCHEDULED_BEAT"))
             bad("physical fixed schedule/plan key mismatch");
       }
       if(e.kind=="CANCEL"){
           if(!k){
              if(e.field!="OFFER_RESET"||!elastic()||!held)bad("unbound offer abort");
              ++offer_aborted;held.reset();
           }else{
              if(!e.beat||!accepted.contains(*k))bad("cancel missing planned physical key");
              Beat b{*k,*e.beat};if(!planned.contains(b)||completed.contains(b)||!cancelled.insert(b).second)
                  bad("duplicate/completed/unplanned cancel");
              accepted_cancelled.insert(*k);
           }
       }
       if(e.kind=="COMPARE"){
          if(!k||!e.beat||!accepted.contains(*k)||!e.mask||!e.expected||!e.actual)bad("unattributed compare");
          Beat b{*k,*e.beat};if(!completed.contains(b)||cancelled.contains(b))bad("compare without physical completion");
          Field f{b,e.field};auto it=regs.find(f);
          if(it!=regs.end()&&it->second.state=="required"){
             auto& r=it->second;if(!r.result.empty())bad("duplicate required field comparison");
             r.result=e.result;r.mask=mask_hex(*e.mask);
             for(std::size_t i=0;i<e.mask->size();++i)if((*e.mask)[i]=='1'&&(*e.expected)[i]!=(*e.actual)[i])r.diff=true;
          } // Optional comparisons can never establish an independent obligation.
       }
       if(events::is_failure(e.result)){
          if(k&&accepted.contains(*k))faults.insert(*k);
          else if(e.kind=="ISSUE"||e.kind=="TIMEOUT")unlinked_failure=true;
       }
    }
    check_size();
 }
 void internal(const J& j){
    if(!j.at("values").is_object()||!j.at("values").empty()||pending)bad("unbound internal capture row");
    auto kind=opttext(j.at("kind")),field=opttext(j.at("field")),state=opttext(j.at("state"));
    if(kind=="GEN_BEGIN"||kind=="GENERATED"||kind=="RESET"){
       for(auto k:{"channel","epoch","tick","input_seq","beat","field"})if(!j.at(k).is_null())bad("invented internal stage identity");
       if(state!="OK")bad("invalid internal stage");
       if(kind=="RESET"){if(j.at("domain")!=plan.domain)bad("reset domain mismatch");reset_seen=true;}
       else {if(!j.at("domain").is_null())bad("invented generated domain");
          if(kind=="GEN_BEGIN")gen_seen=true;else{if(!gen_seen)bad("generation without generator entry");++generated;}}
       return;
    }
    if(kind!="PLAN"&&kind!="REGISTER")bad("unknown coverage row");
    const auto domain=opttext(j.at("domain")),channel=opttext(j.at("channel"));
    auto epoch=optnum(j.at("epoch")),input=optnum(j.at("input_seq")),tick=optnum(j.at("tick")),beat=optnum(j.at("beat"));
    if(!epoch||!input||!tick||!beat||domain!=plan.domain||channel.empty())bad("unbound planned beat/field");
    Key k{domain,channel,*epoch,*input};Beat b{k,*beat};
    if(!accepted.contains(k)||samples.at(accept_samples.at(k)).tick!=*tick)bad("planned beat not bound to actual ACCEPT");
    if(kind=="PLAN"){
       if(state!="OK"||!field.empty()||!planned.insert(b).second)bad("duplicate malformed planned beat");
    }else{
       if(!planned.contains(b)||field.empty()||(state!="required"&&state!="waived"&&state!="unreached"&&state!="unknown")||
          !regs.emplace(Field{b,field},Regulation{state,{}}).second)bad("duplicate or unknown independent field registration");
    }
    check_size();
 }
 void consume(V line,const Request& req){
    if(line.starts_with(events::row_tag)){
       auto e=events::parse(line);if(!e)bad("malformed original E03 event");raw_event(std::move(*e));return;
    }
    if(line.starts_with(begin)){
       if(began||closed||pending||unmatched_original)bad("duplicate/late capture BEGIN");
       auto j=ir::parse(line.substr(begin.size()),"coverage BEGIN");
       exact_keys(j,{"schema","run_id","task_id","plan_sha256","mode"});
       if(j.at("schema")!="svut.coverage.capture.v1"||j.at("run_id")!=req.run||j.at("task_id")!=req.task||
          j.at("plan_sha256")!=plan.digest||j.at("mode")!=plan.mode)bad("capture declaration/run/task differs");
       began=true;return;
    }
    if(line.starts_with(row)){
       if(!began||closed||records>=max_rows)bad("capture record outside closed bounded stream");
       auto j=ir::parse(line.substr(row.size()),"coverage ROW");
       exact_keys(j,{"record_seq","kind","event_seq","domain","channel","epoch","tick","input_seq","beat","field","state","values"});
       if(j.at("record_seq")!=++records||!j.at("record_seq").is_number_unsigned())bad("missing/duplicate/out-of-order capture row");
       if(j.at("event_seq").is_null())internal(j);else consume_event(j);
       return;
    }
    if(line.starts_with(end)){
       if(!began||closed||pending)bad("malformed capture END");
       U count=0;auto x=line.substr(end.size());auto p=std::from_chars(x.data(),x.data()+x.size(),count);
       if(p.ec!=std::errc{}||p.ptr!=x.data()+x.size()||count!=records)bad("capture count mismatch");
       closed=true;return;
    }
    if(line.starts_with("[SVUT_COVERAGE_") || pending)bad("missing/malformed adjacent coverage event row");
    if(line.starts_with("[SVUT_OBLIGATIONS_END_V1] COUNT="))obligation_end=true;
 }
 void verify_physical(const audit::Result& raw){
    if(!began||!closed||pending||unmatched_original||!raw.events.complete()||!raw.saw_terminal||raw.verdict=="INVALID")
       bad("coverage/E03 stream incomplete or invalid");
    if(elastic()){
       if(!raw.elastic)bad("missing independent P08 physical summary");
       auto& e=*raw.elastic;
       if(planned.size()!=accepted.size())bad("P08 each physical ACCEPT requires one independently planned output beat");
       for(auto& k:accepted)if(!planned.contains(Beat{k,0}))bad("P08 planned beat zero missing");
       if(e.offered!=offers||e.accepted!=accepted.size()||e.completed!=completed.size()||
          e.cancelled!=accepted_cancelled.size()||e.available!=available||e.mode!=plan.mode||
          accepted.size()!=e.completed+e.cancelled+e.pending||offers<accepted.size()+offer_aborted)
           bad("coverage physical stage counts contradict independent P08 report");
    }else if(planned!=expected_beats)bad("fixed planned beats contradict actual E03 EXPECT source");
 }
 std::optional<Aggregate> obligations(const audit::Result& raw,std::set<Key>& compared,std::set<Key>& matched){
    if(raw.offline_pending||!obligation_end||raw.obligations.empty()||!raw.fields.empty())return {};
    std::map<Rule,Aggregate> actual;std::map<Rule,S> masks;
    std::map<std::pair<S,U>,std::vector<S>> declared;
    for(const auto& obligation:raw.obligations){
       Rule rule{obligation.channel,obligation.beat,obligation.name};
       if(!actual.emplace(rule,Aggregate{obligation.required,obligation.checked,obligation.missed,obligation.unknown,obligation.diff,obligation.waived,obligation.unreached}).second)
          bad("duplicate independent obligation summary");
       masks.emplace(rule,normalize_hex(obligation.mask));
       declared[{obligation.channel,obligation.beat}].push_back(obligation.name);
    }
    // Fixed non-offline reset retains predicate inactive/waived counts in
    // existing F06; required pending are removed. P08 removes every state.
    std::map<Rule,Aggregate> observed;std::map<Key,U> needed,checked,good,beats,done;
    for(const auto& b:planned){++beats[b.key];if(completed.contains(b))++done[b.key];}
    for(const auto& [f,r]:regs){
       Rule rule{f.beat.key.channel,f.beat.beat,f.field};
       auto& a=observed[rule];
       if(!actual.contains(rule))bad("registration absent from independent summary");
       if(r.state=="unknown")return {};
       const bool cancel=cancelled.contains(f.beat);
       if(cancel&&(!r.result.empty()||elastic()||r.state=="required")){
          if(!r.result.empty())bad("cancelled required field had a comparison");continue;
       }
       if(r.state=="waived"){++a.waived;continue;}
       if(r.state=="unreached"){++a.unreached;continue;}
       ++a.required;++needed[f.beat.key];
       if(r.result.empty()||r.result=="SKIP"){++a.missed;continue;}
       ++a.checked;++checked[f.beat.key];if(r.result=="MATCH")++good[f.beat.key];
       if(r.result=="UNKNOWN")++a.unknown;if(r.diff)++a.diff;
       if(masks.at(rule)!=r.mask)bad("comparison mask differs from independent field rule");
    }
    Aggregate total;
    for(const auto& [rule,a]:actual){
       auto b=observed[rule];
       if(std::tie(a.required,a.checked,a.missed,a.unknown,a.diff,a.waived,a.unreached)!=
          std::tie(b.required,b.checked,b.missed,b.unknown,b.diff,b.waived,b.unreached))
          bad("per-key F06 registration/compare counts contradict independent summary");
       total.required+=a.required;total.checked+=a.checked;total.missed+=a.missed;
       total.unknown+=a.unknown;total.diff+=a.diff;total.waived+=a.waived;total.unreached+=a.unreached;
    }
    // A registration's denominator must cover every actual planned beat for
    // each independently declared rule, not just the entries we observed.
    for(const auto& b:planned)if(auto it=declared.find({b.key.channel,b.beat});it!=declared.end())
       for(const auto& field:it->second)if(!regs.contains(Field{b,field}))bad("missing per-transaction independent rule registration");
    for(auto& k:accepted)if(!accepted_cancelled.contains(k)&&beats[k]>0&&beats[k]==done[k]&&needed[k]>0&&needed[k]==checked[k]){
       compared.insert(k);
       if(needed[k]==good[k]&&!faults.contains(k)&&!unlinked_failure)matched.insert(k);
    }
    return total;
 }
};
S known_reason="physical evidence not collected or unsupported";
J metric(std::optional<U> n,V unit,V reason={}){return {{"count",num(n)},{"unit",unit},{"reason",n?J(nullptr):J(reason.empty()?known_reason:S(reason))}};}
J rate(std::optional<U> a,std::optional<U> b,V unit){
    J r={{"numerator",num(a)},{"denominator",num(b)},{"unit",unit},{"value",nullptr}};
    if(!a||!b){r["state"]="unavailable";r["reason"]=known_reason;}
    else if(!*b){r["state"]="not_reached";r["reason"]="zero denominator";}
    else{if(*a>*b)bad("coverage conversion numerator exceeds same-unit denominator");r["state"]="available";r["reason"]=nullptr;r["value"]=double(*a)/double(*b);}
    return r;
}
J hit(bool available,U n=0,U minimum=1,J first=nullptr){
    return {{"hits",available?J(n):J(nullptr)},{"covered",available?J(n>=minimum):J(nullptr)},{"first",std::move(first)}};
}
J point_projection(const J& p,bool valid){
 return {{"id",p.at("id")},{"phase",p.at("phase")},{"disposition",p.at("disposition")},{"min_hits",p.at("min_hits")},
   {"in_denominator",p.at("disposition")=="normal"},{"reason",p.at("reason")},{"stimulated",hit(valid)},{"verified",hit(false)}};
}
J empty(const Request& req,const Plan* plan,V state,V reason,V digest={}){
    J counts=J::object();
    for(auto n:{"generated","driven","accepted","offer_aborted","accepted_cancelled","compared_transactions","matched_transactions"})
       counts[n]=metric({},"input_transaction",reason);
    for(auto n:{"planned_outputs","completed_outputs"})counts[n]=metric({},"output_beat",reason);
    for(auto n:{"required","checked","missed","unknown","diff","waived","unreached"})counts[n]=metric({},"field_obligation",reason);
    J points=J::array();if(plan)for(auto& p:plan->canonical.at("points"))points.push_back(point_projection(p,false));
    return {{"schema","svut.coverage.result.v1"},{"formal_signoff",false},{"evidence",{{"state",state},{"reason",reason},{"raw_sha256",txt(digest)},
           {"run_id",req.run},{"task_id",req.task},{"qualification","diagnostic_only"}}},{"funnel",{{"counts",counts},
           {"rates",{{"accepted_per_driven",rate({},{},"input_transaction")},{"compared_per_accepted",rate({},{},"input_transaction")},
                     {"completed_per_planned",rate({},{},"output_beat")},{"checked_per_required",rate({},{},"field_obligation")}}},
           {"configured_weights",{{"state","unavailable"},{"reason",reason},{"items",J::array()}}}}},{"points",points}};
}
int cmp(V a,V b,bool sign){if(sign&&a.front()!=b.front())return a.front()=='1'?-1:1;return a==b?0:a<b?-1:1;}
enum class Test { No, Yes, Unknown };
Test yes(bool value){return value?Test::Yes:Test::No;}
Test combine(Test a,Test b){
 if(a==Test::No||b==Test::No)return Test::No;
 return a==Test::Unknown||b==Test::Unknown?Test::Unknown:Test::Yes;
}
Test pred(const J& p,const Sample& sample){
    auto type=p.at("kind").get<S>();
    if(type=="cross"){auto result=Test::Yes;for(auto& term:p.at("terms"))result=combine(result,pred(term,sample));return result;}
    if(type=="reset")return yes(sample.reset);
    if(type=="stall")return sample.stall?yes(*sample.stall>=p.at("min_cycles").get<U>()&&*sample.stall<=p.at("max_cycles").get<U>()):Test::Unknown;
    auto i=sample.values.find(p.at("port_id").get<S>());
    if(i==sample.values.end()||!known(i->second))return Test::Unknown;
    const auto& bits=i->second;
    if(type=="value")return yes(p.at("bits")==bits);
    if(type=="range"){bool s=p.at("signed").get<bool>();return yes(cmp(bits,p.at("low_bits").get<S>(),s)>=0&&cmp(bits,p.at("high_bits").get<S>(),s)<=0);}
    if(type=="boundary"){
       auto edge=p.at("edge").get<S>();bool s=p.at("physical_signed").get<bool>();
       S expected(bits.size(),edge=="ones"||edge=="max"?'1':'0');
       if(s&&(edge=="min"||edge=="max"))expected[0]=edge=="min"?'1':'0';
       return yes(bits==expected);
    }
    return Test::Unknown;
}
J locator(const Sample& s,const Request& req,const S& digest){
    // OFFER has no input_seq in original E03; keep its original locator null
    // even when its physical request later receives an accepted key.
    return {{"run_id",req.run},{"task_id",req.task},{"domain",s.domain},{"channel",s.channel},{"epoch",s.epoch},
       {"input_seq",s.phase=="drive"?J(nullptr):num(s.input)},{"beat",num(s.beat)},{"event_seq",s.event},{"tick",s.tick},{"raw_sha256",digest}};
}
J points(const Analysis& a,const Request& req,const S& digest,bool verified,const std::set<Key>& matches){
    J out=J::array();
    for(const auto& p:a.plan.canonical.at("points")){
       auto item=point_projection(p,true);U sh=0,vh=0,sunknown=0,vunknown=0,observed=0;J sf=nullptr,vf=nullptr;
       const auto phase=p.at("phase").get<S>();const auto minimum=p.at("min_hits").get<U>();
       const auto& predicate=p.at("predicate");
       const bool sequence=predicate.at("kind")=="sequence";std::deque<const Sample*> recent;
       for(const auto& s:a.samples){
          if(s.phase!=phase)continue;
          Test test=Test::No;bool checked=false;
          if(sequence){
             if(!recent.empty()&&(recent.back()->epoch!=s.epoch||recent.back()->channel!=s.channel||recent.back()->domain!=s.domain))recent.clear();
             recent.push_back(&s);auto& terms=predicate.at("terms");while(recent.size()>terms.size())recent.pop_front();
             if(recent.size()==terms.size()){
                test=Test::Yes;checked=true;
                for(std::size_t i=0;i<terms.size();i++){test=combine(test,pred(terms[i],*recent[i]));checked=checked&&recent[i]->key&&matches.contains(*recent[i]->key);}
             }
          }else{test=pred(predicate,s);checked=s.key&&matches.contains(*s.key);}
          ++observed;
          if(test==Test::Unknown){++sunknown;if(verified&&checked)++vunknown;continue;}
          if(test!=Test::Yes)continue;
          if(++sh==1)sf=locator(s,req,digest);
          if(verified&&checked){if(++vh==1)vf=locator(s,req,digest);}
       }
       item["stimulated"]=hit(true,sh,minimum,sf);
       item["verified"]=hit(verified,vh,minimum,vf);
       item["stimulated"]["observed_samples"]=observed;
       item["stimulated"]["unknown_samples"]=sunknown;
       item["verified"]["unknown_samples"]=verified?J(vunknown):J(nullptr);
       if(sh<minimum&&sunknown){item["stimulated"]["covered"]=nullptr;item["stimulated"]["reason"]="unknown physical samples; not a known miss";}
       if(verified&&vh<minimum&&vunknown){item["verified"]["covered"]=nullptr;item["verified"]["reason"]="unknown physical samples; not a known miss";}
       if(p.at("disposition")=="illegal") {item["illegal_hits"]=sh;item["stimulated"]["covered"]=false;item["verified"]["covered"]=verified?J(false):J(nullptr);}
       if(p.at("disposition")=="ignore"||p.at("disposition")=="waiver"){item["stimulated"]["covered"]=nullptr;item["verified"]["covered"]=nullptr;}
       out.push_back(std::move(item));
    }
    return out;
}
J weights(const J& doc,V qualification){
    const auto& ext=doc.at("extensions");J rows=J::array();
    if(!ext.value("legacy",J::object()).value("stim_unparsed",false))
       for(auto& row:ext.value("managed_stimulus",J::array()))if(row.value("typ",S{})=="dist")
          rows.push_back({{"signal",row.at("sig")},{"declared_distribution",row.at("val")},{"unit","configured_weight_expression"}});
    const bool bound=qualification=="scenario_receipt_limited";
    return {{"state",rows.empty()?"unavailable":"configured"},{"reason",rows.empty()?J("no proven structured configured weights"):
        J(bound?"configured declaration bound to scenario receipt; not measured frequencies":
                "current project declared weights only; not attributed to this original run or measured frequencies")},
        {"scope",bound?"scenario_original_declaration":"current_project_declaration"},{"run_bound",bound},{"items",rows}};
}
S proof(const Request& req,const J& doc,const audit::Result& raw,const S& digest){
    // These checks never elevate the derived report to formal sign-off. A
    // detached controlled physical log is diagnostic, regardless of supplied SHA.
    if(!req.proof_dir.empty()){
       if(req.seed.empty()||req.case_name.empty()||req.task!=req.case_name+"_"+req.seed)bad("task/seed original spelling differs");
       if(!std::all_of(req.seed.begin(),req.seed.end(),[](char c){return c>='0'&&c<='9';})||
          !std::all_of(req.case_name.begin(),req.case_name.end(),sv::word))bad("unsafe original task identity");
       auto parent=fs::weakly_canonical(req.project/"sim"/"log");
       auto actual_dir=fs::weakly_canonical(req.proof_dir);
       if(actual_dir!=parent&&actual_dir.parent_path()!=parent)bad("task proof is not in this project's original log directory");
       auto candidate=req.proof_dir/("sim_"+req.task+".log");
       if(!regular(candidate)||!fs::equivalent(candidate,req.log))bad("proof does not reference selected original task log");
       S verified;auto outcome=judge::read_task(req.proof_dir,req.case_name,req.seed,req.run,&verified);
       if(verified!=digest||outcome.context.expected_event_run!=req.run||!outcome.context.reasons.empty())
           bad("original task proof missing, changed or stale");
       // The E01 proof binds raw bytes and exact launch identity, not a
       // cryptographic assertion of the current project's source.
       return "original_task_digest_verified";
    }
    if(!req.receipt.empty()){
       auto j=bounded_json(req.receipt);
       auto schema=j.value("schema",S{});
       auto seed=j.value("scenario_seed",S{});
       const bool scoped=schema=="svut.scenario.run.v2"?j.value("schedule",J::object()).value("prefix_verified",false):
          j.value("coverage_capture_scope_verified",false)||j.value("trial_scope_verified",false);
       if(!scoped||seed.empty()||!req.task.ends_with("_"+seed))bad("original scenario scope/seed not verified");
       if((schema!="svut.scenario.run.v1"&&schema!="svut.scenario.run.v2")||j.at("run_id")!=req.run||j.at("task_id")!=req.task||
          j.at("project_id")!=doc.at("project_id")||j.at("compile_identity")!=doc.at("dut").at("compile_identity")||
          j.at("capture_sha256")!=digest||j.at("raw_log_verified")!=true||j.at("raw_audit")!=audit::as_json(raw)||
          j.value("capture_overflow",false)||j.value("capture_timeout",false)||!j.value("runtime_receipt_error",S{}).empty()||
          !j.value("identity_error",S{}).empty()||!trust::valid_run(j.at("trustIdentity"),req.run))
          bad("scenario receipt is missing, changed or disagrees with actual capture");
       auto f=req.receipt.parent_path()/sv::path_from_utf8(j.at("capture_file").get<S>());
       if(!regular(f)||!fs::equivalent(f,req.log))bad("scenario receipt points to another raw capture");
       return "scenario_receipt_limited";
    }
    return "diagnostic_only";
}
}
// Hash the physical bytes in the same pass as analysis. A separate pre/post
// file digest cannot prove the transient bytes actually consumed.
std::string detail::scan_raw(std::istream& stream,std::string_view expected,
    const std::function<void(std::string_view)>& consumer,std::uint64_t limit){
    std::array<char,65536> chunk;U total=0;
    picosha2::hash256_one_by_one hash;
    S line;line.reserve(4096);
    while(stream.read(chunk.data(),chunk.size())||stream.gcount()){
        const auto n=static_cast<U>(stream.gcount());
        if(n>limit||total>limit-n)bad("actual streamed raw coverage byte budget exceeded");
        total+=n;hash.process(chunk.data(),chunk.data()+n);
        for(U i=0;i<n;++i){
            const char ch=chunk[i];
            if(ch=='\n'){
                if(!line.empty()&&line.back()=='\r')line.pop_back();
                consumer(line);line.clear();
            }else{
                if(line.size()>=events::max_line)bad("oversized raw coverage record");
                line+=ch;
            }
        }
    }
    if(stream.bad()||!stream.eof())bad("raw log read failure");
    if(!line.empty()){if(line.back()=='\r')line.pop_back();consumer(line);}
    hash.finish();auto consumed=picosha2::get_hash_hex_string(hash);
    if(consumed!=expected)bad("raw log bytes consumed differ from original SHA256");
    return consumed;
}
J analyze(const Request& req){
    std::optional<Plan> plan;S digest;
    try{
       auto doc=ir::load(req.project);
       if(!enabled(doc))return empty(req,nullptr,"unavailable","no canonical scenario coverage plan");
       plan=load_plan(doc);
       if(req.run.empty()||req.task.empty()||req.task.size()>1024||req.run.size()>1024)bad("explicit run and task required");
       if(!req.proof_dir.empty()&&!req.receipt.empty())bad("choose exactly one evidence proof");
       if(!regular(req.log)||fs::file_size(req.log)>max_bytes)return empty(req,&*plan,"unavailable","raw log missing/oversized");
       if(!req.expected_digest.empty()&&!hex(req.expected_digest))bad("invalid raw log digest");
       auto before=sha256_file(req.log);
       if(!req.expected_digest.empty()&&req.expected_digest!=before)bad("original raw log digest differs");
       std::ifstream file(req.log,std::ios::binary);if(!file)bad("unable to read raw log");
       // The same pass verifies every byte actually used for coverage
       // samples, including CRLF and records after the coverage END.
       Analysis a(*plan);
       auto consumed=detail::scan_raw(file,before,[&](V line){a.consume(line,req);},max_bytes);
       if(fs::file_size(req.log)>max_bytes)bad("raw log exceeded budget before independent audit");
       auto snap=judge::read_log(req.log);digest=snap.digest;
       if(consumed!=before||digest!=consumed||sha256_file(req.log)!=consumed)
           bad("raw log changed while analyzing");
       if(!a.began)return empty(req,&*plan,"unavailable","no physical coverage capture",digest);
       if(snap.audit.events.count&&(snap.audit.events.run!=req.run||snap.audit.events.task!=req.task))bad("original E03 run/task differs");
       a.verify_physical(snap.audit);
       auto qual=proof(req,doc,snap.audit,digest);
       std::set<Key> compared,matched;
       auto fields=a.obligations(snap.audit,compared,matched);
       J result=empty(req,&*plan,"complete","internally consistent physical capture; derived coverage is not formal sign-off",digest);
       auto& e=result["evidence"];e["qualification"]=qual;e["plan_sha256"]=plan->digest;
       e["project_id"]=plan->project_id;e["parameter_set_id"]=plan->parameter_set_id;e["parameter_version"]=plan->parameter_version;
       e["original_audit"]=snap.audit.verdict;e["records"]=a.records;
       auto& f=result["funnel"];auto& counts=f["counts"];
       std::optional<U> generation=a.gen_seen?std::optional<U>(a.generated):std::nullopt;
       std::optional<U> drive=a.elastic()?std::optional<U>(a.offers):std::nullopt;
       std::optional<U> checked=fields?std::optional<U>(compared.size()):std::nullopt;
       const bool plans=!a.planned.empty()||(!a.accepted.size()&&fields.has_value());
       counts["generated"]=metric(generation,"input_transaction");
       counts["driven"]=metric(drive,"input_transaction");counts["accepted"]=metric(a.accepted.size(),"input_transaction");
       counts["offer_aborted"]=metric(a.elastic()?std::optional<U>(a.offer_aborted):std::nullopt,"input_transaction");
       counts["accepted_cancelled"]=metric(a.accepted_cancelled.size(),"input_transaction");
       counts["planned_outputs"]=metric(plans?std::optional<U>(a.planned.size()):std::nullopt,"output_beat");
       counts["completed_outputs"]=metric(plans?std::optional<U>(a.completed.size()):std::nullopt,"output_beat");
       counts["compared_transactions"]=metric(checked,"input_transaction");
       counts["matched_transactions"]=metric(fields?std::optional<U>(matched.size()):std::nullopt,"input_transaction");
       if(fields){
          counts["required"]=metric(fields->required,"field_obligation");counts["checked"]=metric(fields->checked,"field_obligation");
          counts["missed"]=metric(fields->missed,"field_obligation");counts["unknown"]=metric(fields->unknown,"field_obligation");
          counts["diff"]=metric(fields->diff,"field_obligation");counts["waived"]=metric(fields->waived,"field_obligation");counts["unreached"]=metric(fields->unreached,"field_obligation");
       }
       f["rates"]["accepted_per_driven"]=rate(a.accepted.size(),drive,"input_transaction");
       f["rates"]["compared_per_accepted"]=rate(checked,a.accepted.size(),"input_transaction");
       f["rates"]["completed_per_planned"]=rate(plans?std::optional<U>(a.completed.size()):std::nullopt,plans?std::optional<U>(a.planned.size()):std::nullopt,"output_beat");
       f["rates"]["checked_per_required"]=rate(fields?std::optional<U>(fields->checked):std::nullopt,fields?std::optional<U>(fields->required):std::nullopt,"field_obligation");
       f["configured_weights"]=weights(doc,qual);result["points"]=points(a,req,digest,fields.has_value(),matched);
       J summaries=J::object();for(auto column:{"stimulated","verified"}){
          U den=0,n=0;bool complete=true;
          for(auto& p:result["points"])if(p.at("in_denominator")==true){
             auto& hit=p.at(column).at("covered");if(!hit.is_boolean()){complete=false;continue;}++den;if(hit==true)++n;
          }
          summaries[column]=complete?rate(n,den,"coverage_bin"):rate({},{}, "coverage_bin");
       }
       result["point_coverage"]=std::move(summaries);
       return result;
    }catch(const std::exception& e){return empty(req,plan?&*plan:nullptr,"invalid",e.what(),digest);}
}
int cli(const std::vector<S>& args){
    if(args.size()==4&&args[1]=="validate-plan"){
       auto doc=ir::load(sv::path_from_utf8(args[2]));doc["extensions"].erase("scenario_coverage");
       auto raw=bounded_json(sv::path_from_utf8(args[3]));
       configure(doc,raw);auto p=load_plan(doc);
       std::cout<<J({{"document",p.canonical},{"plan_sha256",p.digest}}).dump(2)<<"\n";return 0;
    }
    if(args.size()<8||args[1]!="analyze")bad("Usage: svut coverage analyze PROJECT LOG --run RUN --task TASK [--log-sha256 SHA] [--proof-dir DIR --case TC --seed RAW | --receipt RECEIPT]");
    Request r;r.project=sv::path_from_utf8(args[2]);r.log=sv::path_from_utf8(args[3]);
    std::set<S> seen;
    for(std::size_t i=4;i<args.size();i+=2){
       if(i+1>=args.size()||!seen.insert(args[i]).second)bad("missing or duplicate coverage argument");
       const auto& k=args[i];const auto& v=args[i+1];
       if(k=="--run")r.run=v;else if(k=="--task")r.task=v;else if(k=="--log-sha256")r.expected_digest=v;
       else if(k=="--proof-dir")r.proof_dir=sv::path_from_utf8(v);else if(k=="--case")r.case_name=v;
       else if(k=="--seed")r.seed=v;else if(k=="--receipt")r.receipt=sv::path_from_utf8(v);
       else bad("unknown coverage option "+k);
    }
    auto result=analyze(r);std::cout<<result.dump(2)<<"\n";return result.at("evidence").at("state")=="complete"?0:1;
}
}
