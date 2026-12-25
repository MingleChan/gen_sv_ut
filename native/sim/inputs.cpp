#include "sim/sim.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace svut::sim {
namespace {
bool executable(const fs::path& path) {
    if (!fs::is_regular_file(path)) return false;
#ifdef _WIN32
    return true;
#else
    return ::access(path.c_str(),X_OK)==0;
#endif
}

fs::path which(const fs::path& cwd, const string& program) {
    auto path=sv::path_from_utf8(program);
#ifdef _WIN32
    constexpr auto sep=';';
    if (!path.has_extension()) path+=".exe";
#else
    constexpr auto sep=':';
#endif
    if (path.has_parent_path()) return cwd/path;
    const auto env=std::getenv("PATH");
    std::istringstream search(env?env:"");
    for (string dir;std::getline(search,dir,sep);) {
        auto candidate=cwd/sv::path_from_utf8(dir)/path;
        if (executable(candidate)) return candidate;
    }
    return {};
}

string read(const fs::path& path) {
    if (!fs::is_regular_file(path)) throw std::runtime_error("Not a regular source file");
    std::ifstream input(path,std::ios::binary);
    if (!input) throw std::runtime_error("Cannot read "+sv::utf8(path));
    input.exceptions(std::ios::badbit);
    return {std::istreambuf_iterator<char>(input),{}};
}

} // namespace

string executable_id(const fs::path& path) {
    if (!executable(path)) return {};
    return sv::utf8(fs::canonical(path))+"\n"+std::to_string(fs::file_size(path))+"\n"+
           std::to_string(fs::last_write_time(path).time_since_epoch().count())+"\n"+sha256_file(path);
}

// Cache only literal source lists and unambiguous quoted includes. Unknown
// options or inaccessible dependencies fall back to a real compilation.
namespace {
std::optional<string> expand_env(std::string_view text) {
    if (text.find('$')==std::string_view::npos) return string(text);
    string out;
    out.reserve(text.size());
    for (size_t i=0;i<text.size();++i) {
        if (text[i]!='$') { out+=text[i]; continue; }
        string name;
        if (i+1<text.size() && (text[i+1]=='{' || text[i+1]=='(')) {
            const char closeChar=text[i+1]=='{'?'}':')';
            const auto close=text.find(closeChar,i+2);
            if (close==std::string_view::npos) return std::nullopt;
            name=string(text.substr(i+2,close-(i+2)));
            i=close;
        } else {
            size_t j=i+1;
            if (j>=text.size() || !sv::alpha(text[j])) return std::nullopt;
            while (j<text.size() && sv::word(text[j])) ++j;
            name=string(text.substr(i+1,j-(i+1)));
            i=j-1;
        }
        if (name.empty() || !sv::alpha(name[0]) ||
            !std::all_of(name.begin(),name.end(),sv::word)) return std::nullopt;
        const char* val=std::getenv(name.c_str());
        if (!val) return std::nullopt;
        out+=val;
    }
    return out;
}

std::optional<string> strip_filelist_comments(const string& list) {
    string out;
    out.reserve(list.size());
    bool inQuote=false;
    for (size_t i=0;i<list.size();) {
        const char c=list[i];
        if (inQuote) {
            out+=c;
            if (c=='"' || c=='\n') inQuote=false;
            ++i;
            continue;
        }
        if (c=='"') { inQuote=true; out+=c; ++i; continue; }
        if (c=='/' && i+1<list.size() && list[i+1]=='/') {
            const auto nl=list.find('\n',i+2);
            if (nl==string::npos) break;
            out+='\n';
            i=nl+1;
            continue;
        }
        if (c=='/' && i+1<list.size() && list[i+1]=='*') {
            const auto end=list.find("*/",i+2);
            if (end==string::npos) return std::nullopt;
            for (size_t k=i+2;k<end;++k) if (list[k]=='\n') out+='\n';
            i=end+2;
            continue;
        }
        out+=c;
        ++i;
    }
    return out;
}

std::string_view unquote(std::string_view s) {
    if (s.size()>1 && s.front()=='"' && s.back()=='"') return s.substr(1,s.size()-2);
    return s;
}

string fingerprint_inputs(const fs::path& cwd, const Args& args, string data) try {
    if (args.empty()) return {};
    if (fs::exists(cwd/"Makefile")) data+=sha256_file(cwd/"Makefile");
    std::vector<fs::path> dirs{cwd}, queue;
    std::set<std::pair<fs::path,fs::path>> seenLists;
    auto hashArg=[&](std::string_view arg){ data+='\0'; data.append(arg.data(),arg.size()); };
    hashArg(args[0]);

    auto parseFilelist=[&](auto&& self,const fs::path& rawPath,bool relativeToList) -> bool {
        const auto path=fs::canonical(rawPath);
        const fs::path baseDir=relativeToList?path.parent_path():cwd;
        if (!seenLists.insert({path,baseDir}).second) return true;
        data+=sha256(sv::utf8(path));
        const auto list=read(path);
        data+=sha256(list);
        const auto cleaned=strip_filelist_comments(list);
        if (!cleaned) return false;
        std::istringstream lines(*cleaned);
        for (string raw;std::getline(lines,raw);) {
            auto line=sv::trim(raw);
            if (line.empty() || line.starts_with("#")) continue;
            const auto expanded=expand_env(line);
            if (!expanded) return false;
            if (*expanded!=line) hashArg(*expanded);
            auto s=sv::trim(*expanded);
            if (s.empty()) continue;
            if (s.starts_with("+define+")) continue;
            if (s.starts_with("+incdir+")) {
                std::istringstream paths(string(s.substr(8)));
                for (string seg;std::getline(paths,seg,'+');) {
                    const auto cleanSeg=unquote(sv::trim(seg));
                    if (!cleanSeg.empty()) dirs.push_back(baseDir/sv::path_from_utf8(cleanSeg));
                }
                continue;
            }
            if (s.front()=='-') {
                const auto sep=s.find_first_of(" \t");
                if (sep==std::string_view::npos) return false;
                const auto flag=s.substr(0,sep);
                const auto val=unquote(sv::trim(s.substr(sep+1)));
                if (val.empty()) return false;
                if (flag=="-f" || flag=="-F" || flag=="-filelist") {
                    if (!self(self,baseDir/sv::path_from_utf8(val),flag=="-F")) return false;
                    continue;
                }
                if (flag=="-include" || flag=="-incdir") {
                    dirs.push_back(baseDir/sv::path_from_utf8(val));
                    continue;
                }
                return false;
            }
            if (s.front()=='+') return false;
            queue.push_back(baseDir/sv::path_from_utf8(unquote(s)));
        }
        return true;
    };

    for (size_t i=1;i<args.size();++i) {
        if (args[i]=="-logfile") {
            // Log output path varies per run (e.g., LOG_DIR=log/run-<UUID>) and does not affect uvsim.
            if (++i==args.size()) return {};
            continue;
        }
        if (args[i]=="-include") {
            if (++i==args.size()) return {};
            const auto expanded=expand_env(args[i]);
            if (!expanded) return {};
            hashArg(args[i-1]);
            hashArg(*expanded);
            dirs.emplace_back(cwd/sv::path_from_utf8(*expanded));
        } else if (args[i]=="-filelist" || args[i]=="-f" || args[i]=="-F") {
            const bool relativeToList=args[i]=="-F";
            if (++i==args.size()) return {};
            const auto expanded=expand_env(args[i]);
            if (!expanded) return {};
            hashArg(args[i-1]);
            hashArg(*expanded);
            if (!parseFilelist(parseFilelist,cwd/sv::path_from_utf8(*expanded),relativeToList)) return {};
        } else if (args[i].starts_with("+define+")) {
            const auto expanded=expand_env(args[i]);
            if (!expanded) return {};
            hashArg(*expanded);
        } else if (args[i].starts_with("+incdir+")) {
            const auto expanded=expand_env(args[i]);
            if (!expanded) return {};
            hashArg(*expanded);
            std::istringstream paths(expanded->substr(8));
            for (string seg;std::getline(paths,seg,'+');) {
                const auto cleanSeg=unquote(sv::trim(seg));
                if (!cleanSeg.empty()) dirs.push_back(cwd/sv::path_from_utf8(cleanSeg));
            }
        } else if (args[i]=="-top" || args[i]=="-define" || args[i]=="-timescale" ||
                   args[i]=="-cov" || args[i]=="-covdir") {
            if (++i==args.size()) return {};
            hashArg(args[i-1]);
            hashArg(args[i]);
        } else if (args[i]=="-sv" || args[i]=="-ddb" || args[i]=="-usdbon") {
            hashArg(args[i]);
        } else return {};
    }
    if (queue.empty()) return {};
    std::set<fs::path> seen;
    while (!queue.empty()) {
        auto file=fs::canonical(queue.back());
        queue.pop_back();
        if (!seen.insert(file).second) continue;
        auto bytes=read(file);
        data+=sha256(sv::utf8(file))+sha256(bytes);
        bool atLineStart=true;
        for (size_t i=0;i<bytes.size();) {
            const char c=bytes[i];
            if (c=='\n') { atLineStart=true; ++i; continue; }
            if (c==' ' || c=='\t' || c=='\r' || c=='\f' || c=='\v') { ++i; continue; }
            if (c=='/' && i+1<bytes.size() && bytes[i+1]=='/') {
                const auto nl=bytes.find('\n',i+2);
                if (nl==string::npos) break;
                i=nl+1;
                atLineStart=true;
                continue;
            }
            if (c=='/' && i+1<bytes.size() && bytes[i+1]=='*') {
                const auto end=bytes.find("*/",i+2);
                if (end==string::npos) return {};
                for (size_t k=i+2;k<end;++k) if (bytes[k]=='\n') atLineStart=true;
                i=end+2;
                continue;
            }
            if (c=='"') {
                atLineStart=false;
                ++i;
                while (i<bytes.size()) {
                    if (bytes[i]=='\\' && i+1<bytes.size()) { i+=2; continue; }
                    if (bytes[i]=='"') { ++i; break; }
                    if (bytes[i]=='\n') { atLineStart=true; ++i; break; }
                    ++i;
                }
                continue;
            }
            if (c=='`' && bytes.compare(i,8,"`include")==0 &&
                (i+8==bytes.size() || !sv::word(bytes[i+8]))) {
                if (!atLineStart) return {};
                i+=8;
                while (i<bytes.size() && (bytes[i]==' ' || bytes[i]=='\t' || bytes[i]=='\r')) ++i;
                if (i>=bytes.size() || bytes[i]!='"') return {};
                const auto end=bytes.find('"',i+1);
                const auto nl=bytes.find('\n',i+1);
                if (end==string::npos || (nl!=string::npos && end>nl)) return {};
                auto name=sv::path_from_utf8(std::string_view(bytes).substr(i+1,end-(i+1)));
                std::set<fs::path> found;
                dirs.push_back(file.parent_path());
                for (const auto& dir : dirs)
                    if (fs::is_regular_file(dir/name)) found.insert(fs::canonical(dir/name));
                dirs.pop_back();
                if (found.size()!=1) return {};
                queue.push_back(*found.begin());
                i=end+1;
                atLineStart=false;
                continue;
            }
            atLineStart=false;
            ++i;
        }
    }
    return sha256(data);
} catch (const std::exception&) { return {}; }
} // namespace

string source_fingerprint(const fs::path& cwd, const Args& args) {
    return fingerprint_inputs(cwd,args,"svut-source-fingerprint-v1");
}

string fingerprint(const fs::path& cwd, const Args& args) try {
    const auto tool=executable_id(which(cwd,args.at(0)));
    return tool.empty()?string{}:fingerprint_inputs(cwd,args,sha256(tool));
} catch (const std::exception&) { return {}; }
} // namespace svut::sim
