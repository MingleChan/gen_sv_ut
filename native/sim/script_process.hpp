#pragma once
#include "sim/sim.hpp"
#include <cstdint>
namespace svut::script_golden {
struct ProcessResult {
    int exit_code=1;
    bool timeout=false,stdout_overflow=false,stderr_overflow=false,cancelled=false,orphaned=false;
    std::uintmax_t stdout_bytes=0,stderr_bytes=0;
};
ProcessResult execute_script(const sim::Args&,const sim::fs::path& cwd,const sim::EnvMap& environment,
    const sim::fs::path& stdoutFile,const sim::fs::path& stderrFile,unsigned timeout,
    std::uintmax_t stdoutLimit,std::uintmax_t stderrLimit);
}
