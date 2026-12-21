// Only a test adapter: there is no production grouped-write command.
#include "core/workbench/graph.hpp"
#include "core/workbench.hpp"
#include "core/sv_text.hpp"
#include "third_party/json.hpp"

#include <fstream>
#include <iostream>

namespace {
using namespace svut;
using J=nlohmann::json;
using std::string;

J project(const InstructionGraph& graph) {
    J result={{"schema",graph.schema},{"diagnostics",graph.diagnostics},
              {"instructions",J::array()},{"cases",J::array()}};
    for (const auto& row : graph.instructions)
        result["instructions"].push_back({{"id",row.id},{"name",row.name},{"model",row.model_code},
            {"source",row.model_source},{"function",row.function},{"file",row.model_file},
            {"resolved",row.model_resolved},{"members",row.members},{"diagnostic",row.diagnostic}});
    for (const auto& row : graph.cases)
        result["cases"].push_back({{"id",row.id},{"name",row.name},{"registration",row.registration},
                                   {"instruction",row.instruction_id},{"file",row.file}});
    return result;
}

int run(const std::vector<string>& args) try {
    if (args.size()<2) return 2;
    const auto root=sv::path_from_utf8(args[1]);
    if (args[0]=="case-identities") {
        EditRequest request;
        request.include_case_identities=true;
        const auto result=J::parse(edit_project(root,request).document);
        std::cout<<result.at("_case_identities").dump()<<'\n';
        return 0;
    }
    if (args[0]=="inject-case-rebuild") {
        if (args.size()!=3) return 2;
        std::ifstream input(sv::path_from_utf8(args[2]),std::ios::binary);
        if (!input) return 2;
        EditRequest request;
        request.action=EditAction::patch;
        request.document=string(std::istreambuf_iterator<char>(input),{});
        ProjectTree tree(root);
        const auto plan=plan_edit(tree,request);
        if (!plan.changes.contains("tb/tests/tc_add_carry.sv")) return 2;
        tree.commit(true,[](std::string_view step,const string& path) {
            if (step=="done" && path=="tb/tests/tc_add_carry.sv")
                throw std::runtime_error("injected same-path rebuild failure");
        });
        return 0;
    }
    if (args[0]=="graph") {
        std::cout<<project(read_instruction_graph(root)).dump()<<'\n';
        return 0;
    }
    unsigned index=0;
    auto id=[&]() {
        // Force deterministic short-key collisions to exercise extensions.
        const auto number=std::to_string(++index);
        return "00000000-000"+number+"-4000-8000-000000000000";
    };
    if (args[0]=="preview") {
        const auto out=preview_instruction_grouping(root,id);
        J result={{"graph",project(out.graph)},{"conflicts",out.conflicts},{"revision",out.source_revision}};
        for (const auto& [key,bytes] : out.changes) result["changes"][key]=bytes ? J(*bytes) : J();
        std::cout<<result.dump()<<'\n';
        return 0;
    }
    if (args[0]!="trial") return 2;
    const auto review=prepare_grouping_review(root,id);
    if (review.review_digest().empty()) {
        for (const auto& conflict : review.preview().conflicts) std::cerr<<conflict<<'\n';
        return 1;
    }
    if (args.size()<3) return 2;
    const auto target=sv::path_from_utf8(args[2]);
    Checkpoint checkpoint;
    string accept=review.review_digest();
    if (args.size()==4 && args[3]=="wrong-digest") accept="wrong-digest";
    if (args.size()==4 && args[3]=="inject-stage") checkpoint=[](std::string_view step,const string& key){
        if (step=="stage" && key=="tb/tb.f") throw std::runtime_error("injected trial staging failure");
    };
    if (args.size()==4 && args[3]=="source-changed") checkpoint=[&](std::string_view step,const string& key){
        if (step=="stage" && key=="tb/tb.f") {
            auto path=root/"tb/tests/tc_add_smoke.sv";
            // Replace one byte without changing file size. Check byte
            // snapshots, not timestamps. This only runs in test temp roots.
            std::fstream out(path,std::ios::in|std::ios::out|std::ios::binary);
            out.put('X');
        }
    };
    review.write_experimental_copy(target,accept,checkpoint);
    std::cout<<J({{"digest",review.review_digest()},{"files",review.target_files()}}).dump()<<'\n';
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
}

#ifdef _WIN32
int wmain(int argc,wchar_t** argv) {
    std::vector<std::string> args;
    for (int i=1;i<argc;++i) args.push_back(svut::sv::utf8(argv[i]));
    return run(args);
}
#else
int main(int argc,char** argv) { return run({argv+1,argv+argc}); }
#endif
