#pragma once
#include "sim/sim.hpp"
#include <chrono>
namespace svut::golden {
// One bounded, exclusive original merged stdout/stderr transcript, no shell.
// CLI-only, signal-safe cancellation. The existing process group / Windows
// job owns descendants. A cancelled launch must never be reported as passed.
void cancel_captures(int);
bool cancelled();
struct ProcessCapture {int exit_code=1;bool timeout=false,overflow=false;};
inline constexpr std::uintmax_t capture_limit=128ull*1024*1024;
ProcessCapture capture_process(const svut::sim::Args&,const std::filesystem::path&,
    std::chrono::milliseconds timeout=std::chrono::minutes(10),std::uintmax_t byte_limit=capture_limit);
}
