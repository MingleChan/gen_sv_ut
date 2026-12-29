#include "core/workbench/detail.hpp"
#include "core/workbench/graph.hpp"
#include "core/regions.hpp"
#include "core/project_ir.hpp"
#include "core/output_beats.hpp"
#include "core/auxiliary_ir.hpp"
#include "core/elastic_protocol.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace svut::wb {
namespace {
namespace fs = std::filesystem;

J stamp(const fs::path& path) {
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&attr)) fail("Cannot stat "+sv::utf8(path));
    const auto t=attr.ftLastWriteTime;
    const auto ticks=(static_cast<int64_t>(t.dwHighDateTime)<<32)+t.dwLowDateTime;
    return J::array({(ticks-116444736000000000LL)*100,(static_cast<uint64_t>(attr.nFileSizeHigh)<<32)+attr.nFileSizeLow});
#else
    struct stat s{};
    if (::stat(path.c_str(),&s)) fail("Cannot stat "+sv::utf8(path));
    return J::array({s.st_mtim.tv_sec*1000000000LL+s.st_mtim.tv_nsec,s.st_size});
#endif
}

J hashes_of(const Files& files) {
    J hashes=J::object();
    for (const auto& [path,text] : files) hashes[path]=sha256(text);
    return hashes;
}

// Keep the editor's order even when filenames sort differently. A missing
// registration disappears, and new registrations follow in scan order.
string case_key(const J& row) {
    const auto name=val(row,"name");
    if (row.value("meta",J::object()).value("origin","")=="external") return "external:"+name;
    const auto key=lower(name);
    return key.starts_with("tc_") ? key : "tc_"+key;
}

Disk scan(const Files& files, const Index& index, const Signals& signals, const J& preferred, J* identities) {
    Disk disk;
    for (const auto key : {proto,txn,pkg}) if (!files.contains(key)) fail(string("Missing SV source: ")+key);
    parse_protocol(disk,files,signals);
    disk.meta["builtin_cases"]=index.sanity;
    auto found=cases(index,signals,models(disk.gui.at("instrs"),false),identities);
    std::map<string,size_t> by_name;
    for (size_t i=0; i<found.size(); ++i) by_name.emplace(case_key(found.at(i)),i);
    auto ordered=J::array();
    auto take=[&](J& row) {
        if (row.at("meta").at("origin")=="gui") disk.managed.push_back("tc_"+val(row,"name"));
        ordered.push_back(std::move(row));
    };
    for (const auto& row : preferred) {
        auto it=by_name.find(case_key(row));
        if (it!=by_name.end()) { take(found.at(it->second)); by_name.erase(it); }
    }
    for (auto& row : found) if (!row.is_null()) take(row);
    disk.meta["cases_snapshot"]=ordered;
    disk.gui["cases"]=std::move(ordered);
    return disk;
}

J visible(J value) {
    if (value.is_array()) for (auto& row : value) if (row.is_object()) row.erase("meta");
    return value;
}

void validate_gui(const J& gui) {
    if (!gui.is_object() || !gui.at("in_cond").is_string()) fail("Invalid gui.in_cond");
    for (auto field : {"instrs","stim","cases"}) {
        if (!gui.at(field).is_array()) fail(string("Expected array: gui.")+field);
        for (const auto& row : gui.at(field)) if (!row.is_object()) fail(string("Invalid row in ")+field);
    }
}

void describe_case_ownership(J& identities,const CaseOwnerships& ownership) {
    for (auto& [registration,identity]:identities.items()) {
        const auto it=ownership.find(registration);
        const bool managed=it!=ownership.end();
        identity["managed_v4"]=managed;
        identity["rebuild_safe"]=managed && it->second.safe();
        identity["rebuild_reason"]=managed?it->second.reason:"not a managed v4 testcase";
        identity["source_digest"]=managed?it->second.digest:"";
        if (managed) identity["original_row"]=it->second.row;
    }
}


bool parsed(const Disk& disk, const string& key) {
    if (key=="cases") return true;
    if (key=="stim") return !disk.meta.value("stim_unparsed",false);
    return disk.meta.at("proto_unparsed").at(key)==false;
}

// A draft is relative to the disk snapshots, not to a later background
// scan. Merge disjoint tabs; never auto-resolve competing edits to a tab.
J reconcile(const J& old, const Disk& disk, bool external, bool accept, EditResult& result) {
    J gui=old.value("gui",J::object());
    const auto meta=old.value("sync_meta",J::object());
    const auto protocol=meta.value("proto_snapshot",J::object());
    const bool legacy=old.value("file_hashes",J::object()).empty();
    const bool draft=gui.value("draft",false);
    if (!gui.contains("run")) gui["run"]={{"case",""},{"seed",""},{"txn_num",""}};
    for (const string key : {"in_cond","instrs","stim","cases"}) {
        const auto& from=disk.gui.at(key);
        if (!parsed(disk,key)) {
            result.warnings.push_back("Unrecognized SV for "+key+"; automatic replacement disabled");
            if (!gui.contains(key)) gui[key]=from;
            continue;
        }
        const bool group=key=="instrs" || key=="in_cond";
        const auto& src=group ? protocol : meta;
        const auto snapshot=group ? key : key+"_snapshot";
        if (!gui.contains(key)) { gui[key]=from; continue; }
        const auto saved=visible(gui.at(key)), current=visible(from);
        if (saved==current) { gui[key]=from; continue; }
        const auto has_value=[](const J& v){ return v.is_string() ? !v.get_ref<const string&>().empty() : !v.empty(); };
        if (legacy && has_value(saved) && !has_value(current) && !accept) {
            // Carry forward a config-only edit as a draft on schema upgrade.
            // Otherwise the very next sync would discard it.
            gui["draft"]=true;
            continue;
        }
        if (draft || (legacy && has_value(saved))) {
            if (src.contains(snapshot)) {
                auto base=visible(src.at(snapshot));
                if (current==base) continue;
                if (saved==base) { gui[key]=from; continue; }
            } else if (!external && !accept) {
                gui["draft"]=true;
                continue;
            }
            if (!accept) fail("Draft conflicts with disk: "+key+". Review before sync --accept-disk");
            result.warnings.push_back("Accepted disk changes to "+key);
        }
        gui[key]=from;
    }
    validate_gui(gui);
    return gui;
}

string revision(const FileImage& cfg, const FileImage& state, const J& hashes) {
    return sha256(sha256(cfg.value_or(""))+sha256(state.value_or(""))+hashes.dump());
}
} // namespace

EditResult edit(ProjectTree& tree, const EditRequest& req, bool prepare=false) {
    if (!tree.exists()) fail("Missing project");
    if(!req.hot_source_observations.empty() && (req.action!=EditAction::sync||req.write||prepare||req.accept_disk||req.discard_draft||req.document||req.ir_document))
        fail("E08 source observation is read-only, not a write or review authorization");
    const auto raw=tree.text(config), state=tree.text(state_file);
    const auto ir_raw=tree.bytes(ir::filename);
    J ir_doc;
    if(ir_raw) {
        ir_doc=ir::parse(*ir_raw,ir::filename);
        ir::validate(ir_doc,ir::filename);
        if(ir_doc.at("schema_minor")!=0&&(req.write||prepare||req.action!=EditAction::sync))
            throw std::runtime_error("Newer project IR minor version is read-only");
        if(aux_ir::active(ir_doc)&&req.action==EditAction::patch)
            fail("Auxiliary protocol declarations are create-only; use reviewed source regions or regenerate a new project, not generic fixed-latency writeback");
        ir::check_editor_sources(tree,ir_doc,req.accept_disk,req.hot_source_observations);
    }
    J old=raw ? document(*raw) : J::object();
    legacy_schema(old);
    J dut=old.value("dut",J::object());
    if (state) {
        validate_state(*state);
        dut=document(*state).at("dut");
    }
    if (!dut.contains("ports") || !dut.at("ports").is_array() || val(dut,"module").empty())
        fail("Missing DUT metadata in .ut-state.json or ut_gui_config.json");
    Files files;
    J stats=J::object();
    for (const auto& key : tree.track_sources()) {
        auto path=tree.root()/sv::path_from_utf8(key);
        stats[key]=stamp(path);
        auto contents=tree.text(key);
        if (!contents || stats.at(key)!=stamp(path)) fail("File changed during scan: "+key);
        files.emplace(key,std::move(*contents));
    }
    auto hashes=hashes_of(files);
    const auto rev=ir_raw?sha256(revision(raw,state,hashes)+sha256(*ir_raw)):revision(raw,state,hashes);
    const auto previous=old.value("file_hashes",J::object());
    const bool external=!previous.empty() && previous!=hashes;
    auto primaryDut=dut;
    if(ir_raw&&aux_ir::active(ir_doc)){
        const auto ids=aux_ir::port_ids(ir_doc);std::set<string> names;
        for(const auto& port:ir_doc.at("ports"))if(ids.contains(port.at("id").get<string>()))names.insert(port.at("name").get<string>());
        auto ports=J::array();for(const auto& p:dut.at("ports"))if(!names.contains(p.at("name").get<string>()))ports.push_back(p);
        primaryDut["ports"]=std::move(ports);
    }
    const Signals signals(primaryDut);
    const Index index(files);
    const auto saved=old.value("sync_meta",J::object());
    J identities=J::object();
    auto disk=scan(files,index,signals,saved.contains("cases_snapshot") ? saved.at("cases_snapshot") :
                   old.value("gui",J::object()).value("cases",J::array()),
                   req.include_case_identities && req.action!=EditAction::patch ? &identities : nullptr);
    if(ir_raw)ir::check_projection(ir_doc,disk.gui,disk.meta,req.accept_disk);
    const auto top=val(dut,"module");
    const CaseBytes scanned_bytes=[&tree](const string& path) {return tree.bytes(path);};
    EditResult result;
    J gui;
    if (req.document) {
        auto doc=document(*req.document);
        legacy_schema(doc);
        if (val(doc,"_revision")!=rev) fail("Stale document: config, DUT or SV changed. Sync again");
        gui=doc.at("gui");
        validate_gui(gui);
    } else if (req.discard_draft) {
        gui=old.value("gui",J::object());
        if (!gui.contains("run") || !gui.at("run").is_object())
            gui["run"]={{"case",""},{"seed",""},{"txn_num",""}};
        for (const string key : {"in_cond","instrs","stim","cases"})
            gui[key]=disk.gui.at(key);
        gui.erase("draft");
        validate_gui(gui);
    } else {
        if (req.action==EditAction::draft) fail("A draft needs a sync document");
        if (req.action==EditAction::patch && external)
            fail("SV changed since the last save. Review sync before patching");
        gui=reconcile(old,disk,external,req.accept_disk,result);
    }
    // The class index scans source files, even when the package forgot
    // to include them. Check a real tokenized include (comments do not count)
    // separately, leaving intentionally sample-free projects quiet.
    bool sanity_include=false;
    const Code pkg_code(files.at(pkg));
    for (size_t i=0;i<pkg_code.size();++i) if (pkg_code.at(i,{"`","include"}) && quoted(pkg_code[i+2])) {
        const auto path=unquote(pkg_code[i+2]);
        if (path=="tc_sanity.sv" || path.ends_with("/tc_sanity.sv") || path.ends_with("\\tc_sanity.sv")) {
            sanity_include=true;
            break;
        }
    }
    if ((sanity_include && index.sanity.empty()) ||
        (!sanity_include && tree.bytes("tb/tests/tc_sanity.sv").has_value()))
        result.warnings.push_back("Check the tc_sanity.sv include in dut_pkg.sv");
    if (req.action==EditAction::draft) gui["draft"]=true;
    if (req.action==EditAction::patch) {
        auto next=files;
        patch_protocol(next,signals,gui,disk,req.keep_external_stimulus);
        const auto ownership=verify_managed_cases(files,signals,disk,index,top,scanned_bytes);
        patch_cases(next,signals,gui,disk,index,top,ownership,result);
        if (req.write && !result.shared.empty() && !req.allow_shared_rm)
            fail("Shared RM confirmation required (--allow-shared-rm): "+join(result.shared,", "));
        // Re-read the proposed sources in memory. Refresh the actual owning
        // class, dependent children, hashes and all shared-model snapshots.
        const Index after(next);
        auto updated=scan(next,after,signals,gui.at("cases"),req.include_case_identities ? &identities : nullptr);
        const CaseBytes proposed_bytes=[&](const string& path)->FileImage {
            const auto file=next.find(path);
            if (file==next.end()) return std::nullopt;
            const auto previous=files.find(path);
            return previous!=files.end() && previous->second==file->second ? tree.bytes(path) : FileImage(file->second);
        };
        const auto after_ownership=verify_managed_cases(next,signals,updated,after,top,proposed_bytes);
        for (const auto& name:after.managed) {
            const auto path="tb/tests/"+name+".sv";
            const auto before=files.find(path);
            if (before!=files.end() && before->second==next.at(path)) continue;
            const auto owner=after_ownership.find(name);
            if (owner==after_ownership.end() || !owner->second.safe())
                fail("Cannot safely read back rebuilt testcase "+name+
                     (owner==after_ownership.end() ? "" : ": "+owner->second.reason));
        }
        if (req.include_case_identities) describe_case_ownership(identities,after_ownership);
        for (const string key : {"in_cond","instrs","stim","cases"}) {
            if (!parsed(updated,key)) {
                if (gui.at(key)!=disk.gui.at(key)) fail("Cannot read back "+key);
                continue;
            }
            gui[key]=updated.gui.at(key);
        }
        disk=std::move(updated);
        for (const auto& [key,text] : next) {
            if (!files.contains(key) || files.at(key)!=text) {
                tree.set(key,text);
                stats.erase(key); // mtime belongs to the staged inode, not the old file
            }
        }
        for (const auto& [key,_] : files) if (!next.contains(key)) {
            tree.set(key,std::nullopt);
            stats.erase(key);
        }
        hashes=hashes_of(next);
        gui.erase("draft");
        result.changes=tree.changes();
    } else if (req.include_case_identities) {
        describe_case_ownership(identities,verify_managed_cases(files,signals,disk,index,top,scanned_bytes));
    }
    J cfg=old;
    cfg.erase("_case_identities"); // authoritative scan data is never persisted
    cfg.erase("_timing_drag"); // derived editor capability is never persisted
    cfg["dut"]=dut;
    if(ir_raw&&elastic::enabled(ir_doc))cfg["elastic_protocol"]=elastic::presentation(ir_doc);
    else cfg.erase("elastic_protocol");
    if(ir_raw&&aux_ir::active(ir_doc)){
        auto projected=J::object();const auto ids=aux_ir::port_ids(ir_doc);
        auto owners=J::array();
        for(const auto& p:ir_doc.at("ports"))if(ids.contains(p.at("id").get<string>()))owners.push_back(p.at("name"));
        projected["owned_pins"]=std::move(owners);
        for(auto key:{"control_plane","p10_responders"})if(ir_doc.at("extensions").contains(key))
            projected[key]=ir_doc.at("extensions").at(key);
        cfg["auxiliary_config"]=std::move(projected);
    }else cfg.erase("auxiliary_config");
    cfg["sync_version"]=4;
    cfg["file_hashes"]=hashes;
    cfg["file_stats"]=stats;
    cfg["sync_meta"]=disk.meta;
    cfg["generated_tcs"]=disk.managed;
    cfg["gui"]=gui;
    cfg.erase("_revision");
    if(ir_raw&&(req.action==EditAction::patch||req.accept_disk))
    {
        auto seed=ir_doc;
        if(req.ir_document){
            seed=ir::parse(*req.ir_document,"requested IR");
            ir::validate(seed,"requested IR");
            ir::validate_editable_declaration(ir_doc,seed);
        }
        ir::stage_editor_projection(tree,std::move(seed),cfg);
    }
    if(ir_raw&&req.action==EditAction::patch)result.changes=tree.changes();
    auto persisted=raw;
    if (req.write || prepare) {
        // Statistics are an optional read cache. Don't rewrite a project
        // solely to refresh missing stat hints after a successful patch.
        auto compare=old;
        compare["file_stats"]=stats;
        if (cfg!=compare) {
            persisted=cfg.dump(2);
            tree.set(config,*persisted);
        }
        if (prepare || tree.changes().empty()) tree.verify();
        else result.backup=tree.commit(!result.changes.empty() || req.accept_disk);
    } else tree.verify();
    auto proposed_ir=tree.changes().find(ir::filename);
    const auto effective_ir=proposed_ir!=tree.changes().end()?proposed_ir->second:ir_raw;
    const auto rev_out=revision(persisted,state,hashes);
    cfg["_revision"]=effective_ir?sha256(rev_out+sha256(*effective_ir)):rev_out;
    if (req.include_case_identities) cfg["_case_identities"]=std::move(identities);
    if (effective_ir) cfg["_timing_drag"]=ir::output_beats::editable(ir::parse(*effective_ir,ir::filename));
    result.document=cfg.dump(2);
    return result;
}
} // namespace svut::wb

namespace svut {
EditResult plan_edit(ProjectTree& tree, const EditRequest& request) {
    if (request.write) throw std::invalid_argument("Cannot write while preparing a review");
    return wb::edit(tree,request,true);
}

EditResult edit_project(const std::filesystem::path& root, const EditRequest& request) {
    ProjectTree tree(root);
    return wb::edit(tree,request);
}
} // namespace svut
