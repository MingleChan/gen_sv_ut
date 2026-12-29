#pragma once
#include "core/golden_binding.hpp"
#include "sim/audit.hpp"
#include "sim/sim.hpp"
#include <map>
#include <iosfwd>
#include <cstdint>
#include <optional>
#include <tuple>
namespace svut::golden {
using Json=nlohmann::json;
struct Key {
    std::string param_group,channel,field;
    std::uint64_t epoch=0,input_seq=0,beat=0;
    bool operator==(const Key&)const=default;
    bool operator<(const Key& b)const{
        return std::tie(param_group,channel,epoch,input_seq,beat,field)<std::tie(b.param_group,b.channel,b.epoch,b.input_seq,b.beat,b.field);
    }
};
struct Row {
    Key key;
    std::string port_id,mask,state,bits,waiver;
    unsigned width=0;
    bool signed_value=false;
    std::optional<Json> fixed_point;
};
struct Vectors {
    Json identity,ports;
    std::string file_sha256;
    std::map<Key,Row> rows;
};
Vectors load(const std::filesystem::path& project,const std::filesystem::path& sceneBundle,const std::filesystem::path& vectorFile);
// Pure comparison of the original bounded capture stream, not an E01
// qualification. Production scenario_run separately requires the raw
// physical/SVA audit and the exact verified S13/build/tool receipt.
struct RunIdentity {std::string run,task;};
struct CaptureResult {
    Json report;
    std::vector<audit::Obligation> obligations;
    bool complete=false,physical_identity_verified=false;
};
CaptureResult compare_capture(const Vectors&,std::istream& log,const std::optional<RunIdentity>& expected={},
    const std::optional<std::string>& physical_domain={},bool physical_fixed=false,
    const std::optional<std::string>& deferred_binding={});
// F11 exports strictly input-only actual physical evidence. Never include
// F08 ACTUAL output bits in the script request.
Json script_input_evidence(const std::filesystem::path& project,const std::filesystem::path& sceneBundle,
    std::istream& capture,const RunIdentity& run,const std::string& deferred_binding);
int cli(const std::vector<std::string>& args);
}
