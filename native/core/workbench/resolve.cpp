#include "core/workbench/detail.hpp"

namespace svut::wb {
namespace {
using Chain = vector<const Class*>;

struct CustomValue { string signal, value; const Class* owner; };
using Custom = vector<CustomValue>;
void assign(Custom& items, const CustomValue& item) {
    for (auto& v : items) if (v.signal==item.signal) { v=item; return; }
    items.push_back(item);
}
J sources(const Custom& items) {
    J out=J::object();
    for (const auto& v : items) out[v.signal]={{"class",v.owner->name},{"file",v.owner->file}};
    return out;
}

// Evaluate simple assignments at the actual super call. A later super call
// can replace a child value, but that order is not safe to rewrite.
J custom_values(const Chain& chain, const Signals& signals, J& meta) {
    struct Layer { const Class* owner; Custom actions; };
    vector<Layer> layers;
    bool complex=false;
    for (auto cl : chain) {
        const Code code(cl->body);
        auto m=method(code,"customize_txn");
        if (!m) continue;
        const auto arg=code[m->semi-2];
        if (!ident(arg) || code[m->semi-3]!="dut_txn") complex=true;
        bool parent=false;
        Custom actions;
        for (auto [a,b] : code.split(m->semi+1,m->last,";")) {
            if (a==b) continue;
            if (b==a+6 && code.at(a,{"super",".","customize_txn","(",arg,")"})) {
                if (!actions.empty()) complex=true;
                actions.push_back({{}, {}, nullptr});
                parent=true;
            } else if (b==a+6 && code.at(a,{"dut_protocol","::","apply_ctrl_defaults","(",arg,")"})) {
                if (!actions.empty()) complex=true;
            } else if (b>a+4 && code.at(a,{arg,"."}) && signals.inputs.contains(code[a+2]) && code[a+3]=="=") {
                actions.push_back({string(code[a+2]),code.clean(a+4,b),cl});
            } else complex=true;
        }
        layers.push_back({cl,std::move(actions)});
        if (!parent) break;
    }
    Custom values, inherited;
    bool has_parent=false;
    for (auto it=layers.rbegin(); it!=layers.rend(); ++it) {
        auto prior=std::move(values);
        values.clear();
        if (it->owner==chain.front()) inherited=prior;
        else has_parent=true;
        for (const auto& action : it->actions) {
            if (action.owner) assign(values,action);
            else for (const auto& v : prior) assign(values,v);
        }
    }
    if (!layers.empty() && layers.front().owner!=chain.front()) inherited=values;
    J custom=J::array(), inherited_values=J::object(), inherited_sigs=J::array();
    for (const auto& v : values) custom.push_back({{"sig",v.signal},{"val",v.value}});
    for (const auto& v : inherited) {
        inherited_sigs.push_back(v.signal);
        inherited_values[v.signal]=v.value;
    }
    meta["complex_custom"]=complex;
    meta["parent_has_custom"]=has_parent;
    meta["inherited_custom_sigs"]=inherited_sigs;
    meta["inherited_values"]=inherited_values;
    meta["custom_sources"]=sources(values);
    meta["parent_sources"]=sources(inherited);
    return custom;
}

struct Binding {
    string kind, type;
    int hint=-1;
    bool inherited=true, multi=false, many_kinds=false;
};

string variable(const Code& code, V name, int& hint) {
    static const Names skip{"return","new","function","virtual","input","output","if","else","ref","this","super","class"};
    for (size_t i=0; i<code.size(); ++i) {
        if (code[i]!=name || (code[i+1]!="=" && code[i+1]!=";" && code[i+1]!=",")) continue;
        size_t a=i;
        while (a && code[a-1]!=";" && code[a-1]!="endfunction") --a;
        while (code[a]=="protected" || code[a]=="static" || code[a]=="local" || code[a]=="rand" ||
               code[a]=="automatic") ++a;
        while (code[a+1]=="::") a+=2;
        if (a>=i || !ident(code[a]) || skip.contains(code[a])) continue;
        size_t after=a+1;
        if (code.at(after,{"#","("})) {
            const auto end=code.close(after+1);
            if (digits(code[after+2]) && hint<0) hint=std::stoi(string(code[after+2]));
            after=end+1;
        }
        if (after==i || (after<i && ident(code[after]) && code[i-1]==",")) return string(code[a]);
    }
    return {};
}

string factory(V name, const Chain& chain, int& hint) {
    for (auto cl : chain) {
        const Code code(cl->body);
        auto m=method(code,name);
        if (!m) continue;
        const auto ret=code.find("return",m->semi+1);
        if (ret<m->last && code.find("return",ret+1)>=m->last) {
            const auto pos=ret+(code.at(ret+1,{"this","."}) ? 3 : 1);
            if (code[pos+1]==";") {
                const auto var=variable(code,code[pos],hint);
                if (!var.empty()) return var;
            }
        }
        if (ident(code[m->name-1])) return string(code[m->name-1]);
    }
    return {};
}

void resolve_binding(Binding& binding, const Code& c, size_t call, const Chain& chain) {
    const auto args=c.split(call+4,c.close(call+3));
    if (args.empty()) return;
    if (args.size()>=2) {
        auto [a,b]=args[1];
        if (b==a+1 && ident(c[a])) {
            for (size_t i=0; i<call; ++i)
                if (c.at(i,{c[a],"=","'","{"})) { a=i+2; b=c.close(i+3)+1; break; }
        }
        for (auto i=a; i<b; ++i) if (quoted(c[i])) {
            if (!binding.kind.empty()) binding.many_kinds=true;
            else binding.kind=unquote(c[i]);
        }
    }
    auto [a,b]=args.front();
    if (c.at(a,{"this","."})) a+=2;
    if (b!=a+1) {
        if (c[a+1]=="(") binding.type=factory(c[a],chain,binding.hint);
        else for (auto i=a; i<b; ++i)
            if (c[i+1]=="::" && c[i]!="type_id") binding.type=c[i];
        return;
    }
    const auto name=c[a];
    const Code scope(c.slice(0,call));
    binding.type=variable(scope,name,binding.hint);
    if (binding.type.empty()) for (auto cl : chain) {
        binding.type=variable(Code(cl->body),name,binding.hint);
        if (!binding.type.empty()) break;
    }
    for (size_t i=0; i<call; ++i) {
        if (!c.at(i,{name,"="})) continue;
        const auto j=i+(c.at(i+2,{"this","."})?4:2);
        if (c[j]=="new") {
            if (c[j+1]=="(") {
                auto params=c.split(j+2,c.close(j+1));
                if (params.size()>1 && digits(c[params[1].first]))
                    binding.hint=std::stoi(string(c[params[1].first]));
            }
        } else if (c[j+1]=="(") {
            const auto type=factory(c[j],chain,binding.hint);
            if (!type.empty()) binding.type=type;
        } else if (binding.type=="dut_rm_base" && c[j+1]==";") {
            const auto type=variable(scope,c[j],binding.hint);
            if (!type.empty()) binding.type=type;
        }
    }
}

Binding binding_of(const Chain& chain) {
    Binding binding;
    bool seen=false;
    for (auto cl : chain) {
        Code cls(cl->body);
        auto m=method(cls,"build");
        if (!m) continue;
        Code c(cls.slice(m->semi+1,m->last));
        bool parent=false;
        for (size_t i=0; i<c.size(); ++i) {
            if (c.at(i,{"super",".","build","("})) parent=true;
            if (!c.at(i,{"env",".","add_rm","("})) continue;
            if (seen) return {{},{},-1,false,true,false};
            seen=true;
            binding.inherited=cl!=chain.front();
            resolve_binding(binding,c,i,chain);
        }
        if (!parent) break;
    }
    const auto& last=chain.back()->parent;
    if (!seen && (last.empty() || last=="base_test")) binding.type="dut_rm_comb";
    return binding;
}

string user_code(const Class& cl, const Code& c) {
    auto ctor=method(c,"new");
    if (!ctor) return reindent(cl.body);
    auto a=cl.body.substr(0,ctor->begin), b=cl.body.substr(ctor->end);
    while (a.ends_with('\n')) a.remove_suffix(1);
    while (b.starts_with('\n')) b.remove_prefix(1);
    return reindent(string(a)+(sv::trim(a).empty() || sv::trim(b).empty() ? "" : "\n\n")+string(b));
}

string rm_code(const Index& index, const Binding& bind, const Models& models, Names& deps, J& meta, J* identity) {
    meta.update({{"rm_class",bind.type},{"rm_file",""},{"rm_def_class",""},{"rm_base",""},
                 {"rm_param",0},{"rm_fn",""},{"rm_inherited_from_tc",bind.inherited},
                 {"multi_rm",bind.multi},{"multi_kind",bind.many_kinds}});
    if (bind.type.empty()) return {};
    auto chain=index.chain(bind.type);
    if (identity && !chain.empty()) {
        (*identity)["implementation"]=chain.front()->name;
        (*identity)["rm_file"]=chain.front()->file;
    }
    int param=bind.hint;
    string base;
    for (auto cl : chain) {
        deps.insert(cl->file);
        if (base.empty() && builtins.contains(cl->name) && cl->name!="dut_rm_base") {
            base=cl->name.substr(7);
            if (identity) {
                (*identity)["base"]=cl->name;
                (*identity)["base_file"]=cl->file;
            }
        }
        if (base.empty() && param<0) {
            param=cl->param;
            if (param<0) {
                Code c(cl->body);
                for (size_t i=0; i<c.size(); ++i)
                    if (c.at(i,{"super",".","new","("}) && c[i+5]=="," && digits(c[i+6]))
                        param=std::stoi(string(c[i+6]));
            }
        }
    }
    meta["rm_param"]=std::max(0,param);
    meta["rm_base"]=base;
    Model inferred=models.contains(bind.kind)?models.at(bind.kind):Model{};
    if (base.empty()) base=inferred.base;
    const string primary=base=="multicycle"?"calc_multicycle":
        base=="pipe" && inferred.fn=="calc_pipe_expected"?"calc_pipe_expected":"calc_expected";
    vector<string> candidates{primary};
    if (base=="pipe") candidates={"calc_pipe_expected","calc_expected"};
    for (const auto& fn : candidates) for (auto cl : chain) {
        const Code c(cl->body);
        const auto m=method(c,fn);
        if (!m) continue;
        auto first=m->semi+1;
        if (cl->name=="dut_rm_pipe" && fn=="calc_pipe_expected" && m->last==first+7 &&
            c.at(first,{"calc_expected","(","in_txn",",","exp_txn",")",";"})) continue;
        // The bound class can inherit its calculation from another file.
        if (identity && cl!=chain.front()) {
            (*identity)["inherited_from"]=cl->name;
            (*identity)["method_file"]=cl->file;
        }
        meta["rm_def_class"]=cl->name;
        meta["rm_file"]=cl->file;
        meta["rm_fn"]=fn;
        string code;
        if (builtins.contains(cl->name)) {
            if (first==m->last || (c.at(first,{"exp_txn","=","init_exp_from_in","("}) &&
                c.close(first+3)+2==m->last)) return {};
            const auto pos=leading(cl->body,m->begin);
            code=reindent(cl->body.substr(pos,m->end-pos));
        } else code=user_code(*cl,c);
        if (trim(code).empty() || trim(code)==trim(default_code(primary,bind.kind))) return {};
        return code+"\n";
    }
    if (!chain.empty()) {
        meta["rm_def_class"]=chain.front()->name;
        meta["rm_file"]=chain.front()->file;
        meta["rm_fn"]=primary;
    }
    return {};
}
} // namespace

J cases(const Index& index, const Signals& signals, const Models& by_name, J* identities) {
    J result=J::array();
    std::map<string,int> counts;
    auto identity=[&](const Class& tc)->J* {
        if (!identities) return nullptr;
        auto& entry=(*identities)[tc.reg];
        entry={{"name",tc.reg},{"source_file",tc.file}};
        return &entry;
    };
    // The built-in smoke test is indexed but deliberately excluded from editable rows.
    if (identities && !index.sanity_class.empty()) {
        auto entry=identity(index.classes.at(index.sanity_class));
        try {
            Names deps;
            J meta=J::object();
            auto info=*entry;
            rm_code(index,binding_of(index.chain(index.sanity_class)),by_name,deps,meta,&info);
            *entry=std::move(info);
        } catch (const std::runtime_error&) {
            // Keep only the verified registration if the built-in model cannot be resolved.
        }
    }
    for (const auto& key : index.registrations) {
        const auto& tc=index.classes.at(key);
        const auto chain=index.chain(key);
        Names deps;
        for (auto cl : chain) deps.insert(cl->file);
        const bool managed=index.managed.contains(tc.reg);
        J meta={{"origin","external"},{"source_file",tc.file},{"class_name",key},
                {"reg_name",tc.reg},{"parent_class",tc.parent}};
        auto binding=binding_of(chain);
        auto custom=custom_values(chain,signals,meta);
        auto code=rm_code(index,binding,by_name,deps,meta,identity(tc));
        J row={{"name",managed?tc.reg.substr(3):tc.reg},{"kind",binding.kind},
               {"custom",custom},{"rm_code",code}};
        if (managed) row["meta"]={{"origin","gui"}};
        else {
            meta["dependencies"]=deps;
            meta["snapshot"]=row;
            ++counts[val(meta,"rm_def_class")];
            row["meta"]=std::move(meta);
        }
        result.push_back(std::move(row));
    }
    for (auto& row : result) {
        auto& meta=row.at("meta");
        if (meta.at("origin")!="external") continue;
        auto def=val(meta,"rm_def_class");
        meta["rm_shared"]=!def.empty() && (builtins.contains(def) || counts[def]>1);
    }
    return result;
}
} // namespace svut::wb
