#pragma once
#include "sim/sim.hpp"
#include "third_party/json.hpp"

namespace svut::sim {
using CacheJson=nlohmann::json;
// Deterministic versioned snapshot of the actual compile-only input graph.
// "key" is empty if any dependency resolution or option is unproven.
CacheJson cache_inputs(const fs::path& cwd,const Args& command,const EnvMap& extraEnv={});
// Read-only inspection of the same actual decision used by native compile.
// HIT only if versioned manifest, original native stamp, dependency key and
// current executable are all proven. Non-HIT is not a claim comp has run.
CacheJson cache_decision(const fs::path& cwd,const Args& command,const EnvMap& extraEnv={});
// Exact immutable actual-decision receipt or latest pointer when id empty.
// Throws for corrupt, missing, expired, or mismatched receipt.
CacheJson cache_explanation(const fs::path& cwd,const string& decisionId={});
int cache_cli(const Args& args);
// GUI, U04 and replay verification must not reuse a compiler's in-flight
// artifact. Kernel releases the lock on process death; legacy path supported.
bool cache_atomic_write(const fs::path& target,const string& bytes);
bool compile_lock_available(const fs::path& cwd);
bool native_cache_matches(const fs::path& cwd,const string& key,const string& binaryId);
// Verify an ORIGINAL native compile artifact for a standalone S13 replay.
// Independent current source/argv/tool/parameter/generator material must
// match that receipt; runtime env isn't reinterpreted as a new compile env.
// This API is not a compilation cache HIT decision.
bool native_cache_material_matches(const fs::path& cwd,const string& originalKey,const string& binaryId,
                                   const Args& argv,const EnvMap& runtimeEnv={});
}
