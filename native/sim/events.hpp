#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace svut::events {
inline constexpr std::string_view begin_tag="[SVUT_EVENTS_BEGIN_V2]";
inline constexpr std::string_view row_tag="[SVUT_EVENT_V2] ";
inline constexpr std::string_view end_tag="[SVUT_EVENTS_END_V2] COUNT=";
inline constexpr std::size_t max_line=65536;
inline constexpr std::size_t window_limit=16*1024*1024;
inline constexpr std::size_t deep_limit=32*1024*1024;
inline constexpr std::uint64_t radius=32;

struct Event {
    bool operator==(const Event&) const = default;
    std::string run, task, domain, channel, region, kind, field, result;
    std::uint64_t seq=0;
    std::optional<std::uint64_t> epoch, tick, time_fs, input_seq, beat, width;
    std::optional<std::string> expected, actual, mask;
    std::string wire;
};
bool is_failure(std::string_view result);
std::optional<Event> parse(std::string_view line);
bool is_protocol(std::string_view line);

struct Summary {
    bool operator==(const Summary&) const = default;
    bool began=false, ended=false, invalid=false;
    std::uint64_t count=0, failures=0;
    std::map<std::string,std::uint64_t> by_result, by_kind;
    std::optional<Event> first;
    std::string run, task;
    bool complete() const { return began && ended && !invalid; }
};
// Counts never depend on display or detail budget; retain one first-error record.
class Reader {
public:
    std::optional<std::pair<std::string,std::string>> line(std::string_view text);
    const Summary& summary() const { return state; }
private:
    Summary state;
};

// A file identity plus the digest of exact bytes consumed.
struct SourceStamp {
    std::string identity, digest;
    bool operator==(const SourceStamp&) const = default;
};
std::string file_identity(const std::string& utf8Path);
struct Index {
    Summary summary;
    SourceStamp source;
    bool window_truncated=false, deep_truncated=false;
    std::string window_reason;
    std::map<std::uint64_t,std::vector<Event>> window;
    std::vector<Event> deep;
    std::size_t window_bytes=0, deep_bytes=0;
    const std::vector<Event>* at(std::uint64_t tick) const;
};
using Cancel=std::function<bool()>;
Index index_file(const std::string& utf8Path, std::size_t deep_budget=0,
                 const Cancel& cancelled={}, const std::optional<SourceStamp>& expected={});
std::string json(const Summary& summary);
std::string json(const Index& index);
}
