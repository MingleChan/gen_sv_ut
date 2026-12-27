#include "sim/audit.hpp"
#include "core/sv_text.hpp"
#include "third_party/json.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <iostream>
#include <set>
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

bool counts(Tokens& t,Field& f) {
    if (!number(t.take("REQUIRED="),f.required) || !number(t.take("CHECKED="),f.checked)
        || !number(t.take("MISSED="),f.missed) || !number(t.take("UNKNOWN="),f.unknown)
        || !number(t.take("DIFF="),f.diff) || f.checked>f.required
        || f.required-f.checked!=f.missed || f.unknown>f.checked || f.diff>f.checked) return false;
    return true;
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

nlohmann::json as_json(const Result& r) {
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
    return {{"schema",1},{"verdict",r.verdict},{"reason",r.reason},{"fields",fields},{"obligations",obligations},{"first_issue",first}};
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

Result read(std::istream& stream) {
    Result r;
    std::set<std::pair<string,string>> seen;
    bool closed=false, failed=false, incomplete=false, empty=false, bad=false, bypass=false;
    std::set<std::tuple<string,std::uint64_t,string>> rules;
    bool rules_closed=false, exercised=false;
    bool terminal=false;
    std::array<char,max_line+2> buf; // space for CR and the terminating NUL
    while (stream.getline(buf.data(),buf.size())) {
        string_view line(buf.data(),static_cast<size_t>(stream.gcount())-(stream.eof()?0:1));
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.size()>max_line || line.find_first_of("\0\r",0,2)!=line.npos) {
            bad=true;
            continue;
        }
        // Do not let a log prefix hide an issue, or whitespace repair a corrupt token.
        if (line.find("[SVUT_OBL")!=line.npos) {
            if (terminal || closed || rules_closed) { bad=true; continue; }
            if (line.starts_with(rule_end)) {
                std::uint64_t count=0;
                if (!number(line.substr(rule_end.size()),count) || !count || count!=rules.size()) bad=true;
                rules_closed=true;
            } else if (auto o=parse_rule(line)) {
                if (rules.size()>=65536 || !rules.emplace(o->channel,o->beat,o->name).second) {
                    bad=true; continue;
                }
                empty |= !o->required && !o->waived;
                exercised |= o->required!=0;
                incomplete |= o->missed!=0;
                failed |= o->diff!=0 || o->unknown!=0;
                r.obligations.push_back(*o);
            } else bad=true;
            continue;
        }
        if (line.find("[SVUT_F")!=line.npos || line.find("[SVUT_I")!=line.npos) {
            if (terminal || closed) { bad=true; continue; }
            if (line.starts_with(end_tag)) {
                std::uint64_t count=0;
                if (!number(line.substr(end_tag.size()),count) || count!=r.fields.size()) bad=true;
                closed=true;
            } else if (auto f=parse_field(line)) {
                if (r.fields.size()>=65536 || !seen.emplace(f->channel,f->name).second) { bad=true; continue; }
                empty |= !f->required;
                incomplete |= f->missed!=0;
                failed |= f->diff!=0 || f->unknown!=0;
                r.fields.push_back(*f);
            } else if (auto i=parse_issue(line)) {
                if (i->kind=="SKIP") incomplete=true;
                else failed=true;
                if (!r.first) r.first=*i;
            } else bad=true;
            continue;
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
                continue;
            }
            terminal=true;
            line.remove_prefix(terminal_tag.size());
            if (!line.starts_with(' ')) bad=true;
            line=sv::trim(line);
            if (line=="FAIL" || line.starts_with("FAIL ")) failed=true;
            else if (line.starts_with("PASS (BYPASS_SCB UNCHECKED)")) bypass=true;
            else if (!pass_line(line)) bad=true;
        }
        // Logger verbosity may suppress individual errors. Read the surviving
        // summary and bypass signals even when another line advertises PASS.
        if (line.find("[SCOREBOARD SUMMARY]")!=line.npos) {
            bypass |= line.find("BYPASS MODE")!=line.npos;
            failed |= bad_summary_count(line,"MISMATCH:") || bad_summary_count(line,"MISSING:") ||
                      bad_summary_count(line,"UNEXPECTED:") || bad_summary_count(line,"| MATCH:",false) ||
                      bad_summary_count(line,"| FIELDS:",false);
        }
        if (line.find("[LOGGER SUMMARY]")!=line.npos) failed |= bad_summary_count(line,"ERROR:");
        if (line.find("[TEST_MGR]")!=line.npos) {
            failed |= bad_summary_count(line,"| FAIL=");
            bypass |= line.find(" +BYPASS_SCB")!=line.npos;
        }
        bypass |= line.find("+BYPASS_SCB active")!=line.npos || line.find("BYPASS_SCB UNCHECKED")!=line.npos;
        failed |= line.find("[SCB MISMATCH]")!=line.npos || line.find("[FATAL]")!=line.npos ||
                  line.find("[ERROR]")!=line.npos || line.find("WATCHDOG TIMEOUT")!=line.npos ||
                  line.find("DRAIN TIMEOUT")!=line.npos || line.find("[FAIL]")!=line.npos ||
                  line.find("[TIMEOUT]")!=line.npos || line.find("(Result=FAIL)")!=line.npos;
    }
    if (stream.bad()) throw std::runtime_error("Cannot read simulation log");
    if (!stream.eof()) bad=true; // overlong line, never accept the prefix as a complete log
    for (const auto& o:r.obligations)
        if (seen.contains({o.channel,o.name})) bad=true;
    if (bad) { r.verdict="INVALID"; r.reason="invalid, duplicate or contradictory evidence"; }
    else if (failed) { r.verdict="FAIL"; r.reason=incomplete?"failure and missing checks":"simulation or check failure"; }
    else if ((!rules.empty() && !rules_closed) || (!r.fields.empty() && !closed)) {
        r.verdict="UNVERIFIED"; r.reason=!rules.empty() && !rules_closed?"missing obligation trailer":"missing field trailer";
    } else if (bypass || !terminal || (r.fields.empty() && rules.empty())) {
        r.verdict="UNVERIFIED";
        r.reason=bypass?"scoreboard bypassed":!terminal?"missing terminal result":
                 !closed?"missing field trailer":"no required fields";
    } else if (incomplete || empty || (r.fields.empty() && !exercised)) {
        r.verdict="INCOMPLETE"; r.reason=incomplete?"missing checks":"required field not exercised";
    } else { r.verdict="COMPLETE"; r.reason="declared field checks complete"; }
    return r;
}

int run(const std::vector<string>& args) {
    if (args.size()<2 || args.size()>3 || args[1].empty() || args[1].starts_with("--") ||
        (args.size()==3 && args[2]!="--json" && args[2]!="--junit"))
        throw std::invalid_argument("usage: svut audit LOG [--json|--junit]");
    Result r;
    try {
        const auto path=sv::path_from_utf8(args[1]);
        if (!std::filesystem::is_regular_file(path)) throw std::runtime_error("Not a log file");
        std::ifstream file(path,std::ios::binary);
        if (!file) throw std::runtime_error("Cannot open simulation log");
        r=read(file);
    } catch (const std::runtime_error&) {
        if (args.size()!=3) throw;
        r.verdict="UNVERIFIED";
        r.reason="cannot read simulation log";
    }
    const bool ok=r.verdict=="COMPLETE";
    if (args.size()==3 && args[2]=="--json") std::cout<<as_json(r).dump()<<'\n';
    else if (args.size()==3) {
        // Only the verdict, fixed reasons and validated protocol tokens enter XML.
        std::cout<<"<testsuite name=\"svut.audit\" tests=\"1\" failures=\""<<!ok
                 <<"\"><testcase name=\"required_fields\">";
        if (!ok) std::cout<<"<failure type=\""<<r.verdict<<"\">"<<describe(r)<<"</failure>";
        std::cout<<"</testcase></testsuite>\n";
    } else {
        std::cout<<describe(r)<<'\n';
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
