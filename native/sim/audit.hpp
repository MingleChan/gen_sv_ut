#pragma once

#include "sim/events.hpp"
#include "sim/id_order_evidence.hpp"
#include "sim/csr_behavior_evidence.hpp"
#include "sim/multiclock.hpp"
#include "sim/dpi_model_evidence.hpp"
#include "sim/burst_evidence.hpp"
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <set>
#include <tuple>
#include "third_party/json.hpp"

namespace svut::audit {
struct Issue {
    std::string kind, channel, txn, cycle, field, expected, actual;
};
struct Field {
    std::string channel, name;
    std::uint64_t required, checked, missed, unknown, diff;
};
struct Obligation : Field {
    std::uint64_t beat, unreached, waived;
    std::string mask, reason_hex, reason;
};
struct Cause { std::string source,kind; std::uint64_t line=0,count=1; };
struct SvaReceipt { std::string kind,check,state; std::uint64_t line=0; };
struct AuxiliaryReceipt {
    std::string id,kind;
    std::uint64_t ticks=0,started=0,completed=0,cancelled=0,pending=0,errors=0,data=0,line=0;
};
struct ScenarioEventReceipt {
    std::string layout,program,state,reason;
    std::uint64_t ticks=0,drive=0,accepted=0,completed=0,cancelled=0,line=0,column=0;
    bool closed=false;
};
struct ElasticSummary {
    std::string mode;
    std::uint64_t offered=0,accepted=0,available=0,completed=0,cancelled=0,pending=0,
        wait_ready=0,wait_available=0,wait_consume=0,errors=0;
};
struct Result {
    std::vector<Cause> sources;
    bool timeout=false,saw_terminal=false;
    // Restriction-only marker emitted by an E04 light harness. Detached raw
    // logs still cannot be upgraded to formal FULL by an audit caller.
    bool lightweight_backend=false;
    // Runtime F08 capture is restriction-only. Raw evidence is never
    // a field-check pass without the independent external matcher.
    bool offline_pending=false,offline_capture_complete=false;
    std::vector<Obligation> obligations;
    std::vector<Field> fields;
    std::optional<Issue> first;
    std::string verdict, reason;
    events::Summary events;
    std::optional<ElasticSummary> elastic;
    // Receipt witnesses constrain the verdict; they do not create field proof.
    std::vector<SvaReceipt> sva_receipts;
    std::vector<AuxiliaryReceipt> auxiliary_receipts;
    std::optional<ScenarioEventReceipt> scenario_event;
    nlohmann::json p06=nullptr;
    csr_behavior::Evidence s11;
    std::shared_ptr<const multiclock::EvidenceCollector> p07;
    dpi_model::Evidence f09;
    nlohmann::json s12=nullptr;
};
class Reader {
public:
    void feed(std::string_view bytes);
    void line(std::string_view);
    void defect() { bad=true; }
    // Live progress only. An open stream cannot establish a verdict.
    bool observed_event(std::string_view run,std::string_view task) const {
        const auto& stream=eventReader.summary();
        return !bad && !terminal && stream.began && !stream.invalid && !stream.ended &&
               stream.count==1 && !run.empty() && !task.empty() && stream.run==run && stream.task==task;
    }
    Result finish();
private:
    std::string buffer;
    bool overflow=false, ended=false;
    std::uint64_t line_number=0;
    Result r;
    events::Reader eventReader;
    id_order_evidence::Collector p06Collector;
    bool p06Seen=false;
    multiclock::EvidenceCollector p07Collector;
    dpi_model::EvidenceReader f09Collector;
    burst_evidence::Collector s12Collector;
    bool s12Seen=false,compareBeforeS12=false;
    std::map<std::pair<std::string,std::string>,std::uint64_t> eventNegativeCounts;
    std::set<std::pair<std::string,std::string>> seen;
    std::set<std::tuple<std::string,std::uint64_t,std::string>> rules;
    bool closed=false, failed=false, incomplete=false, empty=false, bad=false, bypass=false;
    bool rules_closed=false, exercised=false, terminal=false, all=false, backend_ended=false;
    std::string elastic_mode;
    std::uint64_t flow_issues=0;
    bool offline_ended=false;
    std::uint64_t offline_records=0;
    // Typed receipt plus raw legacy sibling are two encodings of ONE
    // (rule,check,state). Preserve first cause and exact multiplicity.
    struct SvaWitness { std::string state; unsigned encodings=0; };
    std::map<std::pair<std::string,std::string>,SvaWitness> sva_witnesses;
    bool sva_witness(SvaReceipt receipt,bool typed);
    struct AuxiliaryWitness { std::string kind; std::uint64_t issues=0,max_tick=0,traces=0; bool closed=false; };
    std::map<std::string,AuxiliaryWitness> auxiliary_witnesses;
    void auxiliary_line(std::string_view,bool p09);
    void scenario_event_line(std::string_view);
    void cause(std::string source,std::string kind);
};
nlohmann::json as_json(const Result&);
std::optional<Issue> parse_issue(std::string_view line);
Result read(std::istream& stream,std::string* exact_digest=nullptr);
Result read_file(const std::string& utf8Path);
int run(const std::vector<std::string>& args);
} // namespace svut::audit
