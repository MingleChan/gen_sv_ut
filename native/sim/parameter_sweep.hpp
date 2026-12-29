#pragma once
#include "sim/sim.hpp"
#include "third_party/json.hpp"
namespace svut::sweep {
using Json=nlohmann::json;
Json plan(const sim::fs::path& project,const sim::fs::path& spec,const sim::fs::path& session);
Json status(const sim::fs::path& session);
// C04 read-only historical archive: same plan seal and each original task
// evidence inventory, no execution and no relaxation of live session paths.
Json inspect_archive(const sim::fs::path& archive);
int cli(const sim::Args&);
}
