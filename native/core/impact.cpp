#include "core/impact.hpp"
#include "core/declarations.hpp"
#include "core/workbench/detail.hpp"

#include <charconv>
#include <iostream>
#include <map>
#include <optional>
#include <tuple>

namespace svut {
namespace {
using namespace wb;
using Number = std::optional<int64_t>;
using Values = std::map<string,int64_t,std::less<>>;
using Items = std::map<string,J,std::less<>>;
constexpr int64_t limit = 2147483647;
constexpr auto sva = "tb/sva/dut_sva.sv";
constexpr auto rm = "tb/env/dut_rm.sv";

bool identifier(V s) {
    return !s.empty() && sv::alpha(s.front()) && std::all_of(s.begin(),s.end(),sv::id_char);
}

// Only evaluate small decimal arithmetic. Each operand fits 31 magnitude bits,
// so even an intermediate multiply fits int64_t.
struct Expression {
    const Code& c;
    const Values& values;
    size_t i;
    Number parse(int precedence = 0, int depth = 0) {
        if (depth > 64) return {};
        V t = c[i++];
        int64_t v = 0;
        if (t == "(" || t == "-" || t == "+") {
            auto n = parse(t == "(" ? 0 : 3, depth+1);
            if (!n || (t == "(" && c[i++] != ")")) return {};
            v = t == "-" ? -*n : *n;
        } else if (auto it = values.find(t); it != values.end()) v = it->second;
        else if (!digits(t) || std::from_chars(t.data(), t.data()+t.size(), v).ec != std::errc{} || v > limit)
            return {};
        for (;;) {
            auto op = c[i];
            int p = op == "*" ? 2 : op == "+" || op == "-" ? 1 : 0;
            if (p <= precedence) return v;
            ++i;
            auto rhs = parse(p,depth+1);
            if (!rhs) return {};
            v = op == "*" ? v * *rhs : op == "+" ? v + *rhs : v - *rhs;
            if (v < -limit || v > limit) return {};
        }
    }
};

Number width(const PortInfo& port, const Values& values) {
    static const Values bits{{"",1},{"logic",1},{"bit",1},{"reg",1},{"wire",1},
        {"byte",8},{"shortint",16},{"int",32},{"integer",32},{"longint",64},{"time",64}};
    auto type = bits.find(port.data_type);
    if (type == bits.end()) return {};
    int64_t w = type->second;
    Code c(port.packed_dim);
    Expression e{c,values,0};
    while (e.i < c.size()) {
        if (c[e.i++] != "[") return {};
        auto a = e.parse();
        if (!a || c[e.i++] != ":") return {};
        auto b = e.parse();
        if (!b || c[e.i++] != "]") return {};
        auto n = std::abs(*a-*b)+1;
        if (w > limit/n) return {};
        w *= n;
    }
    return w;
}

string required(ProjectTree& tree, const string& path) {
    auto data = tree.text(path);
    if (!data || data->find('\0') != string::npos) fail("Missing or invalid file: "+path);
    return std::move(*data);
}

struct Snapshot {
    string module;
    Items ports, params;
    Names controls;
    explicit Snapshot(ProjectTree& tree) : Snapshot(document(required(tree,state_file))) {}
    explicit Snapshot(J state) {
        const auto& d = state.at("dut");
        module = d.at("module").get<string>();
        if (module.empty() || !d.at("params").is_array() || !d.at("ports").is_array()
            || !state.at("ports").is_object() || state.at("ports").size()!=d.at("ports").size())
            fail("Invalid DUT snapshot");
        for (string key : {"clk","rst"})
            if (d.value("has_"+key+"_port",false)) controls.insert(d.at(key+"_name").get<string>());
        Values values;
        for (const auto& row : d.at("params")) {
            DutInfo info;
            auto text = row.at("text").get<string>();
            sv::parse_declarations(info,{},true,text,{},{});
            if (info.params.size()!=1) fail("Bad parameter declaration: "+text);
            const auto& p = info.params.front();
            if (!identifier(p.name) || row.at("name")!=p.name || row.at("kind")!=p.param_kind || params.contains(p.name))
                fail("Invalid or duplicate parameter: "+text);
            Code c(p.default_val);
            Expression e{c,values,0};
            auto n = e.parse();
            if (n && e.i==c.size() && (p.data_type.empty() || p.data_type=="int" || p.data_type=="integer" ||
                (p.data_type=="int unsigned" && *n>=0)))
                values.emplace(p.name,*n);
            params[p.name]={{"kind",p.param_kind},{"type",p.data_type},{"default",p.default_val}};
        }
        for (const auto& row : d.at("ports")) {
            DutInfo info;
            auto text = row.at("text").get<string>();
            sv::parse_declarations(info,{},true,{},text,{});
            if (info.ports.size()!=1) fail("Bad port declaration: "+text);
            const auto& p = info.ports.front();
            if (!identifier(p.name) || row.at("name")!=p.name || row.at("direction")!=p.direction ||
                ports.contains(p.name) || params.contains(p.name) || !state.at("ports").contains(p.name))
                fail("Invalid or duplicate port: "+text);
            const string expected=p.direction+" "+p.sv_var_type()+p.unpacked_dim;
            const Code canonical(expected), saved(state.at("ports").at(p.name).get_ref<const string&>());
            if (canonical.size()!=saved.size()) fail("Conflicting port summary: "+p.name);
            for (size_t i=0;i<canonical.size();++i)
                if (canonical[i]!=saved[i]) fail("Conflicting port summary: "+p.name);
            auto w = width(p,values);
            ports[p.name]={{"type",p.data_type},{"signed",p.is_signed},{"direction",p.direction},
                           {"packed",p.packed_dim},{"unpacked",p.unpacked_dim},{"width",w ? J(*w) : J(nullptr)}};
        }
    }
};

bool depends(const J& item, const Names& names) {
    for (auto key : {"type","packed","unpacked","default"}) if (item.contains(key)) {
        Code c(item.at(key).get_ref<const string&>());
        for (size_t i=0;i<c.size();++i)
            if (names.contains(c[i]) && c[i-1]!="." && c[i-1]!="'") return true;
    }
    return false;
}

J differences(const Snapshot& old, const Snapshot& now) {
    Names changed;
    J changes = J::array();
    for (bool param : {true,false}) {
        const auto& a = param ? old.params : old.ports;
        const auto& b = param ? now.params : now.ports;
        Names keys;
        for (auto& [name,_] : a) keys.insert(name);
        for (auto& [name,_] : b) keys.insert(name);
        if (param) {
            for (auto& k : keys)
                if (!a.contains(k) || !b.contains(k) || a.at(k)!=b.at(k)) changed.insert(k);
            size_t last;
            do {
                last = changed.size();
                for (auto& k : keys)
                    if (!changed.contains(k) && depends(b.at(k),changed)) changed.insert(k);
            } while (last!=changed.size());
        }
        for (auto& k : keys) {
            J before = a.contains(k) ? a.at(k) : J(nullptr);
            J after = b.contains(k) ? b.at(k) : J(nullptr);
            J why = J::array();
            if (!before.is_null() && !after.is_null()) {
                for (auto& [key,value] : before.items())
                    if (value!=after.at(key)) why.push_back(key);
                if (depends(before,changed) || depends(after,changed)) why.push_back("parameter_dependency");
                if (why.empty()) continue;
            }
            changes.push_back({{"kind",param?"parameter":"port"},{"name",k},
                {"change",before.is_null()?"added":after.is_null()?"removed":"modified"},
                {"old",before},{"new",after},{"reasons",why},{"references",J::array()}});
        }
    }
    return changes;
}

enum class Binding { local, txn, expected, vif };
using Scope = std::map<string,Binding,std::less<>>;

struct Index {
    J& changes;
    string side;
    std::map<string,size_t,std::less<>> parameters, ports;
    Index(J& diff, string version) : changes(diff), side(version) {
        for (size_t i=0;i<diff.size();++i) {
            auto& item=diff[i];
            auto name=item.at("name").get<string>();
            auto& decl=item.at(side);
            if (item["kind"]=="parameter") {
                if (!decl.is_null()) parameters[name]=i;
                continue;
            }
            // Keep explicit stale transaction references after a removal.
            if (decl.is_null() && side=="old") continue;
            ports[name]=i;
            auto& dir=(decl.is_null()?item.at("old"):decl).at("direction");
            if (dir!="input") ports.try_emplace("check_"+name,i);
            if (dir=="inout") {
                ports.try_emplace(name+"_drv",i);
                ports.try_emplace(name+"_oe",i);
            }
        }
    }
};

struct Source {
    Index& index;
    string path;
    Code c;
    vector<size_t> starts{0};
    size_t method=0;
    Source(Index& idx, const string& file, V raw) : index(idx), path(file), c(raw) {
        for (size_t i=0;i<raw.size();++i) if (raw[i]=='\n') starts.push_back(i+1);
    }

    void record(size_t id, size_t i, V category, Binding receiver, V object={}) {
        auto& item=index.changes[id];
        size_t pos=c.start(i);
        size_t line=std::upper_bound(starts.begin(),starts.end(),pos)-starts.begin();
        size_t j=i+1;
        while (c[j]=="[") j=c.close(j)+1;
        string role="read";
        if (c[j]=="=") {
            role="write";
            if (category=="rm" && receiver==Binding::expected) {
                auto name=item.at("name").get<string>();
                if (c[i]==name) role="expected_value";
                if (c[i]=="check_"+name) {
                    auto end=c.find(";",j+1);
                    string rhs;
                    for (auto k=j+1;k<end;++k) rhs+=c[k];
                    if (rhs=="1" || rhs=="'1" || rhs=="1'b1" || rhs=="1'B1") role="check_enable";
                }
            }
        }
        J ref={{"side",index.side},{"category",category},{"file",path},
            {"line",line},{"column",pos-starts[line-1]+1},{"symbol",string(c[i])},{"role",role}};
        if (receiver==Binding::expected) {
            ref["receiver"]=string(object);
            ref["method_line"]=std::upper_bound(starts.begin(),starts.end(),c.start(method))-starts.begin();
            ref["method_offset"]=c.start(method);
        }
        item["references"].push_back(std::move(ref));
    }

    // Parse formal arguments and simple local declarations. Ignore dimensions
    // and default expressions when selecting a declared name.
    void declarations(size_t a,size_t b,Scope& scope,bool formal) const {
        Binding binding=Binding::local;
        for (auto [first,last] : c.split(a,b)) {
            bool writable=false,constant=false;
            V name;
            int ids=0;
            for (size_t k=first;k<last && c[k]!="=";++k) {
                if (c[k]=="[" || c[k]=="(" || c[k]=="{") { k=c.close(k); continue; }
                if (!identifier(c[k])) continue;
                name=c[k];
                if (++ids==2) binding=Binding::local;
                if (name=="const") constant=true;
                if (name=="ref" || name=="output" || name=="inout") writable=true;
            }
            if (name.empty()) continue;
            if (ids>=2) {
                for (size_t k=first;k<last && c[k]!="=";++k) {
                    if (c[k]=="dut_txn") binding=formal && writable && !constant ? Binding::expected : Binding::txn;
                    if (c[k]=="dut_vif_t") binding=Binding::vif;
                }
            }
            scope[string(name)]=binding;
        }
    }

    bool declaration_start(size_t i) const {
        static const Names types{"bit","logic","int","integer","byte","shortint","longint","reg","string",
            "real","time","var","localparam","parameter","automatic","const","dut_txn","dut_vif_t"};
        return types.contains(c[i]) || (c[i].ends_with("_t") && identifier(c[i+1]));
    }

    void body(size_t a,size_t b,V category,Scope scope={}) {
        vector<Scope> scopes;
        std::map<size_t,std::pair<Binding,V>> members;
        std::map<string,size_t,std::less<>> loops;
        for (size_t i=a;i<b;++i) {
            V t=c[i];
            if (t=="begin") { scopes.push_back(scope); continue; }
            if (t=="end" && !scopes.empty()) { scope=std::move(scopes.back()); scopes.pop_back(); continue; }
            if (t=="foreach" && c[i+1]=="(") {
                auto end=c.close(i+1);
                size_t stop=c[end+1]=="{" ? c.close(end+1) : c.find(";",end+1);
                for (size_t k=end;k>i+1 && c[k]!="[";--k)
                    if (identifier(c[k])) loops[string(c[k])]=stop;
            }
            if (!identifier(t) || c[i-1]=="'" || c[i-1]=="\x60") continue;
            if ((i==a || c[i-1]==";" || c[i-1]=="begin" || c[i-1]=="end" || c[i-1]=="(")
                 && declaration_start(i)) {
                auto end=c.find(";",i);
                if (end<b && c[i+1]!="(") declarations(i,end,scope,false);
            }
            if (auto m=members.find(i); m!=members.end()) {
                if (auto p=index.ports.find(t);p!=index.ports.end()) record(p->second,i,category,m->second.first,m->second.second);
                continue;
            }
            bool self=c[i-1]=="." && c[i-2]=="this";
            if (c[i-1]=="." && !self) continue;
            bool package=c[i-1]=="::" && c[i-2]=="dut_pkg";
            if (c[i-1]=="::" && !package) continue;
            if (!self && !package) {
                if (auto l=loops.find(t);l!=loops.end() && l->second>=i) continue;
                if (auto local=scope.find(t);local!=scope.end()) {
                    if (local->second!=Binding::local) {
                        size_t j=i+1;
                        while (c[j]=="[") j=c.close(j)+1;
                        if (local->second==Binding::vif && (c.at(j,{".","mon_cb"}) || c.at(j,{".","drv_cb"}))) j+=2;
                        if (c[j]==".") members[j+1]={local->second,t};
                    }
                    continue;
                }
            }
            if (c[i+1]=="::" || c[i+1]=="(" || c[i+1]==".") continue;
            if (auto p=index.parameters.find(t);p!=index.parameters.end() && !self)
                record(p->second,i,category,Binding::local);
            if (!package && (category=="constraint" || category=="assertion"))
                if (auto p=index.ports.find(t);p!=index.ports.end()) record(p->second,i,category,Binding::local);
        }
    }

    void scan() {
        V cls,base;
        vector<Scope> blocks(1);
        for (size_t i=0;i<c.size();++i) {
            if (path==sva) {
                if (c[i]=="begin" || c[i]=="function" || c[i]=="task") {
                    Scope nested=blocks.back();
                    if (c[i]!="begin") {
                        auto open=c.find("(",i);
                        if (open<c.find(";",i)) declarations(open+1,c.close(open),nested,true);
                    }
                    blocks.push_back(std::move(nested));
                } else if ((c[i]=="end" || c[i]=="endfunction" || c[i]=="endtask") && blocks.size()>1)
                    blocks.pop_back();
                else if (blocks.size()>1 && declaration_start(i) &&
                         (c[i-1]=="begin" || c[i-1]==";" || c[i-2]==":"))
                    declarations(i,c.find(";",i),blocks.back(),false);
            }
            if (c[i]=="class" && c[i-1]!="typedef") {
                cls=c[i+1]; base={};
                auto end=c.find(";",i);
                for (auto k=i+2;k<end;++k) if (c[k]=="extends") base=c[k+1];
            }
            if (c[i]=="endclass") cls=base=V{};
            if (c[i]=="constraint" && c[i+2]=="{" && (cls=="dut_txn" || base=="dut_txn" || path==txn)) {
                auto end=c.close(i+2);
                body(i+3,end,"constraint");
                i=end;
            } else if ((c[i]=="function" || c[i]=="task") && (path==rm || path==proto ||
                        builtins.contains(base) || base=="dut_protocol")) {
                if (c[i-1]=="extern" || c[i-2]=="extern" || c[i-2]=="pure") continue;
                auto semi=c.find(";",i);
                auto end=c.find(c[i]=="task"?"endtask":"endfunction",semi);
                if (end==c.size()) fail("Unterminated method: "+path);
                method=i;
                auto open=c.find("(",i);
                Scope s;
                if (open<semi) declarations(open+1,c.close(open),s,true);
                if (open>=semi || c[open-1]!="init_exp_from_in")
                    body(semi+1,end,path==proto || base=="dut_protocol"?"instruction":"rm",s);
                i=end;
            } else if (path==sva && (c[i]=="property" || c[i]=="sequence") && identifier(c[i+1])) {
                size_t semi=c.find(";",i);
                size_t end=c.find(c[i]=="property"?"endproperty":"endsequence",semi);
                if (end==c.size()) fail("Unterminated assertion: "+path);
                Scope s=blocks.back();
                if (c[i+2]=="(") declarations(i+3,c.close(i+2),s,true);
                body(semi+1,end,"assertion",s);
                i=end;
            } else if (path==sva && (c[i]=="assert" || c[i]=="assume" || c[i]=="cover")) {
                size_t open=i+1;
                if (c[open]=="property" || c[open]=="sequence") ++open;
                if (c[open]=="(") {
                    auto end=c.close(open);
                    body(open+1,end,"assertion",blocks.back());
                    i=end;
                }
            }
        }
    }
};

void collect(ProjectTree& tree, J& diff, const string& side) {
    Index index(diff,side);
    auto& sources=tree.track_sources();
    Names files(sources.begin(),sources.end());
    files.insert({txn,rm,proto,sva});
    for (auto& file : files) {
        auto text=required(tree,file);
        Source(index,file,text).scan();
    }
}

J missing(const J& diff,const Snapshot& now) {
    J out=J::array();
    for (auto& item : diff) {
        if (item["kind"]!="port" || item["new"].is_null()) continue;
        string name=item["name"];
        if (now.controls.contains(name)) continue;
        bool used=false;
        std::map<std::tuple<string,size_t,string>,Names> roles;
        for (auto& r : item["references"]) if (r["side"]=="new") {
            if (r["category"]!="assertion") used=true;
            if (r.contains("receiver"))
                roles[{r["file"].get<string>(),r["method_offset"].get<size_t>(),r["receiver"].get<string>()}]
                    .insert(r["role"].get<string>());
        }
        J gaps=J::array();
        if (item["new"]["direction"]=="input") {
            if (!used) gaps.push_back("input_reference");
        } else {
            bool value=false,enable=false,paired=false;
            for (auto& [_,rs] : roles) {
                value |= rs.contains("expected_value");
                enable |= rs.contains("check_enable");
                paired |= rs.contains("expected_value") && rs.contains("check_enable");
            }
            if (!value) gaps.push_back("expected_value");
            if (!enable) gaps.push_back("check_enable");
            if (value && enable && !paired) gaps.push_back("same_rm");
        }
        if (!gaps.empty()) out.push_back({{"name",name},{"missing",gaps}});
    }
    return out;
}
J rename_candidates(const J& changes) {
    std::vector<const J*> removed, added;
    for (const auto& item : changes) {
        if (item.value("kind", "") != "port") continue;
        const auto ch = item.value("change", "");
        if (ch == "removed") removed.push_back(&item);
        else if (ch == "added") added.push_back(&item);
    }
    J candidates = J::array();
    for (const auto* r : removed) {
        const auto& ro = r->at("old");
        for (const auto* a : added) {
            const auto& an = a->at("new");
            if (ro.value("direction", "") != an.value("direction", "")) continue;
            const bool same_width = ro.value("width", J(nullptr)) == an.value("width", J(nullptr));
            const bool same_type = ro.value("type", "") == an.value("type", "");
            if (same_width || same_type) {
                candidates.push_back({
                    {"old_name", r->at("name")},
                    {"new_name", a->at("name")},
                    {"direction", ro.value("direction", "")},
                    {"old_width", ro.value("width", J(nullptr))},
                    {"new_width", an.value("width", J(nullptr))},
                    {"requires_manual_confirmation", true},
                    {"auto_replace", false}
                });
            }
        }
    }
    return candidates;
}

void collect_table_references(ProjectTree& tree, J& diff) {
    const auto table_raw = tree.bytes("svut.table.json");
    if (!table_raw) return;
    std::istringstream in(*table_raw);
    std::string line;
    size_t line_no = 0;
    while (std::getline(in, line)) {
        ++line_no;
        for (auto& item : diff) {
            if (item.value("kind", "") != "port") continue;
            const auto name = item.at("name").get<std::string>();
            const auto quoted = "\"" + name + "\"";
            auto pos = line.find(quoted);
            if (pos != std::string::npos) {
                item["references"].push_back({
                    {"side", "old"},
                    {"file", "svut.table.json"},
                    {"line", line_no},
                    {"column", pos + 2},
                    {"symbol", name},
                    {"category", "table_check"},
                    {"role", "binding"}
                });
            }
        }
    }
}
} // namespace

nlohmann::json impact_current(const std::filesystem::path& root,const DutInfo& observed) {
    ProjectTree tree(root);
    const auto original=document(required(tree,state_file));
    const auto prospective=document(state_json(observed,"",{}));
    Snapshot before(original),after(prospective);
    auto changes=differences(before,after);
    bool interfaceChanged=before.module!=after.module || before.controls!=after.controls ||
            original.at("dut").at("ports")!=prospective.at("dut").at("ports") ||
            original.at("dut").at("params")!=prospective.at("dut").at("params") ||
            original.at("dut").at("clk_name")!=prospective.at("dut").at("clk_name") ||
            original.at("dut").at("rst_name")!=prospective.at("dut").at("rst_name") ||
            !changes.empty();
    // Index the existing configuration exactly as it stands, not a
    // fabricated copy of an updated project. A removed or narrowed port can
    // still be referenced in a user RM, constraint, instruction or assertion.
    if(!changes.empty()) {
        collect(tree,changes,"old");
        collect(tree,changes,"new");
        collect_table_references(tree,changes);
    }
    auto gaps=missing(changes,after);
    auto renames=rename_candidates(changes);
    tree.verify();
    return J{{"schema","svut.impact.v1"},{"scope","current_project_read_only"},
             {"old_module",before.module},{"new_module",after.module},
             {"interface_changed",interfaceChanged},{"changes",std::move(changes)},
             {"rename_candidates",std::move(renames)},{"unconfigured",std::move(gaps)}};
}
int impact_cli(const std::vector<std::string>& args) {
    if (args.size()!=3 || args.front()!="impact") {
        std::cout << J{{"error","usage: svut impact OLD NEW"}}.dump() << '\n';
        return 2;
    }
    try {
        ProjectTree a(sv::path_from_utf8(args[1])), b(sv::path_from_utf8(args[2]));
        Snapshot before(a),after(b);
        auto diff=differences(before,after);
        collect(a,diff,"old");
        collect(b,diff,"new");
        auto gaps=missing(diff,after);
        a.verify();
        b.verify();
        J result={{"schema","svut.impact.v1"},{"old_module",before.module},{"new_module",after.module},
                  {"changes",std::move(diff)},{"unconfigured",std::move(gaps)}};
        std::cout << result.dump() << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cout << J{{"error",e.what()}}.dump(-1,' ',false,J::error_handler_t::replace) << '\n';
        return 1;
    }
}
} // namespace svut
