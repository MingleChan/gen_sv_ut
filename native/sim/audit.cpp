#include "sim/audit.hpp"
#include "sim/external_audit.hpp"
#include "sim/judge.hpp"
#include "sim/backend.hpp"
#include "core/sv_text.hpp"
#include "third_party/json.hpp"
#include "third_party/picosha2.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <tuple>
#include <stdexcept>

namespace svut::audit {
namespace {
using namespace std::literals;
using std::string;
using std::string_view;
constexpr auto field_tag = "[SVUT_FIELD_V1] "sv;
constexpr auto issue_tag = "[SVUT_ISSUE_V1] "sv;
constexpr auto end_tag = "[SVUT_FIELDS_END_V1] COUNT="sv;
constexpr auto rule_tag = "[SVUT_OBLIGATION_V1] "sv;
constexpr auto rule_end = "[SVUT_OBLIGATIONS_END_V1] COUNT="sv;
constexpr auto terminal_tag = "[TB_TOP] SIMULATION"sv;
constexpr std::size_t max_line=65536;

bool number(string_view value, std::uint64_t& n) {
    if (value.empty()) return false;
    const auto end = value.data()+value.size();
    const auto r = std::from_chars(value.data(),end,n);
    return r.ec == std::errc{} && r.ptr == end;
}

bool identifier(string_view s) {
    return !s.empty() && s.size()<=1024 && sv::alpha(s.front()) &&
           std::all_of(s.begin(),s.end(),sv::id_char);
}

// FIELD emits the base port. Handwritten V1 producers may identify an element.
// Use canonical decimal subscripts so [1] and [01] cannot evade duplicate detection.
bool field_name(string_view s) {
    const auto first=s.find('[');
    if (s.size()>1024 || !identifier(s.substr(0,first))) return false;
    if (first==s.npos) return true;
    s.remove_prefix(first);
    while (!s.empty()) {
        const auto close=s.find(']');
        if (s.front()!='[' || close==s.npos) return false;
        const auto index=s.substr(1,close-1);
        std::uint64_t unused;
        if ((index.size()>1 && index.front()=='0') || !number(index,unused)) return false;
        s.remove_prefix(close+1);
    }
    return true;
}

// A plain PASS is supported for short logs. If the producer started the
// extended form, require both complete columns, not just a PASS prefix.
bool pass_line(string_view s) {
    if (s=="PASS") return true;
    if (!s.starts_with("PASS ")) return false;
    s=sv::trim(s.substr(5));
    if (!s.starts_with('|')) return false;
    s=sv::trim(s.substr(1));
    const auto split=s.find('|');
    if (split==s.npos || !s.starts_with("DUT:") || !identifier(sv::trim(s.substr(4,split-4))))
        return false;
    s=sv::trim(s.substr(split+1));
    if (!s.starts_with("TIME:")) return false;
    s=sv::trim(s.substr(5));
    const auto digits=[](string_view& value) {
        const auto end=value.find_first_not_of("0123456789");
        if (value.empty() || end==0) return false;
        value.remove_prefix(end==value.npos ? value.size() : end);
        return true;
    };
    if (!digits(s)) return false;
    if (s.starts_with('.')) {
        s.remove_prefix(1);
        if (!digits(s)) return false;
    }
    s=sv::trim(s);
    return s.empty() || s=="s" || s=="ms" || s=="us" || s=="ns" || s=="ps" || s=="fs";
}

// Only consume counters that the legacy formatter actually printed.
bool bad_summary_count(string_view line,string_view label,bool expect_zero=true) {
    const auto start=line.find(label);
    if (start==line.npos) return false;
    if (line.find(label,start+label.size())!=line.npos) return true;
    auto value=sv::trim(line.substr(start+label.size()));
    std::uint64_t count;
    return !number(value.substr(0,value.find_first_of(" |(")),count) || (count==0)!=expect_zero;
}

bool sample(string_view s) {
    return s=="-" || (!s.empty() && s.find_first_not_of("0123456789abcdefABCDEFxXzZ")==s.npos);
}

struct Tokens {
    string_view rest;
    string_view take(string_view key) {
        if (!rest.starts_with(key)) return {};
        rest.remove_prefix(key.size());
        const auto split = rest.find(' ');
        auto out = rest.substr(0,split);
        rest = split==rest.npos ? string_view{} : rest.substr(split+1);
        return out;
    }
};

// F10 summary rows are strict, bounded and only restrict qualification.
// No receipt, even EXERCISED, is a substitute for the independent fields.
constexpr auto sva_tag="[SVUT_SVA_V1] "sv;
bool sva_port_kind(string_view kind) {
    return kind=="RESET_CONTROL" || kind=="RESET_RELEASE" || kind=="FIFO_LEVEL_RANGE";
}
bool sva_check(string_view kind,string_view check,string_view state) {
    const bool two_side=kind=="RV_VALID_HOLD"||kind=="DATA_STABLE"||kind=="DATA_KNOWN";
    const bool port=sva_port_kind(kind);
    const bool known=two_side||port||kind=="CTRL_KNOWN"||kind=="RESPONSE_BOUND"||kind=="NO_SPURIOUS_RESPONSE";
    if(!known) return false;
    if(state=="DISABLED") return check.empty()||(port&&identifier(check));
    if(state!="EXERCISED"&&state!="NOT_EXECUTED"&&state!="UNREACHED")return false;
    if(port)return identifier(check);
    if(two_side)return check=="request"||check=="response";
    if(kind=="CTRL_KNOWN")return check=="reset"||check=="handshake";
    if(kind=="RESPONSE_BOUND")return check=="accept_to_first_available";
    return check=="physical_response";
}
std::optional<SvaReceipt> parse_sva_receipt(string_view line) {
    if(!line.starts_with(sva_tag)||line.ends_with(' '))return {};
    Tokens t{line.substr(sva_tag.size())};
    const auto kind=t.take("KIND=");
    auto check=string_view{};
    const bool has_check=t.rest.starts_with("CHECK=");
    if(has_check){check=t.take("CHECK=");if(check.empty())return {};}
    const auto state=t.take("STATE=");
    if(!t.rest.empty()||!sva_check(kind,check,state))return {};
    return SvaReceipt{string(kind),string(check),string(state),0};
}
// Exact generated legacy sibling format. Any nonmatching old SVA diagnostic
// still uses the historical error parser and can never promote a raw PASS.
std::optional<SvaReceipt> parse_sva_sibling(string_view line) {
    string_view state;
    constexpr auto missing="[SVA][F10_NOT_EXECUTED] "sv;
    constexpr auto unreached="[SVA][F10_UNREACHED] "sv;
    if(line.starts_with(missing)){state="NOT_EXECUTED";line.remove_prefix(missing.size());}
    else if(line.starts_with(unreached)){state="UNREACHED";line.remove_prefix(unreached.size());}
    else return {};
    const auto split=line.find(' ');
    if(split==line.npos)return {};
    const auto kind=line.substr(0,split), check=line.substr(split+1);
    if(!sva_check(kind,check,state))return {};
    return SvaReceipt{string(kind),string(check),string(state),0};
}

bool counts(Tokens& t,Field& f) {
    if (!number(t.take("REQUIRED="),f.required) || !number(t.take("CHECKED="),f.checked)
        || !number(t.take("MISSED="),f.missed) || !number(t.take("UNKNOWN="),f.unknown)
        || !number(t.take("DIFF="),f.diff) || f.checked>f.required
        || f.required-f.checked!=f.missed || f.unknown>f.checked || f.diff>f.checked) return false;
    return true;
}

std::optional<ElasticSummary> parse_elastic(string_view line) {
    constexpr auto tag="[P08_SUMMARY] "sv;
    if(!line.starts_with(tag)||line.ends_with(' '))return {};
    Tokens t{line.substr(tag.size())};ElasticSummary f;
    f.mode=t.take("MODE=");
    if((f.mode!="ordered_untagged"&&f.mode!="ordered_tagged"&&f.mode!="id_ordered")||
       !number(t.take("OFFERED="),f.offered)||!number(t.take("ACCEPTED="),f.accepted)||
       !number(t.take("AVAILABLE="),f.available)||!number(t.take("COMPLETE="),f.completed)||
       !number(t.take("CANCELLED="),f.cancelled)||!number(t.take("PENDING="),f.pending)||
       !number(t.take("WAIT_READY="),f.wait_ready)||!number(t.take("WAIT_AVAILABLE="),f.wait_available)||
       !number(t.take("WAIT_CONSUME="),f.wait_consume)||!number(t.take("ERRORS="),f.errors)||
       !t.rest.empty()||f.offered<f.accepted||f.available>f.accepted||f.completed>f.available||
       f.cancelled>f.accepted-f.completed||f.pending!=f.accepted-f.completed-f.cancelled||
       f.wait_ready>f.errors||f.wait_available>f.errors-f.wait_ready||
       f.wait_consume>f.errors-f.wait_ready-f.wait_available)return {};
    return f;
}

std::optional<Obligation> parse_rule(string_view line) {
    if (!line.starts_with(rule_tag) || line.ends_with(' ')) return {};
    Tokens t{line.substr(rule_tag.size())};
    Obligation rule{};
    rule.channel=t.take("CH=");
    if (!identifier(rule.channel) || !number(t.take("BEAT="),rule.beat) || rule.beat>2147483647) return {};
    rule.name=t.take("FIELD=");
    if (!identifier(rule.name) || !counts(t,rule) ||
        !number(t.take("UNREACHED="),rule.unreached) || !number(t.take("WAIVED="),rule.waived)) return {};
    rule.mask=t.take("MASK=");
    rule.reason_hex=t.take("REASON=");
    const auto hex=[](const string& value){
        return !value.empty() && value.find_first_not_of("0123456789abcdefABCDEF")==string::npos;
    };
    if (!t.rest.empty() || !hex(rule.mask) || rule.mask.size()>256 ||
        rule.mask.find_first_not_of('0')==string::npos) return {};
    if (rule.reason_hex=="-") {
        if (rule.waived) return {};
    } else if (!hex(rule.reason_hex) || rule.reason_hex.size()%2 || rule.required) return {};
    else {
        for (size_t i=0;i<rule.reason_hex.size();i+=2) {
            const char* ptr=rule.reason_hex.data()+i;
            unsigned byte=0;
            std::from_chars(ptr,ptr+2,byte,16); // Already checked for even length and hex digits.
            rule.reason.push_back(static_cast<char>(byte));
        }
        try { sv::check_utf8(rule.reason,"waiver reason"); }
        catch (const std::runtime_error&) { return {}; }
        if (sv::trim(rule.reason).empty()) return {};
    }
    return rule;
}

std::optional<Field> parse_field(string_view line) {
    if (!line.starts_with(field_tag)) return {};
    Tokens t{line.substr(field_tag.size())};
    const auto channel=t.take("CH=");
    const auto name=t.take("FIELD=");
    if (!identifier(channel) || !field_name(name) || line.ends_with(' ')) return {};
    Field f{string(channel),string(name),0,0,0,0,0};
    if (!counts(t,f) || !t.rest.empty()) return {};
    return f;
}

nlohmann::json legacy_json(const Result& r) {
    auto fields=nlohmann::json::array();
    for (const auto& f:r.fields)
        fields.push_back({{"channel",f.channel},{"field",f.name},{"required",f.required},
            {"checked",f.checked},{"missed",f.missed},{"unknown",f.unknown},{"diff",f.diff}});
    auto obligations=nlohmann::json::array();
    for (const auto& o:r.obligations)
        obligations.push_back({{"channel",o.channel},{"field",o.name},{"beat",o.beat},{"required",o.required},
            {"checked",o.checked},{"missed",o.missed},{"unknown",o.unknown},{"diff",o.diff},
            {"unreached",o.unreached},{"waived",o.waived},{"mask",o.mask},{"reason_hex",o.reason_hex},{"reason",o.reason}});
    nlohmann::json first=nullptr;
    if (r.first) {
        const auto& i=*r.first;
        first={{"kind",i.kind},{"channel",i.channel},{"field",i.field},{"txn",i.txn},
               {"cycle",i.cycle},{"expected",i.expected},{"actual",i.actual}};
    }
    nlohmann::json out={{"schema",1},{"verdict",r.verdict},{"reason",r.reason},{"fields",fields},{"obligations",obligations},{"first_issue",first},{"event_evidence",nlohmann::json::parse(events::json(r.events))}};
    if(r.lightweight_backend) out["backend_scope"]="L1_LIGHTWEIGHT";
    if(r.offline_pending){out["offline_pending"]=true;out["offline_capture_complete"]=r.offline_capture_complete;}
    if(!r.sva_receipts.empty()){
        auto receipts=nlohmann::json::array();
        for(auto& row:r.sva_receipts)receipts.push_back({{"kind",row.kind},
            {"check",row.check.empty()?nlohmann::json(nullptr):nlohmann::json(row.check)},
            {"state",row.state},{"line",row.line}});
        out["sva_receipts"]=std::move(receipts);
    }
    if(r.scenario_event){
        const auto& e=*r.scenario_event;
        out["scenario_event"]={{"layout",e.layout},{"program",e.program},{"state",e.state},{"reason",e.reason},
           {"ticks",e.ticks},{"drive",e.drive},{"accepted",e.accepted},{"completed",e.completed},{"cancelled",e.cancelled},
           {"line",e.line},{"column",e.column},{"closed",e.closed}};
    }
    if(!r.auxiliary_receipts.empty()){
        auto rows=nlohmann::json::array();
        for(const auto& a:r.auxiliary_receipts)rows.push_back({{"id",a.id},{"kind",a.kind},{"ticks",a.ticks},
            {"started",a.started},{"completed",a.completed},{"cancelled",a.cancelled},{"pending",a.pending},
            {"errors",a.errors},{"data",a.data},{"line",a.line}});
        out["auxiliary_receipts"]=std::move(rows);
    }
    if(!r.p06.is_null()&&r.p06.value("present",false))out["p06"]=r.p06;
    if(r.s11.seen)out["s11"]=csr_behavior::json(r.s11);
    if(r.p07){auto p=r.p07->verify(nlohmann::json::object());if(p.value("available",false))out["p07"]=std::move(p);}
    if(r.f09.seen)out["f09"]=dpi_model::as_json(r.f09);
    if(r.s12.is_object()&&r.s12.value("present",false))out["s12"]=r.s12;
    if(r.elastic){
        const auto& e=*r.elastic;
        out["elastic"]={{"mode",e.mode},{"offered",e.offered},{"accepted",e.accepted},
            {"available",e.available},{"completed",e.completed},{"cancelled",e.cancelled},
            {"pending",e.pending},{"wait_ready",e.wait_ready},{"wait_available",e.wait_available},
            {"wait_consume",e.wait_consume},{"errors",e.errors},
            {"wire_identity",e.mode=="ordered_tagged"?"tagged":e.mode=="id_ordered"&&r.p06.is_object()&&r.p06.value("valid",false)&&r.p06.at("scope").value("witness",false)?"id_ordered_with_physical_witness":"not_observable_for_equal_payload"}};
    }
    return out;
}

string describe(const Result& r) {
    string s=r.verdict+" "+r.reason;
    if (r.first) {
        const auto& i=*r.first;
        s+=" "+i.kind+" "+i.channel+" #"+i.txn+" C"+i.cycle+" "+i.field+" EXP="+i.expected+" ACT="+i.actual;
    }
    return s;
}
} // namespace

std::optional<Issue> parse_issue(string_view line) {
    if (!line.starts_with(issue_tag) || line.size()>max_line || line.ends_with(' ')) return {};
    Tokens t{line.substr(issue_tag.size())};
    const auto kind=t.take("KIND=");
    const auto ch=t.take("CH=");
    const auto txn=t.take("TXN=");
    const auto cycle=t.take("CYCLE=");
    const auto field=t.take("FIELD=");
    const auto exp=t.take("EXP=");
    const auto act=t.take("ACT=");
    std::uint64_t n;
    if ((kind!="DIFF" && kind!="UNKNOWN" && kind!="SKIP" && kind!="MISSING" &&
         kind!="EXTRA" && kind!="VALID_X") || (ch!="-" && !identifier(ch)) ||
        (txn!="-" && !number(txn,n)) || (cycle!="-" && !number(cycle,n)) || (field!="-" && !field_name(field)) ||
        !sample(exp) || !sample(act) || !t.rest.empty()) return {};
    return Issue{string(kind),string(ch),string(txn),string(cycle),string(field),string(exp),string(act)};
}

void Reader::line(string_view line) {
    ++line_number;
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.size()>max_line || line.find_first_of("\0\r",0,2)!=line.npos) {
            bad=true;
            return;
        }
        if(line.starts_with("[SVUT_P06_"))p06Seen=true;
        if(p06Seen)p06Collector.feed_line(line);
        p07Collector.line(line);
        f09Collector.line(line);
        s12Collector.line(line);
        if(auto first=line.find_first_not_of(" \t");first!=line.npos&&line.substr(first).starts_with("[SVUT_S12")){
            if(!s12Seen&&compareBeforeS12){bad=true;cause("S12","COMPARE_BEFORE_BURST_BEGIN");}
            s12Seen=true;
        }
        if(r.s11.feed(line)){
            if(r.s11.invalid||terminal)bad=true;
            return;
        }
        if (line.find("[SVUT_BACKEND")!=line.npos) {
            if (line=="[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1") {
                if (r.lightweight_backend || backend_ended || terminal || closed || rules_closed ||
                    !r.obligations.empty() || !r.fields.empty() || eventReader.summary().began) {
                    bad=true; cause("BACKEND","MARKER_MALFORMED");
                } else r.lightweight_backend=true;
            } else if (line=="[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1") {
                if(!r.lightweight_backend||backend_ended||terminal||!rules_closed||r.obligations.empty()){
                    bad=true; cause("BACKEND","MARKER_TRUNCATED");
                } else backend_ended=true;
            } else {
                bad=true; cause("BACKEND","MARKER_MALFORMED");
            }
            return;
        }
        if(line.find("[SVUT_S05")!=line.npos){scenario_event_line(line);return;}
        if(line.find("[SVUT_P09")!=line.npos || line.find("[SVUT_P10")!=line.npos){
            auxiliary_line(line,line.find("[SVUT_P09")!=line.npos);
            return;
        }
        if(line.find("[SVUT_SVA")!=line.npos){
            auto receipt=parse_sva_receipt(line);
            if(terminal||!receipt){bad=true;cause("SVA","F10_RECEIPT_MALFORMED");}
            else sva_witness(std::move(*receipt),true);
            return;
        }
        if (events::is_protocol(line)) {
            if (terminal) bad=true;
            if (auto negative=eventReader.line(line)) {
                const auto& [source,kind]=*negative;
                ++eventNegativeCounts[{source,kind}];
                // SKIP is incomplete rather than a failed comparison in E01.
                if (kind=="SKIP") incomplete=true;
                else {
                    failed=true;
                    if (kind=="TIMEOUT") r.timeout=true;
                    auto& sources=r.sources;
                    if (std::none_of(sources.begin(),sources.end(),[&](const auto& entry){
                            return entry.source==source && entry.kind==kind;}))
                        sources.push_back({source,kind,line_number,0});
                }
            }
            if (eventReader.summary().invalid) bad=true;
            else if(p06Seen||s12Seen||(!compareBeforeS12&&line.find("COMPARE")!=line.npos))if(auto event=events::parse(line)){
                if(p06Seen)p06Collector.observe_event(*event);
                if(s12Seen)s12Collector.event(*event);else if(event->kind=="COMPARE")compareBeforeS12=true;
            }
            return;
        }
        // Restriction-only F08 framing; the production external matcher
        // additionally verifies every six-key row and exact identities.
        if (line.find("[SVUT_F08_")!=line.npos) {
            constexpr auto begin="[SVUT_F08_BEGIN_V1] "sv;
            constexpr auto row="[SVUT_F08_ROW_V1] "sv;
            constexpr auto end="[SVUT_F08_END_V1] COUNT="sv;
            if(terminal){bad=true;return;}
            if(line.starts_with(begin)){
                if(r.offline_pending||offline_ended||!line.substr(begin.size()).starts_with('{')||!line.ends_with('}'))bad=true;
                r.offline_pending=true;
            }else if(line.starts_with(row)){
                if(!r.offline_pending||offline_ended||!line.substr(row.size()).starts_with('{')||!line.ends_with('}')||
                   offline_records>=786432)bad=true;
                else ++offline_records;
            }else if(line.starts_with(end)){
                std::uint64_t n=0;
                if(!r.offline_pending||offline_ended||!number(line.substr(end.size()),n)||n!=offline_records)bad=true;
                offline_ended=true;
            }else bad=true;
            return;
        }
        if (sv::trim(line)=="[TB_TOP] OFFLINE_CAPTURE_COMPLETE") {
            if(terminal||!r.offline_pending||!offline_ended||!rules_closed||rules.empty())bad=true;
            else r.offline_capture_complete=true;
            terminal=true;r.saw_terminal=true;
            return;
        }
        // Do not let a log prefix hide an issue, or whitespace repair a corrupt token.
        if (line.find("[SVUT_OBL")!=line.npos) {
            if (terminal || closed || rules_closed) { bad=true; return; }
            if (line.starts_with(rule_end)) {
                std::uint64_t count=0;
                if (!number(line.substr(rule_end.size()),count) || !count || count!=rules.size()) bad=true;
                rules_closed=true;
            } else if (auto o=parse_rule(line)) {
                if (rules.size()>=65536 || !rules.emplace(o->channel,o->beat,o->name).second) {
                    bad=true; return;
                }
                empty |= !o->required && !o->waived;
                exercised |= o->required!=0;
                incomplete |= o->missed!=0;
                if (o->diff || o->unknown) cause("SCB",o->diff?"DIFF":"UNKNOWN");
                r.obligations.push_back(*o);
            } else bad=true;
            return;
        }
        if ((line.find("[SVUT_F")!=line.npos && line.find("[SVUT_FAIL_V1] ")==line.npos) || line.find("[SVUT_I")!=line.npos) {
            if (terminal || closed) { bad=true; return; }
            if (line.starts_with(end_tag)) {
                std::uint64_t count=0;
                if (!number(line.substr(end_tag.size()),count) || count!=r.fields.size()) bad=true;
                closed=true;
            } else if (auto f=parse_field(line)) {
                if (r.fields.size()>=65536 || !seen.emplace(f->channel,f->name).second) { bad=true; return; }
                empty |= !f->required;
                incomplete |= f->missed!=0;
                if (f->diff || f->unknown) cause("SCB",f->diff?"DIFF":"UNKNOWN");
                r.fields.push_back(*f);
            } else if (auto i=parse_issue(line)) {
                if (i->kind=="SKIP") incomplete=true;
                else cause(i->kind=="EXTRA" || i->kind=="MISSING" || i->kind=="VALID_X"?"OBS":"SCB",i->kind);
                if (!r.first) r.first=*i;
            } else bad=true;
            return;
        }
        line=sv::trim(line);
        if (line.starts_with("[TB_TOP]") && !line.starts_with(terminal_tag)) {
            const auto tail=sv::trim(line.substr("[TB_TOP]"sv.size()));
            if (tail.starts_with("SIMULATION") || (!tail.empty() && "SIMULATION"sv.starts_with(tail)))
                bad=true;
        }
        if (line.find(terminal_tag)!=line.npos) {
            if (terminal || !line.starts_with(terminal_tag) || line.find(terminal_tag,1)!=line.npos) {
                bad=true;
                return;
            }
            terminal=true; r.saw_terminal=true;
            line.remove_prefix(terminal_tag.size());
            if (!line.starts_with(' ')) bad=true;
            line=sv::trim(line);
            if (line=="FAIL" || line.starts_with("FAIL ")) cause("SCB","SIMULATION_FAIL");
            else if (line.starts_with("PASS (BYPASS_SCB UNCHECKED)")) bypass=true;
            else if (!pass_line(line) || r.offline_pending) bad=true;
        }
        if (line.starts_with("[SCB MISMATCH]") || line.starts_with("[SVUT_FAIL_V1] "))
            cause("SCB","MISMATCH");
        if (line.starts_with("[P08_MODE] ")) {
            constexpr auto tag="[P08_MODE] "sv;
            auto mode=line.substr(tag.size(),line.find(';',tag.size())-tag.size());
            if(!elastic_mode.empty()||terminal||(mode!="ordered_untagged"&&mode!="ordered_tagged"&&mode!="id_ordered"))bad=true;
            else elastic_mode=mode;
        }
        if (line.starts_with("[P08_SUMMARY] ")) {
            auto phase=parse_elastic(line);
            if(!phase||r.elastic||terminal||elastic_mode!=phase->mode||phase->errors!=flow_issues)bad=true;
            else {
                r.elastic=phase;
                if(phase->errors)cause("FLOW","ELASTIC_ERROR");
                if(phase->pending)cause("FLOW","PENDING");
                if(phase->completed==0)incomplete=true;
                r.timeout |= phase->wait_ready||phase->wait_available||phase->wait_consume;
            }
            return;
        }
        if (line.starts_with("[FLOW_ISSUE] ")) {
            auto kind=Tokens{line.substr(13)}.take("KIND=");
            ++flow_issues;
            if(!identifier(kind)){bad=true;cause("FLOW","MALFORMED");}
            else {
                r.timeout |= kind=="WAIT_READY"||kind=="WAIT_AVAILABLE"||kind=="WAIT_CONSUME";
                cause("FLOW",string(kind));
            }
        }
        if (line.starts_with("[OBS_ISSUE]") || line.starts_with("[OBS_ERROR]") ||
            line.starts_with("[OBS MISMATCH]")) cause("OBS","FAIL");
        if (line.starts_with("[SVA]") ||
            ((line.starts_with("ERROR:") || line.starts_with("Error:") || line.starts_with("%Error") ||
              line.starts_with("[ERROR]")) && line.find("[SVA][")!=line.npos))
            {
                auto at=line.find("[SVA][");
                auto stop=at==line.npos?line.npos:line.find(']',at+6);
                auto kind=stop==line.npos?string_view{}:line.substr(at+6,stop-at-6);
                if(stop!=line.npos && !identifier(kind)) {bad=true;cause("SVA","MALFORMED");}
                else if(auto receipt=parse_sva_sibling(line))sva_witness(std::move(*receipt),false);
                else cause("SVA",kind.empty()?"FAIL":string(kind));
            }
        if (line=="SIMULATION FAIL") cause("SCB","SIMULATION_FAIL");
        if(line.starts_with("UVM_ERROR @") || line.starts_with("UVM_FATAL @") ||
           line.starts_with("ERROR:") || line.starts_with("Error:") || line.starts_with("FATAL:") ||
           line.starts_with("Error-[") || line.starts_with("ERROR-[") ||
           line.starts_with("%Error") || line.starts_with("%Fatal") ||
           line.starts_with("\"ERROR\"") || line.starts_with("\"FATAL\"") ||
           (line.starts_with('"') && (line.find(".sv\",")!=line.npos || line.find(".svh\",")!=line.npos) &&
            (line.find("Error-[")!=line.npos || line.find("ERROR:")!=line.npos || line.find("FATAL:")!=line.npos)))
            cause("TOOL","ERROR");
        if (line.starts_with("[TEST_MGR]") &&
            (line.find("Running ALL ")!=line.npos || line.find("+TC=all")!=line.npos))
            all=true;
        // Logger verbosity may suppress individual errors. Read the surviving
        // summary and bypass signals even when another line advertises PASS.
        r.timeout |= line.find("WATCHDOG TIMEOUT")!=line.npos || line.find("DRAIN TIMEOUT")!=line.npos || line.starts_with("[TIMEOUT]");
        bool line_failed=false;
        if (line.find("[SCOREBOARD SUMMARY]")!=line.npos) {
            bypass |= line.find("BYPASS MODE")!=line.npos;
            line_failed |= bad_summary_count(line,"MISMATCH:") || bad_summary_count(line,"MISSING:") ||
                      bad_summary_count(line,"UNEXPECTED:") || bad_summary_count(line,"| MATCH:",false) ||
                      bad_summary_count(line,"| FIELDS:",false);
        }
        if (line.find("[LOGGER SUMMARY]")!=line.npos) line_failed |= bad_summary_count(line,"ERROR:");
        if (line.find("[TEST_MGR]")!=line.npos) {
            line_failed |= bad_summary_count(line,"| FAIL=");
            bypass |= line.find(" +BYPASS_SCB")!=line.npos;
        }
        bypass |= line.find("+BYPASS_SCB active")!=line.npos || line.find("BYPASS_SCB UNCHECKED")!=line.npos;
        line_failed |= line.find("[FATAL]")!=line.npos ||
                  line.find("[ERROR]")!=line.npos || line.find("WATCHDOG TIMEOUT")!=line.npos ||
                  line.find("DRAIN TIMEOUT")!=line.npos || line.find("[FAIL]")!=line.npos ||
                  line.find("[TIMEOUT]")!=line.npos || line.find("(Result=FAIL)")!=line.npos;
        if (line_failed) cause("SCB","FAIL");
}
void Reader::scenario_event_line(string_view line){
    constexpr auto begin="[SVUT_S05_BEGIN_V1] "sv,stop="[SVUT_S05_STOP_V1] "sv;
    auto invalid=[&]{bad=true;cause("S05","SCENE_RECEIPT_MALFORMED");};
    auto hash=[](string_view h){return h.size()==64&&h.find_first_not_of("0123456789abcdef")==h.npos;};
    auto token=[](string_view t){return !t.empty()&&t.size()<=64&&t.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")==t.npos;};
    if(terminal||line.ends_with(' ')){invalid();return;}
    if(line.starts_with(begin)){
        Tokens t{line.substr(begin.size())};auto layout=t.take("LAYOUT="),program=t.take("PROGRAM=");
        if(r.scenario_event||!hash(layout)||!hash(program)||!t.rest.empty()){invalid();return;}
        ScenarioEventReceipt e;e.layout=layout;e.program=program;r.scenario_event=std::move(e);return;
    }
    if(!line.starts_with(stop)||!r.scenario_event||r.scenario_event->closed){invalid();return;}
    Tokens t{line.substr(stop.size())};auto layout=t.take("LAYOUT="),program=t.take("PROGRAM="),
        state=t.take("STATE="),reason=t.take("REASON=");
    auto e=*r.scenario_event;
    if(layout!=e.layout||program!=e.program||(state!="COMPLETE"&&state!="FAIL")||
       !token(reason)||((state=="COMPLETE")!=(reason=="OK"))||
       !number(t.take("TICKS="),e.ticks)||!number(t.take("DRIVE="),e.drive)||
       !number(t.take("ACCEPT="),e.accepted)||!number(t.take("COMPLETE="),e.completed)||
       !number(t.take("CANCEL="),e.cancelled)||!number(t.take("LINE="),e.line)||
       !number(t.take("COL="),e.column)||!t.rest.empty()||
       e.accepted>e.drive||e.completed>e.accepted||e.cancelled>e.accepted-e.completed||
       (state=="COMPLETE"&&e.cancelled!=e.accepted-e.completed)){
        invalid();return;
    }
    e.state=state;e.reason=reason;e.closed=true;r.scenario_event=std::move(e);
    if(state=="FAIL")cause("S05",string(reason));
}
void Reader::auxiliary_line(string_view line,bool p09){
    const string source=p09?"P09":"P10";
    auto invalid=[&]{bad=true;cause(source,"AUX_RECEIPT_MALFORMED");};
    const string stem="[SVUT_"+source+"_";
    const auto begin=stem+"BEGIN_V1] ", summary=stem+"SUMMARY_V1] ", issue=stem+"ISSUE_V1] ", trace=stem+"TXN_V1] ";
    auto valid_kind=[&](string_view k){return p09?(k=="APB4"||k=="AXI4_LITE"):(k=="SRAM"||k=="REQ_ACK"||k=="SINK");};
    auto token=[](string_view k){return !k.empty()&&k.size()<=64&&k.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")==k.npos;};
    auto id_ok=[&](string_view id){return id.size()==28&&id.starts_with(p09?"p09_":"p10_")&&id.substr(4).find_first_not_of("0123456789abcdef")==id.npos;};
    auto bits=[](string_view value){return value=="-"||(!value.empty()&&value.size()<=4096&&value.find_first_not_of("01xXzZ")==value.npos);};
    if(terminal||line.ends_with(' ')){invalid();return;}
    if(line.starts_with(begin)){
        Tokens t{line.substr(begin.size())};auto id=t.take("ID="),kind=t.take("KIND=");
        if(!id_ok(id)||!valid_kind(kind)||!t.rest.empty()||auxiliary_witnesses.size()>=1024||
           !auxiliary_witnesses.emplace(string(id),AuxiliaryWitness{string(kind)}).second)invalid();
        return;
    }
    const bool is_summary=line.starts_with(summary),is_issue=line.starts_with(issue),is_trace=!p09&&line.starts_with(trace);
    if(!is_summary&&!is_issue&&!is_trace){invalid();return;}
    Tokens t{line.substr(is_summary?summary.size():is_issue?issue.size():trace.size())};
    auto id=t.take("ID=");auto it=auxiliary_witnesses.find(string(id));
    if(!id_ok(id)||it==auxiliary_witnesses.end()||it->second.closed){invalid();return;}
    auto& w=it->second;
    if(is_issue){
        auto kind=t.take("KIND=");auto port=p09?string_view{}:t.take("PORT=");std::uint64_t tick=0;
        if(!token(kind)||(!p09&&port!="A"&&port!="B"&&port!="LINK")||!number(t.take("TICK="),tick)||
           !t.rest.empty()||w.issues==UINT64_MAX){invalid();return;}
        ++w.issues;w.max_tick=std::max(w.max_tick,tick);
        cause(source,string(kind));return;
    }
    if(is_trace){
        std::uint64_t tick=0;const bool valid_tick=number(t.take("TICK="),tick);
        const auto op=t.take("OP="),port=t.take("PORT="),addr=t.take("ADDR="),mask=t.take("MASK="),
            data=t.take("DATA="),status=t.take("STATUS=");
        if(!valid_tick||!token(op)||(port!="A"&&port!="B"&&port!="LINK")||!bits(addr)||!bits(mask)||!bits(data)||
           !token(status)||!t.rest.empty()||w.traces>=1000000){invalid();return;}
        ++w.traces;w.max_tick=std::max(w.max_tick,tick);return;
    }
    auto kind=t.take("KIND=");AuxiliaryReceipt a;a.id=id;a.kind=kind;a.line=line_number;
    if(kind!=w.kind||!number(t.take("TICKS="),a.ticks)||!number(t.take("STARTED="),a.started)||
       !number(t.take("COMPLETED="),a.completed)||!number(t.take("CANCELLED="),a.cancelled)||
       !number(t.take("PENDING="),a.pending)||!number(t.take("ERRORS="),a.errors)||
       (p09&&!number(t.take("DATA="),a.data))||!t.rest.empty()||
       a.completed>a.started||a.cancelled>a.started-a.completed||
       a.pending!=a.started-a.completed-a.cancelled||a.errors!=w.issues||a.ticks<w.max_tick){
        invalid();return;
    }
    w.closed=true;
    r.auxiliary_receipts.push_back(a);
    if(!a.ticks||!a.completed||a.pending||(p09&&!a.data))cause(source,"AUX_UNEXERCISED_OR_PENDING");
}
bool Reader::sva_witness(SvaReceipt receipt,bool typed) {
    auto invalid=[&]{bad=true;cause("SVA","F10_RECEIPT_MALFORMED");return false;};
    const auto key=std::make_pair(receipt.kind,receipt.check);
    const auto flag=typed?1u:2u;
    auto it=sva_witnesses.find(key);
    if(it!=sva_witnesses.end()){
        if(it->second.state!=receipt.state||(it->second.encodings&flag))return invalid();
        // Same failure, alternate old/raw encoding. Do not increment the
        // source count or reorder its first line.
        it->second.encodings|=flag;
    }else{
        if(sva_witnesses.size()>=1024)return invalid();
        const auto begin=sva_witnesses.lower_bound({receipt.kind,{}});
        if(begin!=sva_witnesses.end()&&begin->first.first==receipt.kind&&
           (receipt.check.empty()||begin->first.second.empty()))return invalid();
        sva_witnesses.emplace(key,SvaWitness{receipt.state,flag});
        if(receipt.state=="NOT_EXECUTED"||receipt.state=="UNREACHED")
            cause("SVA","F10_"+receipt.state);
    }
    if(typed){receipt.line=line_number;r.sva_receipts.push_back(std::move(receipt));}
    return true;
}
void Reader::cause(string source,string kind) {
    failed=true;
    auto previous=std::find_if(r.sources.begin(),r.sources.end(),[&](const Cause& c){return c.source==source && c.kind==kind;});
    if (previous!=r.sources.end()) ++previous->count;
    else if (r.sources.size()<65536) r.sources.push_back({std::move(source),std::move(kind),line_number,1});
    else bad=true;
}
void Reader::feed(string_view bytes) {
    if (ended) return;
    for (char c:bytes) {
        if (c=='\n') {
            if (overflow) { bad=true; ++line_number; }
            else line(buffer);
            buffer.clear(); overflow=false;
        } else if (!overflow) {
            if (buffer.size()>=max_line+1) {overflow=true; bad=true;buffer.clear();}
            else buffer+=c;
        }
    }
}
Result Reader::finish() {
    if (ended) return r;
    ended=true;
    if (overflow) bad=true;
    else if (!buffer.empty()) line(buffer);
    buffer.clear();
    r.events=eventReader.summary();
    p07Collector.seal(r.events);r.p07=std::make_shared<const multiclock::EvidenceCollector>(std::move(p07Collector));
    r.f09=f09Collector.finish();
    if(r.f09.invalid||(r.f09.seen&&!r.f09.complete&&!r.f09.tool_error)){bad=true;cause("F09","DPI_RECEIPT_MALFORMED_OR_INCOMPLETE");}
    if(r.f09.tool_error){cause("F09","DPI_TOOL_ERROR");}
    if(r.lightweight_backend&&!backend_ended){bad=true;cause("BACKEND","MARKER_TRUNCATED");}
    if (r.events.invalid || (r.events.began && !r.events.ended)) bad=true;
    if(p06Seen||elastic_mode=="id_ordered"){
        r.p06=p06Collector.finish();bool ok=r.p06.value("present",false)&&r.p06.value("valid",false)&&r.p06.value("closed",false)&&
            r.events.complete()&&r.p06.value("run_id",string{})==r.events.run&&r.p06.value("task_id",string{})==r.events.task&&
            r.elastic&&r.elastic->mode=="id_ordered";
        if(ok){
            const auto& e=*r.elastic;const auto& s=r.p06.at("summary");
            ok=s.at("accepted")==e.accepted&&s.at("available")==e.available&&s.at("completed")==e.completed&&
               s.at("cancelled")==e.cancelled&&s.at("pending")==e.pending&&s.at("errors")==e.errors;
        }
        if(!ok){bad=true;cause("P06","ID_LEDGER_PROOF_MISMATCH");}
    }
    r.s12=s12Collector.finish();
    if(r.s12.is_object()&&r.s12.value("present",false)){
        bool ok=r.s12.value("valid",false)&&r.s12.value("closed",false)&&r.events.complete()&&
            r.s12.value("run_id",string{})==r.events.run&&r.s12.value("task_id",string{})==r.events.task&&
            r.p06.is_object()&&r.p06.value("valid",false)&&r.p06.value("closed",false)&&r.elastic&&r.elastic->mode=="id_ordered";
        if(ok){const auto& s=r.s12.at("summary");const auto& e=*r.elastic;
            ok=s.at("aw")==e.accepted&&s.at("b")==e.completed&&s.at("cancelled")==e.cancelled&&s.at("pending")==0&&s.at("errors")==0;}
        if(!ok){bad=true;cause("S12","BURST_PHYSICAL_PROOF_MISMATCH");}
    }
    if(r.s11.invalid){bad=true;cause("S11","CSR_BEHAVIOR_MALFORMED");}

    // Alternate V1 and V2 encodings often witness the same event. Preserve
    // physical encounter order and max multiplicity of each kind, not their sum.
    for (auto& source:r.sources)
        if (auto i=eventNegativeCounts.find({source.source,source.kind});i!=eventNegativeCounts.end())
            source.count=std::max(source.count,i->second);
    for(const auto& [id,w]:auxiliary_witnesses)if(!w.closed){bad=true;cause(id.starts_with("p09_")?"P09":"P10","AUX_SUMMARY_MISSING");}
    if(r.elastic)for(const auto& a:r.auxiliary_receipts)
        if(a.id.starts_with("p09_")&&a.data!=r.elastic->accepted){bad=true;cause("P09","DATA_ACCEPT_COUNT_MISMATCH");}
    if(r.scenario_event){
        const auto& e=*r.scenario_event;
        if(!e.closed){bad=true;cause("S05","SCENE_STOP_MISSING");}
        if(e.state=="COMPLETE"&&(!r.elastic||!r.events.complete()||
            e.drive!=r.elastic->offered||e.accepted!=r.elastic->accepted||
            e.completed!=r.elastic->completed||e.cancelled!=r.elastic->cancelled||
            r.elastic->pending||!e.ticks)){
            bad=true;cause("S05","SCENE_PHYSICAL_RECEIPT_MISMATCH");
        }
    }
    if(!elastic_mode.empty()&&terminal&&!r.elastic)bad=true;
    if(r.offline_pending&&(!offline_ended||!r.events.complete()))bad=true;
    if(r.elastic) {
        const auto& e=*r.elastic;
        const auto expected=e.accepted-e.cancelled;
        for(const auto& o:r.obligations) {
            // Every declared elastic output rule is registered on ACCEPT;
            // cancelled work is removed from all denominators. An RM can't
            // reduce obligations by omitting predictions.
            if(o.beat!=0||o.channel!="default"||o.required>expected||
               o.unreached>expected-o.required||o.waived!=expected-o.required-o.unreached||
               o.checked>e.completed)bad=true;
        }
        if(r.events.began&&r.events.ended) {
            auto cnt=[&](const char* key){auto it=r.events.by_kind.find(key);return it==r.events.by_kind.end()?0:it->second;};
            // CANCEL may also describe an OFFER aborted by reset, for which
            // no ACCEPT obligation or fabricated source identity exists.
            if(cnt("OFFER")!=e.offered||cnt("ACCEPT")!=e.accepted||cnt("AVAILABLE")!=e.available||
               cnt("COMPLETE")!=e.completed||cnt("CANCEL")<e.cancelled)bad=true;
        }
        if(r.obligations.empty())incomplete=true;
    }
    for (const auto& o:r.obligations)
        if (seen.contains({o.channel,o.name})) bad=true;
    if (bad) { r.verdict="INVALID"; r.reason="invalid, duplicate or contradictory evidence"; }
    else if (failed) { r.verdict="FAIL"; r.reason=incomplete?"failure and missing checks":"simulation or check failure"; }
    else if ((!rules.empty() && !rules_closed) || (!r.fields.empty() && !closed)) {
        r.verdict="UNVERIFIED"; r.reason=!rules.empty() && !rules_closed?"missing obligation trailer":"missing field trailer";
    } else if (all || bypass || !terminal || (r.fields.empty() && rules.empty())) {
        r.verdict="UNVERIFIED";
        r.reason=all?"unattributed multi-testcase evidence":bypass?"scoreboard bypassed":!terminal?"missing terminal result":
                 !closed?"missing field trailer":"no required fields";
    } else if (r.offline_pending) {
        r.verdict="INCOMPLETE"; r.reason="offline golden comparison pending";
    } else if (incomplete || empty || (r.fields.empty() && !exercised)) {
        r.verdict="INCOMPLETE"; r.reason=incomplete?"missing checks":"required field not exercised";
    } else { r.verdict="COMPLETE"; r.reason="declared field checks complete"; }
    return r;
}

namespace {
Result read_stream(std::istream& stream,string* exact_digest,ExternalAudit* snapshot,std::stop_token cancel) {
    Reader reader;
    std::array<char,65536> chunk;
    picosha2::hash256_one_by_one digest;
    while (stream.read(chunk.data(),chunk.size()) || stream.gcount()) {
        if (snapshot) {
            if (cancel.stop_requested()) throw std::runtime_error("audit cancelled");
            const auto bytes=static_cast<std::size_t>(stream.gcount());
            const auto keep=std::min(bytes,chunk.size()-snapshot->preview.size());
            snapshot->preview.append(chunk.data(),keep);
            snapshot->preview_truncated |= keep<bytes;
        }
        if (exact_digest) digest.process(chunk.data(),chunk.data()+stream.gcount());
        reader.feed(string_view(chunk.data(),static_cast<std::size_t>(stream.gcount())));
    }
    if (stream.bad() || !stream.eof()) throw std::runtime_error("Cannot read simulation log");
    if (exact_digest) {
        digest.finish();
        *exact_digest=picosha2::get_hash_hex_string(digest);
    }
    return reader.finish();
}
} // namespace
Result read(std::istream& stream,string* exact_digest) {
    return read_stream(stream,exact_digest,nullptr,{});
}
Result read_file(const string& utf8Path) {
    auto path=sv::path_from_utf8(utf8Path);
    if (!std::filesystem::is_regular_file(path)) throw std::runtime_error("Not a log file");
    std::ifstream file(path,std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open simulation log");
    return read(file);
}
nlohmann::json as_json(const Result& r) {
    return legacy_json(r);
}

namespace {
int qual_rank(const string& q) {
    if (q=="UNSUPPORTED") return 0;
    if (q=="LIMITED") return 1;
    if (q=="FULL") return 2;
    return -1;
}
string xml_attr(const string& s) {
    string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c=='&') out+="&amp;";
        else if (c=='<') out+="&lt;";
        else if (c=='>') out+="&gt;";
        else if (c=='"') out+="&quot;";
        else out+=c;
    }
    return out;
}
void apply_provenance(const std::filesystem::path& provPath,const string& logDigest,bool qualExplicit,
                      judge::Context& ctx,Result& r) {
    namespace fs=std::filesystem;
    using J=nlohmann::json;
    auto fail=[&](string reason,string kind) {
        r.verdict="INVALID";
        r.reason=std::move(reason);
        r.sources.push_back({"BACKEND",std::move(kind),0,1});
    };
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(provPath,ec)) || ec) {
        fail("backend provenance sidecar missing or symlink","PROVENANCE_INVALID");
        return;
    }
    if (fs::file_size(provPath,ec)>1024*1024 || ec) {
        fail("backend provenance sidecar oversized","PROVENANCE_INVALID");
        return;
    }
    std::ifstream in(provPath,std::ios::binary);
    if (!in) { fail("cannot open backend provenance sidecar","PROVENANCE_INVALID"); return; }
    const string bytes((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
    if (in.bad() || bytes.find('\0')!=string::npos) {
        fail("invalid backend provenance bytes","PROVENANCE_INVALID");
        return;
    }
    try {
        bool duplicate=false;
        std::vector<std::set<string>> seenKeys;
        auto j=J::parse(bytes,[&](int depth,J::parse_event_t ev,J& val) {
            if (depth>16) return false;
            if (ev==J::parse_event_t::object_start) seenKeys.emplace_back();
            else if (ev==J::parse_event_t::object_end && !seenKeys.empty()) seenKeys.pop_back();
            else if (ev==J::parse_event_t::key && !seenKeys.empty())
                if (!seenKeys.back().insert(val.get<string>()).second) duplicate=true;
            return true;
        });
        if (duplicate || !j.is_object() || j.at("schema")!="svut.backend.provenance.v1") {
            fail("invalid backend provenance schema","PROVENANCE_INVALID");
            return;
        }
        const auto savedDigest=j.at("log_sha256").get<string>();
        if (savedDigest.size()!=64 || savedDigest!=logDigest) {
            fail("backend provenance log digest mismatch","PROVENANCE_DIGEST_MISMATCH");
            return;
        }
        const auto& b=j.at("backend");
        const auto bname=b.at("name").get<string>();
        const auto bver=b.at("version").get<string>();
        const auto bflags=b.at("flags").get<sim::Args>();
        const auto declared=backend::declare(bname,bver,bflags);
        const auto matrixQual=declared.at("qualification").get<string>();
        const auto claimedQual=j.at("qualification").get<string>();
        if (qual_rank(claimedQual)<0 || qual_rank(claimedQual)>qual_rank(matrixQual)) {
            fail("forged or unverified backend qualification claim","PROVENANCE_FORGED");
            return;
        }
        const bool provSmoke=j.value("smoke",false);
        if (provSmoke && !r.lightweight_backend) {
            fail("lightweight backend marker stripped from provenance-bound log","MARKER_TRUNCATED");
            return;
        }
        if (qualExplicit) {
            if (qual_rank(claimedQual)<qual_rank(ctx.qualification)) ctx.qualification=claimedQual;
        } else {
            ctx.qualification=claimedQual;
        }
        if (provSmoke) ctx.smoke=true;
    } catch (const std::exception&) {
        fail("malformed backend provenance sidecar","PROVENANCE_INVALID");
    }
}

// Both callers use the CLI's filename restrictions, adjacent-file policy,
// exact byte digest and provenance checks. Never infer proof from a project
// open in another view, nor rediscover files between renderings.
Result read_detached(const string& name,std::optional<std::filesystem::path> provenancePath,
                     judge::Context& ctx,bool qualExplicit,events::SourceStamp* source,
                     ExternalAudit* snapshot=nullptr,std::stop_token cancel={}) {
    const auto logPath=sv::path_from_utf8(name);
    if (!std::filesystem::is_regular_file(logPath)) throw std::runtime_error("Not a log file");
    if (source) *source=events::SourceStamp{events::file_identity(name),{}};
    std::ifstream file(logPath,std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open simulation log");
    string exactDigest;
    auto r=read_stream(file,&exactDigest,snapshot,cancel);
    if (source) {
        source->digest=exactDigest;
        if (source->identity!=events::file_identity(name))
            throw std::runtime_error("event log replaced during audit");
    }
    if (sv::utf8(logPath.filename()).starts_with("sim_all_") && r.verdict=="COMPLETE") {
        r.verdict="UNVERIFIED";r.reason="unattributed multi-testcase evidence";
    }
    if (!provenancePath) {
        auto adjacent=logPath;
        adjacent+=".provenance.json";
        std::error_code ec;
        if (std::filesystem::exists(std::filesystem::symlink_status(adjacent,ec)) && !ec)
            provenancePath=std::move(adjacent);
    }
    if (provenancePath) apply_provenance(*provenancePath,exactDigest,qualExplicit,ctx,r);
    if (snapshot) {
        snapshot->digest=exactDigest;
        if (provenancePath) snapshot->provenance=sv::utf8(*provenancePath);
    }
    return r;
}

nlohmann::json machine_report(const Result& r,const judge::Outcome& judged) {
    auto data=as_json(r);
    data["judgment"]=nlohmann::json::parse(judged.json());
    return data;
}

void write_junit(std::ostream& out,const Result& r,const judge::Outcome& judged) {
    // Only the verdict, fixed reasons and validated protocol tokens enter XML.
    const bool ok=r.verdict=="COMPLETE";
    out<<"<testsuite name=\"svut.audit\" tests=\"1\" failures=\""<<!ok<<"\">"
             <<"<properties>"
             <<"<property name=\"execution\" value=\""<<xml_attr(judge::execution_key(judged.context.execution))<<"\"/>"
             <<"<property name=\"audit\" value=\""<<xml_attr(judged.audit)<<"\"/>"
             <<"<property name=\"qualification\" value=\""<<xml_attr(judged.context.qualification)<<"\"/>"
             <<"<property name=\"qualification_request\" value=\""<<xml_attr(judged.context.qualification_request.empty()?judged.context.qualification:judged.context.qualification_request)<<"\"/>"
             <<"<property name=\"qualification_basis\" value=\""<<xml_attr(judged.context.qualification_basis)<<"\"/>"
             <<"<property name=\"staleness\" value=\""<<(judged.context.reasons.empty()?"CURRENT":"STALE")<<"\"/>"
             <<"<property name=\"formal_pass\" value=\""<<(judged.formal_pass()?"true":"false")<<"\"/>"
             <<"<property name=\"smoke_pass\" value=\""<<(judged.smoke_pass()?"true":"false")<<"\"/>"
             <<"<property name=\"status\" value=\""<<xml_attr(judged.status())<<"\"/>"
             <<"</properties><testcase name=\"required_fields\">";
    if (!ok) out<<"<failure type=\""<<r.verdict<<"\">"<<describe(r)<<"</failure>";
    out<<"</testcase></testsuite>\n";
}
} // namespace

ExternalAudit external_audit(const string& log,const string& provenance,std::stop_token cancel) {
    ExternalAudit snapshot;
    judge::Context ctx;
    ctx.qualification="LIMITED";
    std::optional<std::filesystem::path> path;
    if (!provenance.empty()) path=sv::path_from_utf8(provenance);
    events::SourceStamp source;
    const auto r=read_detached(log,path,ctx,false,&source,&snapshot,cancel);
    if (cancel.stop_requested()) throw std::runtime_error("audit cancelled");
    const auto judged=judge::evaluate(r,ctx);
    snapshot.json=machine_report(r,judged).dump()+'\n';
    std::ostringstream xml;
    write_junit(xml,r,judged);
    snapshot.junit=std::move(xml).str();
    return snapshot;
}

int run(const std::vector<string>& args) {
    if (args.size()<2 || args[1].empty() || args[1].starts_with("--"))
        throw std::invalid_argument("usage: svut audit LOG [--json|--junit]");
    string mode;
    judge::Context ctx;
    bool smoke=false,exec=false,qual=false,stale=false,eventWindow=false,deepSeen=false,projectBound=false,provExplicit=false;
    std::optional<std::filesystem::path> provenancePath;
    std::uint64_t deepBytes=0;
    for (size_t i=2;i<args.size();++i) {
        const auto& opt=args[i];
        if ((opt=="--json" || opt=="--junit") && mode.empty()) mode=opt;
        else if (opt=="--execution" && !exec && i+1<args.size()) {ctx.execution=judge::execution_from(args[++i]);exec=true;}
        else if (opt=="--qualification" && !qual && i+1<args.size()) {ctx.qualification=args[++i];qual=true;}
        else if (opt=="--stale" && !stale && i+1<args.size() && !args[i+1].empty()) {ctx.reasons.push_back(args[++i]);stale=true;}
        else if (opt=="--smoke" && !smoke) {ctx.smoke=true;smoke=true;}
        else if (opt=="--provenance" && !provExplicit && i+1<args.size() && !args[i+1].empty()) {
            provenancePath=sv::path_from_utf8(args[++i]); provExplicit=true;
        }
        else if(opt=="--project"&&!projectBound&&i+1<args.size()){judge::bind_project(ctx,sv::path_from_utf8(args[++i]));projectBound=true;}
        else if (opt=="--event-window" && !eventWindow) eventWindow=true;
        else if (opt=="--deep-events" && !deepSeen && i+1<args.size()) {
            deepSeen=true;
            if (!number(args[++i],deepBytes) || !deepBytes || deepBytes>events::deep_limit)
                throw std::invalid_argument("Invalid deep event budget");
        }
        else throw std::invalid_argument("Invalid or duplicate audit option");
    }
    // A detached log and its writable provenance can only restrict the
    // requested qualification. Explicit FULL is a request, never grant.
    if(!qual)ctx.qualification="LIMITED";
    else if(ctx.qualification=="FULL")ctx.qualification_request="FULL";
    judge::validate(ctx);
    eventWindow |= deepSeen;
    if (eventWindow && mode!="--json") throw std::invalid_argument("Event index requires --json");
    Result r;
    std::optional<events::SourceStamp> source;
    try {
        r=read_detached(args[1],provenancePath,ctx,qual,eventWindow?&source.emplace():nullptr);
    } catch (const std::runtime_error&) {
        source.reset();
        if (mode.empty()) throw;
        r.verdict="UNVERIFIED";
        r.reason="cannot read simulation log";
        if (provExplicit) {
            r.verdict="INVALID"; r.reason="cannot verify backend provenance without readable log";
        }
    }
    if(projectBound){
        auto bound=judge::evaluate(r,ctx);
        if(bound.audit!=r.verdict){r.verdict=bound.audit;r.reason=bound.reason;r.sources=std::move(bound.sources);}
    }
    const bool ok=r.verdict=="COMPLETE";
    if (mode=="--json") {
        auto data=machine_report(r,judge::evaluate(r,ctx));
        if (eventWindow) {
            try {
                if (!source) throw std::runtime_error("no stable audited event source");
                const auto index=events::index_file(args[1],static_cast<std::size_t>(deepBytes),{},source);
                if (!(index.summary==r.events)) throw std::runtime_error("event log changed after audit");
                data["event_index"]=nlohmann::json::parse(events::json(index));
            } catch (const std::runtime_error& e) {
                r.verdict="INVALID"; r.reason="cannot bind event index to audited evidence";
                data=machine_report(r,judge::evaluate(r,ctx));
                data["event_index"]={{"available",false},{"reason",e.what()}};
                std::cout<<data.dump()<<'\n';
                return 1;
            }
        }
        std::cout<<data.dump()<<'\n';
    } else if (mode=="--junit") {
        write_junit(std::cout,r,judge::evaluate(r,ctx));
    } else {
        std::cout<<describe(r)<<'\n';
        const auto judged=judge::evaluate(r,ctx);
        std::cout<<"qualification="<<judged.context.qualification<<" status="<<judged.status()
                 <<" formal_pass="<<(judged.formal_pass()?"true":"false");
        if(!judged.context.qualification_basis.empty())std::cout<<" ("<<judged.context.qualification_basis<<")";
        std::cout<<'\n';
        for (const auto& o:r.obligations)
            std::cout<<o.channel<<"["<<o.beat<<"]."<<o.name<<" checked="<<o.checked<<'/'<<o.required
                     <<" missed="<<o.missed<<" unknown="<<o.unknown<<" diff="<<o.diff
                     <<" unreached="<<o.unreached<<" waived="<<o.waived<<" mask="<<o.mask
                     <<" reason="<<nlohmann::json(o.reason).dump()<<'\n';
        for (const auto& f:r.fields)
            std::cout<<f.channel<<'.'<<f.name<<" checked="<<f.checked<<'/'<<f.required
                     <<" missed="<<f.missed<<" unknown="<<f.unknown<<" diff="<<f.diff<<'\n';
    }
    return ok && std::cout.flush() ? 0 : 1;
}
} // namespace svut::audit
