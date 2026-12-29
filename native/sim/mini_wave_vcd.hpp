#pragma once
#include "sim/mini_wave.hpp"
namespace svut::mini_wave::detail {
struct Capture {
    std::vector<Track> tracks;
    std::string identity,digest,reason;
    bool limited=false;
};
Capture vcd(const WaveSource& source,const std::vector<SignalHint>& bindings,
            std::uint64_t firstFs,std::uint64_t lastFs,const events::Cancel& cancel);
}
