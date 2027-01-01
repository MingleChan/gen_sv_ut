#include "sim/edition.hpp"
#include "sim/sim.hpp"
#include "sim/cache_explain.hpp"
#include "sim/scenario_run.hpp"
#include "sim/sequence_shrink.hpp"
#include "sim/parameter_sweep.hpp"
#include "sim/evidence_bundle.hpp"
#include "sim/code_coverage.hpp"
#include "sim/coverage_capture.hpp"
#include "sim/coverage_merge.hpp"
#include "sim/coverage_gap.hpp"
#include "sim/multiclock.hpp"
#include "sim/ai_diagnosis.hpp"
#include "sim/ai_draft.hpp"
#include "sim/coverage_suggestions.hpp"
#include "sim/audit.hpp"
#include "sim/backend.hpp"
#include "sim/blueprint.hpp"
#include "sim/protocol.hpp"
#include "core/fixed_point.hpp"
#include "sim/golden_vectors.hpp"
#include "sim/script_golden.hpp"
#include "core/scenario.hpp"
#include "core/generic_scenario.hpp"
#include <algorithm>
#include "core/vectors.hpp"
#include "core/bind.hpp"
#include "core/project_ir.hpp"
#include "core/impact.hpp"
#include "core/parser.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"

#include "core/workbench.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <fstream>
#include <ctime>
#include <iostream>
#include <stdexcept>

namespace {
using namespace svut;
using std::string;
namespace fs = std::filesystem;

constexpr auto usage = R"(Usage: svut -f FILE [options]
       svut --gui [-o PROJECT] [--check-gui]
       svut migrate SOURCE TARGET [--apply]
       svut uvs {compile COMMAND ... | regress MAKE LOG TOP JOBS CASES SEEDS WAVE COV COUNT PATTERN [--policy strict|allow-smoke] | report LOG}
       svut triage INDEX.json [--baseline OLD.json]
       svut triage --history PROJECT ENTRY.json [--baseline OLD_ENTRY.json]
       svut manifest ROOT RUN.json [--check MANIFEST.json]
       svut cache explain SIM_DIRECTORY [--decision ID]
       svut fixed-point evaluate DECL INPUTS | compare DECL EXPECTED ACTUAL | sv DECL | golden PROJECT SCENE_BUNDLE DECL INPUT_MAPPING
       svut golden binding PROJECT SCENE_BUNDLE | validate PROJECT SCENE_BUNDLE VECTORS
       svut script-golden plan-input PROJECT --session NEW --python ABS --script ABS --args JSON_ARRAY --seed RAW
       svut script-golden generate SESSION --approve SHA | capture SESSION [--case TC] [--sim EXE]
       svut script-golden plan-compare SESSION --python ABS --script ABS --args JSON_ARRAY
       svut script-golden compare SESSION --approve SHA | verify SESSION [PROJECT]
       svut edition
       svut protocol list | detect RTL_OR_FILELIST [--top MODULE] [-P NAME=INTEGER ...] [--profile ID] [--map ROLE=PORT ...]
       svut protocol generate|run RTL_OR_FILELIST CHECKER NEW_DIR [--top MODULE] [-P NAME=INTEGER ...]
            [--profile ID] [--map ROLE=PORT ...] [--reset auto|low|high]
            [--interfaces JSON_ARRAY] [--steps JSON_ARRAY] [--plan-only] [--check OUTPUT=GATE[:MSB:LSB] ...]
            [--pattern mixed|continuous|random|boundary|exception] [--count N] [--seed N] [--gap N] [--stall N]
            [--timeout N] [--access both|read|write] [--base ADDR] [--burst N] [--burst_kind 0|1|2]
            [--outstanding N] [--depth N] [--deadline N] [--address N]
            [--rv-mode elastic|registered] [--require-raw] [--rtl-sha256 HASH] [--inputs-sha256 HASH]
            OPEN: --execute --verilator ABS --coverage-tool ABS [--strict] [--four-state]
            UVS:  --execute --uvs ABS [--strict]  (protocol coverage, review code coverage in UVD)
            OPEN --strict checks all applicable points and requires iverilog + vvp for the four-state RM replay
       svut blueprint list | generate ID NEW_DIR [--variant normal|fault] | preview DIR | run DIR
       svut project-ir inspect-import SOURCE PROJECT [creation options]
       svut project-ir create SOURCE PROJECT [creation options] [--accept-inputs DIGEST]
       svut backend matrix
       svut backend probe [--iverilog FILE --vvp FILE] [--require L1]
       svut backend declare NAME --version VERSION [--flag FLAG] [--require L0|L1|L2|L3]
       svut backend table-layout PROJECT
       svut backend quick PROJECT --profile table --table FILE [--evidence EMPTY_DIR]
       svut backend quick PROJECT --profile alu|rv-echo [--iverilog FILE --vvp FILE] [--require L1]
       svut audit LOG [--json|--junit] [--execution STATE] [--qualification LEVEL] [--stale REASON] [--smoke]
       svut scenario INPUT -o MEMH [--width W] [--seed N]
       svut scenario shrink PROJECT BUNDLE --plan PLAN.json --output NEW_DIR --attempts N --seconds N [--case TC] [--sim EXE]
       svut parameter-sweep plan PROJECT SPEC.json --session NEW_DIR | run SESSION --approve SHA | cancel SESSION | resume SESSION --approve SHA | status SESSION
       svut evidence plan|export PROJECT --receipt FILE [--scene DIR] --grade diagnostic|reproduction|full [--include ID...] [--approve SHA --out ZIP]
       svut evidence verify EXTRACTED_DIRECTORY
       svut coverage-merge capture PROJECT --receipt RECEIPT --out DIR | summarize CAPSULE ...
       svut coverage gap preview|code-preview|apply|verify PROJECT ...
       svut coverage analyze PROJECT LOG --run RUN --task TASK [--log-sha256 SHA]
       svut code-coverage snapshot|import|inspect|source|capabilities|verilator-plan|verilator-run ...
       svut code-coverage verilator-plan PROJECT BENCH --top TOP --verilator ABS --coverage-tool ABS --session NEW [--checks sva]
       svut impact OLD NEW
       svut bind PROJECT [--bindings OVERRIDES.json]
       svut vectors import FILE | arithmetic [--help]
       svut sync DIR [--save] [--accept-disk]
       svut draft DIR DOCUMENT.json
       svut patch DIR [DOCUMENT.json] [--apply] [--allow-shared-rm]
Generate or update a pure SystemVerilog module-level UT project.

  -f, --dut_file FILE       DUT Verilog/SystemVerilog source
  -m, --top_module NAME     Override top module selection
  -o, --out_dir DIR         Output directory (default: ut_<module>)
  -t, --template_dir DIR    Use an external .tpl tree instead of embedded templates
  -I DIR                    Include directory (repeatable)
  -D NAME[=VALUE]           Preprocessor definition (repeatable)
      --clk NAME            Clock signal
      --rst NAME            Reset signal
      --rst_pol low|high    Reset active polarity
      --update              Preserve edits and reject regeneration conflicts
      --force               Replace generated files, backing up originals
      --gui                 Open the bundled workbench after generation
      --check-gui           With --gui, verify window startup then exit
      --dry-run             Print port changes and unified diffs without writing
  -h, --help                Show help
      --version             Show version

Migration previews protocol and RM hooks by default. --apply writes to TARGET.
sync exports an editable JSON document. draft saves only the configuration.
patch previews SV changes by default. --apply writes the project and config.
The desktop executable must be beside this executable.
)";

string timestamp() {
    const auto now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &now)) throw std::runtime_error("Local time unavailable");
#else
    if (!localtime_r(&now, &local)) throw std::runtime_error("Local time unavailable");
#endif
    char result[32];
    if (!std::strftime(result, sizeof(result), "%Y-%m-%d %H:%M:%S", &local))
        throw std::runtime_error("Cannot format timestamp");
    return result;
}

fs::path desktop_path() {
#ifdef _WIN32
    std::wstring path(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) throw std::runtime_error("Cannot locate executable");
    path.resize(size);
    const auto gui = fs::path(path).parent_path() / "svut-studio.exe";
#else
    const auto gui = fs::read_symlink("/proc/self/exe").parent_path() / "svut-studio";
#endif
    if (!fs::is_regular_file(gui)) throw std::runtime_error("Desktop executable missing: " + sv::utf8(gui));
    return gui;
}

struct Request {
    ParseOptions options;
    fs::path source, output, templates;
    bool update = false, force = false, preview = false, gui = false, check_gui = false;
};

Request parse_args(const std::vector<string>& args) {
    Request request;
    auto& opts = request.options;
    opts.warn = [](const string& warning) { std::cerr << warning << '\n'; };
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto& arg = args[i];
        if (arg == "--force") { request.force = true; continue; }
        if (arg == "--update") { request.update = true; continue; }
        if (arg == "--dry-run") { request.preview = true; continue; }
        if (arg == "--gui") { request.gui = true; continue; }
        if (arg == "--check-gui") { request.check_gui = true; continue; }
        const auto split = arg.starts_with("--") ? arg.find('=') : std::size_t(2);
        const auto key = arg.substr(0, split);
        string value;
        if (!arg.starts_with('-')) throw std::invalid_argument("Unexpected argument: " + arg);
        if (split < arg.size()) value = arg.substr(split + (arg.starts_with("--") ? 1 : 0));
        else if (i + 1 < args.size() && !args[i+1].starts_with('-')) value = args[++i];
        if (value.empty()) throw std::invalid_argument("Unknown or incomplete option: " + arg);
        if (key == "-f" || key == "--dut_file") request.source = sv::path_from_utf8(value);
        else if (key == "-m" || key == "--top_module") opts.top_module = value;
        else if (key == "-o" || key == "--out_dir") request.output = sv::path_from_utf8(value);
        else if (key == "-t" || key == "--template_dir") request.templates = sv::path_from_utf8(value);
        else if (key == "-D") opts.defines.push_back(value);
        else if (key == "-I") opts.include_dirs.push_back(sv::path_from_utf8(value));
        else if (key == "--clk") opts.clk_override = value;
        else if (key == "--rst") opts.rst_override = value;
        else if (key == "--rst_pol") {
            if (value != "low" && value != "high") throw std::invalid_argument("--rst_pol expects low or high");
            opts.rst_pol_override = value;
        } else throw std::invalid_argument("Unknown option: " + key);
    }
    while (!request.output.empty() && !request.output.has_filename() && request.output != request.output.root_path())
        request.output = request.output.parent_path();
    if (request.update && request.force) throw std::runtime_error("Choose --update or --force");
    return request;
}

void report(const DutInfo& d, const fs::path& output, std::size_t count, const Checklist& todos) {
    const string bar(72, '=');
    auto truth = [](bool flag) { return flag ? "True" : "False"; };
    std::cout << bar
              << "\n[INFO] Successfully generated pure-SV UT environment for '" << d.module_name << "'"
              << "\n[INFO] Output directory : " << sv::utf8(fs::canonical(output))
              << "\n[INFO] Clock signal     : " << d.clk_name << " (in_dut=" << truth(d.has_clk_port) << ")"
              << "\n[INFO] Reset signal     : " << d.rst_name << " (active-" << d.rst_pol << ", "
              << (d.rst_pol == "low" ? "negedge" : "posedge") << ", in_dut=" << truth(d.has_rst_port) << ")"
              << "\n[INFO] Parsed summary   : " << d.params.size() << " param(s), " << d.ports.size()
              << " port(s), " << count << " file(s) generated.\n";
    if (!todos.required.empty()) {
        std::cout << string(72, '-') << "\n[MUST-DO 必改项 (" << todos.required.size()
                  << ")] 请优先核对并填充以下核心协议与算法位置:\n";
        for (const auto& todo : todos.required) std::cout << todo << '\n';
    }
    if (!todos.optional.empty()) {
        std::cout << string(72, '-') << "\n[OPTIONAL 可选项 (" << todos.optional.size()
                  << ")] 按需扩展的高级钩子:\n";
        for (const auto& todo : todos.optional) std::cout << todo << '\n';
    }
    std::cout << bar << '\n';
}

void apply(const ProjectTree& project) {
    const auto backup = project.commit();
    if (!backup.empty()) std::cout << "[INFO] Backup: " << sv::utf8(backup) << '\n';
}

int migrate(const std::vector<string>& args) {
    if ((args.size() != 3 && args.size() != 4) || (args.size() == 4 && args[3] != "--apply"))
        throw std::invalid_argument("Usage: svut migrate SOURCE TARGET [--apply]");
    ProjectTree source(sv::path_from_utf8(args[1])), target(sv::path_from_utf8(args[2]));
    plan_migration(source, target);
    preview(target, std::cout, true);
    if (args.size() == 4) apply(target);
    std::cout << "Only protocol and RM hooks considered. Review custom tests, constraints, includes and other edits separately.\n";
    return 0;
}

int workbench(const std::vector<string>& args) {
    if (args.size()<2 || args[1].starts_with('-')) throw std::invalid_argument("Project directory required");
    const auto dir=sv::path_from_utf8(args[1]);
    EditRequest request;
    using Action=EditAction;
    const auto action=request.action=args[0]=="sync" ? Action::sync :
        args[0]=="draft" ? Action::draft : Action::patch;
    request.write=action==Action::draft;
    for (std::size_t i=2; i<args.size(); ++i) {
        const auto& arg=args[i];
        if ((action==Action::sync && arg=="--save") || (action==Action::patch && arg=="--apply"))
            request.write=true;
        else if (action==Action::sync && arg=="--accept-disk") request.accept_disk=true;
        else if (action==Action::patch && arg=="--allow-shared-rm") request.allow_shared_rm=true;
        else if (action!=Action::sync && !arg.starts_with('-') && !request.document) {
            std::ifstream input(sv::path_from_utf8(arg),std::ios::binary);
            if (!input) throw std::runtime_error("Cannot read document: "+arg);
            request.document=string(std::istreambuf_iterator<char>(input),{});
        } else throw std::invalid_argument("Invalid "+args[0]+" argument: "+arg);
    }
    const auto result=edit_project(dir,request);
    for (const auto& w : result.warnings) std::cerr << "[WARN] " << w << '\n';
    for (const auto& s : result.shared) std::cerr << "[SHARED RM] " << s << '\n';
    if (!result.backup.empty()) std::cerr << "[INFO] Backup: " << sv::utf8(result.backup) << '\n';
    if (action!=Action::patch) std::cout << result.document << '\n';
    else {
        if (!request.write) {
            ProjectTree tree(dir);
            for (const auto& [key,next] : result.changes) {
                const auto old=tree.text(key);
                unified_diff(std::cout,old.value_or(""),next.value_or(""),old?"old/"+key:"/dev/null",
                             next?"new/"+key:"/dev/null");
            }
        }
        std::cout << "[INFO] " << (request.write ? "Written: " : "Preview: ")
                  << result.changes.size() << " SV files\n";
    }
    return 0;
}

int run(const std::vector<string>& args) {
    if(args.size()==1&&args[0]=="edition"){
        std::cout<<edition::describe()<<"\n";
        return 0;
    }
    if(args.size()>1&&args[0]=="ai"&&args[1]=="diagnose")return ai_diagnosis::cli(args);
    if(args.size()>1&&args[0]=="ai"&&args[1]=="draft")return ai_draft::cli(args);
    if(args.size()>1&&args[0]=="ai"&&args[1]=="coverage-suggestions")return ai_coverage::cli(args);
    if(!args.empty()&&args[0]=="ai"){
        std::cerr<<"Only local commands are supported: ai diagnose, ai draft, ai coverage-suggestions\n";
        return 2;
    }
    if(args.size()>1&&args[0]=="scenario"&&args[1]=="run")return sim::scenario_run(args);
    if(args.size()>1&&args[0]=="scenario"&&args[1]=="shrink")return sim::sequence_shrink(args);
    if(!args.empty()&&args[0]=="evidence")return evidence_bundle::cli(args);
    if(!args.empty()&&args[0]=="coverage-merge"){
        try{return coverage_merge::cli(args);}
        catch(const std::exception& e){std::cerr<<"[ERROR] "<<e.what()<<'\n';return 1;}
    }
    if(args.size()>1&&args[0]=="coverage"&&args[1]=="gap")return coverage_gap::cli(args);
    if(!args.empty()&&args[0]=="multiclock"){
        try{return multiclock::cli(args);}catch(const std::exception& e){std::cerr<<"[ERROR] "<<e.what()<<"\n";return 1;}
    }
    if(!args.empty()&&args[0]=="coverage"){
        try{return coverage::cli(args);}
        catch(const std::exception& e){std::cerr<<"[ERROR] "<<e.what()<<'\n';return 1;}
    }
    if(!args.empty()&&args[0]=="code-coverage"){
        try{return code_coverage::cli(args);}
        catch(const std::exception& e){std::cerr<<"[ERROR] "<<e.what()<<'\n';return 1;}
    }
    if(!args.empty()&&args[0]=="parameter-sweep"){
        try{return sweep::cli(args);}
        catch(const std::exception& e){std::cerr<<"[ERROR] "<<e.what()<<'\n';return 1;}
    }
    if (!args.empty() && args.front()=="impact") return impact_cli(args);
    if (!args.empty() && args.front()=="bind") return bind_cli(args);
    if (!args.empty() && (args.front()=="scenario"||args.front()=="vectors") &&
        (std::find(args.begin(),args.end(),"--project")!=args.end() ||
         (args.size()>1&&args.front()=="scenario"&&args[1]=="verify"))) return scenarios::cli(args);
    if (!args.empty() && args.front()=="vectors") return vectors_cli(args);
    if (!args.empty() && args.front()=="scenario") {
        std::vector<string> words{"svut"};
        words.insert(words.end(),args.begin(),args.end());
        std::vector<char*> argv;
        for (auto& word:words) argv.push_back(word.data());
        argv.push_back(nullptr);
        return scenario_cli(static_cast<int>(words.size()),argv.data());
    }
    if (!args.empty() && args.front()=="uvs") {
        try { return sim::run({args.begin()+1,args.end()}); }
        catch (const std::exception& e) { std::cerr << "[ERROR] " << e.what() << '\n'; return 1; }
    }
    // Backend declarations own their --version option; do not let the
    // top-level convenience flag swallow the subcommand's capability query.
    if (!args.empty() && args.front()=="cache") {
        try{return sim::cache_cli(args);}
        catch(const std::exception& e){std::cerr<<"[ERROR] "<<e.what()<<'\n';return 1;}
    }
    if (!args.empty() && args.front()=="backend") {
        try { return backend::cli(args); }
        catch(const std::exception& e) { std::cerr << "[ERROR] " << e.what() << '\n'; return 1; }
    }
    for (const auto& arg : args) {
        if (arg == "-h" || arg == "--help") { std::cout << usage; return 0; }
        if (arg == "--version") { std::cout << "svut " SVUT_VERSION "\n"; return 0; }
    }
    try {
        if (!args.empty() && args.front()=="fixed-point") return fixed_point::cli(args);
        if (!args.empty() && args.front()=="golden") return golden::cli(args);
        if (!args.empty() && args.front()=="script-golden") return script_golden::cli(args);
        if (!args.empty() && args.front()=="protocol") return protocol::cli(args);
        if (!args.empty() && args.front()=="blueprint") return blueprint::cli(args);
        if (!args.empty() && args.front()=="project-ir") return ir::cli(args);
        if (!args.empty() && args.front()=="triage") return sim::triage(args);
        if (!args.empty() && args.front()=="manifest") return sim::manifest(args);
        if (!args.empty() && args.front()=="audit") return audit::run(args);
        if (!args.empty() && (args.front()=="sync" || args.front()=="draft" || args.front()=="patch"))
            return workbench(args);
        if (!args.empty() && args.front() == "migrate") return migrate(args);
        auto request = parse_args(args);
        if (request.check_gui && !request.gui) throw std::invalid_argument("--check-gui requires --gui");
        sim::Args launch;
        if (request.gui) {
            if (request.preview) throw std::invalid_argument("Choose --gui or --dry-run");
            launch.push_back(sv::utf8(desktop_path()));
            if (request.check_gui) launch.push_back("--self-test");
            if (request.source.empty()) {
                if (request.update || request.force || !request.options.top_module.empty())
                    throw std::invalid_argument("Generation options require -f");
                if (!request.output.empty()) launch.push_back(sv::utf8(fs::absolute(request.output)));
                return sim::execute(launch);
            }
        }
        if (request.source.empty()) throw std::runtime_error("-f/--dut_file is required");
        if (!fs::is_regular_file(request.source))
            throw std::runtime_error("DUT file does not exist: '" + sv::utf8(request.source) + "'");
        for (const auto& path : request.options.include_dirs)
            if (!fs::is_directory(path))
                throw std::runtime_error("Include directory does not exist: '" + sv::utf8(path) + "'");
        const auto dut = parse_file(request.source, request.options);
        auto& output = request.output;
        if (output.empty()) output = sv::path_from_utf8("ut_" + dut.module_name);
        ProjectTree tree(output);
        if (tree.exists() && !request.force && !request.update && !request.preview)
            throw std::runtime_error("Output directory already exists: '" + sv::utf8(output) + "'. Use --update or --force.");
        const auto plan = plan_generation(tree, dut, timestamp(), request.templates, request.force);
        for (const auto& change : plan.port_changes) std::cout << change << '\n';
        if (request.preview) preview(tree, std::cout);
        else apply(tree);
        std::cout << "[INFO] " << (request.preview ? "Preview" : "Written") << ": "
                  << tree.changes().size() << " files\n";
        if (!request.preview) report(dut, output, plan.file_count, plan.todos);
        if (request.gui) {
            launch.push_back(sv::utf8(fs::absolute(output)));
            std::cout.flush();
            return sim::execute(launch);
        }
        return 0;
    } catch (const std::invalid_argument& e) {
        std::cerr << "[ERROR] " << e.what() << '\n';
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "[ERROR] " << e.what() << '\n';
        return 1;
    }
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.push_back(svut::sv::utf8(argv[i]));
    return run(args);
}
#else
int main(int argc, char** argv) {
    return run({argv + 1, argv + argc});
}
#endif
