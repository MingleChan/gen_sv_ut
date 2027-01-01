#pragma once
#include "sim/sim.hpp"
#include "third_party/json.hpp"
namespace svut::code_coverage {
using Json=nlohmann::json;
Json snapshot(const sim::fs::path& project,const std::string& run,const std::string& backend,
              const std::string& version,const sim::fs::path& cwd,const sim::fs::path& out);
Json import_report(const sim::fs::path& project,const sim::fs::path& report,const std::string& format,
                   const sim::fs::path& manifest,const sim::fs::path& out);
Json inspect(const sim::fs::path& project,const std::vector<sim::fs::path>& snapshots);
Json source(const sim::fs::path& project,const sim::fs::path& snapshot,const std::string& source_id,unsigned line);
Json capabilities();
Json plan_sva(const sim::fs::path& project,const sim::fs::path& harness,const std::string& verilator,
              const std::string& exporter,const sim::fs::path& session);
Json execute_plan(const sim::fs::path& session,const std::string& approval);
int cli(const sim::Args&);
}
