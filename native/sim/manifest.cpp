#include "sim/sim.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "third_party/json.hpp"
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

namespace svut::sim {
namespace {
using Json=nlohmann::json;

void require(bool ok,const string& why) {
    if (!ok) throw std::runtime_error(why);
}

Json load(const fs::path& path) {
    require(fs::is_regular_file(path) && fs::file_size(path)<=16*1024*1024,"missing or oversized JSON");
    std::ifstream in(path);
    require(bool(in),"cannot open JSON");
    std::vector<std::set<string>> keys;
    auto j=Json::parse(in,[&](int depth,Json::parse_event_t event,Json& value){
        require(depth<32,"JSON nesting limit");
        if (event==Json::parse_event_t::object_start) keys.emplace_back();
        if (event==Json::parse_event_t::object_end) keys.pop_back();
        if (event==Json::parse_event_t::key) require(keys.back().insert(value.get<string>()).second,"duplicate key");
        return true;
    });
    require(j.is_object(),"expected JSON object");
    return j;
}

bool literal(const string& s) {
    return !s.empty() && s.size()<=256 && s.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789.:=+@,-' ")==s.npos;
}

void validate(const Json& spec) {
    require(spec.size()==10,"expected exactly ten run properties");
    for (auto k:{"seed","transactions"}) {
        auto& v=spec.at(k);
        require(v.is_number_unsigned() && v<=UINT32_MAX,"invalid unsigned count");
    }
    require(spec.at("transactions")!=0,"empty transaction budget");
    for (auto k:{"case","tool","top"}) require(literal(spec.at(k).get<string>()),"invalid identifier or tool");
    for (auto k:{"parameters","defines"}) {
        auto& m=spec.at(k);
        require(m.is_object(),"expected name-value object");
        for (auto& [name,value]:m.items())
            require(literal(name)&&literal(value.get<string>()),"invalid parameter or define");
    }
    for (auto k:{"args","files","filelists"}) {
        auto& v=spec.at(k);
        require(v.is_array() && v.size()<=10000,"expected bounded array");
        for (auto& token:v) require(token.is_string(),"expected string");
    }
    for (auto& arg:spec.at("args")) require(literal(arg.get<string>()),"unsupported argument");
    require(!spec.at("files").empty() || !spec.at("filelists").empty(),"no declared inputs");
}

// Never expand shell expressions or use paths read from the previous manifest.
struct Snapshot {
    fs::path root;
    std::set<string> active;
    Json files=Json::object(), order=Json::array();
    size_t lines=0;
    explicit Snapshot(const fs::path& dir):root(fs::canonical(dir)) {
        require(fs::is_directory(root),"not a directory");
    }
    string relative(const fs::path& base,const string& s) const {
        auto path=sv::path_from_utf8(s);
        require(!s.empty() && s.find_first_of("$\r\n\t\x60")==string::npos && s.find('\0')==string::npos
                && !path.has_root_path(),"expected literal relative path");
        auto dir=root;
        for (auto& part:(base/path)) {
            if (part=="." || part.empty()) continue;
            if (part=="..") {
                require(dir!=root,"outside root");
                dir=dir.parent_path();
            } else {
                dir/=part;
                require(!fs::is_symlink(dir),"symlink in source path");
            }
        }
        auto u=dir.lexically_relative(root).generic_u8string();
        return {u.begin(),u.end()};
    }
    void add(const string& name) {
        auto p=root/sv::path_from_utf8(name);
        require(fs::is_regular_file(p),"missing source "+name);
        if (!files.contains(name)) {
            require(files.size()<10000,"too many dependencies");
            files[name]=sha256_file(p);
        }
    }
    void list(const string& name,bool local) {
        require(active.size()<32 && active.insert(name).second,"filelist cycle or depth limit "+name);
        add(name);
        auto path=sv::path_from_utf8(name);
        auto base=local?path.parent_path():fs::path{};
        require(fs::file_size(root/path)<=1024*1024,"oversized filelist");
        std::ifstream in(root/path);
        require(bool(in),"cannot open filelist");
        size_t n=0;
        for (string line;std::getline(in,line);) {
            ++n;
            try {
                require(++lines<=50000 && line.size()<=8192,"filelist limit");
                auto tokens=filelist_line(line);
                for (size_t i=0;i<tokens.size();++i) {
                    auto& token=tokens[i];
                    auto value=[&] {
                        require(++i<tokens.size(),"missing argument for "+token);
                        return tokens[i];
                    };
                    auto emit=[&](const string& k,const string& text) {
                        require(order.size()<50000,"too many entries");
                        order.push_back({{"list",name},{"line",n},{"kind",k},{"value",text}});
                    };
                    if (token=="-f" || token=="-F" || token=="-filelist") {
                        auto child=relative(base,value());
                        emit("filelist",child);
                        list(child,token=="-F");
                    } else if (token.starts_with("+incdir+") || token=="-I") {
                        auto dir=relative(base,token=="-I"?value():token.substr(8));
                        require(fs::is_directory(root/sv::path_from_utf8(dir)),"missing include directory");
                        emit("include",dir);
                    } else if (token.starts_with("+define+") || token=="-D") {
                        auto def=token=="-D"?value():token.substr(8);
                        require(literal(def),"unsupported define");
                        emit("define",def);
                    } else {
                        require(!token.starts_with("-")&&!token.starts_with("+"),"unsupported option "+token);
                        auto file=relative(base,token);
                        add(file);
                        emit("source",file);
                    }
                }
            } catch (const std::exception& e) {
                throw std::runtime_error(name+":"+std::to_string(n)+": "+e.what());
            }
        }
        require(in.eof()&&!in.bad(),"filelist read error");
        active.erase(name);
    }
    Json build(const Json& spec) {
        validate(spec);
        for (auto& item:spec.at("filelists")) list(relative({},item.get<string>()),false);
        for (auto& item:spec.at("files")) add(relative({},item.get<string>()));
        // Also track unlisted headers and additions in the declared source tree.
        for (const auto& e:fs::recursive_directory_iterator(root)) {
            require(!e.is_symlink(),"symlink in source root");
            auto ext=e.path().extension();
            if (ext==".sv" || ext==".svh" || ext==".v" || ext==".vh" || ext==".f" ||
                ext==".memh" || e.path().filename()=="Makefile") {
                auto u=e.path().lexically_relative(root).generic_u8string();
                add(relative({},string(u.begin(),u.end())));
            }
        }
        Json result={{"schema","svut.manifest.v1"},{"run",spec},{"order",order},{"files",files}};
        require(result.dump().size()<=16*1024*1024,"manifest too large");
        return result;
    }
};
} // namespace

int manifest(const Args& args) {
    if (args.size()!=3 && !(args.size()==5 && args[3]=="--check"))
        throw std::invalid_argument("usage: svut manifest ROOT RUN.json [--check MANIFEST.json]");
    try {
        auto current=Snapshot(sv::path_from_utf8(args[1])).build(load(sv::path_from_utf8(args[2])));
        if (args.size()==3) {
            std::cout<<current.dump()<<'\n';
            return 0;
        }
        auto saved=load(sv::path_from_utf8(args[4]));
        auto diff=Json::diff(saved,current);
        for (auto& change:diff) change.erase("value");
        std::cout<<Json{{"match",diff.empty()},{"changes",diff}}.dump()<<'\n';
        return diff.empty()?0:1;
    } catch (const std::exception& e) {
        std::cout<<Json{{"match",false},{"error",e.what()}}.dump(-1,' ',false,Json::error_handler_t::replace)<<'\n';
        return 1;
    }
}
} // namespace svut::sim
