#pragma once
#include "core/project_ir.hpp"
#include "sim/events.hpp"
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace svut::id_order_evidence {
// A physical ledger paired with the original E03 stream, not an alternate
// scoreboard. Active slots and epoch ordinal keys have explicit hard limits.
inline constexpr std::size_t distinct_id_limit=65536;
ir::Json expected_scope(const ir::Json& doc);
class Collector {
public:
    void feed_line(std::string_view line);
    void observe_event(const events::Event& event);
    ir::Json finish();
private:
    using J=ir::Json;using U=std::uint64_t;
    struct Slot {U epoch,input,ordinal;std::string req_epoch,req_seq;bool available=false;};
    J scope=nullptr,summary=nullptr;
    std::string run,task,reason,flow,cancel;
    bool present=false,began=false,closed=false,invalid=false;
    std::optional<events::Event> pending_event;
    std::map<std::string,std::deque<Slot>> active;
    std::map<std::string,U> next;
    std::optional<U> current_epoch,edge_epoch,edge_tick,last_accept_tick;
    unsigned edge_phase=0;
    U epoch_accepts=0,ops=0,accepted=0,available=0,completed=0,cancelled=0,errors=0,
      outstanding=0,max_pending=0,max_same_id=0;
    void fail(std::string why);
    void begin(const J&);
    void op(const J&);
    void end(const J&);
    void flush_edge();
    J counts() const;
};
}
