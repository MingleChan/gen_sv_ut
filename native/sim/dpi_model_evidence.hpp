#pragma once
#include "third_party/json.hpp"
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
namespace svut::dpi_model {
struct Evidence {
    bool seen=false,invalid=false,complete=false,tool_error=false;
    std::string binding,run,task,reason;
    uint64_t accepted=0,steps=0,cancelled=0,created=0,resets=0,closed=0;
};
// Reads the actual physical E03 ACCEPT/CANCEL source and the independent
// bridge lifecycle sideband in original stream order. No DLL/model action.
// Normal non-F09 logs retain only a small bounded pre-BEGIN identity buffer.
class EvidenceReader {
public:
    void line(std::string_view);
    Evidence finish() const;
private:
    using Key=std::pair<uint64_t,uint64_t>;
    struct Work {bool stepped=false,cancelled=false;};
    struct Instance {bool initialized=false,ended=false,recent_reset=false;uint64_t steps=0;std::optional<uint64_t> epoch;};
    Evidence result;
    bool pre_overflow=false;
    uint64_t receipt_seq=0;
    std::string domain;
    std::map<Key,Work> work;
    std::map<uint64_t,Instance> instances;
    void bad(std::string_view);
    void identify(std::string_view run,std::string_view task);
};
nlohmann::json as_json(const Evidence&);
bool matches(const Evidence&,std::string_view binding,std::string_view run,std::string_view task);
}
