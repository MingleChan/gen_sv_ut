#include "core/workbench/graph.hpp"
#include "core/project_ir.hpp"
#include "core/regions.hpp"
#include "core/workbench/detail.hpp"

#include <array>
#include <random>

namespace svut::wb {
namespace {
constexpr V layout = "instruction-files-v1";
constexpr V hex = "0123456789abcdef";
constexpr V group_prefix = "// SVUT-INSTRUCTION-GROUP v1 ";

bool uuid(V id) {
    if (id.size()!=36 || id[8]!='-' || id[13]!='-' || id[18]!='-' || id[23]!='-') return false;
    for (size_t i=0; i<id.size(); ++i)
        if (i!=8 && i!=13 && i!=18 && i!=23 && hex.find(id[i])==V::npos) return false;
    return true;
}
string compact(string id) {
    id.erase(std::remove(id.begin(),id.end(),'-'),id.end());
    return id;
}
string new_id() {
    std::random_device random;
    std::array<unsigned,16> b{};
    for (auto& c : b) c=random()&255;
    b[6]=(b[6]&15)|64;
    b[8]=(b[8]&63)|128;
    string id;
    for (size_t i=0; i<b.size(); ++i) {
        if (i==4 || i==6 || i==8 || i==10) id+='-';
        id+=hex[b[i]>>4];
        id+=hex[b[i]&15];
    }
    return id;
}

struct Snapshot {
    ProjectTree& tree;
    J cfg, dut, prior_state;
    Files files, raw_files;
    string revision, scope;

    explicit Snapshot(ProjectTree& source) : tree(source) {
        if (!tree.exists()) fail("Missing project");
        const auto raw=tree.bytes(config), state=tree.bytes(state_file);
        cfg=raw ? document(*raw) : J::object();
        // Unknown schemas fail closed, including before interpreting SV.
        if (schema(cfg)>5) fail("Unsupported newer workbench schema for graph");
        if (schema(cfg)<5) legacy_schema(cfg);
        if (state) { validate_state(*state); prior_state=document(*state); }
        else prior_state=J::object();
        dut=prior_state.value("dut",cfg.value("dut",J::object()));
        if (!dut.contains("ports") || !dut.at("ports").is_array() || val(dut,"module").empty())
            fail("Missing DUT metadata for instruction graph");
        J hashes=J::object();
        for (const auto& path : tree.track_sources()) {
            const auto& bytes=tree.bytes(path);
            const auto normal=tree.text(path);
            if (!bytes || !normal) fail("Source vanished: "+path);
            raw_files[path]=*bytes;
            files[path]=*normal;
            hashes[path]=sha256(*bytes);
        }
        for (const auto path : {pkg, proto, txn})
            if (!files.contains(path)) fail(string("Missing SV source: ")+path);
        scope=sv::utf8(tree.root());
        revision=sha256(sha256(raw.value_or(""))+sha256(state.value_or(""))+hashes.dump());
        tree.verify();
    }
};

string v4_id(const Snapshot& src, V role, V name) {
    return "legacy-"+sha256(J::array({src.scope,role,name}).dump()).substr(0,24);
}

struct Projection {
    InstructionGraph graph;
    Disk disk;
    J rows, identities=J::object();
    Models signatures;
    std::map<string,size_t> instruction;
    std::map<string,size_t> visible;
};

Projection project_v4(const Snapshot& src, const Index& index, const Signals& signals) {
    Projection out;
    parse_protocol(out.disk,src.files,signals);
    const auto& instructions=out.disk.gui.at("instrs");
    out.signatures=models(instructions,false);
    out.rows=cases(index,signals,out.signatures,&out.identities);
    for (const auto& row : instructions) {
        const auto name=val(row,"name");
        if (name.empty() || !out.instruction.emplace(name,out.graph.instructions.size()).second)
            fail("Duplicate or empty instruction in protocol");
        InstructionGroup node;
        node.id=v4_id(src,"instruction",name);
        node.name=name;
        if (out.signatures.contains(name)) node.function=out.signatures.at(name).fn;
        node.model_source="legacy";
        out.graph.instructions.push_back(std::move(node));
    }
    std::map<string,Names> definitions,codes;
    for (const auto& row : out.rows) {
        const auto& info=row.at("meta");
        const auto name=val(row,"name"), kind=val(row,"kind");
        const bool generated=val(info,"origin")=="gui";
        const auto reg=generated ? tc_name(name) : val(info,"reg_name");
        const auto& identity=out.identities.at(reg);
        GroupCase child{v4_id(src,"case",reg),name,reg,{},val(identity,"source_file")};
        if (!out.visible.emplace(reg,out.graph.cases.size()).second) fail("Duplicate case "+reg);
        const auto it=out.instruction.find(kind);
        if (it==out.instruction.end()) {
            out.graph.diagnostics.push_back(reg+": no single known instruction binding");
        } else {
            auto& group=out.graph.instructions.at(it->second);
            child.instruction_id=group.id;
            group.members.push_back(child.id);
            const auto source=val(identity,"rm_file"), implementation=val(identity,"implementation");
            if (group.model_file.empty()) group.model_file=source;
            definitions[kind].insert(J::array({source,implementation}).dump());
            codes[kind].insert(field(row,"rm_code"));
            if (implementation.empty() || source.empty() || info.value("multi_kind",false) ||
                info.value("multi_rm",false)) group.diagnostic="Unresolved or multiple model bindings";
        }
        out.graph.cases.push_back(std::move(child));
    }
    for (auto& group : out.graph.instructions) {
        if (!group.diagnostic.empty()) continue;
        const auto& ds=definitions[group.name];
        const auto& cs=codes[group.name];
        if (ds.empty()) group.diagnostic="No on-disk case uses this instruction";
        else if (ds.size()!=1 || cs.size()!=1) {
            group.diagnostic="Legacy cases resolve to different models; ownership is not shared";
            group.model_file.clear();
        } else {
            group.model_code=*cs.begin();
            group.model_resolved=true;
        }
    }
    return out;
}

// Retain bytes outside the verified, include-only generated region, including
// comments and line endings. Do not use the legacy deletion rules for groups.
string replace_group_include_region(V raw, const Names& old, const vector<string>& next) {
    const Code c(raw);
    std::optional<size_t> open,close;
    for (auto [a,b] : c.comments) {
        if (indented_start(raw,a)!=bol(raw,a)) continue;
        const auto key=sv::trim(raw.substr(a,b-a));
        if (key==string(begin_key)+" (由 ut_gui 生成, 请勿手工修改此区块)") { if (open) fail("Multiple managed include regions"); open=eol(raw,b); }
        if (key==end_key) { if (close) fail("Multiple managed include regions"); close=bol(raw,a); }
    }
    if (!open || !close || *open>*close) fail("Missing or ambiguous managed include region");
    Names managed;
    for (size_t p=*open; p<*close;) {
        const auto e=eol(raw,p);
        const auto line=sv::trim(raw.substr(p,e-p));
        if (e>*close) fail("Invalid include region bounds");
        if (!line.empty()) {
            const Code include(line);
            if (include.size()!=3 || !include.at(0,{"`","include"}) || !quoted(include[2]) ||
                !include.comments.empty()) fail("Non-generated data in managed include region");
            const auto name=unquote(include[2]);
            if (!old.contains(name) || !managed.insert(name).second)
                fail("Unproven or duplicate managed include: "+name);
        }
        p=e;
    }
    if (old!=managed) fail("Every legacy test needs one exact managed include");
    for (size_t i=0;i<c.size();++i) {
        if (c.start(i)>=*open && c.start(i)<*close) continue;
        if (c.at(i,{"`","include"}) && quoted(c[i+2])) {
            const auto path=unquote(c[i+2]), name=path.substr(path.rfind('/')+1);
            if (old.contains(name) || std::any_of(next.begin(),next.end(),[&](const auto& n){return lower(n)==lower(name);}))
                fail("Hand-written include conflicts with grouping: "+path);
        }
    }
    string out(raw.substr(0,*open));
    const V newline=(*open>=2 && raw.substr(*open-2,2)=="\r\n") ? "\r\n" : "\n";
    for (const auto& path : next) { out+="    `include \""+path+"\""; out+=newline; }
    out+=raw.substr(*close);
    return out;
}

// The v5 graph is accepted only if references, renderer, ownership, source
// members and cold scan all agree. A comment or config digest alone grants no
// write ownership. This decoder has no path that edits or accepts disk changes.
InstructionGraph read_v5(const J& cfg, const Files& raw, const Files& files,
                         const Signals& signals, const Index& index) {
    if (schema(cfg)!=5 || cfg.value("layout",string{})!=layout)
        fail("Unknown grouped layout");
    const auto& gui=cfg.at("gui");
    const auto& instructions=gui.at("instrs");
    const auto& rows=gui.at("cases");
    const auto& owners=cfg.at("ownership");
    if (!instructions.is_array() || !rows.is_array() || !owners.is_object())
        fail("Invalid grouped graph collections");
    InstructionGraph graph;
    graph.schema=5;
    Names ids, names, paths, regs;
    std::map<string,size_t> by_id;
    std::map<string,vector<J>> case_rows;
    std::map<string,string> case_regs;
    const auto sig=models(instructions,true);
    for (const auto& source : instructions) {
        const auto id=val(source,"id"), name=val(source,"name");
        const auto& rm=source.at("rm");
        if (!uuid(id) || !ids.insert(id).second || !names.insert(name).second || !sig.contains(name) ||
            val(rm,"source")!="generated" || val(rm,"fn")!=sig.at(name).fn ||
            !rm.at("code").is_string()) fail("Invalid grouped instruction: "+name);
        by_id[id]=graph.instructions.size();
        InstructionGroup node;
        node.id=id;
        node.name=name;
        node.model_code=field(rm,"code");
        node.model_source="generated";
        node.function=val(rm,"fn");
        graph.instructions.push_back(std::move(node));
    }
    for (const auto& row : rows) {
        const auto id=val(row,"id"), instruction=val(row,"instructionId"), name=val(row,"name");
        const auto reg=tc_name(name);
        if (!uuid(id) || !ids.insert(id).second || !by_id.contains(instruction) ||
            reg=="tc_sanity" || !regs.insert(reg).second || row.contains("rm_code") ||
            row.contains("kind") || row.contains("meta")) fail("Invalid grouped case: "+name);
        const auto& owner=owners.at(instruction);
        graph.cases.push_back({id,name,reg,instruction,val(owner,"path")});
        auto row_for_render=row;
        auto& group=graph.instructions.at(by_id.at(instruction));
        group.members.push_back(id);
        row_for_render["kind"]=group.name;
        case_rows[instruction].push_back(std::move(row_for_render));
        case_regs.emplace(id,reg);
    }
    for (const auto& [id,owner] : owners.items()) {
        if (!by_id.contains(id)) fail("Unknown group ownership: "+id);
        auto& group=graph.instructions.at(by_id.at(id));
        const auto key=val(owner,"key"), path=val(owner,"path");
        const auto expected="tb/tests/tc_i_"+key+".sv", cls="rm_i_"+key;
        if ((key.size()!=8 && key.size()!=12 && key.size()!=16 && key.size()!=32) ||
            !compact(id).starts_with(key) || path!=expected || !paths.insert(path).second ||
            val(owner,"rmClass")!=cls || owner.at("members")!=group.members ||
            !raw.contains(path) || val(owner,"baseDigest")!=sha256(raw.at(path)))
            fail("Invalid or changed grouped ownership: "+path);
        const J rm_row={{"kind",group.name},{"rm_code",group.model_code}};
        if (raw.at(path)!=render_group_file(id,key,rm_row,sig.at(group.name),signals,case_rows[id]))
            fail("Grouped file does not match its reviewed ownership: "+path);
        if (!index.classes.contains(cls) || index.classes.at(cls).file!=path)
            fail("Cannot read grouped RM: "+path);
        for (const auto& member : group.members) {
            const auto& reg=case_regs.at(member);
            if (!index.classes.contains(reg) || index.classes.at(reg).reg!=reg ||
                index.classes.at(reg).file!=path) fail("Cannot read grouped test: "+reg);
        }
        group.model_file=path;
        group.model_resolved=true;
    }
    // All include lines in the managed area must refer to these exact files.
    Names filenames;
    vector<string> sorted_includes;
    for (const auto& path : paths) {
        filenames.insert(path.substr(path.rfind('/')+1));
        sorted_includes.push_back(path.substr(path.rfind('/')+1));
    }
    replace_group_include_region(raw.at(pkg),filenames,sorted_includes);
    for (const auto& key : index.registrations) {
        const auto& item=index.classes.at(key);
        if (paths.contains(item.file) && !regs.contains(item.reg))
            fail("Unexpected grouped registration "+item.reg);
        if (!paths.contains(item.file))
            graph.diagnostics.push_back("Unmanaged registration: "+item.reg);
    }
    for (const auto& [path,bytes] : files)
        if (!paths.contains(path) && V(bytes).starts_with(group_prefix))
            fail("Group marker has no verified owner: "+path);
    // Verify the resolved class and the actual kind binding independently of
    // ownership metadata. Check v5 contains the same protocol instruction list.
    Disk protocol;
    parse_protocol(protocol,files,signals);
    auto actual=protocol.gui.at("instrs"), desired=instructions;
    for (auto& row : desired) { row.erase("id"); row.erase("rm"); }
    auto identity_fields=[](J& row) {
        J selected=J::object();
        for (const auto key : {"name","beats","lat","cond"}) selected[key]=row.at(key);
        row=std::move(selected);
    };
    for (auto& row : actual) identity_fields(row);
    for (auto& row : desired) identity_fields(row);
    if (protocol.meta.at("proto_unparsed").at("instrs")!=false ||
        protocol.meta.at("proto_unparsed").at("in_cond")!=false ||
        protocol.meta.value("stim_unparsed",false) || actual!=desired ||
        protocol.gui.at("in_cond")!=gui.at("in_cond") || protocol.gui.at("stim")!=gui.at("stim"))
        fail("Grouped configuration does not match protocol or stimulus");
    const auto disk_cases=cases(index,signals,sig,nullptr);
    for (const auto& row : disk_cases) {
        const auto meta=row.at("meta");
        if (val(meta,"origin")!="external") continue;
        const auto reg=val(meta,"reg_name");
        const auto tc=std::find_if(graph.cases.begin(),graph.cases.end(),[&](const auto& k){return k.registration==reg;});
        if (tc==graph.cases.end()) continue;
        const auto& group=graph.instructions.at(by_id.at(tc->instruction_id));
        if (val(row,"kind")!=group.name || val(meta,"rm_def_class")!=val(owners.at(group.id),"rmClass") ||
            val(meta,"rm_file")!=group.model_file || meta.value("multi_kind",false) || meta.value("multi_rm",false))
            fail("Case readback does not resolve to its instruction RM: "+reg);
    }
    return graph;
}

GroupPreview convert(const Snapshot& src, const Index& index, const Signals& signals,
                     const GroupIdFactory& make_id) {
    auto projection=project_v4(src,index,signals);
    GroupPreview result{projection.graph,{}, {},src.revision};
    auto conflict=[&](const string& message){result.conflicts.push_back(message);};
    if (src.cfg.value("gui",J::object()).value("draft",false))
        conflict("Commit or discard the v4 draft before grouping");
    for (const auto key : {"in_cond","instrs"})
        if (projection.disk.meta.at("proto_unparsed").at(key)!=false)
            conflict(string("Unrecognized protocol: ")+key);
    if (projection.disk.meta.value("stim_unparsed",false)) conflict("Unrecognized stimulus");
    if (projection.rows.empty()) conflict("No recognized generated testcase to group");
    std::map<string,vector<J>> by_instruction;
    Names removed, removed_tokens, used_names;
    for (const auto& row : projection.rows) {
        const auto& info=row.at("meta");
        const auto kind=val(row,"kind"), name=val(row,"name");
        if (val(info,"origin")!="gui" || !projection.signatures.contains(kind)) {
            conflict(name+": not a single generated case for a known instruction");
            continue;
        }
        const auto tc=tc_name(name), path="tb/tests/"+tc+".sv";
        const auto& model=projection.signatures.at(kind);
        // A generated comment alone is not sufficient proof. Exact raw bytes
        // must reconstruct from the observed model and stimulus semantics.
        if (!src.raw_files.contains(path) || src.raw_files.at(path)!=
            render_v4_case(val(src.dut,"module"),tc,row,model,signals)) {
            conflict(path+": not byte-identical to the recognized v4 renderer");
            continue;
        }
        by_instruction[kind].push_back(row);
        removed.insert(tc+".sv");
        removed_tokens.insert(tc);
        removed_tokens.insert(tc.substr(3)+"_dut_rm_"+model.base);
    }
    for (const auto& [name, rows] : by_instruction) {
        for (const auto& row : rows) if (field(row,"rm_code")!=field(rows.front(),"rm_code")) {
            conflict(name+": legacy RM definitions differ; no automatic winner");
            break;
        }
    }
    for (const auto& [kind, rows] : by_instruction) {
        const auto code=field(rows.front(),"rm_code");
        const Code tokens(code);
        for (size_t t=0;t<tokens.size();++t) if (removed_tokens.contains(tokens[t]) ||
            (quoted(tokens[t]) && removed_tokens.contains(unquote(tokens[t])))) {
            conflict(kind+": model references a legacy case or RM class");
            break;
        }
    }
    for (const auto& [path, raw] : src.files) {
        used_names.insert(lower(path));
        if (path==pkg || removed.contains(path.substr(path.rfind('/')+1))) continue;
        const Code c(raw);
        for (size_t i=0;i<c.size();++i) {
            const auto token=c[i];
            if (removed_tokens.contains(token) || (quoted(token) && removed_tokens.contains(unquote(token))) ||
                (c.at(i,{"`","include"}) && quoted(c[i+2]) &&
                 removed.contains(unquote(c[i+2]).substr(unquote(c[i+2]).rfind('/')+1)))) {
                conflict(path+": refers to legacy testcase/model; resolve manually");
                break;
            }
        }
    }
    if (!result.conflicts.empty()) return result;

    Names ids;
    const auto allocate=[&](){
        const auto id=make_id ? make_id() : new_id();
        if (!uuid(id) || !ids.insert(id).second) fail("Invalid/duplicate grouped identity");
        return id;
    };
    J cfg=src.cfg;
    if (cfg.contains("ownership") || cfg.contains("group_conversion_source"))
        fail("Legacy configuration contains reserved grouped metadata");
    cfg["sync_version"]=5;
    cfg["layout"]=layout;
    cfg["dut"]=src.dut;
    cfg.erase("_revision");
    cfg.erase("_case_identities");
    cfg.erase("file_stats");
    cfg.erase("generated_tcs");
    cfg.erase("sync_meta");
    auto& gui=cfg["gui"];
    gui.erase("draft");
    gui["in_cond"]=projection.disk.gui.at("in_cond");
    gui["stim"]=projection.disk.gui.at("stim");
    // Preserve unknown v4 fields on a verified instruction/case identity;
    // known v4 mirrors, transient metadata and RM copies are replaced below.
    std::map<string,J> old_instructions, old_cases;
    for (const auto& row : gui.value("instrs",J::array())) {
        if (!row.is_object() || !old_instructions.emplace(val(row,"name"),row).second ||
            row.contains("id") || row.contains("rm"))
            fail("Legacy instruction metadata conflicts with grouped schema");
    }
    for (const auto& row : gui.value("cases",J::array())) {
        if (!row.is_object() || !old_cases.emplace(tc_name(val(row,"name")),row).second ||
            row.contains("id") || row.contains("instructionId"))
            fail("Legacy case metadata conflicts with grouped schema");
    }
    for (const auto& [name, _] : old_instructions)
        if (!projection.instruction.contains(name)) fail("Legacy metadata has no on-disk instruction: "+name);
    for (const auto& [reg, _] : old_cases)
        if (!projection.visible.contains(reg)) fail("Legacy metadata has no on-disk case: "+reg);
    gui["cases"]=J::array();
    gui["instrs"]=projection.disk.gui.at("instrs");
    auto& owners=cfg["ownership"]=J::object();
    auto& audit=cfg["group_conversion_source"]=J::array();
    Files next=src.raw_files;
    vector<string> includes;
    for (auto& owner : gui["instrs"]) {
        const auto instruction=val(owner,"name"), id=allocate();
        if (old_instructions.contains(instruction)) {
            auto merged=old_instructions.at(instruction);
            merged.update(owner);
            owner=std::move(merged);
        }
        owner["id"]=id;
        const auto& model=projection.signatures.at(instruction);
        const auto found=by_instruction.find(instruction);
        const auto code=found==by_instruction.end() ? string{} : field(found->second.front(),"rm_code");
        owner["rm"]={{"source","generated"},{"code",code},{"fn",model.fn}};
        if (found==by_instruction.end()) continue;
        const auto digits=compact(id);
        string key,path,cls;
        for (const size_t count : {8,12,16,32}) {
            key=digits.substr(0,count);
            path="tb/tests/tc_i_"+key+".sv";
            cls="rm_i_"+key;
            const auto guard="SVUT_GROUP_"+key+"_SV";
            const auto token_exists=[&](V token) {
                return std::any_of(src.files.begin(),src.files.end(),[&](const auto& x) {
                    const Code c(x.second);
                    return c.find(token)!=c.size();
                });
            };
            if (!used_names.contains(lower(path)) && !token_exists(cls) && !token_exists(guard)) break;
            path.clear();
        }
        if (path.empty()) fail("No unused group file/class key: "+instruction);
        used_names.insert(lower(path));
        vector<J> rendered;
        vector<string> ids_for_group;
        // Honor the saved editor order where the identity still exists.
        std::map<string,size_t> order;
        size_t rank=0;
        for (const auto& prior : src.cfg.value("gui",J::object()).value("cases",J::array()))
            order.emplace(tc_name(val(prior,"name")),rank++);
        auto members=found->second;
        std::stable_sort(members.begin(),members.end(),[&](const auto& a,const auto& b) {
            const auto ai=order.find(tc_name(val(a,"name"))), bi=order.find(tc_name(val(b,"name")));
            return (ai==order.end() ? rank : ai->second)<(bi==order.end() ? rank : bi->second);
        });
        for (const auto& prior : members) {
            const auto reg=tc_name(val(prior,"name")), oldpath="tb/tests/"+reg+".sv";
            J row=old_cases.contains(reg) ? old_cases.at(reg) : J::object();
            for (const auto key : {"rm_code","kind","meta"}) row.erase(key);
            row.update({{"id",allocate()},{"name",val(prior,"name")},{"instructionId",id},
                        {"custom",prior.at("custom")}});
            ids_for_group.push_back(val(row,"id"));
            gui["cases"].push_back(row);
            row["kind"]=instruction;
            rendered.push_back(std::move(row));
            audit.push_back({{"registration",reg},{"path",oldpath},{"sha256",sha256(next.at(oldpath))},
                             {"instructionId",id},{"caseId",ids_for_group.back()}});
            next.erase(oldpath);
        }
        const J rm_row={{"kind",instruction},{"rm_code",code}};
        next[path]=render_group_file(id,key,rm_row,model,signals,rendered);
        owners[id]={{"key",key},{"path",path},{"rmClass",cls},{"members",ids_for_group},
                    {"baseDigest",sha256(next.at(path))}};
        includes.push_back(path.substr(path.rfind('/')+1));
    }
    next[pkg]=replace_group_include_region(src.raw_files.at(pkg),removed,includes);
    const Index output(next);
    result.graph=read_v5(cfg,next,next,signals,output);
    for (const auto& [path, raw] : src.raw_files)
        if (!next.contains(path)) result.changes[path]=std::nullopt;
        else if (raw!=next.at(path)) result.changes[path]=next.at(path);
    J hashes=J::object();
    for (const auto& [path,raw] : next) {
        hashes[path]=sha256(raw);
        if (!src.raw_files.contains(path)) result.changes[path]=raw;
    }
    cfg["file_hashes"]=std::move(hashes);
    result.changes[config]=cfg.dump(2);
    return result;
}

} // namespace
} // namespace svut::wb

namespace svut {
InstructionGraph read_instruction_graph(const std::filesystem::path& root) {
    ProjectTree tree(root);
    const wb::Snapshot source(tree);
    const wb::Signals signals(source.dut);
    const wb::Index index(source.files);
    auto result=wb::schema(source.cfg)==5
        ? wb::read_v5(source.cfg,source.raw_files,source.files,signals,index)
        : wb::project_v4(source,index,signals).graph;
    // Persisted IR identities supersede path-derived v4 projection IDs. Never
    // invent replacements for an unreviewed disk binding change.
    if(auto raw=tree.bytes(ir::filename)) {
        auto doc=ir::parse(*raw,ir::filename);
        ir::validate(doc,ir::filename);
        ir::check_editor_sources(tree,doc,false);
        std::map<std::string,std::string> instructions,cases;
        for(const auto& item:doc.at("instructions"))
            instructions.emplace(item.at("name").get<std::string>(),item.at("id").get<std::string>());
        for(const auto& item:doc.at("scenarios"))
            cases.emplace(item.at("registration").get<std::string>(),item.at("id").get<std::string>());
        std::map<std::string,std::string> translated;
        for(auto& item:result.instructions) {
            const auto it=instructions.find(item.name);
            if(it==instructions.end())throw std::runtime_error("IR instruction identity missing: "+item.name);
            translated[item.id]=it->second;item.id=it->second;
        }
        for(auto& item:result.cases) {
            const auto it=cases.find(item.registration);
            if(it==cases.end())throw std::runtime_error("IR scenario identity missing: "+item.registration);
            translated[item.id]=it->second;item.id=it->second;
        }
        for(auto& item:result.instructions)
            for(auto& member:item.members)member=translated.at(member);
        for(auto& item:result.cases)
            if(!item.instruction_id.empty())item.instruction_id=translated.at(item.instruction_id);
    }
    tree.verify();
    return result;
}

GroupPreview preview_instruction_grouping(const std::filesystem::path& root, const GroupIdFactory& make_id) {
    ProjectTree tree(root);
    return wb::convert_on_snapshot(tree,make_id);
}
} // namespace svut

namespace svut::wb {
GroupPreview convert_on_snapshot(ProjectTree& tree, const GroupIdFactory& make_id) {
    GroupPreview result;
    try {
        const Snapshot source(tree);
        legacy_schema(source.cfg);
        const Signals signals(source.dut);
        const Index index(source.files);
        result=convert(source,index,signals,make_id);
    } catch (const std::exception& e) {
        result.conflicts.push_back(e.what());
    }
    tree.verify();
    return result;
}
} // namespace svut::wb
