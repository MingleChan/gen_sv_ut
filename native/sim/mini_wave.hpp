#pragma once
#include "sim/events.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace svut::mini_wave {
inline constexpr unsigned max_signals=128;
inline constexpr unsigned max_fixed=16;
enum class Level { none, transactions, samples, waveform };
enum class TrackKind { unavailable, wave, sample, expected, actual, lifecycle };
struct WaveSource {
    // Exact isolated producing file and full SHA-256, never a sampled-wave
    // fingerprint. The event digest and run/task bind it to the selected log.
    std::string path,sha256,event_sha256,run,task;
};
struct SignalHint {
    std::string name,path,role; // explicit VCD path, or an unambiguous exact name
    bool fixed=false;
};
struct Context {
    std::optional<WaveSource> wave;
    std::vector<SignalHint> hints;
    std::string reason;
};
struct Slot {
    std::uint64_t tick=0;
    std::optional<std::uint64_t> time_fs;
    bool conflict=false;
};
struct Span {
    std::uint64_t from_fs=0,to_fs=0;
    std::string value; // lossless VCD state, MSB first; no span if uncaptured
};
struct Track {
    std::string name,path,role,identity;
    TrackKind kind=TrackKind::unavailable;
    unsigned width=0;
    bool fixed=false,continuous=false,truncated=false;
    std::vector<Span> spans; // actual VCD transitions only
    std::vector<const events::Event*> points; // raw actual stored E03 records
};
struct TrackSlice {
    const Track* track=nullptr;
    std::span<const Span> spans;
    std::span<const events::Event* const> points,untimed;
};
struct HotSlice {
    std::uint64_t first_tick=0,last_tick=0;
    std::optional<std::uint64_t> from_fs,to_fs;
    std::vector<const Track*> tracks;
    std::vector<TrackSlice> visible;
};
struct Delta {
    std::uint64_t ticks=0;
    std::optional<std::uint64_t> time_fs;
};
struct Model {
    std::shared_ptr<const events::Index> source;
    const events::Event* center=nullptr;
    Level level=Level::none;
    std::uint64_t first_tick=0,last_tick=0;
    std::vector<Slot> sampleSlots;
    std::vector<Track> tracks;
    std::string reason,wave_path,wave_identity,wave_sha256;
    bool limited=false;
    const Slot* at(std::uint64_t tick)const;
    HotSlice hot(std::uint64_t first,std::uint64_t last,unsigned signalLimit)const;
    Delta delta(std::uint64_t a,std::uint64_t b)const;
};
std::shared_ptr<Model> build(std::shared_ptr<const events::Index> source,
                             std::uint64_t center_seq,const Context& context={},
                             const events::Cancel& cancelled={});
}
