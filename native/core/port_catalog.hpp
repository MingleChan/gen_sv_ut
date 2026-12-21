#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace svut::ports {
enum class Role { clock, reset, valid, ready, request, response, opcode, enable,
                  address, data, mask, status, other };
enum class Basis { ordinary, structural, suggested, explicit_label };
struct Input {
    std::string name, direction;
    Role explicitRole=Role::other;
    bool hasExplicitRole=false;
    bool declaredClock=false, declaredReset=false;
};
struct Entry {
    Role role=Role::other;
    Basis basis=Basis::ordinary;
    bool eligible=false, preferred=false;
};

inline bool lower(char c) { return c>='a' && c<='z'; }
inline bool upper(char c) { return c>='A' && c<='Z'; }
inline bool number(char c) { return c>='0' && c<='9'; }
inline std::vector<std::string> tokens(std::string_view name) {
    std::vector<std::string> out;
    std::string next;
    for (size_t i=0; i<name.size(); ++i) {
        const char c=name[i], prev=i?name[i-1]:' ', following=i+1<name.size()?name[i+1]:' ';
        const bool alpha=lower(c)||upper(c);
        if (!alpha && !number(c)) {
            if (!next.empty()) out.push_back(next);
            next.clear();
            continue;
        }
        if (upper(c) && !next.empty() &&
            (lower(prev) || number(prev) || (upper(prev)&&lower(following)))) {
            out.push_back(next);
            next.clear();
        }
        next+=upper(c)?static_cast<char>(c-'A'+'a'):c;
    }
    if (!next.empty()) out.push_back(next);
    return out;
}
inline Entry classify(const Input& input) {
    const auto parts=tokens(input.name);
    const auto has=[&](std::string_view s) {
        return std::any_of(parts.begin(),parts.end(),[&](std::string_view p) {
            return p.starts_with(s) && std::all_of(p.begin()+s.size(),p.end(),number);
        });
    };
    const bool valid=has("vld") || has("valid");
    Role role=Role::other;
    auto basis=Basis::suggested;
    if (input.declaredClock || input.declaredReset) {
        role=input.declaredClock?Role::clock:Role::reset;
        basis=Basis::structural;
    } else if (input.hasExplicitRole) {
        role=input.explicitRole;
        basis=Basis::explicit_label;
    } else if (has("clk") || has("clock")) role=Role::clock;
    else if (has("rst") || has("reset")) role=Role::reset;
    else if (valid) role=Role::valid;
    else if (has("rdy") || has("ready")) role=Role::ready;
    else if (has("req") || has("request")) role=Role::request;
    else if (has("ack") || has("rsp") || has("response")) role=Role::response;
    else if (has("opcode") || has("op") || has("cmd")) role=Role::opcode;
    else if (has("enable") || has("en")) role=Role::enable;
    else if (has("address") || has("addr")) role=Role::address;
    else if (has("mask") || has("strobe") || has("strb")) role=Role::mask;
    else if (has("status") || has("error") || has("err")) role=Role::status;
    else if (has("data") || has("din") || has("dout")) role=Role::data;
    else basis=Basis::ordinary;
    return {role,basis,input.direction=="input" && role!=Role::clock && role!=Role::reset,valid};
}
}
