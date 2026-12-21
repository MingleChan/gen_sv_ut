#include "core/workbench/detail.hpp"

namespace svut {
namespace {
namespace fs=std::filesystem;
using namespace wb;

bool under(const fs::path& root, const fs::path& path) {
    auto p=path.begin();
    for (const auto& part : root) {
        if (p==path.end()) return false;
#ifdef _WIN32
        if (lower(sv::utf8(part))!=lower(sv::utf8(*p))) return false;
#else
        if (part!=*p) return false;
#endif
        ++p;
    }
    return true;
}

bool has_ancestor(const fs::path& root, fs::path path) {
    for (;;) {
        if (fs::exists(path) && fs::equivalent(root,path)) return true;
        const auto parent=path.parent_path();
        if (parent==path) return false;
        path=parent;
    }
}

bool source_locked(const fs::path& root) {
    return fs::symlink_status(root/".ut-write-lock").type()!=fs::file_type::not_found;
}

vector<string> logical_lines(V text) {
    vector<string> out;
    for (size_t at=0;at<text.size();) {
        const auto e=eol(text,at);
        auto line=sv::trim(text.substr(at,e-at));
        if (!line.empty() && !line.starts_with("//")) out.emplace_back(line);
        at=e;
    }
    return out;
}

// Restricted first experiment: a stand-alone, explicitly listed RTL input
// and the stock TB/Makefile. Nested filelists, DPI, custom commands and RTL
// includes need their own dependency inventory, not a guessed partial copy.
string checked_rtl(ProjectTree& project, const J& state, const string& filelist,
                   fs::path& original) {
    const auto lines=logical_lines(filelist);
    if (lines.size()!=1) fail("Trial supports one stand-alone RTL file; review external dependencies");
    V path=lines.front();
    if (quoted(path)) path=path.substr(1,path.size()-2);
    if (path.empty() || path.find_first_of("\r\n\t\"")!=V::npos || path.find('\0')!=V::npos)
        fail("Invalid trial RTL path");
    const auto entry=sv::path_from_utf8(path);
    const auto declared=sv::path_from_utf8(val(state.at("dut"),"dut_file"));
    if (!entry.is_absolute() || !declared.is_absolute() ||
        !fs::is_regular_file(entry) || !fs::is_regular_file(declared) ||
        entry.lexically_normal()!=declared.lexically_normal() || fs::is_symlink(fs::symlink_status(entry)))
        fail("RTL filelist does not identify the exact recorded standalone DUT");
    original=fs::canonical(entry);
    if (under(project.root(),original) || has_ancestor(project.root(),original.parent_path())) fail("Trial RTL must be outside the legacy project");

    // Reuse ProjectTree's exact byte snapshot and unsafe-component checks.
    ProjectTree rtl(original.parent_path());
    const auto bytes=rtl.bytes(sv::utf8(original.filename()));
    if (!bytes) fail("RTL source disappeared");
    const Code c(*bytes);
    for (size_t i=0;i<c.size();++i) if (c.at(i,{"`","include"}))
        fail("External RTL include closure must be reviewed separately");
    rtl.verify();
    return *bytes;
}

void check_include_inventory(const Images& files) {
    for (const auto& [path, text] : files) {
        if (!text || (!path.ends_with(".sv") && !path.ends_with(".svh"))) continue;
        const Code c(*text);
        for (size_t i=0;i<c.size();++i) {
            if (!c.at(i,{"`","include"})) continue;
            if (!quoted(c[i+2])) fail("Dynamic include in "+path);
            const auto name=unquote(c[i+2]);
            if (name.empty() || name.find_first_of("/\\:")!=string::npos || name=="." || name=="..")
                fail("External include in "+path+": "+name);
            const auto base=path.substr(0,path.rfind('/')+1);
            Names candidates;
            for (const auto& prefix : {base,string("tb/env/"),string("tb/tests/")})
                if (files.contains(prefix+name) && files.at(prefix+name)) candidates.insert(prefix+name);
            if (candidates.size()!=1) fail("Unresolved or shadowed include in "+path+": "+name);
        }
    }
}
} // namespace

GroupingReview prepare_grouping_review(const std::filesystem::path& source,
                                       const GroupIdFactory& make_id) {
    GroupingReview review(source);
    auto& tree=review.source_;
    review.preview_=wb::convert_on_snapshot(tree,make_id);
    if (!review.preview_.conflicts.empty()) return review;
    try {
        if (source_locked(tree.root())) fail("Source project has a pending write lock");
        const auto saved=tree.bytes(state_file);
        if (!saved) fail("Missing source state");
        const auto state=document(*saved);
        const auto& generated=state.at("files");
        // Use a fixed, supportable manifest, never paths directly from JSON.
        const vector<string> stock{"rtl/rtl.f","sim/Makefile","tb/tb.f","tb/tb_top.sv",
                                   "tb/sva/dut_sva.sv","tb/sva/dut_sva_bind.sv"};
        auto& images=review.target_images_;
        for (const auto& name : stock) {
            const auto& bytes=tree.bytes(name);
            if (!bytes || !generated.contains(name)) fail("Unrecognized generated input: "+name);
            if ((name.ends_with(".f") || name=="sim/Makefile") && sha256(*bytes)!=field(generated,name))
                fail("Modified filelist or driver Makefile needs manual dependency review: "+name);
            images.emplace(name,bytes);
        }
        if (auto script=tree.bytes("sim/uvs_tools.py")) {
            if (!generated.contains("sim/uvs_tools.py") || sha256(*script)!=field(generated,"sim/uvs_tools.py"))
                fail("Modified Python compile helper needs manual dependency review");
            images["sim/uvs_tools.py"]=std::move(script);
        }
        const vector<string> tb_filelist{
            "+incdir+../tb/env","+incdir+../tb/tests","../tb/env/dut_if.sv","../tb/env/dut_pkg.sv",
            "../tb/sva/dut_sva.sv","../tb/sva/dut_sva_bind.sv","../tb/tb_top.sv"};
        if (logical_lines(*images.at("tb/tb.f"))!=tb_filelist)
            fail("Unexpected TB filelist topology");
        const auto rtl=checked_rtl(tree,state,*images.at("rtl/rtl.f"),review.rtl_source_);
        review.rtl_digest_=sha256(rtl);
        images["rtl/dut/standalone.sv"]=rtl;
        images["rtl/rtl.f"]="../rtl/dut/standalone.sv\n";
        for (const auto& key : tree.track_sources()) {
            const auto& bytes=tree.bytes(key);
            if (!bytes) fail("Missing source: "+key);
            images.emplace(key,bytes);
        }
        for (const auto& [key,next] : review.preview_.changes) {
            // Preserve every changed original out of the include tree and
            // without a compileable extension, including original metadata.
            if (const auto& previous=tree.bytes(key)) images["group-review/originals/"+key+".txt"]=previous;
            if (next) images[key]=next;
            else images.erase(key);
        }
        images[state_file]=saved;
        check_include_inventory(images);
        J hashes=J::object();
        for (const auto& [key,bytes] : images) hashes[key]=sha256(*bytes);
        J record={{"format","SVUT-grouping-trial-v1"},{"sourceRevision",review.preview_.source_revision},
                  {"rtlSourceSha256",review.rtl_digest_},{"files",hashes},{"productionApproved",false}};
        review.digest_=sha256(record.dump());
        record["reviewDigest"]=review.digest_;
        images["group-review/manifest.json"]=record.dump(2);
        for (const auto& [key,_] : images) review.target_files_.push_back(key);
    } catch (const std::exception& e) {
        review.preview_.conflicts.push_back(e.what());
        review.preview_.changes.clear();
        review.target_images_.clear();
        review.target_files_.clear();
        review.digest_.clear();
    }
    tree.verify();
    return review;
}

void GroupingReview::write_experimental_copy(const fs::path& destination,
                                             std::string_view accepted_digest,
                                             const Checkpoint& checkpoint) const {
    if (!preview_.conflicts.empty() || digest_.empty() || accepted_digest!=digest_)
        wb::fail("A conflict-free, specifically reviewed grouping trial is required");
    ProjectTree target(destination);
    if (target.exists() || under(source_.root(),target.root()) || under(target.root(),source_.root()) ||
        !fs::is_directory(target.root().parent_path()) || has_ancestor(source_.root(),target.root().parent_path()))
        wb::fail("Specify a new isolated target in an existing parent directory");
    auto verify=[&]{
        if (source_locked(source_.root())) wb::fail("Source project has a pending write lock");
        ProjectTree rtl(rtl_source_.parent_path());
        const auto& bytes=rtl.bytes(sv::utf8(rtl_source_.filename()));
        if (!bytes || sha256(*bytes)!=rtl_digest_) wb::fail("RTL source changed since grouping review");
        rtl.verify();
        source_.verify();
    };
    verify();
    for (const auto& [name,bytes] : target_images_) target.set(name,bytes);
    auto guarded=[&](std::string_view step,const std::string& key) {
        if (checkpoint) checkpoint(step,key);
        if ((step=="stage" || step=="install") && key==state_file) verify();
    };
    target.commit(false,guarded);
}
} // namespace svut
