#include "sim/sim.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <cstdlib>
#include <fstream>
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
string fingerprint_inputs(const fs::path& cwd, const Args& args, string data) try {
    if (args.empty()) return {};
    if (fs::exists(cwd/"Makefile")) data+=sha256_file(cwd/"Makefile");
    std::vector<fs::path> dirs{cwd}, queue;
    for (const auto& arg : args) { data+='\0'; data+=arg; }
    for (size_t i=1;i<args.size();++i) {
        if (args[i]=="-include") dirs.emplace_back(cwd/sv::path_from_utf8(args.at(++i)));
        else if (args[i]=="-filelist") {
            auto path=fs::canonical(cwd/sv::path_from_utf8(args.at(++i)));
            data+=sha256(sv::utf8(path));
            auto list=read(path);
            data+=sha256(list);
            std::istringstream lines(list);
            for (string raw;std::getline(lines,raw);) {
                auto line=sv::trim(raw);
                if (line.empty() || line.starts_with("//")) continue;
                if (line.find('$')!=line.npos) return {};
                if (line.starts_with("+define+")) continue;
                if (line.starts_with("+incdir+")) {
                    std::istringstream paths(string(line.substr(8)));
                    for (string path;std::getline(paths,path,'+');) dirs.push_back(cwd/sv::path_from_utf8(path));
                } else {
                    if (line.front()=='+' || line.front()=='-') return {};
                    if (line.size()>1 && line.front()=='"' && line.back()=='"') line=line.substr(1,line.size()-2);
                    queue.push_back(cwd/sv::path_from_utf8(line));
                }
            }
        } else if (args[i]=="-top" || args[i]=="-logfile" || args[i]=="-define" || args[i]=="-timescale" ||
                   args[i]=="-cov" || args[i]=="-covdir") {
            if (++i==args.size()) return {};
        } else if (args[i]!="-sv" && args[i]!="-ddb" && args[i]!="-usdbon") return {};
    }
    if (queue.empty()) return {};
    std::set<fs::path> seen;
    while (!queue.empty()) {
        auto file=fs::canonical(queue.back());
        queue.pop_back();
        if (!seen.insert(file).second) continue;
        auto bytes=read(file);
        data+=sha256(sv::utf8(file))+sha256(bytes);
        for (size_t pos=0;(pos=bytes.find("`include",pos))!=string::npos;) {
            const auto line=bytes.rfind('\n',pos);
            const auto prefix=sv::trim(std::string_view(bytes).substr(line+1,pos-(line+1)));
            if (prefix.starts_with("//")) { pos+=8; continue; }
            if (!prefix.empty()) return {};
            pos+=8;
            auto operand=sv::trim(std::string_view(bytes).substr(pos,bytes.find('\n',pos)-pos));
            auto end=operand.find('"',1);
            if (!operand.starts_with('"') || end==operand.npos) return {};
            auto name=sv::path_from_utf8(operand.substr(1,end-1));
            std::set<fs::path> found;
            dirs.push_back(file.parent_path());
            for (const auto& dir : dirs)
                if (fs::is_regular_file(dir/name)) found.insert(fs::canonical(dir/name));
            dirs.pop_back();
            if (found.size()!=1) return {};
            queue.push_back(*found.begin());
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
