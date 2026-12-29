#include "sim/event_timeline.hpp"
#include <algorithm>
#include <tuple>
#include <stdexcept>

namespace svut::timeline {
Identity identity(const events::Event& e){
    Identity k{e.run,e.task,e.domain,e.channel,e.epoch,e.input_seq,e.beat,{}};
    if(e.run.empty()||e.task.empty()||e.domain.empty()||!e.epoch||e.channel.empty()||!e.input_seq)
        k.unlinked_event=e.seq;
    return k;
}
Marks marks(const events::Event& e){
    Marks m;
    m.plan=e.kind=="EXPECT";
    m.expected=e.expected.has_value();m.actual=e.actual.has_value();
    m.observation=!m.plan&&(m.actual||e.kind=="OFFER"||e.kind=="ACCEPT"||
        e.kind=="AVAILABLE"||e.kind=="COMPLETE"||e.kind=="SAMPLE"||e.kind=="OBSERVE");
    m.cancellation=e.kind=="CANCEL";
    m.check=e.kind=="COMPARE"||e.kind=="OBSERVE"||e.kind=="ISSUE"||
        e.kind=="TIMEOUT"||e.kind=="DRAIN";
    return m;
}
bool sample_time(const events::Event& e){
    return e.kind!="EXPECT"&&!e.domain.empty()&&e.epoch&&e.tick&&e.time_fs&&!e.region.empty();
}
namespace {
auto order(const events::Event& e){
    // Domain / reset epoch groups are independent timing domains; there is
    // no synthetic global tick. Preserve known raw record ticks and stable
    // event_seq within the same tick. Null fields sort last, not at tick 0.
    return std::tuple<std::string_view,std::string_view,bool,std::string_view,bool,std::uint64_t,bool,std::uint64_t,std::uint64_t>{
        e.run,e.task,e.domain.empty(),e.domain,!e.epoch,e.epoch.value_or(0),
        !e.tick,e.tick.value_or(0),e.seq};
}
}
Model::Model(std::shared_ptr<const events::Index> source,Scope scope)
    :index(std::move(source)),mode(scope){
    if(!index||index->summary.invalid)throw std::invalid_argument("invalid timeline source");
    auto add=[&](const events::Event& e){
        if(!e.seq||e.seq>index->summary.count||e.run!=index->summary.run||e.task!=index->summary.task)
            throw std::runtime_error("timeline row outside selected event stream");
        ordered.push_back(&e);
    };
    for(const auto& [tick,rows]:index->window){(void)tick;for(const auto& e:rows)add(e);}
    if(scope==Scope::deep)for(const auto& e:index->deep)add(e);
    if(index->summary.first)add(*index->summary.first);
    // Stable order prefers an actual window row over its identical copy in
    // deep or summary. Compare duplicates to fail closed on a forged Index.
    std::stable_sort(ordered.begin(),ordered.end(),[](auto a,auto b){return a->seq<b->seq;});
    auto next=std::unique(ordered.begin(),ordered.end(),[](auto a,auto b){
        if(a->seq!=b->seq)return false;
        if(*a!=*b)throw std::runtime_error("conflicting duplicate event identity");
        return true;
    });
    ordered.erase(next,ordered.end());
    if(ordered.size()>index->summary.count)throw std::runtime_error("invalid retained event count");
    std::sort(ordered.begin(),ordered.end(),[](auto a,auto b){return order(*a)<order(*b);});
    locator.reserve(ordered.size());
    for(std::size_t i=0;i<ordered.size();++i)locator.push_back({ordered[i]->seq,i});
    std::sort(locator.begin(),locator.end());
}
bool Model::limited()const{
    return !index->summary.complete()||omitted()!=0||index->window_truncated||
        (mode==Scope::deep&&index->deep_truncated);
}
const events::Event* Model::at(std::size_t row)const{return row<ordered.size()?ordered[row]:nullptr;}
std::optional<std::size_t> Model::find(std::uint64_t seq)const{
    auto p=std::lower_bound(locator.begin(),locator.end(),seq,[](const auto& item,auto n){return item.first<n;});
    if(p==locator.end()||p->first!=seq)return {};return p->second;
}
std::optional<std::size_t> Model::first_row()const{
    return index->summary.first?find(index->summary.first->seq):std::nullopt;
}
std::vector<std::size_t> Model::group(std::size_t row)const{
    auto e=at(row);if(!e)return {};
    const auto key=identity(*e);if(!key.linked())return {row};
    std::vector<std::size_t> result;
    for(std::size_t i=0;i<ordered.size();++i)if(identity(*ordered[i])==key)result.push_back(i);
    return result;
}
}
