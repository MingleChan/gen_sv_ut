#include "sim/multiclock.hpp"
#include "sim/events.hpp"
#include "core/sv_text.hpp"
#include "third_party/picosha2.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>

namespace svut::multiclock {
namespace {
using J=ir::Json;using S=std::string;using V=std::string_view;using U=std::uint64_t;
namespace fs=std::filesystem;
constexpr V p07_begin="[SVUT_P07_BEGIN_V1] ";
constexpr V p07_end="[SVUT_P07_END_V1] ";
constexpr V region="p07_clocking_1step";
constexpr V reset_region="p07_reset_transition";
constexpr U max_raw=512ULL*1024*1024, max_rows=80000;
constexpr U max_time=1000000000000000ULL; // exact integer fs within double resolution
[[noreturn]]void bad(V reason){throw std::runtime_error("P07 observation: "+S(reason));}
U exact(V text){
    U n=0;auto r=std::from_chars(text.data(),text.data()+text.size(),n);
    if(text.empty()||(text.size()>1&&text.front()=='0')||r.ec!=std::errc{}||r.ptr!=text.data()+text.size())bad("invalid exact unsigned integer");
    return n;
}
bool hex(V v){return v.size()==64&&v.find_first_not_of("0123456789abcdef")==V::npos;}
bool unknown(V v){return v.find_first_of("xz")!=V::npos;}
U need(const std::optional<U>& v){if(!v)bad("missing physical time/epoch/tick");return *v;}
std::map<S,S> fields(V line,const std::set<S>& expected){
    std::map<S,S> out;
    while(!line.empty()){
        auto split=line.find(' ');auto tok=line.substr(0,split);auto eq=tok.find('=');
        if(tok.empty()||eq==V::npos||eq==0||eq+1==tok.size()||!out.emplace(S(tok.substr(0,eq)),S(tok.substr(eq+1))).second)bad("malformed/duplicate typed receipt field");
        if(split==V::npos)break;
        line.remove_prefix(split+1);if(line.empty())bad("trailing typed receipt separator");
    }
    std::set<S> actual;for(auto& [k,v]:out){(void)v;actual.insert(k);}
    if(actual!=expected)bad("missing or unexpected typed receipt fields");
    return out;
}
struct Ledger {
    bool began=false,ended=false;
    U finish=0,samples=0,resets=0,ticks=0,unknowns=0;
    std::vector<events::Event> tokens,gates,reset_events;
};
struct ClockSummary { U edges=0;std::vector<U> reset_times; };
U count_edges(const Domain& d,U after,U until){
    // Configured selected sample times phase + n*period. Both arguments
    // refer to observed reset/terminal timestamps, never a match identity.
    if(until<=after||until<d.phase)return 0;
    auto top=(until-d.phase)/d.period+1;
    auto prior=after<d.phase?0:(after-d.phase)/d.period+1;
    return top-prior;
}
ClockSummary verify_domain(const MultiClock& m,const Domain& d,const Ledger& l){
    if(!l.began||!l.ended||l.reset_events.empty())bad("missing typed domain begin/end or initial physical reset");
    if(l.finish>max_time||l.finish%m.precision)bad("unrepresentable actual final time");
    if(l.resets!=l.reset_events.size()||l.samples!=l.tokens.size())bad("typed domain sample/reset inventory mismatch");
    U unknowns=0,epoch=1,total_ticks=0;char active=d.polarity=="low"?'0':'1';
    char previous='?';U prior_time=0;
    ClockSummary result;
    for(const auto& r:l.reset_events){
        auto t=need(r.time_fs);auto v=r.actual->at(0);
        if(result.reset_times.empty()){if(t!=0)bad("first observed reset level is not time zero");}
        else {
            if(t<=prior_time||v==previous)bad("ambiguous/duplicate reset transition");
            if(previous==(active=='0'?'1':'0'))total_ticks+=count_edges(d,prior_time,t);
            if(v==active&&previous!=active)epoch++;
        }
        if(t>l.finish||t%m.precision||need(r.epoch)!=epoch||need(r.tick)!=0)bad("wrong observed reset epoch/tick/time");
        if(v=='x'||v=='z')unknowns++;
        result.reset_times.push_back(t);prior_time=t;previous=v;
    }
    if(previous==(active=='0'?'1':'0'))total_ticks+=count_edges(d,prior_time,l.finish);
    if(total_ticks!=l.ticks)bad("typed total active-sampling ticks differ from actual reset ledger and clock schedule");
    result.edges=total_ticks;
    if(!d.windows.empty()){
        std::vector<std::pair<U,char>> expected;
        for(const auto& w:d.windows){
            if(w.start<=l.finish)expected.emplace_back(w.start,active);
            if(w.end<=l.finish)expected.emplace_back(w.end,active=='0'?'1':'0');
        }
        if(expected.size()!=l.reset_events.size())bad("independent secondary reset schedule not observed exactly");
        for(std::size_t i=0;i<expected.size();++i)if(need(l.reset_events[i].time_fs)!=expected[i].first||
            l.reset_events[i].actual->at(0)!=expected[i].second)bad("secondary reset physical transition differs from reviewed declaration");
    }
    std::map<U,std::set<S>> at_tick;
    auto sample=[&](const events::Event& r,bool token){
        auto t=need(r.time_fs);
        if(t<d.phase||t>l.finish||t%m.precision||(t-d.phase)%d.period)bad("sample not at actual declared phase/edge quantum");
        auto prior=std::lower_bound(result.reset_times.begin(),result.reset_times.end(),t);
        if(prior==result.reset_times.begin())bad("sample before observed reset state");
        auto idx=static_cast<std::size_t>(prior-result.reset_times.begin()-1);
        const auto& rst=l.reset_events[idx];
        if(rst.actual->at(0)==active||unknown(*rst.actual)||need(r.epoch)!=need(rst.epoch)||
           need(r.tick)!=count_edges(d,need(rst.time_fs),t)||!need(r.tick))
            bad("sample local reset epoch/tick inconsistent with actual reset transitions");
        auto& seen=at_tick[t];
        if(!seen.insert(r.field).second||(token&&seen.size()!=1)||
            (!token&&seen.contains("token:"+d.token.name)))bad("duplicate or contradictory same-domain physical sample");
        if(unknown(*r.actual))unknowns++;
    };
    for(auto& r:l.tokens)sample(r,true);
    for(auto& r:l.gates)sample(r,false);
    if(unknowns!=l.unknowns)bad("typed unknown-row count mismatch");
    return result;
}
S scan(const fs::path& file,const std::function<void(V)>& consume){
    if(!fs::is_regular_file(file)||fs::file_size(file)>max_raw)bad("missing raw file or exceeds 512MiB cap");
    auto name=sv::utf8(file);auto before=events::file_identity(name);
    std::ifstream in(file,std::ios::binary);if(!in)bad("cannot open original raw stream");
    picosha2::hash256_one_by_one hash;std::array<char,65536> block;S pending;U bytes=0;
    auto handle=[&](V v){
        if(v.ends_with('\r'))v.remove_suffix(1);
        if(v.size()>events::max_line||v.find('\0')!=V::npos)bad("oversized or invalid physical log line");
        consume(v);
    };
    while(in.read(block.data(),block.size())||in.gcount()){
        auto n=static_cast<std::size_t>(in.gcount());
        if(n>max_raw-bytes)bad("raw file exceeds cap during read");
        bytes+=n;hash.process(block.data(),block.data()+n);V rest(block.data(),n);
        while(!rest.empty()){
            auto nl=rest.find('\n');auto part=rest.substr(0,nl);
            if(part.size()>events::max_line+1-pending.size())bad("oversized raw line");
            if(nl==V::npos){pending.append(part);break;}
            if(!pending.empty()){pending.append(part);part=pending;}
            handle(part);pending.clear();rest.remove_prefix(nl+1);
        }
    }
    if(in.bad()||!in.eof())bad("raw file read failure");
    if(!pending.empty())handle(pending);
    if(events::file_identity(name)!=before)bad("raw file replaced or changed while reading");
    hash.finish();return picosha2::get_hash_hex_string(hash);
}
}
J expected_scope(const J& doc){
    auto plan=decode(doc);if(!plan)return J::object();
    std::set<S> wanted;
    for(auto& d:plan->domains){
        wanted.insert(d.clock.id);wanted.insert(d.reset.id);wanted.insert(d.token.id);
        for(auto& g:d.gates)wanted.insert(g.id);
    }
    J ports=J::array();for(auto& p:doc.at("ports"))if(wanted.contains(p.at("id").get<S>()))ports.push_back(p);
    return {{"project_id",doc.at("project_id")},{"clock_domains",doc.at("clock_domains")},{"resets",doc.at("resets")},
        {"ports",ports},{"channels",doc.at("channels")},{"assertions",J::array()},
        {"extensions",{{key,doc.at("extensions").at(key)}}}};
}
struct Verifier {
    J doc;
    std::shared_ptr<const MultiClock> plan;
    std::map<S,const Domain*> names,ids;
    std::map<S,Ledger> ledgers;
    const events::Summary& stream;
    U retained=0;
    explicit Verifier(J scope,const events::Summary& original):doc(std::move(scope)),stream(original){
        if(!doc.empty())plan=decode(doc);
        if(plan)for(const auto& d:plan->domains){names.emplace(d.clock.name,&d);ids.emplace(d.clock_id,&d);ledgers.emplace(d.clock.name,Ledger{});}
    }
    void consume(V line){
        if(line.starts_with(events::row_tag)){
            auto parsed=events::parse(line);
            if(!parsed)bad("invalid E03 original event");
            auto& e=*parsed;
            if(e.channel!="p07"){
                if(e.region==region||e.region==reset_region)bad("P07 physical event has wrong channel");
                return;
            }
            auto dit=names.find(e.domain);if(dit==names.end())bad("unknown observed physical domain");
            const auto& d=*dit->second;auto& l=ledgers.at(e.domain);
            if(!l.began||l.ended)bad("P07 physical event outside matching typed domain receipt");
            if(++retained>max_rows)bad("P07 original observation rows exceed bounded report capacity");
            if(e.kind!="SAMPLE"||e.result!="NONE"||!e.actual||e.expected||e.mask||e.input_seq||e.beat||
               !e.epoch||!*e.epoch||!e.tick||!e.time_fs||!e.width)bad("malformed typed physical observation E03 row");
            if(e.field=="reset:"+d.reset.name){
                if(e.region!=reset_region||*e.width!=1)bad("wrong reset observation width/region");
                l.reset_events.push_back(std::move(e));
            }else if(e.field=="token:"+d.token.name){
                if(e.region!=region||*e.width!=d.token.width)bad("wrong token width/region");
                l.tokens.push_back(std::move(e));
            }else{
                bool gate=false;
                for(const auto& g:d.gates)if(e.field=="gate:"+g.name)gate=true;
                if(!gate||e.region!=region||*e.width!=1||!unknown(*e.actual))bad("wrong/unknown gate observation row");
                l.gates.push_back(std::move(e));
            }
            return;
        }
        if(!line.starts_with("[SVUT_P07"))return;
        const bool begin=line.starts_with(p07_begin),end=line.starts_with(p07_end);
        if(!begin&&!end)bad("unknown typed P07 receipt");
        auto f=fields(line.substr((begin?p07_begin:p07_end).size()),
            begin?std::set<S>{"DOMAIN","PLAN"}:std::set<S>{"DOMAIN","PLAN","TIME_FS","SAMPLES","RESETS","TICKS","UNKNOWN","OVERFLOW"});
        auto i=ledgers.find(f.at("DOMAIN"));if(i==ledgers.end()||f.at("PLAN")!=plan->plan_sha)bad("typed receipt domain/configuration identity mismatch");
        auto& l=i->second;
        if(begin){if(l.began||l.ended)bad("duplicate domain begin");l.began=true;}
        else{
            if(!l.began||l.ended)bad("missing/duplicate domain end");
            l.ended=true;l.finish=exact(f.at("TIME_FS"));l.samples=exact(f.at("SAMPLES"));
            l.resets=exact(f.at("RESETS"));l.ticks=exact(f.at("TICKS"));l.unknowns=exact(f.at("UNKNOWN"));
            if(f.at("OVERFLOW")!="0")bad("domain observation incomplete, overflow or sampling race");
        }

    }
    J report(bool detail) const {
        if(!plan)bad("P07 declaration unavailable for observed raw evidence");
    if(!stream.complete()||stream.run.empty()||stream.task.empty())bad("complete original E03 identity required");
    J result={{"schema","svut.multiclock.report.v1"},{"available",true},{"complete",true},{"cdc_signoff",false},{"formal_signoff",false},
        {"limitation","Physical sample correlation only; no CDC, metastability, causality, or commercial signoff"},
        {"project_id",doc.at("project_id")},{"plan_sha256",plan->plan_sha},{"precision_fs",std::to_string(plan->precision)},
        {"run_id",stream.run},{"task_id",stream.task},{"domains",J::array()},
        {"samples",J::array()},{"links",J::array()},{"unlinked",J::array()}};
    std::map<S,ClockSummary> summaries;std::vector<const events::Event*> order;
    std::optional<U> finish;
    for(const auto& d:plan->domains){
        const auto& l=ledgers.at(d.clock.name);
        auto summary=verify_domain(*plan,d,l);
        if(finish&&*finish!=l.finish)bad("domain end timestamps differ");
        finish=l.finish;
        summaries.emplace(d.clock.name,std::move(summary));
        result["domains"].push_back({{"clock",d.clock.name},{"clock_id",d.clock_id},{"clock_port_id",d.clock.id},
            {"reset",d.reset.name},{"reset_id",d.reset_id},{"reset_port_id",d.reset.id},{"token_port_id",d.token.id},
            {"token",d.token.name},{"edge",d.edge},{"polarity",d.polarity},{"period_fs",std::to_string(d.period)},
            {"phase_fs",std::to_string(d.phase)},{"finish_fs",std::to_string(l.finish)},{"sample_count",l.samples},
            {"reset_count",l.resets},{"active_ticks",l.ticks},{"unknown_rows",l.unknowns},{"epoch",need(l.reset_events.back().epoch)}});
        for(auto* list:{&l.tokens,&l.gates,&l.reset_events})for(auto& e:*list)order.push_back(&e);
    }
    std::sort(order.begin(),order.end(),[](auto* a,auto* b){return a->seq<b->seq;});
    if(detail)for(auto* event:order){
        auto row=J::parse(event->wire);auto* d=names.at(event->domain);
        row["clock_id"]=d->clock_id;row["reset_id"]=d->reset_id;
        S port_id=event->field=="token:"+d->token.name?d->token.id:
                  event->field=="reset:"+d->reset.name?d->reset.id:S{};
        if(port_id.empty())for(auto& g:d->gates)if(event->field=="gate:"+g.name)port_id=g.id;
        row["port_id"]=port_id;result["samples"].push_back(std::move(row));
    }
    U link_count=0,unlinked_count=0;
    for(const auto& relation:plan->links){
        const auto& a=*ids.at(relation.source_id);const auto& b=*ids.at(relation.target_id);
        auto barriers=summaries.at(a.clock.name).reset_times;
        const auto& rb=summaries.at(b.clock.name).reset_times;barriers.insert(barriers.end(),rb.begin(),rb.end());
        std::sort(barriers.begin(),barriers.end());barriers.erase(std::unique(barriers.begin(),barriers.end()),barriers.end());
        using K=std::pair<std::size_t,S>;using Rows=std::vector<const events::Event*>;
        std::map<K,Rows> source,target;std::set<S> source_tokens,target_tokens;
        std::set<std::size_t> uncertain_segments;
        auto segment_at=[&](U t){return static_cast<std::size_t>(std::upper_bound(barriers.begin(),barriers.end(),t)-barriers.begin());};
        auto unlinked=[&](const events::Event& e,V side,V reason){
            ++unlinked_count;
            if(detail)result["unlinked"].push_back({{"event_seq",e.seq},{"domain",e.domain},{"side",side},{"reason",reason},
                {"source_clock_id",a.clock_id},{"target_clock_id",b.clock_id}});
        };
        auto group=[&](const Domain& d,std::map<K,Rows>& groups,std::set<S>& tokens,V side){
            const auto& l=ledgers.at(d.clock.name);
            for(auto& e:l.tokens){
                auto t=need(e.time_fs);auto segment=segment_at(t);
                if(unknown(*e.actual)){
                    uncertain_segments.insert(segment);unlinked(e,side,"UNKNOWN_TOKEN");continue;
                }
                if(t!=0&&std::binary_search(barriers.begin(),barriers.end(),t)){
                    unlinked(e,side,"RESET_BOUNDARY");continue;
                }
                groups[{segment,*e.actual}].push_back(&e);tokens.insert(*e.actual);
            }
            for(auto& e:l.gates){
                uncertain_segments.insert(segment_at(need(e.time_fs)));unlinked(e,side,"UNKNOWN_GATE");
            }
        };
        group(a,source,source_tokens,"source");group(b,target,target_tokens,"target");
        std::set<K> keys;for(auto& [k,v]:source){(void)v;keys.insert(k);}for(auto& [k,v]:target){(void)v;keys.insert(k);}
        for(auto& k:keys){
            const auto& x=source[k];const auto& y=target[k];
            if(!uncertain_segments.contains(k.first)&&x.size()==1&&y.size()==1&&need(x.front()->time_fs)<need(y.front()->time_fs)){
                ++link_count;
                if(detail)result["links"].push_back({{"source_event_seq",x.front()->seq},{"target_event_seq",y.front()->seq},
                    {"source_clock_id",a.clock_id},{"target_clock_id",b.clock_id},{"token",k.second}});
                continue;
            }
            S reason=uncertain_segments.contains(k.first)?"UNKNOWN_SEGMENT":
                x.size()>1||y.size()>1?"AMBIGUOUS_REPEATED_TOKEN":
                !x.empty()&&!y.empty()?"NONCAUSAL_OR_SAME_TIME":
                x.empty()?(source_tokens.contains(k.second)?"RESET_BOUNDARY":"MISSING_SOURCE"):
                          (target_tokens.contains(k.second)?"RESET_BOUNDARY":"MISSING_TARGET");
            for(auto* e:x)unlinked(*e,"source",reason);
            for(auto* e:y)unlinked(*e,"target",reason);
        }
    }
    result["link_count"]=link_count;result["unlinked_count"]=unlinked_count;
    result["observation_rows"]=retained;
    // The retained observation/report cap is separate from the original E03
    // stream; no truncation may be dressed as a complete correlation.
    if(result.dump().size()>64u*1024u*1024u)bad("normalized report exceeds 64MiB cap");
    return result;
}
};
struct EvidenceCollector::Impl {
    std::shared_ptr<std::vector<S>> relevant=std::make_shared<std::vector<S>>();
    events::Summary original;
    std::size_t bytes=0;
    bool observed=false,began=false,ended=false,sealed=false;
    S error;
};
EvidenceCollector::EvidenceCollector():impl(std::make_shared<Impl>()){}
EvidenceCollector::~EvidenceCollector()=default;
EvidenceCollector::EvidenceCollector(EvidenceCollector&&) noexcept=default;
EvidenceCollector& EvidenceCollector::operator=(EvidenceCollector&&) noexcept=default;
EvidenceCollector::EvidenceCollector(const EvidenceCollector&) noexcept=default;
EvidenceCollector& EvidenceCollector::operator=(const EvidenceCollector&) noexcept=default;
void EvidenceCollector::line(V raw){
    if(!impl||impl->sealed||!impl->error.empty())return;
    // shared_ptr::unique was removed in C++20 (MSVC does not retain the
    // old extension). Keep the same exclusive-ownership COW condition.
    auto detach=[&]{if(impl.use_count()!=1)impl=std::make_shared<Impl>(*impl);};
    try{
        if(raw==events::begin_tag){detach();impl->began=true;return;}
        if(raw.starts_with(events::end_tag)){detach();impl->ended=true;return;}
        V reserved=raw;
        while(!reserved.empty()&&(reserved.front()==' '||reserved.front()=='\t'))reserved.remove_prefix(1);
        const bool marker=reserved.starts_with("[SVUT_P07");
        if(marker&&reserved.size()!=raw.size()){
            detach();impl->observed=true;bad("indented/malformed reserved P07 receipt");
        }
        bool relevant=marker;
        // All canonical P07 channel/region tokens include literal p07.
        // Also parse JSON escapes so an escaped spelling cannot bypass
        // capture. Ordinary E03 rows need no second parse here.
        if(!relevant&&raw.starts_with(events::row_tag)&&
           (raw.find("p07")!=V::npos||raw.find('\\')!=V::npos)){
            if(auto e=events::parse(raw);e&&(e->channel=="p07"||e->region==region||e->region==reset_region))relevant=true;
        }
        if(!relevant)return;
        detach();impl->observed=true;
        if(!impl->began||impl->ended)bad("typed observation outside actual E03 stream");
        constexpr std::size_t cap=64u*1024u*1024u;
        if(impl->relevant->size()>=max_rows+16||raw.size()>cap-impl->bytes)bad("bounded original P07 capture exhausted");
        if(impl->relevant.use_count()!=1)impl->relevant=std::make_shared<std::vector<S>>(*impl->relevant);
        impl->relevant->emplace_back(raw);impl->bytes+=raw.size();
    }catch(const std::exception& e){detach();impl->error=e.what();}
}
void EvidenceCollector::seal(const events::Summary& original){
    if(!impl||impl->sealed)return;
    if(impl.use_count()!=1)impl=std::make_shared<Impl>(*impl);
    impl->original=original;impl->sealed=true;
}
J EvidenceCollector::verify(const J& scope,bool detail) const {
    if(!impl)return {{"available",false},{"complete",false},{"cdc_signoff",false},{"reason","P07 evidence collector unavailable"}};
    try{
        if(!impl->error.empty())bad(impl->error);
        if(scope.empty()&&!impl->observed)return {{"available",false},{"required",false},{"complete",false},{"cdc_signoff",false},{"reason","P07 not configured"}};
        if(scope.empty())bad("original P07 evidence has no verified canonical declaration");
        if(!impl->sealed)bad("original E03 summary not sealed");
        Verifier verifier(scope,impl->original);
        for(const auto& raw:*impl->relevant)verifier.consume(raw);
        auto report=verifier.report(detail);report["required"]=true;return report;
    }catch(const std::exception& e){
        return {{"schema","svut.multiclock.report.v1"},{"available",impl->observed},{"required",!scope.empty()},
            {"complete",false},{"cdc_signoff",false},{"formal_signoff",false},{"reason",e.what()}};
    }
}
J inspect(const J& doc,const fs::path& raw,V expected_sha){
    if(!enabled(doc))bad("project has no explicit P07 declaration");
    if(!expected_sha.empty()&&!hex(expected_sha))bad("invalid expected raw SHA256");
    EvidenceCollector collector;events::Reader reader;
    auto raw_sha=scan(raw,[&](V line){collector.line(line);reader.line(line);});
    collector.seal(reader.summary());
    if(!expected_sha.empty()&&expected_sha!=raw_sha)bad("original raw SHA256 differs");
    auto report=collector.verify(expected_scope(doc),true);
    if(!report.value("complete",false))bad(report.value("reason",S("incomplete original observation")));
    report["raw_sha256"]=raw_sha;return report;
}

int cli(const std::vector<S>& args){
    if(args.size()!=4&&(args.size()!=6||args[4]!="--expect-sha"))bad("Usage: svut multiclock inspect PROJECT LOG [--expect-sha SHA]");
    if(args[1]!="inspect")bad("expected inspect");
    const auto doc=ir::load(sv::path_from_utf8(args[2]));
    auto report=inspect(doc,sv::path_from_utf8(args[3]),args.size()==6?V(args[5]):V{});
    std::cout<<report.dump(2)<<'\n';return 0;
}
}
