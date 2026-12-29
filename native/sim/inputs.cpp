#include "sim/sim.hpp"
#include "sim/cache_explain.hpp"
#include "core/project_ir.hpp"
#include "core/generator.hpp"
#include "core/filelist.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <cctype>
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

struct CacheMaterial {
    CacheJson inputs={{"compile_args",CacheJson::array()},{"expanded_filelists",CacheJson::array()},
        {"filelists",CacheJson::object()},{"sources",CacheJson::object()},{"macros",CacheJson::array()},
        {"include_dirs",CacheJson::array()},{"dpi_include_dirs",CacheJson::array()},
        {"source_order",CacheJson::array()},{"environment",CacheJson::object()},{"library_dirs",CacheJson::array()},
        {"runtime_policy",{{"excluded",{"SEED","TC","TXN_NUM","runtime scenario vectors passed by plusarg","-logfile output path"}},
                           {"boundary","Only compiler argv and resolved dependencies are compile material. Unknown stage is not certified."}}}};
    string phase="compile command",managedScenarioDigest;
    std::vector<string> problems;
    void fail(string reason){problems.push_back(std::move(reason));}
};
using J=CacheJson;
bool dpi_source(std::string_view ext){return ext==".c"||ext==".cc"||ext==".cpp"||ext==".cxx"||ext==".C";}
bool dpi_header(std::string_view ext){return ext==".h"||ext==".hh"||ext==".hpp"||ext==".hxx"||ext==".inc"||ext==".inl"||ext==".ipp";}
bool sv_source(std::string_view ext){return ext==".v"||ext==".sv"||ext==".vh"||ext==".svh";}
string path_text(const fs::path& path){return sv::utf8(fs::weakly_canonical(path));}
const char* env_value(const EnvMap& extra,const char* key) {
    auto it=extra.find(key);return it!=extra.end()?it->second.c_str():std::getenv(key);
}
bool search_environment(std::string_view key){
    return key=="PATH"||key=="LD_LIBRARY_PATH"||key=="CPATH"||key=="C_INCLUDE_PATH"||key=="CPLUS_INCLUDE_PATH"||
           key=="LIBRARY_PATH"||key=="COMPILER_PATH"||key=="INCLUDE"||key=="LIB"||key=="LIBPATH";
}
// A recursive Make may prepend its same Verdi/PLI search dirs again. A
// first-occurrence search list is semantically equivalent; do not invalidate
// only because a later exact/alias duplicate was added. Preserve order,
// current-directory empty elements, missing directory status, and dynamic
// loader tokens whose meaning cannot be resolved at this stage.
Args search_paths(const fs::path& cwd,std::string_view raw,bool ld=false){
#ifdef _WIN32
    constexpr std::string_view separators=";";
#else
    const std::string_view separators=ld?":;":":";
#endif
    Args ordered;std::set<string> seen;
    for(;;){
        auto end=raw.find_first_of(separators);auto token=raw.substr(0,end);
        string value;
        if(token.find('$')!=token.npos)value=string(token);
        else {
            // Only actual traversable directories can share a canonical
            // identity. Lexically collapsing missing/foo/../lib would
            // incorrectly certify a different loader search path.
            const auto dir=cwd/sv::path_from_utf8(string(token));
            value=fs::is_directory(dir)?sv::utf8(fs::canonical(dir)):sv::utf8(dir);
        }
        if(seen.insert(value).second)ordered.push_back(std::move(value));
        if(end==raw.npos)break;
        raw.remove_prefix(end+1);
    }
    return ordered;
}
J search_identity(const fs::path& cwd,std::string_view raw,bool ld=false) {
    J result=J::array();
    for(const auto& path:search_paths(cwd,raw,ld)){
        if(path.find('$')!=string::npos)result.push_back({{"dynamic",path}});
        else result.push_back({{"path",path},{"exists",fs::is_directory(sv::path_from_utf8(path))}});
    }
    return result;
}
std::optional<fs::path> resolve_unique(const fs::path& file,const fs::path& name,const std::vector<fs::path>& dirs,bool local) {
    std::set<fs::path> candidates;
    auto add=[&](const fs::path& p){if(fs::is_regular_file(p))candidates.insert(fs::canonical(p));};
    if(name.is_absolute())add(name);
    else{
        if(local)add(file.parent_path()/name);
        for(const auto& dir:dirs)add(dir/name);
    }
    if(candidates.size()!=1)return {};
    return *candidates.begin();
}
// Strict local C/C++ include closure. Every potential preprocessor branch is
// scanned; an unresolved system/macro/header probe is unproven, not ignored.
bool dpi_dependencies(const fs::path& file,const string& bytes,const std::vector<fs::path>& dirs,
                      std::vector<fs::path>& queue,std::set<fs::path>& headers,CacheMaterial& cache) {
    string logical;logical.reserve(bytes.size());
    for(size_t i=0;i<bytes.size();++i){
        if(bytes[i]=='\\'&&i+1<bytes.size()&&bytes[i+1]=='\n'){++i;continue;}
        if(bytes[i]=='\\'&&i+2<bytes.size()&&bytes[i+1]=='\r'&&bytes[i+2]=='\n'){i+=2;continue;}
        logical+=bytes[i];
    }
    // Digraph/trigraph directives, include probes and compiler import/forced
    // library directives can introduce inputs outside this literal scanner.
    if(logical.find("?" "?=")!=string::npos||logical.find("%:")!=string::npos||
       logical.find("__has_include")!=string::npos||logical.find(".incbin")!=string::npos||logical.find("import <")!=string::npos||logical.find("import \"")!=string::npos){cache.fail("unproven DPI preprocessor dependency: "+sv::utf8(file));return false;}
    auto cleaned=strip_filelist_comments(logical);
    if(!cleaned){cache.fail("unclosed DPI comment: "+sv::utf8(file));return false;}
    std::istringstream lines(*cleaned);
    for(string line;std::getline(lines,line);){
        auto t=sv::trim(line);
        if(!t.starts_with('#'))continue;
        t=sv::trim(t.substr(1));
        if(t.starts_with("include_next")||t.starts_with("import")||t.starts_with("embed")||t.starts_with("pragma comment")||t.starts_with("pragma GCC dependency")){
            cache.fail("unsupported DPI include/link directive: "+sv::utf8(file));return false;
        }
        if(!t.starts_with("include")||(t.size()>7&&sv::word(t[7])))continue;
        t=sv::trim(t.substr(7));
        if(t.empty()||(t.front()!='"'&&t.front()!='<')){cache.fail("nonliteral DPI include: "+sv::utf8(file));return false;}
        const bool local=t.front()=='"';auto end=t.find(local?'"':'>',1);
        if(end==t.npos||end==1){cache.fail("malformed DPI include: "+sv::utf8(file));return false;}
        auto name=sv::path_from_utf8(string(t.substr(1,end-1)));
        try {
            auto resolved=resolve_unique(file,name,dirs,local);
            if(!resolved){cache.fail("missing/ambiguous DPI include "+sv::utf8(name)+" in "+sv::utf8(file));return false;}
            headers.insert(*resolved);queue.push_back(*resolved);
        }catch(const std::exception&){cache.fail("DPI include cannot be resolved: "+sv::utf8(name));return false;}
    }
    return true;
}
// Narrow E07 lightweight toolchain support. Only explicitly selected native
// Icarus plus its entire bounded -B component directory is cacheable; never
// equate this with the commercial S13/UVS formal graph.
bool icarus_name(const fs::path& p){
    const auto n=sv::utf8(p.filename());return n=="iverilog"||n=="iverilog.exe";
}
bool icarus_graph(const fs::path& cwd,const Args& args,const EnvMap& env,CacheMaterial& cache){
    const auto fail=[&](string reason){cache.fail("Icarus light graph: "+reason);return false;};
    const auto tool=fs::canonical(which(cwd,args.at(0),env));
    std::ifstream bin(tool,std::ios::binary);char magic[4]{};bin.read(magic,4);
#ifdef _WIN32
    if(!bin||magic[0]!='M'||magic[1]!='Z')return fail("physical native compiler required, no wrapper script");
#else
    if(!bin||magic[0]!='\x7f'||magic[1]!='E'||magic[2]!='L'||magic[3]!='F')return fail("physical native compiler required, no wrapper script");
#endif
    for(auto name:{"IVERILOG_ICONFIG","IVERILOG_VPI_MODULE_PATH","IVL_ROOT","VVP_HOME","LD_PRELOAD"})
        if(auto v=env_value(env,name);v&&*v)return fail(string("ambient tool setting not supported: ")+name);
    fs::path base;unsigned b=0,g=0,top=0,out=0,sources=0;
    for(std::size_t i=1;i<args.size();++i){
        const auto& flag=args[i];
        if(flag=="-B"){
            if(++b!=1||++i>=args.size())return fail("exactly one explicit -B directory required");
            base=fs::canonical(cwd/sv::path_from_utf8(args[i]));if(!fs::is_directory(base))return fail("invalid -B directory");
        }else if(flag=="-g2012"){
            if(++g!=1)return fail("duplicate language flag");
        }else if(flag=="-s"){
            if(++top!=1||++i>=args.size()||args[i]!="svut_e07_light")return fail("known light harness top required");
        }else if(flag=="-o"){
            if(++out!=1||++i>=args.size()||args[i]!="uvsim")return fail("fixed uvsim output required");
        }else if(flag=="-I"||flag=="-D"){
            if(++i>=args.size()||args[i].empty())return fail("missing include or define value");
        }else if((flag.starts_with("-I")||flag.starts_with("-D"))&&flag.size()>2){
            continue;
        }else if(!flag.empty()&&flag[0]!='-'&&flag[0]!='+'){
            auto source=sv::path_from_utf8(flag);if(!sv_source(sv::utf8(source.extension())))return fail("only explicit HDL sources supported");
            ++sources;
        }else return fail("unsupported option "+flag);
    }
    if(b!=1||g!=1||top!=1||out!=1||!sources)return fail("missing explicit compiler base, language, top, output or source");
#ifdef _WIN32
    const auto ivl=base/"ivl.exe",ivlpp=base/"ivlpp.exe";
#else
    const auto ivl=base/"ivl",ivlpp=base/"ivlpp";
#endif
    if(!executable(ivl)||!executable(ivlpp)||!fs::is_regular_file(base/"vvp.tgt")||!fs::is_regular_file(base/"vvp.conf"))
        return fail("canonical compiler components absent");
    std::map<string,J> files;std::uintmax_t total=0;
    for(const auto& e:fs::recursive_directory_iterator(base)){
        if(fs::is_symlink(e.symlink_status()))return fail("symlink component is not proven");
        if(e.is_directory())continue;
        if(!e.is_regular_file()||files.size()>=256)return fail("unbounded/nonregular toolchain component");
        const auto size=e.file_size();if(size>64u*1024*1024||total>128u*1024*1024-size)return fail("toolchain exceeds hash budget");
        total+=size;files.emplace(sv::utf8(e.path().lexically_relative(base)),J{{"bytes",size},{"sha256",sha256_file(e.path())}});
    }
    if(files.empty())return fail("empty toolchain");
    cache.inputs["tool"]["light_icarus_components"]={{"directory",path_text(base)},{"files",files}};
    return true;
}
string fingerprint_inputs(const fs::path& cwd, const Args& args, const EnvMap& extraEnv, string data, bool formal=false, SourceMaterial* observed=nullptr,CacheMaterial* cache=nullptr) try {
    if (args.empty()) return {};
    const bool icarus=cache&&icarus_name(sv::path_from_utf8(args[0]));
    if(icarus&&!icarus_graph(cwd,args,extraEnv,*cache))return {};
    if (fs::exists(cwd/"Makefile")) {
        const auto digest=sha256_file(cwd/"Makefile");
        data+=digest;
        if(cache)cache->inputs["recipe"]={{"path",path_text(cwd/"Makefile")},{"sha256",digest}};
    }else if(cache)cache->inputs["recipe"]=nullptr;
    std::vector<fs::path> dirs{cwd}, queue, libDirs, cDirs;
    std::set<fs::path> dpiHeaders,compileData;
    std::set<std::pair<fs::path,fs::path>> activeLists;
    std::set<fs::path> svHeaders;
    if(cache){
        // Explicit build-sensitive environment material only; store hashes,
        // not unrelated private environment values.
        for(const auto* key:{"PATH","UVS_HOME","UVS_PATH","CC","CXX","CFLAGS","CXXFLAGS","CPPFLAGS","LDFLAGS",
                             "CPATH","C_INCLUDE_PATH","CPLUS_INCLUDE_PATH","LIBRARY_PATH","LD_LIBRARY_PATH",
                             "SYSTEMC_HOME","GCC_EXEC_PREFIX","COMPILER_PATH","INCLUDE","LIB","LIBPATH"}){
            auto* val=env_value(extraEnv,key);
            // Absent, explicitly empty, and an empty component inside a
            // nonempty list are distinguishable. Empty path elements refer to
            // the real current directory for POSIX searches.
            if(val)cache->inputs["environment"][key]=search_environment(key)?
                sha256(J{{"empty",!*val},{"paths",search_identity(cwd,val,string(key)=="LD_LIBRARY_PATH")}}.dump()):sha256(val);
        }
        // C ambient include paths can affect actual DPI header selection.
        for(const auto* name:{"CPATH","C_INCLUDE_PATH","CPLUS_INCLUDE_PATH","INCLUDE"})
            if(auto* val=env_value(extraEnv,name);val&&*val)
                for(const auto& item:search_paths(cwd,val))cDirs.push_back(cwd/sv::path_from_utf8(item));
    }
    std::set<string> libExts;
    std::set<std::pair<fs::path,fs::path>> seenLists;
    std::set<fs::path> formalTopLists;
    unsigned formalTop=0;
    auto hashArg=[&](std::string_view arg){ data+='\0'; data.append(arg.data(),arg.size());if(cache)cache->inputs["compile_args"].push_back(string(arg)); };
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

    auto noteMacro=[&](const string& value){if(cache)cache->inputs["macros"].push_back(value);};
    auto cflags=[&](std::string_view kind,const string& value,const fs::path& base)->bool{
        if(!cache)return true;
        cache->phase="DPI " + string(kind) + " " + value;
        auto tokens=split_filelist_tokens(value);if(!tokens)return false;
        for(size_t i=0;i<tokens->size();++i){
            const auto& flag=tokens->at(i);
            if(kind=="-LDFLAGS"){
                // Library search/internal linker dependencies cannot be
                // derived from a bare -l/-L or response script.
                auto path=base/sv::path_from_utf8(flag);
                if(flag.empty()||flag.front()=='-'||!fs::is_regular_file(path))return false;
                queue.push_back(path);continue;
            }
            if(flag=="-I"){
                if(++i==tokens->size())return false;
                cDirs.push_back(base/sv::path_from_utf8(tokens->at(i)));
            }else if(flag.starts_with("-I")&&flag.size()>2)cDirs.push_back(base/sv::path_from_utf8(flag.substr(2)));
            else if(flag=="-D"||flag=="-U"){
                if(++i==tokens->size())return false;
                noteMacro("DPI:"+flag+tokens->at(i));
            }else if(flag.starts_with("-D")||flag.starts_with("-U"))noteMacro("DPI:"+flag);
            else if(flag=="-include"||flag=="-imacros"){
                if(++i==tokens->size())return false;
                auto path=base/sv::path_from_utf8(tokens->at(i));if(!fs::is_regular_file(path))return false;
                path=fs::canonical(path);dpiHeaders.insert(path);queue.push_back(path);
            }else if(flag.starts_with("-std=")||flag=="-O"||flag=="-O0"||flag=="-O1"||flag=="-O2"||flag=="-O3"||
                     flag=="-Os"||flag=="-Og"||flag=="-Ofast"||flag=="-g"||flag=="-g0"||flag=="-g3"||
                     flag=="-fPIC"||flag=="-fpic"||flag=="-Wall"||flag=="-Wextra"||flag=="-Werror"||
                     flag.starts_with("-Wno-")||flag=="-pipe")continue;
            else return false;
        }
        return true;
    };
    auto parseFilelist=[&](auto&& self,const fs::path& rawPath,bool relativeToList) -> bool {
        const auto path=fs::canonical(rawPath);
        const fs::path baseDir=relativeToList?path.parent_path():cwd;
        if(cache){cache->phase="filelist "+sv::utf8(path);if(activeLists.contains({path,baseDir})){cache->fail("cyclic filelist "+sv::utf8(path));return false;}}
        if (!seenLists.insert({path,baseDir}).second) return true;
        if(cache)activeLists.insert({path,baseDir});
        if(cache&&fs::file_size(path)>16*1024*1024){cache->fail("filelist exceeds evidence budget");return false;}
        data+=sha256(sv::utf8(path));
        const auto list=read(path);
        const auto listDigest=sha256(list);
        data+=listDigest;
        if(observed)observed->lists[path]=listDigest;
        if(cache)cache->inputs["filelists"][sv::utf8(path)]={{"sha256",listDigest},{"relative_base",path_text(baseDir)}};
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
                    if(cache){
                        if(cache->inputs["expanded_filelists"].size()>=50000)return false;
                        cache->inputs["expanded_filelists"].push_back({{"list",sv::utf8(path)},{"tokens",J::array({*wholeExpanded})}});
                    }
                    queue.push_back(wholePath);
                    continue;
                }
            }
            const auto rawTokens=svut::split_filelist_tokens(line);
            if (!rawTokens) return false;
            Args tokens;
            tokens.reserve(rawTokens->size());
            for (const auto& rt : *rawTokens) {
                const auto expanded=expand_env(rt,extraEnv);
                if (!expanded) return false;
                if (*expanded!=rt) hashArg(*expanded);
                tokens.push_back(*expanded);
            }
            if(cache){
                if(cache->inputs["expanded_filelists"].size()>=50000)return false;
                cache->inputs["expanded_filelists"].push_back({{"list",sv::utf8(path)},{"tokens",tokens}});
            }
            for (size_t k=0;k<tokens.size();++k) {
                const auto& tok=tokens[k];
                if (tok.starts_with("+define+")) {
                    if(observed)observed->defines.push_back(tok);
                    noteMacro(tok);
                    continue;
                }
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
                if(cache&&(tok=="-I"||tok=="-D")){
                    if(++k>=tokens.size())return false;
                    if(tok=="-I")addIncdir(tokens[k],baseDir);else noteMacro("-D"+tokens[k]);
                    continue;
                }
                if(cache&&tok.starts_with("-I")&&tok.size()>2){addIncdir(tok.substr(2),baseDir);continue;}
                if(cache&&tok.starts_with("-D")&&tok.size()>2){noteMacro(tok);continue;}
                if (is_known_value_flag(tok)) {
                    if (formal && (tok=="-top"||tok=="-CFLAGS"||tok=="-LDFLAGS"||tok=="-work")) return false;
                    if(cache&&tok=="-work"){cache->fail("unproven external work library in filelist");return false;}
                    if (++k>=tokens.size()) return false;
                    if(observed && tok=="-define")observed->defines.push_back(tokens[k]);
                    if(tok=="-define")noteMacro(tokens[k]);
                    if((tok=="-CFLAGS"||tok=="-LDFLAGS")&&!cflags(tok,tokens[k],cwd))return false;
                    continue;
                }
                if (tok.front()=='-' || tok.front()=='+') return false;
                queue.push_back(baseDir/sv::path_from_utf8(tok));
            }
        }
        if(cache)activeLists.erase({path,baseDir});
        return true;
    };

    for (size_t i=1;i<args.size();++i) {
        if(cache)cache->phase="compile option "+args[i];
        if(icarus&&(args[i]=="-B"||args[i]=="-s"||args[i]=="-o")){
            hashArg(args[i]);if(++i>=args.size())return {};hashArg(args[i]);continue;
        }
        if(icarus&&args[i]=="-g2012"){hashArg(args[i]);continue;}
        if(cache&&args[i]=="-l"){cache->fail("ambiguous -l switch: could refer to logfile or link/library");return {};}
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
            if (formal) formalTopLists.insert(fs::canonical(cwd/sv::path_from_utf8(*expanded)));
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
            if(observed)observed->defines.push_back(*expanded);
            noteMacro(*expanded);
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
        } else if(cache&&(args[i]=="-I"||args[i]=="-D")){
            const auto flag=args[i];if(++i==args.size())return {};
            auto expanded=expand_env(args[i],extraEnv);if(!expanded)return {};
            hashArg(flag);hashArg(*expanded);
            if(flag=="-I")addIncdir(*expanded,cwd);else noteMacro("-D"+*expanded);
        } else if(cache&&args[i].starts_with("-I")&&args[i].size()>2){
            auto expanded=expand_env(args[i],extraEnv);if(!expanded)return {};hashArg(*expanded);addIncdir(expanded->substr(2),cwd);
        } else if(cache&&args[i].starts_with("-D")&&args[i].size()>2){
            auto expanded=expand_env(args[i],extraEnv);if(!expanded)return {};hashArg(*expanded);noteMacro(*expanded);
        } else if (is_known_value_flag(args[i])) {
            if (formal && (args[i]=="-CFLAGS"||args[i]=="-LDFLAGS"||args[i]=="-work")) return {};
            if(cache&&args[i]=="-work"){cache->fail("unproven external work library");return {};}
            if (formal && args[i]=="-top") {
                if (i+1==args.size()||args[i+1]!="tb_top"||++formalTop!=1) return {};
            }
            if (++i==args.size()) return {};
            hashArg(args[i-1]);
            auto value=cache?expand_env(args[i],extraEnv):std::optional<string>(args[i]);
            if(!value)return {};
            hashArg(*value);
            if(observed && args[i-1]=="-define")observed->defines.push_back(*value);
            if(args[i-1]=="-define")noteMacro(*value);
            if((args[i-1]=="-CFLAGS"||args[i-1]=="-LDFLAGS")&&!cflags(args[i-1],*value,cwd))return {};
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
            if(cache)cache->inputs["library_dirs"].push_back(sv::utf8(dir));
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
    if(cache){
        const bool hasDpi=!dpiHeaders.empty()||std::any_of(queue.begin(),queue.end(),[](const auto& file){return dpi_source(sv::utf8(file.extension()))||dpi_header(sv::utf8(file.extension()));});
        if(hasDpi){
            for(const auto* key:{"C_INCLUDE_PATH","CPLUS_INCLUDE_PATH","INCLUDE"})
                if(auto* value=env_value(extraEnv,key);value&&*value){
                    cache->fail("language-specific ambient DPI include search is unproven: "+string(key));return {};
                }
            // Identify the declared host tool searches as additional material.
            // Proprietary simulator internals are not assumed inspectable.
            for(const auto* key:{"CC","CXX"}){
                auto* value=env_value(extraEnv,key);
                const auto selected=value&&*value?string(value):string(key)=="CC"?"cc":"c++";
                auto path=which(cwd,selected,extraEnv);auto identity=executable_id(path);
                if(identity.empty()){cache->fail("DPI compiler executable identity unavailable: "+string(key));return {};}
                cache->inputs["dpi_tools"][key]={{"path",path_text(path)},{"identity",identity}};
            }
        }
        for(const auto* env:{"CFLAGS","CXXFLAGS","CPPFLAGS","LDFLAGS"})if(auto* val=env_value(extraEnv,env);val&&*val)
            if(!cflags(string(env)=="LDFLAGS"?"-LDFLAGS":"-CFLAGS",val,cwd))return {};
        for(const auto& dir:dirs){
            if(!fs::is_directory(dir)){cache->fail("missing SV include directory "+sv::utf8(dir));return {};}
            cache->inputs["include_dirs"].push_back(path_text(dir));
        }
        for(const auto& dir:cDirs){
            if(!fs::is_directory(dir)){cache->fail("missing DPI include directory "+sv::utf8(dir));return {};}
            cache->inputs["dpi_include_dirs"].push_back(path_text(dir));
        }
        // Ordered explicit source expansion prior to transitive discovery.
        for(const auto& file:queue)cache->inputs["source_order"].push_back(path_text(file));
    }
    std::set<fs::path> seen;
    while (!queue.empty()) {
        auto file=fs::canonical(queue.back());
        queue.pop_back();
        if (!seen.insert(file).second) continue;
        if(cache){cache->phase="dependency "+sv::utf8(file);if(seen.size()>10000||fs::file_size(file)>64*1024*1024)return {};}
        if(observed && fs::file_size(file)>64*1024*1024)return {};
        auto bytes=read(file);
        const auto fileDigest=sha256(bytes);
        data+=sha256(sv::utf8(file))+fileDigest;
        if(observed)observed->files[file]=fileDigest;
        // Only scan SystemVerilog/Verilog sources for `include directives.
        const auto ext=sv::utf8(file.extension());
        if(cache){
            const bool header=dpiHeaders.contains(file)||dpi_header(ext);
            const bool dpi=header||dpi_source(ext);
            const auto kind=compileData.contains(file)?"compile_data":dpi?(header?"dpi_header":"dpi_source"):
                svHeaders.contains(file)||ext==".vh"||ext==".svh"?"sv_header":sv_source(ext)?"sv_source":"opaque_artifact";
            cache->inputs["sources"][sv::utf8(file)]={{"sha256",fileDigest},{"kind",kind}};
            if(compileData.contains(file))continue;
            if(dpi){
                if(!dpi_dependencies(file,bytes,cDirs,queue,dpiHeaders,*cache))return {};
                continue;
            }
            if(!sv_source(ext)){cache->fail("opaque compiled/link artifact cannot prove dependencies: "+sv::utf8(file));return {};}
        }
        // The reuse cache historically accepts C/DPI objects without a full
        // C dependency closure. That is not sufficient proof for S13 replay.
        if ((formal || observed) && ext!=".v"&&ext!=".sv"&&ext!=".vh"&&ext!=".svh") return {};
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
            if(cache&&c=='$'&&(bytes.compare(i,9,"$readmemh")==0||bytes.compare(i,9,"$readmemb")==0)&&
               (i+9==bytes.size()||!sv::word(bytes[i+9]))){
                auto pos=i+9;while(pos<bytes.size()&&std::isspace(static_cast<unsigned char>(bytes[pos])))++pos;
                if(pos==bytes.size()||bytes[pos++]!='('){cache->fail("unproven memory input directive "+sv::utf8(file));return {};}
                while(pos<bytes.size()&&std::isspace(static_cast<unsigned char>(bytes[pos])))++pos;
                if(pos<bytes.size()&&bytes[pos]=='"'){
                    auto end=bytes.find('"',pos+1);
                    if(end==string::npos||end==pos+1){cache->fail("malformed memory input path "+sv::utf8(file));return {};}
                    auto path=sv::path_from_utf8(bytes.substr(pos+1,end-pos-1));
                    auto candidates=dirs;auto resolved=resolve_unique(file,path,candidates,true);
                    if(!resolved){cache->fail("unproven literal memory input "+sv::utf8(path));return {};}
                    compileData.insert(*resolved);queue.push_back(*resolved);
                }else{
                    // S13's unchanged generated decoder takes the MEMH from
                    // a runtime plusarg and checks its layout/hash at runtime.
                    // Any other dynamic source isn't presumed runtime-only.
                    const auto scenario=cwd/"../tb/env/dut_scenario.svh";
                    if(cache->managedScenarioDigest!=fileDigest||!fs::is_regular_file(scenario)||
                       fs::canonical(scenario)!=file||bytes.find("SVUT_SCENARIO_MEMH=%s")==string::npos){
                        cache->fail("unproven dynamic memory input in "+sv::utf8(file));return {};
                    }
                }
            }
            if (c=='`' && bytes.compare(i,8,"`include")==0 &&
                (i+8==bytes.size() || !sv::word(bytes[i+8]))) {
                if (!atLineStart) return {};
                i+=8;
                while (i<bytes.size() && (bytes[i]==' ' || bytes[i]=='\t' || bytes[i]=='\r')) ++i;
                if (i<bytes.size() && bytes[i]=='<') {
                    if (formal || observed ||cache) return {}; // no resolved header proof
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
                if (formal || observed ||cache) {
                    // Do not assume that the proprietary compiler resolves a
                    // quoted include in the same precedence order as this
                    // scanner. If two distinct existing candidates could be
                    // compiled, the exact transitive input graph is unproven.
                    // Canonicalize aliases to the *same* file before counting.
                    std::set<fs::path> candidates;
                    auto consider=[&](const fs::path& p){
                        if(fs::is_regular_file(p))candidates.insert(fs::canonical(p));
                    };
                    consider(file.parent_path()/name);
                    for(const auto& dir:dirs)consider(dir/name);
                    if(candidates.size()!=1)return {};
                    resolved=*candidates.begin();
                } else if (fs::is_regular_file(file.parent_path()/name)) {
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
                if(observed)observed->headers.insert(resolved);
                if(cache)svHeaders.insert(resolved);
                queue.push_back(std::move(resolved));
                i=end+1;
                atLineStart=false;
                continue;
            }
            atLineStart=false;
            ++i;
        }
    }
    if(cache){
        for(const auto& path:svHeaders)cache->inputs["sources"][sv::utf8(path)]["kind"]="sv_header";
        for(const auto& path:dpiHeaders)cache->inputs["sources"][sv::utf8(path)]["kind"]="dpi_header";
        for(const auto& path:compileData)cache->inputs["sources"][sv::utf8(path)]["kind"]="compile_data";
    }
    if (formal) {
        if (formalTop!=1 || !formalTopLists.contains(fs::canonical(cwd/"../rtl/rtl.f")) ||
            !formalTopLists.contains(fs::canonical(cwd/"../tb/tb.f"))) return {};
        for (auto path:{"../tb/tb_top.sv","../tb/env/dut_if.sv","../tb/env/dut_pkg.sv",
                        "../tb/tests/base_test.sv","../tb/env/dut_scenario.svh"})
            if (!seen.contains(fs::canonical(cwd/path))) return {};
    }
    return sha256(data);
} catch (const std::exception& e) {if(cache)cache->fail(cache->phase+": "+e.what());return {}; }
} // namespace

CacheJson cache_inputs(const fs::path& cwd,const Args& args,const EnvMap& extraEnv) {
    CacheMaterial material;
    bool complete=false;
    try{
        const auto tool=which(cwd,args.at(0),extraEnv);const auto id=executable_id(tool);
        if(id.empty())material.fail("compiler executable identity unavailable");
        else {
            material.inputs["tool"]={{"path",path_text(tool)},{"sha256",sha256_file(tool)},
                {"identity",id}};
        }
        // Generator inventory and canonical selected parameter set contribute
        // independently of runtime/testcase settings or workbench draft.
        const auto root=fs::weakly_canonical(cwd/"..");
        const auto state=root/".ut-state.json";
        material.inputs["generator"]={{"state_sha256",fs::is_regular_file(state)?J(sha256_file(state)):J(nullptr)},
            {"builtin_template_sha256",builtin_template_identity()}};
        if(fs::exists(cwd/"GNUmakefile")
#ifndef _WIN32
           ||fs::exists(cwd/"makefile")
#endif
           ) material.fail("alternate Makefile precedence cannot prove native recipe");
        if(fs::is_regular_file(state)){
            auto doc=J::parse(read(state));
            auto files=doc.value("files",J::object());
            material.managedScenarioDigest=files.value("tb/env/dut_scenario.svh",string{});
        }
        material.inputs["parameters"]={{"project",nullptr},{"active_id",nullptr},{"active_values",J::object()},{"compile_identity",nullptr}};
        if(fs::is_regular_file(root/ir::filename)){
            auto doc=ir::load(root);
            auto& p=material.inputs["parameters"];p["project"]=doc.at("project_id");
            const auto& dut=doc.at("dut");
            if(dut.contains("parameter_set_id")){
                p["active_id"]=dut.at("parameter_set_id");bool found=false;
                for(const auto& row:doc.at("parameter_sets"))if(row.at("id")==p["active_id"]){p["active_values"]=row.at("values");found=true;}
                if(!found)material.fail("active parameter declaration missing");
            }
            if(dut.contains("compile_identity"))p["compile_identity"]=ir::compile_fingerprint(doc);
        }
        const auto evidence=fingerprint_inputs(cwd,args,extraEnv,"svut-e02-inputs-v1",false,nullptr,&material);
        if(evidence.empty()&&material.problems.empty())material.fail("dependency or option unproven at "+material.phase);
        complete=!evidence.empty()&&!id.empty()&&material.problems.empty();
        if(!evidence.empty())material.inputs["expanded_graph_sha256"]=evidence;
    }catch(const std::exception& e){material.fail(e.what());}
    if(material.inputs.dump().size()>4*1024*1024){
        material.inputs=J{{"unavailable","input graph exceeds bounded full evidence budget (4 MiB)"}};
        material.fail("dependency manifest exceeds bounded serialization budget");complete=false;
    }
    auto result=J{{"schema","svut.cache.inputs.v1"},{"inputs",material.inputs},{"unproven",material.problems},{"complete",complete},{"key",""}};
    if(complete)result["key"]=sha256(J{{"schema","svut.cache.inputs.v1"},{"inputs",material.inputs}}.dump());
    return result;
}

SourceMaterial source_material(const fs::path& cwd,const Args& args,const EnvMap& env) {
    SourceMaterial material;
    material.complete=!fingerprint_inputs(cwd,args,env,"svut-u04-source-material-v1",false,&material).empty();
    return material;
}
fs::path resolve_tool(const fs::path& cwd,const string& command,const EnvMap& env) {
    return which(cwd,command,env);
}

string scenario_build_key(const fs::path& cwd, const Args& args) try {
    const auto tool=executable_id(which(cwd,args.at(0)));
    return tool.empty()?string{}:fingerprint_inputs(cwd,args,{},sha256("svut-s13-formal-build-v1\n"+tool),true);
} catch (const std::exception&) { return {}; }

string source_fingerprint(const fs::path& cwd, const Args& args) {
    return fingerprint_inputs(cwd,args,{},"svut-source-fingerprint-v1");
}

string reproduction_fingerprint(const fs::path& cwd,const Args& args)try {
    const auto tool=executable_id(which(cwd,args.at(0),{}));
    return tool.empty()?string{}:fingerprint_inputs(cwd,args,{},sha256(tool));
}catch(const std::exception&){return {};}

string fingerprint(const fs::path& cwd, const Args& args) {
    return fingerprint(cwd,args,{});
}

string fingerprint(const fs::path& cwd, const Args& args, const EnvMap& extraEnv) try {
    return cache_inputs(cwd,args,extraEnv).at("key").get<string>();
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
    if (key.empty() || binaryId.empty() || !compile_lock_available(cwd)) return false;
    const auto saved=read_stamp_file(cwd/".uvs-key");
    if (saved.empty()) return false;
    const auto version=saved.size()==128?stamp_revision(cwd/"uvsim"):string{};
    if (!version.empty() && saved.substr(64)==sha256(key+saved.substr(0,64)+version)) return true;
    return saved.substr(0,64)==sha256(key+binaryId);
}

bool write_stamp(const fs::path& cwd, const string& key, const string& binaryId) {
    if (key.empty() || binaryId.empty() || !compile_lock_available(cwd)) return false;
    const auto digest=sha256(key+binaryId);
    const auto current=stamp_revision(cwd/"uvsim");
    return cache_atomic_write(cwd/".uvs-key",digest+(current.empty()?string{}:sha256(key+digest+current)));
}
} // namespace svut::sim
