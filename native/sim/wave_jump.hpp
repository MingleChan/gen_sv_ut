#pragma once
#include "sim/events.hpp"
#include "sim/mini_wave.hpp"
#include "third_party/json.hpp"
#include <memory>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
namespace svut::wave_jump {
using Json=nlohmann::json;
enum class ArtifactKind { file,tree };
struct Budget { std::uint64_t bytes=64ull*1024*1024; unsigned entries=10000; };
inline constexpr Budget wave_budget{64ull*1024*1024,10000};
inline constexpr Budget database_budget{256ull*1024*1024,10000};
inline constexpr Budget log_budget{1024ull*1024*1024,1};
struct Artifact {
    std::string path,sha256; // exact canonical UTF-8 path, original full digest
    ArtifactKind kind=ArtifactKind::file;
    std::uint64_t bytes=0; // optional recorded byte count; old full VCD proof may not retain it
    unsigned entries=0;
};
struct Source {
    std::string run,task,directory,event_sha256;
    Artifact wave;
    std::optional<Artifact> database;
    std::optional<std::uint64_t> precision_fs; // actual original non-VCD wave precision; never inferred from event ticks
};
Artifact capture_artifact(const std::string& path,Budget budget=wave_budget,const events::Cancel& cancelled={});
bool verify_artifact(const Artifact&,Budget budget=wave_budget,const events::Cancel& cancelled={});
Json encode_source(const std::string& canonicalProject,const Source&);
Source decode_source(const std::string& canonicalProject,const Json&,const std::string& run,
                     const std::string& task,const std::string& directory,const std::string& eventSha);
struct Context {
    std::optional<Source> source;
    std::vector<mini_wave::SignalHint> hints; // exact path only, or VCD leaf resolved uniquely
    std::string reason,original_event_sha256; // persisted producing log SHA even when no wave was retained
    std::optional<std::uint64_t> window_from_fs,window_to_fs; // optional active ±32-beat window
};
struct Location {
    std::optional<events::Event> event;
    std::optional<Source> source;
    bool original_verified=false,wave_verified=false;
    std::optional<std::uint64_t> precision_fs,actual_time_fs,window_from_fs,window_to_fs;
    std::vector<std::string> hierarchy,unresolved;
    std::string reason,manual,log_path,log_sha256;
};
Location inspect(const std::shared_ptr<const events::Index>&,std::uint64_t seq,const std::string& originalLog,
                 const Context&,const events::Cancel& cancelled={});
std::string decimal_time(std::uint64_t fs,std::uint64_t unit_fs);
std::optional<std::uint64_t> exact_ticks(std::uint64_t fs,std::uint64_t unit_fs,
                                             std::uint64_t max=0x7fffffffffffffffull);

enum class Viewer { uvd,verdi,gtkwave };
enum class Mode { manual,open_only,jump };
struct Profile {
    Viewer viewer=Viewer::gtkwave;
    std::string program,program_sha256,version,qualification;
    std::string protocol; // "gtkwave_tcl", "qualified_argv", "open_only": never guessed
    std::optional<std::uint64_t> unit_fs;
    std::vector<std::string> argv;
};
Profile parse_profile(const Json&);
struct LaunchPlan {
    Mode mode=Mode::manual;
    std::string reason,program,script,signal_file,manual;
    std::vector<std::string> argv;
};
LaunchPlan plan(const Location&,const Profile&,const std::string& scriptPath,
                const std::string& signalPath,const std::string& receiptPath,const events::Cancel& cancelled={});
}
