#include "core/workbench/detail.hpp"
#include "core/regions.hpp"

namespace svut::wb {
namespace {
string kinds(const string& kind) {
    return kind.empty() ? "'{}" : "'{\""+kind+"\"}";
}
string validated_rm(const J& row, const string& fn) {
    string code=field(row,"rm_code");
    if (trim(code).empty()) code=default_code(fn,val(row,"kind"));
    const Code c(code);
    const auto m=method(c,fn);
    if (!m || c[m->name-1]!="void" || c.find("class")<c.size() ||
        c.find("endclass")<c.size() || method(c,"new"))
        fail("Expected RM function void "+fn+" without class or constructor");
    while (!code.empty() && sv::spaces.find(code.back())!=V::npos) code.pop_back();
    return reindent(code,"    ");
}

string assignments(const J& row, const Signals& signals, const string& arg, const J& inherited) {
    Names seen;
    string lines;
    for (const auto& item : row.value("custom",J::array())) {
        const auto sig=val(item,"sig"), value=val(item,"val");
        if (!signals.inputs.contains(sig) || !seen.insert(sig).second || value.empty() ||
            value.find_first_of(";\r\n")!=string::npos) fail("Invalid custom assignment: "+sig);
        if (field(inherited,sig)!=value) lines+="        "+arg+"."+sig+" = "+value+";\n";
    }
    for (const auto& [key,_] : inherited.items())
        if (!seen.contains(key)) fail("Cannot delete inherited signal: "+key);
    return lines;
}

string rm_definition(const string& rm, const J& row, const Model& model) {
    const auto code=validated_rm(row,model.fn);
    const bool comb=model.base=="comb";
    const auto arg=to_string(model.param);
    const auto ext="dut_rm_"+model.base+(comb ? "" : " #("+arg+")");
    const auto ctor=comb ? "super.new(name);" : "super.new(name, "+arg+");";
    return "class "+rm+" extends "+ext+";\n"
        "    function new(string name = \""+rm+"\");\n"
        "        "+ctor+"\n    endfunction\n\n"+code+"\nendclass : "+rm+"\n";
}
string test_definition(const string& tc, const string& rm, const J& row,
                       const Signals& signals) {
    const auto kind=val(row,"kind");
    const auto lines=assignments(row,signals,"txn",J::object());
    string custom;
    if (!lines.empty()) custom="\n    // 用例级自定义信号: 先保留协议默认规整, 再叠加用例级覆盖\n"
        "    virtual function void customize_txn(dut_txn txn);\n"
        "        dut_protocol::apply_ctrl_defaults(txn);\n"+lines+"    endfunction\n";
    return "class "+tc+" extends base_test;\n"
        "    `DUT_REGISTER_TEST("+tc+")\n\n"
        "    function new(string name = \""+tc+"\");\n"
        "        super.new(name);\n    endfunction\n\n"
        "    virtual function void build();\n"
        "        "+rm+" rm_inst;\n"
        "        super.build();\n"
        "        rm_inst = new(\""+rm+"\");\n"
        "        env.add_rm(rm_inst, "+kinds(kind)+");\n"
        "    endfunction\n\n"
        "    virtual task run_stim();\n"
        "        random_stim rnd_s = new(\"rnd_stim\");\n"
        "        start_stim(rnd_s, txn_num);\n"
        "    endtask\n"+custom+"\nendclass : "+tc+"\n";
}
} // namespace

string render_v4_case(const string& top, const string& tc, const J& row,
                      const Model& model, const Signals& signals) {
    const auto kind=val(row,"kind"), rm=tc.substr(3)+"_dut_rm_"+model.base;
    auto guard=top+"_"+tc+"_SV";
    for (char& c : guard) if (c>='a' && c<='z') c-='a'-'A';
    return string("// =============================================================================\n")+mark+
        "\n// [文件功能]: 测试用例 "+tc+" (指令类型: "+(kind.empty()?"无":kind)+", RM: "+rm+")\n"
        "// [注意]: 本文件由 GUI 的\"生成代码\"按钮生成/覆盖, 请在 GUI 中修改配置\n"
        "// =============================================================================\n"
        "`ifndef "+guard+"\n`define "+guard+"\n\n"+
        rm_definition(rm,row,model)+"\n"+test_definition(tc,rm,row,signals)+"\n`endif // "+guard+"\n";
}

string render_group_file(const string& owner, const string& key, const J& rm_row,
                         const Model& model, const Signals& signals, const vector<J>& cases) {
    const auto cls="rm_i_"+key, guard="SVUT_GROUP_"+key+"_SV";
    string out="// SVUT-INSTRUCTION-GROUP v1 "+owner+"\n`ifndef "+guard+"\n`define "+guard+
        "\n\n"+rm_definition(cls,rm_row,model);
    for (const auto& row : cases) {
        out+="\n// SVUT-CASE v1 "+val(row,"id")+"\n"+
             test_definition(tc_name(val(row,"name")),cls,row,signals);
    }
    return out+"\n`endif // "+guard+"\n";
}

namespace {

void patch_kind(string& body, const string& kind) {
    const Code c(body);
    auto m=method(c,"build");
    if (!m) fail("No local build() method");
    std::optional<R> change;
    string expr=kinds(kind);
    for (auto i=m->semi+1; i<m->last; ++i) {
        if (!c.at(i,{"env",".","add_rm","("})) continue;
        if (change) fail("Multiple RM bindings");
        auto args=c.split(i+4,c.close(i+3));
        if (args.size()==1) {
            const auto pos=c.end(args[0].second-1);
            expr=", "+expr;
            change=R{pos,pos};
        } else if (args.size()==2) {
            auto [a,b]=args[1];
            if (a==b || (!ident(c[a]) && c[a]!="'" && c[a]!="{")) fail("Dynamic kind expression");
            change=R{c.start(a),c.end(b-1)};
        }
    }
    if (!change) fail("Missing env.add_rm in build()");
    body.replace(change->first,change->second-change->first,expr);
}

void patch_custom(string& body, const J& row, const J& meta, const Signals& signals) {
    if (meta.at("complex_custom")==true) fail("Complex customize_txn must be edited in SV");
    const Code c(body);
    auto m=method(c,"customize_txn");
    const bool parent=meta.at("parent_has_custom")==true;
    const string arg=m ? string(c[m->semi-2]) : "txn";
    const auto lines=assignments(row,signals,arg,meta.at("inherited_values"));
    if (lines.empty() && parent) {
        if (m) {
            auto first=leading(body,m->begin);
            if (!sv::trim(V(body).substr(first,m->begin-first)).starts_with("// 用例级自定义信号"))
                first=m->begin;
            body.erase(first,m->end-first);
        }
        return;
    }
    string header=m ? body.substr(m->begin,c.end(m->semi)-m->begin) :
                      "    virtual function void customize_txn(dut_txn txn);";
    string base=parent ? "        super.customize_txn("+arg+");" :
                         "        dut_protocol::apply_ctrl_defaults("+arg+");";
    if (m && !parent && c.find("apply_ctrl_defaults",m->semi)>=m->last) base.clear();
    string fn=header+"\n"+base+"\n"+lines+"    endfunction\n";
    if (m) body.replace(m->begin,m->end-m->begin,fn);
    else {
        while (body.ends_with('\n')) body.pop_back();
        body+="\n\n    // 用例级自定义信号\n"+fn+"\n";
    }
}

void patch_model(string& body, const string& code, const string& fn, bool builtin) {
    const Code c(body);
    if (builtin) {
        auto m=method(c,fn);
        if (!m) fail("Missing builtin RM method "+fn);
        // The editor's default function has no USER_CODE comments. Map its
        // algorithm back into the existing region, retaining the exact bytes
        // of the template around it for a later --update merge.
        const auto original=regions(fn,body.substr(m->begin,m->end-m->begin));
        const auto incoming=regions(fn,code);
        if (original.size()==1) {
            const auto& region=original.front();
            const auto begin=m->begin+region.begin, end=m->begin+region.end;
            const Code edited(code);
            const auto next=method(edited,fn);
            const auto init=c.find(";",m->semi+1);
            if (!next || next->first!=0 || next->end!=code.size() || init>=m->last ||
                c.end(init)>begin || c.start(init+1)<begin || c.end(m->last-1)>end)
                fail("Cannot isolate USER_CODE in "+fn);
            for (size_t i=m->first; i<=init; ++i)
                if (c[i]!=edited[i-m->first]) fail("Preserve the signature and initialization of "+fn);
            const auto first=init-m->first+1;
            const auto start=edited.end(first-1), finish=edited.start(next->last);
            string algorithm;
            if (incoming.empty()) {
                auto text=V(code).substr(start,finish-start);
                while (text.ends_with(' ') || text.ends_with('\t') || text.ends_with('\n')) text.remove_suffix(1);
                algorithm=reindent(text,"        ");
                if (!algorithm.empty()) algorithm+='\n';
            } else {
                const auto& item=incoming.front();
                if (incoming.size()!=1 || item.name!=region.name || item.begin<start || item.end>finish ||
                    edited.start(first)<item.begin || edited.end(next->last-1)>item.end)
                    fail("Preserve the USER_CODE markers in "+fn);
                algorithm=code.substr(item.begin,item.end-item.begin);
            }
            body.replace(begin,end-begin,algorithm);
            return;
        }
        if (!original.empty() || !incoming.empty()) fail("Unexpected USER_CODE markers in "+fn);
        const auto start=sv::trim(code).starts_with("//") ? leading(body,m->begin) : m->begin;
        body.replace(start,m->end-start,code+"\n");
        return;
    }
    const auto ctor=method(c,"new");
    if (!ctor) { body=code+"\n"; return; }
    auto keep=body.substr(ctor->begin,ctor->end-ctor->begin);
    while (keep.ends_with('\n')) keep.pop_back();
    const Code edited(code);
    auto first=std::min(edited.find("function"),edited.find("task"));
    while (first && (edited[first-1]=="virtual" || edited[first-1]=="static" ||
                     edited[first-1]=="protected" || edited[first-1]=="local")) --first;
    const auto split=leading(code,indented_start(code,edited.start(first)));
    auto prefix=code.substr(0,split);
    while (prefix.ends_with('\n')) prefix.pop_back();
    body=(trim(prefix).empty()?"":prefix+"\n\n")+keep+"\n\n"+code.substr(split)+"\n";
}
} // namespace

void patch_cases(Files& files, const Signals& signals, const J& gui, const Disk& disk,
                 const Index& index, const string& top, EditResult& result) {
    const auto by_name=models(gui.at("instrs"),gui.at("instrs")!=disk.gui.at("instrs"));
    const auto prior_models=models(disk.gui.at("instrs"),false);
    std::map<string,J> existing;
    std::map<string,const J*> prior_managed;
    std::map<string,vector<string>> sharers;
    Names reserved;
    for (const auto& [key,cl] : index.classes) {
        if (!index.managed.contains(cl.reg)) reserved.insert(lower(key));
        if (!cl.reg.empty() && !index.managed.contains(cl.reg)) reserved.insert(lower(cl.reg));
    }
    for (const auto& row : disk.gui.at("cases")) {
        const auto& meta=row.at("meta");
        if (meta.at("origin")=="external") {
            existing[val(meta,"reg_name")]=row;
            sharers[val(meta,"rm_def_class")].push_back(val(meta,"reg_name"));
        } else prior_managed["tc_"+val(row,"name")]=&row;
    }
    std::map<string,string> bodies, model_edits;
    Names seen, external;
    vector<string> managed;
    auto edit=[&](const string& key) -> string& {
        if (!bodies.contains(key)) bodies[key]=string(index.classes.at(key).body);
        return bodies.at(key);
    };
    for (const auto& row : gui.at("cases")) {
        const auto name=val(row,"name"), kind=val(row,"kind");
        const auto info=row.value("meta",J::object());
        if (val(info,"origin")!="external") {
            const auto tc=tc_name(name);
            const auto path="tb/tests/"+tc+".sv";
            if (!seen.insert(tc).second || tc=="tc_sanity" || reserved.contains(tc) ||
                (files.contains(path) && !index.managed.contains(tc))) fail("Duplicate or protected test: "+tc);
            if (!kind.empty() && !by_name.contains(kind)) fail("Unknown instruction: "+kind);
            const auto model=kind.empty()?Model{}:by_name.at(kind);
            const auto rm=tc.substr(3)+"_dut_rm_"+model.base;
            if (index.classes.contains(rm) && index.classes.at(rm).file!=path)
                fail("Duplicate RM class: "+rm);
            managed.push_back(tc);
            if (prior_managed.contains(tc)) {
                const auto& prior=*prior_managed.at(tc);
                const auto before=prior_models.contains(kind)?prior_models.at(kind):Model{};
                if (val(prior,"kind")==kind && before.base==model.base && before.param==model.param &&
                    before.fn==model.fn && prior.at("custom")==row.value("custom",J::array()) &&
                    field(prior,"rm_code")==field(row,"rm_code")) continue;
            }
            files[path]=render_v4_case(top,tc,row,model,signals);
            continue;
        }
        // Only a fresh on-disk index can authorize paths, ownership or an RM edit.
        const auto reg=val(info,"reg_name");
        if (name!=reg || !existing.contains(reg) || !external.insert(reg).second)
            fail("Cannot rename, duplicate or fabricate external case: "+reg);
        const auto& prior=existing.at(reg);
        const auto& m=prior.at("meta");
        const auto cls=val(m,"class_name");
        if (kind!=val(prior,"kind")) {
            if (m.at("rm_inherited_from_tc")==true || m.at("multi_kind")==true || m.at("multi_rm")==true)
                fail("Inherited or multiple bindings: "+reg);
            if (!kind.empty() && (!by_name.contains(kind) || (!val(m,"rm_base").empty() &&
                by_name.at(kind).base!=val(m,"rm_base")))) fail("Incompatible instruction: "+kind);
            patch_kind(edit(cls),kind);
        }
        if (row.value("custom",J::array())!=prior.at("custom")) patch_custom(edit(cls),row,m,signals);
        if (val(row,"rm_code")==val(prior,"rm_code")) continue;
        const auto def=val(m,"rm_def_class"), fn=val(m,"rm_fn");
        if (m.at("multi_rm")==true || def.empty() || fn.empty()) fail("Unresolved RM binding: "+reg);
        const auto code=validated_rm(row,fn);
        if (model_edits.contains(def)) {
            if (model_edits.at(def)!=code) fail("Conflicting edits to shared RM "+def);
            continue;
        }
        model_edits[def]=code;
        if (m.at("rm_shared")==true)
            result.shared.push_back(def+" ("+val(m,"rm_file")+"): "+join(sharers.at(def),", "));
        patch_model(edit(def),code,fn,builtins.contains(def));
    }
    if (external.size()!=existing.size()) fail("Cannot remove hand-written cases from the editor");
    // Apply simultaneous class edits from the end of each source file.
    std::map<string,std::map<size_t,string,std::greater<>>> edits;
    for (const auto& [key,_] : bodies) {
        const auto& cl=index.classes.at(key);
        edits[cl.file].emplace(cl.begin,key);
    }
    for (const auto& [path,changes] : edits) for (const auto& [pos,key] : changes) {
        const auto& cl=index.classes.at(key);
        files.at(path).replace(pos,cl.end-pos,bodies.at(key));
    }
    Names removed;
    for (const auto& tc : index.managed) if (!seen.contains(tc)) {
        files.erase("tb/tests/"+tc+".sv");
        removed.insert(tc);
    }
    if (managed!=disk.managed || !removed.empty()) patch_includes(files.at(pkg),managed,removed);
}
} // namespace svut::wb
