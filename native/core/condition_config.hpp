#pragma once
#include <algorithm>
#include <cctype>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace svut::conditions {
inline bool space(char c) { return c==' ' || c=='\t' || c=='\r' || c=='\n'; }
inline std::string_view trim(std::string_view s) {
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}
namespace detail {
inline bool digit(char c) { return c>='0' && c<='9'; }
inline bool letter(char c) { return (c>='A' && c<='Z')||(c>='a' && c<='z')||c=='_'; }
struct Token { std::string text; bool atom=false; };
class Expression {
    std::vector<Token> tokens;
    size_t i=0;
    unsigned depth=0;
    std::string_view peek() const { return i<tokens.size()?tokens[i].text:std::string_view{}; }
    bool take(std::string_view s) { if (peek()!=s) return false; ++i; return true; }
    static int precedence(std::string_view op) {
        if (op=="||") return 1;
        if (op=="&&") return 2;
        if (op=="|") return 3;
        if (op=="^") return 4;
        if (op=="&") return 5;
        if (op=="==" || op=="!=" || op=="===" || op=="!==") return 6;
        if (op=="<" || op=="<=" || op==">" || op==">=" || op=="inside") return 7;
        if (op=="<<" || op==">>" || op=="<<<" || op==">>>") return 8;
        if (op=="+" || op=="-") return 9;
        if (op=="*" || op=="/" || op=="%") return 10;
        return 0;
    }
    bool primary() {
        if (take("!") || take("~") || take("-") || take("+") || take("&") || take("|") || take("^"))
            return expr(11);
        if (take("(")) { if (!expr(1) || !take(")")) return false; }
        else if (i<tokens.size() && tokens[i].atom) ++i;
        else return false;
        while (take("["))
            if (!expr(1) || (take(":")&&!expr(1)) || !take("]")) return false;
        return true;
    }
    bool expr(int minimum) {
        if (++depth>96 || !primary()) return false;
        while (const auto op=precedence(peek())) {
            if (op<minimum) break;
            if (take("inside")) {
                if (!take("{")) return false;
                do {
                    if (take("[")) {
                        if (!expr(1) || !take(":") || !expr(1) || !take("]")) return false;
                    } else if (!expr(1)) return false;
                } while (take(","));
                if (!take("}")) return false;
            } else {
                ++i;
                if (!expr(op+1)) return false;
            }
        }
        --depth;
        return true;
    }
public:
    void add(std::string_view part,bool atom) {tokens.push_back({std::string(part),atom});}
    bool valid() {return expr(1)&&i==tokens.size();}
};
}
inline std::optional<std::string> toSampling(std::string_view source,const std::set<std::string>& names) {
    using namespace detail;
    source=trim(source);
    if (source.empty() || source.size()>65536) return {};
    Expression parser;
    std::string result;
    size_t i=0, copied=0;
    auto skipSpace=[&]{while(i<source.size() && space(source[i])) ++i;};
    auto identifier=[&] {
        const auto begin=i++;
        while(i<source.size()&&(letter(source[i])||digit(source[i]))) ++i;
        return source.substr(begin,i-begin);
    };
    while (i<source.size()) {
        if (space(source[i])) {++i;continue;}
        const auto begin=i;
        if (letter(source[i])) {
            auto token=identifier();
            if (token=="inside") {parser.add(token,false);continue;}
            if (token=="beat") {
                skipSpace();
                if (i==source.size() || source[i++]!='.') return {};
                skipSpace();
                if (i==source.size() || !letter(source[i])) return {};
                token=identifier();
                if (token=="beat_valid" || !names.contains(std::string(token))) return {};
                result.append(source.substr(copied,begin-copied));
                result.append(token);
                copied=i;
            } else if (!names.contains(std::string(token)) || token=="beat_valid") return {};
            parser.add(token,true);
        } else if (digit(source[i]) || source[i]=='\'') {
            while(i<source.size()&&(digit(source[i])||source[i]=='_')) ++i;
            if (i<source.size() && source[i]=='\'') {
                ++i;
                if (i==source.size()) return {};
                const char base=static_cast<char>(std::tolower(static_cast<unsigned char>(source[i])));
                if (i==begin+1 && (base=='0'||base=='1'||base=='x'||base=='z')) ++i;
                else {
                    if (base=='s') ++i;
                    if (i==source.size()) return {};
                    const char b=static_cast<char>(std::tolower(static_cast<unsigned char>(source[i++])));
                    if (b!='b'&&b!='o'&&b!='d'&&b!='h') return {};
                    const auto start=i;
                    bool seenDigit=false;
                    for (;i<source.size();++i) {
                        const char c=static_cast<char>(std::tolower(static_cast<unsigned char>(source[i])));
                        if (c=='_') continue;
                        if (c=='x'||c=='z'||c=='?'||
                            (b=='b'?c=='0'||c=='1':b=='o'?c>='0'&&c<='7':
                             b=='d'?digit(c):digit(c)||(c>='a'&&c<='f'))) seenDigit=true;
                        else break;
                    }
                    if (i==start || !seenDigit) return {};
                }
            }
            parser.add(source.substr(begin,i-begin),true);
        } else {
            const auto rest=source.substr(i);
            if (rest.starts_with("/*") || rest.starts_with("//") || rest.starts_with("++") || rest.starts_with("--"))
                return {};
            std::string_view op;
            for (const std::string_view candidate:{"!==","===","<<<",">>>","!=","==","&&","||","<=",">=","<<",">>", "+","-","*","/","%","<",">","!","~","&","^","|","[","]","(",")",":",",","{","}"}) {
                if (rest.starts_with(candidate)) {op=candidate;break;}
            }
            if (op.empty()) return {};
            i+=op.size();
            parser.add(op,false);
        }
    }
    if (!parser.valid()) return {};
    result.append(source.substr(copied));
    return result;
}
struct Source {std::string name, value;};
enum class Merge { preserve, replace, either, both };
struct Preview {
    std::string group, value, invalid;
    int empty=0, duplicates=0;
    bool ready=false;
};
inline Preview preview(const std::vector<Source>& sources, const std::set<std::string>& names,
                       std::string_view old, bool groupAnd, Merge mode) {
    Preview out;
    std::vector<std::string> terms;
    for (const auto& source:sources) {
        if (trim(source.value).empty()) {++out.empty;continue;}
        const auto term=toSampling(source.value,names);
        if (!term) {out.invalid=source.name;return out;}
        if (std::find(terms.begin(),terms.end(),*term)==terms.end()) terms.push_back(*term);
        else ++out.duplicates;
    }
    if (terms.empty()) return out;
    if (terms.size()==1) out.group=terms.front();
    else for (const auto& term:terms) {
        if (!out.group.empty()) out.group+=groupAnd?" && ":" || ";
        out.group+='('+term+')';
    }
    old=trim(old);
    out.value=out.group;
    if (!old.empty()) {
        if (mode==Merge::preserve) return out;
        if (mode!=Merge::replace) {
            const auto previous=toSampling(old,names);
            if (!previous) {out.invalid="原采样条件";return out;}
            if (*previous!=out.group)
                out.value='('+*previous+(mode==Merge::both?") && (":") || (")+out.group+')';
        }
    }
    out.ready=out.value!=old;
    return out;
}
}
