#pragma once
#include "sim/events.hpp"
#include <memory>
#include <optional>
#include <string_view>
#include <vector>
#include <utility>

namespace svut::timeline {
enum class Scope { window, deep };
// A view onto the identity of a retained Event. Null beat identifies an
// input-level transaction, not beat zero. Missing source identity isolates an
// individual event; never attaches it to another unlinked event.
struct Identity {
    std::string_view run,task,domain,channel;
    std::optional<std::uint64_t> epoch,input_seq,beat,unlinked_event;
    bool operator==(const Identity&)const=default;
    bool linked()const{return !unlinked_event.has_value();}
};
Identity identity(const events::Event& event);
struct Marks {
    bool plan=false,observation=false,cancellation=false,check=false;
    bool expected=false,actual=false;
};
Marks marks(const events::Event& event);
// True only for actual sampled events; an EXPECT record's own timestamp
// does not establish a future planned response timestamp.
bool sample_time(const events::Event& event);

// The source Index owns all Event strings. Timeline references only the
// retained bounded rows, deduplicates their stable sequence, and always keeps
// the exact existing first error even when its time/window is unavailable.
class Model {
public:
    explicit Model(std::shared_ptr<const events::Index> source,Scope scope=Scope::window);
    std::size_t size()const{return ordered.size();}
    Scope scope()const{return mode;}
    std::uint64_t total()const{return index->summary.count;}
    std::uint64_t omitted()const{return total()-size();}
    bool limited()const;
    const events::Index& source()const{return *index;}
    const events::Event* at(std::size_t row)const;
    std::optional<std::size_t> find(std::uint64_t seq)const;
    std::optional<std::size_t> first_row()const;
    // Transaction/beat view of exact source identity. Raw field records
    // remain distinct. Missing identity is a singleton group.
    std::vector<std::size_t> group(std::size_t row)const;
private:
    std::shared_ptr<const events::Index> index;
    Scope mode;
    std::vector<const events::Event*> ordered;
    std::vector<std::pair<std::uint64_t,std::size_t>> locator;
};
}
