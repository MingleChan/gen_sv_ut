#pragma once
#include "core/generic_scenario.hpp"
#include "core/scenario_events.hpp"
#include <memory>
#include <optional>
namespace svut::scenarios::wave {
enum class Kind { Input, Reset, Active, Clock, Output };
struct Track {
    std::string id,name;
    Kind kind=Kind::Output;
    unsigned width=0,offset=0;
    bool signed_value=false,held_request=false,response_ready=false;
};
struct Segment {
    event_plan::Instruction instruction;
    // Only a known, actually TB-owned response-ready value can be drawn in
    // a deterministic delay. Never associate symbolic sends with actual ticks.
    std::optional<bool> ready;
    bool editable=false,repeated=false;
};
struct View {
    std::shared_ptr<const Bundle> product;
    std::vector<Track> tracks;
    std::vector<Segment> segments;
    bool dynamic=false;
    unsigned word_bits=0,digits=0,slot_count=0,wait_offset=0;
    bool reset_low=false;
    unsigned extent(unsigned segment=0) const;
    std::optional<std::string> level(unsigned track,unsigned slot,unsigned segment=0) const;
    unsigned wait(unsigned slot) const;
};
struct Edit {
    std::string source;
    std::shared_ptr<const Bundle> product;
    std::string confirmation;
};
View project(std::shared_ptr<const Bundle> product);
// Compile the complete candidate with the actual canonical compiler and
// compare every untouched packed bit; no alternate PRNG/packing or writeback.
Edit draw(const std::filesystem::path& root,const View&,unsigned track,unsigned segment,
          unsigned first,unsigned last,std::string_view literal);
}
