#pragma once
#include "third_party/json.hpp"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace svut::csr_behavior {
// One actual accepted CSR response. Four-state wire digits are preserved;
// invalid values are not coerced to zero or interpreted as software offers.
struct Operation {
    std::string id,op,addr,strobe,data,resp,read;
    std::uint64_t epoch=0,phase=0,ordinal=0,tick=0;
};
struct Evidence {
    bool seen=false,invalid=false;
    std::string reason;
    std::vector<Operation> rows;
    // True iff this line belongs to the S11 evidence family (including an
    // unknown/malformed version). Sticky invalid on malformed/overflow.
    bool feed(std::string_view);
};
nlohmann::json json(const Evidence&);
// Validate against a frozen svut.csr.behavior.manifest.v1 recomputed by
// csr::behavior_manifest. No detached or shortened aggregate can replace it.
bool verify(const Evidence&,const nlohmann::json& manifest,std::string& reason);
}
