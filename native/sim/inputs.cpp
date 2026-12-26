#include "sim/sim.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#ifdef __linux__
#include <sys/stat.h>
#include <sys/vfs.h>
#include <time.h>
#endif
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

fs::path which(const fs::path& cwd, const string& program, const EnvMap& extraEnv={}) {
    auto path=sv::path_from_utf8(program);
#ifdef _WIN32
    constexpr auto sep=';';
    if (!path.has_extension()) path+=".exe";
#else
    constexpr auto sep=':';
#endif
    if (path.has_parent_path()) return cwd/path;
    const char* env=nullptr;
    if (auto it=extraEnv.find("PATH"); it!=extraEnv.end()) env=it->second.c_str();
    else env=std::getenv("PATH");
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
std::optional<string> expand_env(std::string_view text, const EnvMap& extraEnv) {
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
        if (auto it=extraEnv.find(name); it!=extraEnv.end()) {
            out+=it->second;
            continue;
        }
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
            const bool prevSpace=i==0 || list[i-1]=='\n' || list[i-1]=='\r' ||
                                 list[i-1]==' ' || list[i-1]=='\t';
            if (prevSpace) {
                const auto nl=list.find('\n',i+2);
                if (nl==string::npos) break;
                out+='\n';
                i=nl+1;
                continue;
            }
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

std::optional<Args> split_filelist_tokens(std::string_view line) {
    Args out;
    size_t i=0;
    while (i<line.size()) {
        while (i<line.size() && (line[i]==' ' || line[i]=='\t' || line[i]=='\r')) ++i;
        if (i>=line.size()) break;
        if (line[i]=='#') break;
        if (line[i]=='/' && i+1<line.size() && line[i+1]=='/') break;
        string tok;
        while (i<line.size() && line[i]!=' ' && line[i]!='\t' && line[i]!='\r') {
            if (line[i]=='"') {
                ++i;
                while (i<line.size() && line[i]!='"') tok+=line[i++];
                if (i>=line.size()) return std::nullopt;
                ++i;
            } else {
                tok+=line[i++];
            }
        }
        if (!tok.empty()) out.push_back(std::move(tok));
    }
    return out;
}

bool is_known_unary_flag(std::string_view a) {
    return a=="-sv" || a=="-sverilog" || a=="-v2005" || a=="+v2k" ||
           a=="-ddb" || a=="-usdbon" || a=="-kdb" || a=="-full64" ||
           a=="-debug_pp" || a=="-debug_all" || a=="-q" || a=="-quiet" ||
           a=="+notimingchecks" || a=="+nospecify" ||
           a.starts_with("-debug_access+") || a.starts_with("-timescale=") ||
           a.starts_with("+systemverilogext+") || a.starts_with("+verilog2001ext+") ||
           a.starts_with("+lint=");
}

bool is_known_value_flag(std::string_view a) {
    return a=="-top" || a=="-define" || a=="-timescale" ||
           a=="-cov" || a=="-covdir" || a=="-work" ||
           a=="-CFLAGS" || a=="-LDFLAGS";
}

string fingerprint_inputs(const fs::path& cwd, const Args& args, const EnvMap& extraEnv, string data) try {
    if (args.empty()) return {};
    if (fs::exists(cwd/"Makefile")) data+=sha256_file(cwd/"Makefile");
    std::vector<fs::path> dirs{cwd}, queue, libDirs;
    std::set<string> libExts;
    std::set<std::pair<fs::path,fs::path>> seenLists;
    auto hashArg=[&](std::string_view arg){ data+='\0'; data.append(arg.data(),arg.size()); };
    hashArg(args[0]);

    auto addIncdir=[&](std::string_view spec, const fs::path& baseDir) {
        std::istringstream paths{string(spec)};
        for (string seg;std::getline(paths,seg,'+');) {
            const auto cleanSeg=unquote(sv::trim(seg));
            if (!cleanSeg.empty()) dirs.push_back(baseDir/sv::path_from_utf8(cleanSeg));
        }
    };
    auto addLibext=[&](std::string_view spec) {
        std::istringstream parts{string(spec)};
        for (string seg;std::getline(parts,seg,'+');) {
            const auto cleanSeg=sv::trim(seg);
            if (!cleanSeg.empty()) libExts.insert(string(cleanSeg));
        }
    };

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
            // Handle single file paths that contain spaces (directly or via expanded env vars).
            if (line.front()!='-' && line.front()!='+') {
                const auto wholeExpanded=expand_env(line,extraEnv);
                if (!wholeExpanded) return false;
                const auto wholePath=baseDir/sv::path_from_utf8(unquote(sv::trim(*wholeExpanded)));
                if (fs::is_regular_file(wholePath)) {
                    if (*wholeExpanded!=line) hashArg(*wholeExpanded);
                    queue.push_back(wholePath);
                    continue;
                }
            }
            const auto rawTokens=split_filelist_tokens(line);
            if (!rawTokens) return false;
            Args tokens;
            tokens.reserve(rawTokens->size());
            for (const auto& rt : *rawTokens) {
                const auto expanded=expand_env(rt,extraEnv);
                if (!expanded) return false;
                if (*expanded!=rt) hashArg(*expanded);
                tokens.push_back(*expanded);
            }
            for (size_t k=0;k<tokens.size();++k) {
                const auto& tok=tokens[k];
                if (tok.starts_with("+define+")) continue;
                if (tok.starts_with("+incdir+")) {
                    addIncdir(std::string_view(tok).substr(8),baseDir);
                    continue;
                }
                if (tok.starts_with("+libext+")) {
                    addLibext(std::string_view(tok).substr(8));
                    continue;
                }
                if (is_known_unary_flag(tok)) continue;
                if (tok=="-f" || tok=="-F" || tok=="-filelist") {
                    if (++k>=tokens.size()) return false;
                    if (!self(self,baseDir/sv::path_from_utf8(tokens[k]),tok=="-F")) return false;
                    continue;
                }
                if (tok=="-include" || tok=="-incdir") {
                    if (++k>=tokens.size()) return false;
                    dirs.push_back(baseDir/sv::path_from_utf8(tokens[k]));
                    continue;
                }
                if (tok=="-v") {
                    if (++k>=tokens.size()) return false;
                    queue.push_back(baseDir/sv::path_from_utf8(tokens[k]));
                    continue;
                }
                if (tok=="-y") {
                    if (++k>=tokens.size()) return false;
                    libDirs.push_back(baseDir/sv::path_from_utf8(tokens[k]));
                    continue;
                }
                if (is_known_value_flag(tok)) {
                    if (++k>=tokens.size()) return false;
                    continue;
                }
                if (tok.front()=='-' || tok.front()=='+') return false;
                queue.push_back(baseDir/sv::path_from_utf8(tok));
            }
        }
        return true;
    };

    for (size_t i=1;i<args.size();++i) {
        if (args[i]=="-logfile" || args[i]=="-l") {
            // Log output path varies per run (e.g., LOG_DIR=log/run-<UUID>) and does not affect uvsim.
            if (++i==args.size()) return {};
            continue;
        }
        if (args[i]=="-include" || args[i]=="-incdir") {
            if (++i==args.size()) return {};
            const auto expanded=expand_env(args[i],extraEnv);
            if (!expanded) return {};
            hashArg(args[i-1]);
            hashArg(*expanded);
            dirs.emplace_back(cwd/sv::path_from_utf8(*expanded));
        } else if (args[i]=="-filelist" || args[i]=="-f" || args[i]=="-F") {
            const bool relativeToList=args[i]=="-F";
            if (++i==args.size()) return {};
            const auto expanded=expand_env(args[i],extraEnv);
            if (!expanded) return {};
            hashArg(args[i-1]);
            hashArg(*expanded);
            if (!parseFilelist(parseFilelist,cwd/sv::path_from_utf8(*expanded),relativeToList)) return {};
        } else if (args[i]=="-v") {
            if (++i==args.size()) return {};
            const auto expanded=expand_env(args[i],extraEnv);
            if (!expanded) return {};
            hashArg(args[i-1]);
            hashArg(*expanded);
            queue.push_back(cwd/sv::path_from_utf8(*expanded));
        } else if (args[i]=="-y") {
            if (++i==args.size()) return {};
            const auto expanded=expand_env(args[i],extraEnv);
            if (!expanded) return {};
            hashArg(args[i-1]);
            hashArg(*expanded);
            libDirs.push_back(cwd/sv::path_from_utf8(*expanded));
        } else if (args[i].starts_with("+define+")) {
            const auto expanded=expand_env(args[i],extraEnv);
            if (!expanded) return {};
            hashArg(*expanded);
        } else if (args[i].starts_with("+incdir+")) {
            const auto expanded=expand_env(args[i],extraEnv);
            if (!expanded) return {};
            hashArg(*expanded);
            addIncdir(std::string_view(*expanded).substr(8),cwd);
        } else if (args[i].starts_with("+libext+")) {
            const auto expanded=expand_env(args[i],extraEnv);
            if (!expanded) return {};
            hashArg(*expanded);
            addLibext(std::string_view(*expanded).substr(8));
        } else if (is_known_value_flag(args[i])) {
            if (++i==args.size()) return {};
            hashArg(args[i-1]);
            hashArg(args[i]);
        } else if (is_known_unary_flag(args[i])) {
            hashArg(args[i]);
        } else if (!args[i].empty() && args[i].front()!='-' && args[i].front()!='+') {
            const auto expanded=expand_env(args[i],extraEnv);
            if (!expanded) return {};
            const auto candidate=cwd/sv::path_from_utf8(unquote(*expanded));
            if (!fs::is_regular_file(candidate)) return {};
            hashArg(*expanded);
            queue.push_back(candidate);
        } else return {};
    }
    if (!libDirs.empty()) {
        std::set<fs::path> seenLibDirs;
        std::vector<fs::path> libFiles;
        constexpr size_t maxLibFiles=2000;
        for (const auto& rawDir : libDirs) {
            const auto dir=fs::canonical(rawDir);
            if (!fs::is_directory(dir)) return {};
            if (!seenLibDirs.insert(dir).second) continue;
            data+=sha256("lib-dir:"+sv::utf8(dir));
            for (const auto& entry : fs::directory_iterator(dir)) {
                if (!entry.is_regular_file()) continue;
                const auto ext=sv::utf8(entry.path().extension());
                const bool matches=libExts.empty()
                    ? (ext==".v" || ext==".sv" || ext==".vh" || ext==".svh")
                    : (libExts.count(ext)>0);
                if (!matches) continue;
                libFiles.push_back(fs::canonical(entry.path()));
                if (libFiles.size()>maxLibFiles) return {};
            }
        }
        std::sort(libFiles.begin(),libFiles.end());
        libFiles.erase(std::unique(libFiles.begin(),libFiles.end()),libFiles.end());
        for (const auto& f : libFiles) queue.push_back(f);
    }
    if (queue.empty()) return {};
    std::set<fs::path> seen;
    while (!queue.empty()) {
        auto file=fs::canonical(queue.back());
        queue.pop_back();
        if (!seen.insert(file).second) continue;
        auto bytes=read(file);
        data+=sha256(sv::utf8(file))+sha256(bytes);
        // Only scan SystemVerilog/Verilog sources for `include directives.
        const auto ext=sv::utf8(file.extension());
        if (ext==".c" || ext==".cc" || ext==".cpp" || ext==".cxx" ||
            ext==".so" || ext==".a" || ext==".o") continue;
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
                if (i<bytes.size() && bytes[i]=='<') {
                    const auto end=bytes.find('>',i+1);
                    const auto nl=bytes.find('\n',i+1);
                    if (end==string::npos || (nl!=string::npos && end>nl)) return {};
                    i=end+1;
                    atLineStart=false;
                    continue;
                }
                if (i>=bytes.size() || bytes[i]!='"') return {};
                const auto end=bytes.find('"',i+1);
                const auto nl=bytes.find('\n',i+1);
                if (end==string::npos || (nl!=string::npos && end>nl)) return {};
                auto name=sv::path_from_utf8(std::string_view(bytes).substr(i+1,end-(i+1)));
                fs::path resolved;
                if (fs::is_regular_file(file.parent_path()/name)) {
                    resolved=fs::canonical(file.parent_path()/name);
                } else {
                    for (const auto& dir : dirs) {
                        if (fs::is_regular_file(dir/name)) {
                            resolved=fs::canonical(dir/name);
                            break;
                        }
                    }
                }
                if (resolved.empty()) return {};
                queue.push_back(std::move(resolved));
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

Args filelist_line(std::string_view line) {
    auto tokens = split_filelist_tokens(line);
    if (!tokens) throw std::invalid_argument("unclosed filelist quote");
    return *tokens;
}

string source_fingerprint(const fs::path& cwd, const Args& args) {
    return fingerprint_inputs(cwd,args,{},"svut-source-fingerprint-v1");
}

string fingerprint(const fs::path& cwd, const Args& args) {
    return fingerprint(cwd,args,{});
}

string fingerprint(const fs::path& cwd, const Args& args, const EnvMap& extraEnv) try {
    const auto tool=executable_id(which(cwd,args.at(0),extraEnv));
    return tool.empty()?string{}:fingerprint_inputs(cwd,args,extraEnv,sha256(tool));
} catch (const std::exception&) { return {}; }

namespace {
string stamp_revision(const fs::path& path) {
#ifdef __linux__
    struct stat file{};
    struct statfs volume{};
    timespec now{};
    if (::lstat(path.c_str(),&file) || !S_ISREG(file.st_mode) || ::access(path.c_str(),X_OK) ||
        ::statfs(path.c_str(),&volume) || ::clock_gettime(CLOCK_REALTIME_COARSE,&now)) return {};
    switch (volume.f_type) {
        case 0xef53:
        case 0x58465342:
        case 0x9123683e:
        case 0x01021994:
        case 0x794c7630:
            break;
        default: return {};
    }
    const auto& c=file.st_ctim;
    if (!c.tv_nsec || c.tv_sec>now.tv_sec || (c.tv_sec==now.tv_sec && c.tv_nsec>=now.tv_nsec)) return {};
    return std::to_string(file.st_dev)+":"+std::to_string(file.st_ino)+":"+
           std::to_string(file.st_size)+":"+std::to_string(c.tv_sec)+":"+std::to_string(c.tv_nsec)+":"+
           std::to_string(file.st_mtim.tv_sec)+":"+std::to_string(file.st_mtim.tv_nsec);
#else
    (void)path;
    return {};
#endif
}

string read_stamp_file(const fs::path& stamp) {
    if (!fs::is_regular_file(fs::symlink_status(stamp))) return {};
    std::ifstream in(stamp,std::ios::binary);
    string saved(129,'\0');
    in.read(saved.data(),saved.size());
    if (!in.eof() || in.bad() || (in.gcount()!=64 && in.gcount()!=128)) return {};
    saved.resize(in.gcount());
    return saved;
}
} // namespace

bool stamp_matches(const fs::path& cwd, const string& key, const string& binaryId) {
    if (key.empty() || binaryId.empty()) return false;
    const auto saved=read_stamp_file(cwd/".uvs-key");
    if (saved.empty()) return false;
    const auto version=saved.size()==128?stamp_revision(cwd/"uvsim"):string{};
    if (!version.empty() && saved.substr(64)==sha256(key+saved.substr(0,64)+version)) return true;
    return saved.substr(0,64)==sha256(key+binaryId);
}

bool write_stamp(const fs::path& cwd, const string& key, const string& binaryId) {
    if (key.empty() || binaryId.empty()) return false;
    const auto digest=sha256(key+binaryId);
    const auto current=stamp_revision(cwd/"uvsim");
    std::ofstream out(cwd/".uvs-key",std::ios::binary);
    if (!out) return false;
    out<<digest;
    if (!current.empty()) out<<sha256(key+digest+current);
    return bool(out);
}
} // namespace svut::sim
