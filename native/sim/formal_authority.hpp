#pragma once

#include "third_party/json.hpp"
#include <memory>
#include <string>

namespace svut::formal_authority {
using Json=nlohmann::json;

// An exact identity of an already observed run. Callers must derive these
// values from the actual execution and verified inputs, not a writable
// judgment sidecar, requested profile, or a simulator's textual claim.
struct Binding {
    std::string project,log,run_id,testcase,seed;
    std::string backend,version,profile,tool;
    std::string tool_sha256,argv_sha256,inputs_sha256,raw_sha256;
    std::string execution;
};
struct Decision {
    bool approved=false;
    std::string reason,record_id,registry_sha256;
};

// Strict schema and exact raw seed. A malformed binding is not evidence.
Json binding_json(const Binding&);
Binding parse_binding(const Json&);

// The only source of a positive site snapshot is the protected provider.
// The default-constructed value is deliberately unavailable. Immutable
// copies may be shared between workers without re-reading the registry.
class SiteSnapshot {
public:
    SiteSnapshot()=default;
    bool available() const noexcept {return bool(state_);}
private:
    struct State;
    std::shared_ptr<const State> state_;
    std::string unavailable_reason_="protected site authority not loaded";
    friend SiteSnapshot load_site();
    friend Decision authorize(const Binding&,const SiteSnapshot&);
    friend bool still_current(const SiteSnapshot&);
};

// Linux: only /etc/svut/qualified-runs.v1.json; no environment, CLI,
// project, function argument, or automatic issuer can replace that path.
// Accept only the recognized Linux initial user namespace; a process-
// controlled mapped namespace cannot manufacture an independent site grant.
// Other platforms/unsupported kernel namespace layouts fail closed.
SiteSnapshot load_site();
Decision authorize(const Binding&);
Decision authorize(const Binding&,const SiteSnapshot&);

// Required once at the end of a grouped read before publishing any formal
// result. If the protected policy identity/digest changed, invalidate all
// results from that snapshot, even if individual matches once succeeded.
bool still_current(const SiteSnapshot&);
}
