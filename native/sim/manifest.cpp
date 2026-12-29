#include "sim/sim.hpp"
#include "core/filelist.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "third_party/json.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace svut::sim {
namespace {
using Json=nlohmann::json;
constexpr std::size_t json_limit=16*1024*1024;

void require(bool ok,const string& why) {
    if (!ok) throw std::runtime_error(why);
}

string read_bounded(const fs::path& path,std::size_t limit,const string& label) {
    require(fs::is_regular_file(path),"missing "+label);
    const auto size=fs::file_size(path);
    require(size<=limit,"oversized "+label);
    std::ifstream in(path,std::ios::binary);
    string bytes(static_cast<std::size_t>(size),'\0');
    require(in.read(bytes.data(),static_cast<std::streamsize>(size)) &&
            in.peek()==std::char_traits<char>::eof() && !in.bad(),"cannot read stable "+label);
    return bytes;
}

Json load(const fs::path& path) {
    const auto bytes=read_bounded(path,json_limit,"JSON");
    // The JSON lexer can treat an embedded zero as EOF. Reject the entire
    // document rather than accepting a matching prefix with a hidden suffix.
    require(bytes.find('\0')==string::npos,"NUL in JSON");
    std::vector<std::set<string>> keys;
    auto j=Json::parse(bytes,[&](int depth,Json::parse_event_t event,Json& value){
        require(depth<32,"JSON nesting limit");
        // JSON diff compares numbers by value, including floats. Every numeric
        // property of both v1 documents is an unsigned integer.
        if (event==Json::parse_event_t::value && value.is_number())
            require(value.is_number_unsigned(),"expected unsigned JSON integer");
        if (event==Json::parse_event_t::object_start) keys.emplace_back();
        if (event==Json::parse_event_t::object_end) keys.pop_back();
        if (event==Json::parse_event_t::key) require(keys.back().insert(value.get<string>()).second,"duplicate key");
        return true;
    });
    require(j.is_object(),"expected JSON object");
    return j;
}

bool literal(const string& s) {
    return !sv::trim(s).empty() && s.size()<=256 && s.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789.:=+@,-' ")==s.npos;
}

bool identifier(std::string_view s) {
    return !s.empty() && s.size()<=256 && sv::alpha(s.front()) &&
           std::all_of(s.begin(),s.end(),sv::id_char);
}

bool seed_text(const string& s) {
    return !s.empty() && s.size()<=64 && s.find_first_not_of("0123456789")==string::npos;
}

bool id_token(const string& s) {
    return !s.empty() && s.size()<=256 && std::all_of(s.begin(),s.end(),[](unsigned char c){
        return c>=0x21 && c<=0x7e && c!='"' && c!='\\';
    });
}

void validate_run(const Json& spec,bool allowExtendedSeed) {
    require(spec.is_object() && spec.size()==10,"expected exactly ten run properties");
    const auto& seed=spec.at("seed");
    if (allowExtendedSeed) {
        if (seed.is_string()) require(seed_text(seed.get_ref<const string&>()),"invalid raw seed string");
        else require(seed.is_number_unsigned(),"invalid unsigned 64-bit seed");
    } else {
        require(seed.is_number_unsigned() && seed<=UINT32_MAX,"invalid unsigned count");
    }
    const auto& txns=spec.at("transactions");
    require(txns.is_number_unsigned() && txns<=UINT32_MAX && txns!=0,"invalid transaction budget");
    for (auto k:{"case","tool"}) require(literal(spec.at(k).get<string>()),"invalid case or tool");
    require(identifier(spec.at("top").get<string>()),"invalid top module");
    for (auto k:{"parameters","defines"}) {
        auto& m=spec.at(k);
        require(m.is_object(),"expected name-value object");
        for (auto& [name,value]:m.items())
            require(identifier(name)&&literal(value.get<string>()),"invalid parameter or define");
    }
    for (auto k:{"args","files","filelists"}) {
        auto& v=spec.at(k);
        require(v.is_array() && v.size()<=10000,"expected bounded array");
        for (auto& token:v) require(token.is_string(),"expected string");
    }
    for (auto& arg:spec.at("args")) require(literal(arg.get<string>()),"unsupported argument");
    require(!spec.at("files").empty() || !spec.at("filelists").empty(),"no declared inputs");
}

void validate_v2_envelope(const Json& env) {
    require(env.is_object() && env.size()==4 && env.at("schema")=="svut.manifest.v2","invalid v2 manifest input");
    validate_run(env.at("run"),true);
    const auto& id=env.at("identity");
    require(id.is_object() && id.size()==9,"expected nine Contract F identity fields");
    for (const auto* k:{"project","revision","build","run","task","parameter_set","model","rule_set"})
        require(id.at(k).is_string() && id_token(id.at(k).get_ref<const string&>()),string("invalid identity.")+k);
    const auto& parent=id.at("parent_run");
    require(parent.is_null() || (parent.is_string() && id_token(parent.get_ref<const string&>())),
            "invalid identity.parent_run");
    const auto& si=env.at("seed_identity");
    require(si.is_object() && si.size()==4,"expected four seed_identity fields");
    const auto& raw=si.at("raw");
    require(raw.is_string() && seed_text(raw.get_ref<const string&>()),"invalid seed_identity.raw");
    const auto& dom=si.at("domain");
    require(dom.is_string() && (dom=="scenario_64" || dom=="manifest_32" || dom=="backend"),"invalid seed_identity.domain");
    for (const auto* k:{"backend_requested","backend_observed"})
        require(si.at(k).is_string() && (si.at(k).get_ref<const string&>().empty() || id_token(si.at(k).get_ref<const string&>())),
                string("invalid seed_identity.")+k);
    // Ensure run.seed agrees with seed_identity.raw without silent truncation.
    const auto& runSeed=env.at("run").at("seed");
    if (runSeed.is_string()) require(runSeed.get_ref<const string&>()==raw.get_ref<const string&>(),"run.seed differs from seed_identity.raw");
    else require(std::to_string(runSeed.get<std::uint64_t>())==raw.get_ref<const string&>(),"numeric run.seed differs from seed_identity.raw");
}

// Validate the saved data without ever opening a path from it.
void validate_saved(const Json& saved) {
    require(saved.is_object() && saved.contains("schema") && saved.at("schema").is_string(),"invalid manifest schema");
    const auto schema=saved.at("schema").get<string>();
    if (schema=="svut.manifest.v1") {
        require(saved.size()==4,"invalid manifest schema");
        validate_run(saved.at("run"),false);
    } else if (schema=="svut.manifest.v2") {
        require(saved.size()==6,"invalid v2 manifest schema");
        validate_v2_envelope(Json{{"schema",schema},{"run",saved.at("run")},
            {"identity",saved.at("identity")},{"seed_identity",saved.at("seed_identity")}});
    } else {
        require(false,"invalid manifest schema");
    }
    const auto& files=saved.at("files");
    require(files.is_object() && !files.empty() && files.size()<=10000,"invalid file map");
    for (const auto& [name,digest]:files.items()) {
        const auto& hash=digest.get_ref<const string&>();
        require(!name.empty() && hash.size()==64 && hash.find_first_not_of("0123456789abcdef")==string::npos,
                "invalid file digest");
    }
    const auto& order=saved.at("order");
    require(order.is_array() && order.size()<=50000,"invalid compile order");
    for (const auto& entry:order) {
        const auto& kind=entry.at("kind");
        const auto& line=entry.at("line");
        require(entry.size()==4 && files.contains(entry.at("list").get<string>()) &&
                line.is_number_unsigned() && line!=0 && line<=50000 && entry.at("value").is_string() &&
                (kind=="filelist" || kind=="source" || kind=="include" || kind=="define"),
                "invalid filelist entry");
    }
}

// Never expand shell expressions or use paths read from the previous manifest.
struct Snapshot {
    fs::path root;
    std::set<string> active;
    Json files=Json::object(), order=Json::array();
    size_t lines=0, source_count=0, order_bytes=0;
    explicit Snapshot(const fs::path& dir):root(fs::canonical(dir)) {
        require(fs::is_directory(root),"not a directory");
    }
    string relative(const fs::path& base,const string& s) const {
        auto path=sv::path_from_utf8(s);
        require(!s.empty() && !path.has_root_path() && s.find_first_of("$\x60")==string::npos &&
                std::none_of(s.begin(),s.end(),[](unsigned char c){return c<32 || c==127;}),
                "expected literal relative path");
        auto dir=root;
        for (auto& part:(base/path)) {
            // A missing component or a regular file before /.. is not a directory.
            // Normalizing it away would make a non-compilable dependency look valid.
            require(dir==root || fs::is_directory(dir),"not a directory in "+s);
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
        auto path=sv::path_from_utf8(name);
        auto base=local?path.parent_path():fs::path{};
        auto bytes=read_bounded(root/path,1024*1024,"filelist "+name);
        // Digest and parse the same bytes, including comments and line endings.
        auto digest=sha256(bytes);
        if (files.contains(name)) require(files.at(name)==digest,"filelist changed during import "+name);
        else {
            require(files.size()<10000,"too many dependencies");
            files[name]=digest;
        }
        if (bytes.starts_with("\xef\xbb\xbf")) bytes.erase(0,3);
        std::istringstream in(std::move(bytes));
        size_t n=0;
        for (string line;std::getline(in,line);) {
            ++n;
            try {
                require(++lines<=50000 && line.size()<=8192,"filelist limit");
                sv::check_utf8(line,name);
                require(line.find('\0')==string::npos,"NUL in filelist");
                auto tokens=filelist_line(line);
                // The shared tokenizer omits empty quoted arguments. Do not
                // let the next option or source silently replace a missing value.
                if (line.find("\"\"")!=string::npos) {
                    auto probe=line;
                    for (size_t pos=0;(pos=probe.find("\"\"",pos))!=string::npos;pos+=3)
                        probe.insert(pos+1,1,'_');
                    require(filelist_line(probe).size()==tokens.size(),"empty filelist argument");
                }
                for (size_t i=0;i<tokens.size();++i) {
                    auto& token=tokens[i];
                    auto value=[&] {
                        require(++i<tokens.size(),"missing argument for "+token);
                        require(!tokens[i].starts_with('-') && !tokens[i].starts_with('+'),
                                "expected operand after "+token);
                        return tokens[i];
                    };
                    auto emit=[&](const string& k,const string& text) {
                        order_bytes+=name.size()+text.size();
                        require(order.size()<50000 && order_bytes<json_limit,"too many entries");
                        order.push_back({{"list",name},{"line",n},{"kind",k},{"value",text}});
                    };
                    auto include_dir=[&](const string& arg) {
                        auto dir=relative(base,arg);
                        require(fs::is_directory(root/sv::path_from_utf8(dir)),"missing include directory "+dir);
                        emit("include",dir);
                    };
                    auto define=[&](const string& arg) {
                        auto eq=arg.find('=');
                        require(identifier(arg.substr(0,eq)) && arg.size()<=256 &&
                                (eq==string::npos || eq+1==arg.size() || literal(arg.substr(eq+1))),
                                "unsupported define");
                        emit("define",arg);
                    };
                    auto parts=[&](auto consume) {
                        size_t pos=8; // +incdir+ or +define+
                        for (;;) {
                            const auto next=token.find('+',pos);
                            consume(token.substr(pos,next-pos));
                            if (next==string::npos) break;
                            pos=next+1;
                        }
                    };
                    if (token=="-f" || token=="-F" || token=="-filelist") {
                        auto child=relative(base,value());
                        emit("filelist",child);
                        list(child,token=="-F");
                    } else if (token.starts_with("+incdir+")) parts(include_dir);
                    else if (token.starts_with("+define+")) parts(define);
                    else if (token=="-I" || token=="-incdir") include_dir(value());
                    else if (token=="-D" || token=="-define") define(value());
                    else if (token.starts_with("-I")) include_dir(token.substr(2));
                    else if (token.starts_with("-D")) define(token.substr(2));
                    else {
                        require(!token.starts_with("-")&&!token.starts_with("+"),"unsupported option "+token);
                        auto file=relative(base,token);
                        add(file);
                        emit("source",file);
                        ++source_count;
                    }
                }
            } catch (const std::exception& e) {
                throw std::runtime_error(name+":"+std::to_string(n)+": "+e.what());
            }
        }
        require(in.eof()&&!in.bad(),"filelist read error");
        active.erase(name);
    }
    Json build(const Json& input) {
        const bool isV2=input.is_object() && input.contains("schema") && input.at("schema")=="svut.manifest.v2";
        const Json& spec=isV2 ? input.at("run") : input;
        if (isV2) validate_v2_envelope(input);
        else validate_run(spec,false);
        for (auto& item:spec.at("filelists")) list(relative({},item.get<string>()),false);
        for (auto& item:spec.at("files")) add(relative({},item.get<string>()));
        require(source_count || !spec.at("files").empty(),"no declared source files after expansion");
        // Also track unlisted headers and additions in the declared source tree.
        for (const auto& e:fs::recursive_directory_iterator(root)) {
            require(!e.is_symlink(),"symlink in source root");
            auto ext=sv::utf8(e.path().extension());
            for (char& c:ext) if (c>='A' && c<='Z') c=char(c-'A'+'a');
            if (ext==".sv" || ext==".svh" || ext==".v" || ext==".vh" || ext==".f" || ext==".inc" ||
                ext==".memh" || e.path().filename()=="Makefile") {
                auto u=e.path().lexically_relative(root).generic_u8string();
                add(relative({},string(u.begin(),u.end())));
            }
        }
        Json result=isV2
            ? Json{{"schema","svut.manifest.v2"},{"identity",input.at("identity")},
                   {"seed_identity",input.at("seed_identity")},{"run",spec},{"order",order},{"files",files}}
            : Json{{"schema","svut.manifest.v1"},{"run",spec},{"order",order},{"files",files}};
        require(result.dump().size()<json_limit,"manifest too large");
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
        validate_saved(saved);
        require(saved.at("schema")==current.at("schema"),"manifest schema version mismatch");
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
