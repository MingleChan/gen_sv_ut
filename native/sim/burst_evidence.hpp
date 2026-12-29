#pragma once
#include "core/project_ir.hpp"
#include "sim/events.hpp"
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
namespace svut::burst_evidence {
// Value-owned streaming verifier. No references to transient Reader inputs;
// bounded accepted plans and exact raw W payload, suitable for Result copies.
class Collector {
public:
    void line(std::string_view line);
    void event(const events::Event& event);
    ir::Json finish();
private:
    using J=ir::Json;using U=std::uint64_t;using Key=std::pair<U,U>;
    struct Trace {
        J wire;
        Key key;
        U aw_offer=0,aw_tick=0,progress=0,expected=0,seen=0;
        std::optional<U> min_gap,b_available,b_tick,b_time;
        std::string b_resp,b_region;
        bool cancelled=false,last=false,b_compare_seen=false,b_compare_match=false;
    };
    J scope=nullptr,summary=nullptr;
    std::string run,task,reason,held_raw;
    bool present=false,began=false,closed=false,invalid=false;
    std::optional<events::Event> pending_event,anchor,current_offer,anchor_offer;
    std::vector<Trace> traces;
    std::map<Key,std::size_t> active;
    std::deque<std::size_t> write_queue;
    std::optional<std::size_t> held;
    U offer_tick=0,ops=0,aw=0,w_offers=0,w_beats=0,b=0,cancelled=0,errors=0;
    std::size_t wire_bytes=0;
    void fail(std::string why);
    void begin(const J&);
    void op(const J&);
    void end(const J&);
    J counts()const;
};
bool verify(const ir::Json& raw,const ir::Json& frozen,std::string& why);
}
