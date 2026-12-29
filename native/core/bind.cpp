#include "core/bind.hpp"
#include "core/port_catalog.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "core/transaction.hpp"
#include "third_party/json.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>

namespace svut {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using std::string;
using View = std::string_view;
using Params = std::map<string, int, std::less<>>;
constexpr auto usage = R"(Usage: svut bind PROJECT [--bindings OVERRIDES.json]
Read PROJECT/.ut-state.json only. Save stdout outside PROJECT to replay with --bindings.
Example overrides:
{"clock":{"port":"clk_b","edge":"negedge"},"reset":{"port":"rst_n","polarity":"low"},
 "ports":{"rx_strobe":{"role":"valid","channel":"rx"}}}
Roles: valid, ready, opcode, payload, unknown. Only explicit choices are restored.
)";

[[noreturn]] void reject(const string& message) { throw std::invalid_argument(message); }

Json read_json(const fs::path& path) {
    if (!fs::is_regular_file(path)) reject("expected a regular file: " + sv::utf8(path));
    std::ifstream in(path, std::ios::binary);
    if (!in) reject("cannot open " + sv::utf8(path));
    std::vector<std::set<string>> keys;
    using Event = Json::parse_event_t;
    try {
        Json doc = Json::parse(in, [&](int depth, Event event, Json& item) {
            if (depth > 64) reject("excessive nesting");
            if (event == Event::object_start) keys.emplace_back();
            if (event == Event::object_end) keys.pop_back();
            if (event == Event::key && !keys.back().insert(item.get<string>()).second)
                reject("duplicate JSON key: " + item.get<string>());
            return true;
        });
        if (in.bad() || !doc.is_object()) reject("expected JSON object");
        return doc;
    } catch (const std::exception& e) {
        reject(sv::utf8(path) + ": " + e.what());
    }
}

void check_keys(const Json& obj, const string& context, std::initializer_list<View> allowed) {
    if (!obj.is_object()) reject(context + " must be an object");
    for (const auto& [key, value] : obj.items())
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
            reject(context + ": unknown key " + key);
}

bool one_of(View value, std::initializer_list<View> names) {
    return std::find(names.begin(), names.end(), value) != names.end();
}

std::optional<int> decimal(View text) {
    text = sv::trim(text);
    if (text.empty()) return {};
    int value;
    const auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) return {};
    return value;
}

// A deliberately small subset of ranges, not an SV expression evaluator.
std::optional<int> bound(View expr, const Params& params, bool& used_param) {
    expr = sv::trim(expr);
    if (auto value = decimal(expr)) return value;
    // Macro expansion can produce a literal bound such as "13-1".
    // Match canonical IR's bounded decimal +/- decimal arithmetic, without
    // inventing an arbitrary expression evaluator or treating unknown as 1.
    const auto sign = expr.find_first_of("+-",1);
    const auto lhs=sv::trim(expr.substr(0, sign));
    auto base=decimal(lhs);
    if(!base){
        const auto it=params.find(lhs);
        if(it==params.end())return {};
        used_param=true;base=it->second;
    }
    if(sign==View::npos)return base;
    auto offset=decimal(expr.substr(sign+1));
    if(!offset||*offset<0)return {};
    std::int64_t result=*base;
    result += expr[sign] == '-' ? -*offset : *offset;
    if (result < std::numeric_limits<int>::min() || result > std::numeric_limits<int>::max()) return {};
    return static_cast<int>(result);
}

struct Pin {
    string name, direction, text;
    int width = 0;
    string width_source = "unresolved";
    string role = "unknown", channel, source = "unrecognized", prefix;
    bool manual = false;
};

void resolve_width(Pin& p, const Params& params) {
    View decl = sv::trim(p.text);
    const auto first = decl.find_first_of(sv::spaces);
    if (first == View::npos || decl.substr(0, first) != p.direction)
        reject("inconsistent declaration direction: " + p.name);
    decl = sv::trim(decl.substr(first));
    // Unpacked dimensions follow the identifier. Never treat them as packed.
    if (!decl.ends_with(p.name) || decl.size() <= p.name.size()) return;
    decl.remove_suffix(p.name.size());
    if (sv::spaces.find(decl.back()) == View::npos) return;
    auto dims = decl.find('[');
    auto base = sv::trim(decl.substr(0, dims));
    for (auto suffix : {View(" signed"), View(" unsigned")})
        if (base.ends_with(suffix)) base = sv::trim(base.substr(0, base.size()-suffix.size()));
    int bits;
    if (one_of(base, {"wire","logic","bit","reg","tri","wand","wor","wire logic"})) bits = 1;
    else if (base == "byte") bits = 8;
    else if (base == "shortint") bits = 16;
    else if (base == "int" || base == "integer") bits = 32;
    else if (base == "longint" || base == "time") bits = 64;
    else return;
    bool used_param = false;
    if (dims != View::npos && bits != 1) return;
    auto ranges = dims == View::npos ? View{} : sv::trim(decl.substr(dims));
    while (!ranges.empty()) {
        const auto end = ranges.find(']');
        if (ranges.front() != '[' || end == View::npos) return;
        const auto range = ranges.substr(1, end-1);
        const auto colon = range.find(':');
        if (colon == View::npos) return;
        auto left = bound(range.substr(0, colon), params, used_param);
        auto right = bound(range.substr(colon+1), params, used_param);
        if (!left || !right) return;
        const auto span = std::int64_t(std::max(*left, *right)) - std::min(*left, *right) + 1;
        if (span > std::numeric_limits<int>::max() / bits) return;
        bits *= static_cast<int>(span);
        ranges = sv::trim(ranges.substr(end+1));
    }
    p.width = bits;
    p.width_source = used_param ? "parameter_default" : "declaration";
}

using Pins = std::map<string, Pin>;
Pins load_pins(const Json& dut) {
    Params params;
    if (dut.contains("params")) {
        if (!dut.at("params").is_array()) reject("expected dut.params array");
        std::set<string> names;
        for (const auto& param : dut.at("params")) {
            auto name = param.at("name").get<string>();
            if (!names.insert(name).second) reject("duplicate parameter: " + name);
            const auto text = param.at("text").get<string>();
            const auto eq = text.find('=');
            if (eq == string::npos || text.find('[') < eq) continue;
            if (auto n = decimal(View(text).substr(eq+1))) params.emplace(name, *n);
        }
    }
    Pins pins;
    if (!dut.at("ports").is_array()) reject("expected dut.ports array");
    for (const auto& port : dut.at("ports")) {
        Pin p;
        p.name = port.at("name").get<string>();
        p.direction = port.at("direction").get<string>();
        p.text = port.at("text").get<string>();
        if (p.name.empty() || !one_of(p.direction, {"input", "output", "inout"}))
            reject("invalid port name or direction: " + p.name);
        resolve_width(p, params);
        if (!pins.emplace(p.name, p).second) reject("duplicate port: " + p.name);
    }
    return pins;
}

Json overrides(Json doc, const string& module, const Pins& pins) {
    if (doc.contains("report")) {
        if (doc.at("report") != "svut.bind.v1" || doc.at("module") != module)
            reject("incompatible binding report");
        doc = Json(doc.at("bindings"));
    }
    check_keys(doc, "bindings", {"schema", "module", "clock", "reset", "ports"});
    if (doc.contains("schema") && (!doc.at("schema").is_number_integer() || doc.at("schema") != 1))
        reject("invalid bindings schema");
    if (doc.contains("module") && doc.at("module") != module) reject("bindings module mismatch");
    doc["module"] = module;
    doc["schema"] = 1;
    if (!doc.contains("ports")) doc["ports"] = Json::object();
    auto& labels = doc["ports"];
    if (!labels.is_object()) reject("bindings.ports must be an object");
    for (const auto& [name, item] : labels.items()) {
        if (!pins.contains(name)) reject("unknown port: " + name);
        check_keys(item, name, {"role", "channel"});
        const auto role = item.at("role").get<string>();
        if (!one_of(role, {"valid", "ready", "opcode", "payload", "unknown"}))
            reject("invalid role: " + name);
        if (item.contains("channel")) {
            const auto channel = item.at("channel").get<string>();
            if (role == "unknown" || channel.empty() ||
                !std::all_of(channel.begin(), channel.end(), sv::id_char))
                reject("invalid channel: " + name);
        }
    }
    for (const string key : {"clock", "reset"}) {
        if (!doc.contains(key)) continue;
        const auto& item = doc.at(key);
        const string option = key == "clock" ? "edge" : "polarity";
        check_keys(item, key, {"port", option});
        auto name = item.at("port").get<string>();
        if (!pins.contains(name)) reject("unknown " + key + " port: " + name);
        const auto& p = pins.at(name);
        if (p.direction != "input" || p.width != 1) reject(key + " requires one-bit input: " + name);
        if (labels.contains(name)) reject("conflicting roles for " + name);
        if (item.contains(option)) {
            auto value = item.at(option).get<string>();
            if (key == "clock" ? !one_of(value, {"posedge","negedge"}) : !one_of(value, {"low","high"}))
                reject("invalid " + option + ": " + value);
        }
    }
    if (doc.contains("clock") && doc.contains("reset") && doc["clock"]["port"] == doc["reset"]["port"])
        reject("clock and reset must be distinct");
    return doc;
}

bool timing_name(const string& name, bool clock) {
    for (const auto& token : ports::tokens(name)) {
        View t = token;
        while (!t.empty() && ports::number(t.back())) t.remove_suffix(1);
        if (clock ? one_of(t, {"clk","clock","aclk","pclk","hclk","sclk"})
                  : one_of(t, {"rst","reset","rstn","resetn","arst","srst","arstn","srstn",
                               "areset","aresetn","presetn","hresetn"})) return true;
    }
    return false;
}

bool low_active(const string& name) {
    auto parts = ports::tokens(name);
    if (!parts.empty() && parts.back() == "i") parts.pop_back();
    if (!parts.empty() && one_of(parts.back(), {"n","b","l","ni","bi","li"})) return true;
    if (std::find(parts.begin(), parts.end(), "n") != parts.end()) return true;
    for (const auto& token : parts)
        if (token.ends_with("rstn") || token.ends_with("resetn")) return true;
    return false;
}

Json timing(bool clock, const Json& dut, const Json& choices, Pins& pins) {
    const string key = clock ? "clock" : "reset";
    const string other = clock ? "reset" : "clock";
    const string option = clock ? "edge" : "polarity";
    const bool manual = choices.contains(key);
    const string selected = manual ? choices.at(key).at("port").get<string>() : "";
    const string hint = dut.value(clock ? "has_clk_port" : "has_rst_port", false)
                      ? dut.at(clock ? "clk_name" : "rst_name").get<string>() : "";
    const string other_hint = dut.value(clock ? "has_rst_port" : "has_clk_port", false)
                            ? dut.at(clock ? "rst_name" : "clk_name").get<string>() : "";
    bool overlap = false;
    Json candidates = Json::array();
    Json primary = nullptr;
    for (auto& [name, pin] : pins) {
        if (choices.at("ports").contains(name) ||
            (choices.contains(other) && choices.at(other).at("port") == name)) continue;
        const bool named = timing_name(name, clock);
        if (!named && name != hint && name != selected) continue;
        if (pin.direction != "input" || pin.width != 1) {
            pin.source = "ineligible_" + key;
            continue;
        }
        const bool user = name == selected;
        const bool explicit_option = user && choices.at(key).contains(option);
        const bool low = !clock && low_active(name);
        string source = user ? "user" : name == hint ? "state" : "name";
        Json candidate = {{"port",name}, {"source",source}, {"name_match",named}, {"state_hint",name == hint},
                          {option,clock ? "posedge" : low ? "low" : "high"},
                          {option+"_source",clock ? "template_default" : low ? "name" : "default"}};
        if (explicit_option) {
            candidate[option] = choices.at(key).at(option);
            candidate[option+"_source"] = "user";
        }
        candidates.push_back(candidate);
        if (user) primary = candidate;
        const bool mixed = !user && !choices.contains(other) &&
                           (timing_name(name, !clock) || name == other_hint);
        overlap |= mixed;
        pin.role = mixed ? "timing_candidate" : key + "_candidate";
        pin.source = source;
    }
    const bool ambiguous = !manual && (candidates.size() > 1 || overlap);
    if (!manual && !ambiguous && candidates.size() == 1) primary = candidates.front();
    if (!primary.is_null()) pins.at(primary.at("port").get<string>()).role = key;
    return {{"status", manual ? "confirmed" : ambiguous ? "ambiguous" : candidates.empty() ? "missing" : "suggested"},
            {"requires_confirmation", ambiguous}, {"selected",primary}, {"candidates",candidates}};
}

string opposite(const string& direction) { return direction == "input" ? "output" : "input"; }
string flow(const Pin& p) { return p.role == "ready" ? opposite(p.direction) : p.direction; }

void exclude(Pin& pin, const string& reason) {
    if (pin.manual) reject(pin.name + ": " + reason);
    pin.role = "unknown";
    pin.channel.clear();
    pin.source = reason;
}

// Separate physical _i/_o suffixes from logical in_ / out_ stream prefixes.
// For instance in_ready is an output, while ready_i belongs to an output stream.
void suggest(Pin& p, const Json& labels) {
    auto tokens = ports::tokens(p.name);
    string physical;
    if (tokens.size() > 1 && one_of(tokens.back(), {"i","o","in","out"})) {
        physical = one_of(tokens.back(), {"i","in"}) ? "input" : "output";
        tokens.pop_back();
    }
    if (tokens.size() > 1 && one_of(tokens.front(), {"i","o"})) {
        if (physical.empty()) physical = tokens.front() == "i" ? "input" : "output";
        tokens.erase(tokens.begin());
    }
    // Prefer control words in names such as data_valid or data_ready.
    string role, stem;
    std::size_t selected = tokens.size();
    std::size_t suffix = 0;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const auto& token = tokens[i];
        View base = token;
        while (!base.empty() && ports::number(base.back())) base.remove_suffix(1);
        string match;
        if (one_of(base, {"valid","vld","tvalid"})) match = "valid";
        if (one_of(base, {"ready","rdy","tready"})) match = "ready";
        if (one_of(base, {"opcode","op","cmd"})) match = "opcode";
        if (one_of(base, {"data","tdata","payload","din","dout","result"})) match = "payload";
        if (match.empty()) continue;
        if (role.empty() || (role == "payload" && match != "payload") ||
            (role == "opcode" && one_of(match, {"valid","ready"}))) {
            role = match;
            selected = i;
            suffix = base.size();
        }
    }
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (i == selected) p.prefix = stem;
        View part = tokens[i];
        if (i == selected) part.remove_prefix(suffix);
        if (part.empty()) continue;
        if (!stem.empty()) stem += '_';
        stem += part;
    }
    if (labels.contains(p.name)) {
        const auto& label = labels.at(p.name);
        p.manual = true;
        p.source = "user";
        p.role = label.at("role").get<string>();
        stem = label.value("channel", stem);
    } else {
        if (role.empty()) return;
        p.role = role;
        p.source = "name+direction";
    }
    if (p.role == "unknown") return;
    if (p.direction == "inout") return exclude(p, "inout_direction");
    if (one_of(p.role, {"valid","ready"}) && p.width != 1) return exclude(p, "requires_one_bit");
    if (p.role == "opcode" && p.direction != "input") return exclude(p, "opcode_requires_input");
    if (!p.manual) {
        if (!physical.empty() && physical != p.direction) return exclude(p, "direction_conflict");
        View first = tokens.empty() ? View{} : View(tokens.front());
        while (!first.empty() && ports::number(first.back())) first.remove_suffix(1);
        // s0 / s1 can just be stream indices. Interpret S/M only in AXI names.
        const bool axis = tokens.size() > 1 && tokens[1].starts_with("axis");
        const bool incoming = one_of(first, {"in","rx","sink"}) || (axis && first == "s");
        const bool outgoing = one_of(first, {"out","tx","source"}) || (axis && first == "m");
        if ((incoming && flow(p) != "input") || (outgoing && flow(p) != "output"))
            return exclude(p, "direction_conflict");
    }
    p.channel = stem.empty() ? flow(p) : stem;
}

Json analyze_streams(Pins& pins, const Json& labels) {
    std::set<string> anchors;
    for (auto& [name, p] : pins) {
        if (p.source == "unrecognized") suggest(p, labels);
        if (p.role == "valid") anchors.insert(p.channel);
    }
    // A generic valid_i may accompany data_a_i and data_b_i. Prefer an
    // exact named channel; never fold a named stream into a different one.
    std::map<string, std::vector<Pin*>> groups;
    for (auto& [name, p] : pins) {
        if (p.channel.empty()) continue;
        if (!p.manual && p.role == "payload" && !anchors.contains(p.channel)) {
            const auto& parent = p.prefix.empty() ? p.direction : p.prefix;
            if (anchors.contains(parent)) p.channel = parent;
        }
        groups[p.channel].push_back(&p);
    }
    Json channels = Json::array();
    for (auto& [name, group] : groups) {
        auto unique = [&](const string& role) -> Pin* {
            Pin* chosen = nullptr;
            int count = 0;
            for (auto* p : group) {
                if (p->role != role) continue;
                ++count;
                if (chosen && p->manual && chosen->manual) reject(name + ": duplicate " + role);
                if (!chosen || p->manual) chosen = p;
            }
            if (count > 1) {
                if (!chosen->manual) chosen = nullptr;
                for (auto* p : group)
                    if (p->role == role && p != chosen) exclude(*p, "ambiguous_" + role);
            }
            return chosen;
        };
        auto* valid = unique("valid");
        string direction;
        if (valid) direction = valid->direction;
        else {
            for (const auto* p : group) {
                if (p->role == "unknown" || p->role == "ready") continue;
                if (direction.empty()) direction = p->direction;
                if (direction != p->direction) { direction.clear(); break; }
            }
        }
        for (auto* p : group) {
            if (p->role == "unknown") continue;
            if (p->role == "ready" && !valid) exclude(*p, "no_unique_valid");
            else if (direction.empty() || flow(*p) != direction) exclude(*p, "direction_conflict");
        }
        auto* ready = unique("ready");
        if (direction.empty()) continue;
        Json channel = {{"name",name}, {"direction",direction}, {"valid",nullptr}, {"ready",nullptr},
                        {"opcode",Json::array()}, {"payload",Json::array()}};
        if (valid) channel["valid"] = valid->name;
        if (ready) channel["ready"] = ready->name;
        for (auto* p : group)
            if (p->role == "payload" || p->role == "opcode") channel[p->role].push_back(p->name);
        channels.push_back(std::move(channel));
    }
    return channels;
}

Json analyze(const Json& state, Json config) {
    const auto& dut = state.at("dut");
    const auto module = dut.at("module").get<string>();
    if (module.empty()) reject("missing DUT module name");
    auto pins = load_pins(dut);
    auto choices = overrides(std::move(config), module, pins);
    auto clock = timing(true, dut, choices, pins);
    auto reset = timing(false, dut, choices, pins);
    auto channels = analyze_streams(pins, choices.at("ports"));
    Json ports = Json::array();
    for (const auto& [name, p] : pins) {
        const bool custom_channel = p.manual && choices.at("ports").at(name).contains("channel");
        ports.push_back({{"name",name}, {"direction",p.direction}, {"text",p.text},
                         {"width",p.width ? Json(p.width) : Json(nullptr)}, {"width_source",p.width_source},
                         {"role",p.role}, {"source",p.source},
                         {"channel_source",p.channel.empty() ? "none" : custom_channel ? "user" : "name+direction"},
                         {"channel",p.channel.empty() ? Json(nullptr) : Json(p.channel)}});
    }
    return {{"report","svut.bind.v1"}, {"module",module}, {"clock",clock}, {"reset",reset},
            {"channels",channels}, {"ports",ports}, {"bindings",choices}};
}
} // namespace

nlohmann::json inspect_bindings(const DutInfo& dut,nlohmann::json choices) {
    return analyze(nlohmann::json::parse(state_json(dut,"",{})),std::move(choices));
}
int bind_cli(const std::vector<std::string>& args) {
    try {
        if (args.size() == 2 && args[0] == "bind" && (args[1] == "-h" || args[1] == "--help")) {
            std::cout << usage;
            return 0;
        }
        if ((args.size() != 2 && args.size() != 4) || args[0] != "bind" ||
            args[1].empty() || args[1].starts_with('-') ||
            (args.size() == 4 && (args[2] != "--bindings" || args[3].empty() || args[3].starts_with('-'))))
            reject(usage);
        const auto state = read_json(sv::path_from_utf8(args[1]) / state_file);
        auto config = args.size() == 4 ? read_json(sv::path_from_utf8(args[3])) : Json::object();
        std::cout << analyze(state, std::move(config)).dump(2) << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "[ERROR] bind: " << e.what() << '\n';
        return 2;
    }
}
} // namespace svut
