#include "sim/scenario_run.hpp"
#include "sim/coverage_gap.hpp"
#include "sim/scenario_event_receipt.hpp"
#include "sim/cache_explain.hpp"
#include "sim/golden_vectors.hpp"
#include "sim/golden_process.hpp"
#include "sim/judge.hpp"
#include "sim/trust_identity.hpp"
#include "core/generic_scenario.hpp"
#include "core/scenario_coverage.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>

namespace svut::sim {
namespace {
using J=ir::Json;
[[noreturn]] void bad(const string& msg){throw std::invalid_argument(msg);}
struct ScopedDirectory {
    fs::path old;
    explicit ScopedDirectory(const fs::path& path):old(fs::current_path()){fs::current_path(path);}
    ~ScopedDirectory(){std::error_code ec;fs::current_path(old,ec);}
};
struct Temp {
    fs::path path;
    Temp(){
        std::random_device r;
        for(int i=0;i<32;i++){
            path=fs::temp_directory_path()/("svut-s13-"+std::to_string(r())+"-"+std::to_string(r()));
            if(fs::create_directory(path)){
#ifndef _WIN32
                fs::permissions(path,fs::perms::owner_all,fs::perm_options::replace);
#endif
                return;
            }
        }bad("cannot create isolated scenario run directory");
    }
    ~Temp(){std::error_code ec;fs::remove_all(path,ec);}
};
void write_new(const fs::path& p,const string& bytes){
#ifdef _WIN32
    auto* out=_wfopen(p.c_str(),L"wbx");
#else
    auto* out=std::fopen(p.c_str(),"wbx");
#endif
    if(!out)bad("refusing to overwrite or unable to create "+sv::utf8(p));
    auto count=std::fwrite(bytes.data(),1,bytes.size(),out);
    auto closed=std::fclose(out);
    if(count!=bytes.size()||closed){std::error_code ec;fs::remove(p,ec);bad("incomplete new file "+sv::utf8(p));}
}
string read(const fs::path& p,std::size_t max){
    if(!fs::is_regular_file(p)||fs::file_size(p)>max)bad("missing or invalid actual simulator audit receipt");
    std::ifstream in(p,std::ios::binary);string data((std::istreambuf_iterator<char>(in)),{});
    if(in.bad()||data.size()>max)bad("invalid audit receipt read");return data;
}
string pin(const J& handshake,const char* name){
    auto it=handshake.find(name);return it!=handshake.end()&&it->is_string()?it->get<string>():"-";
}
string request_mask(const J& layout){
    const auto& h=layout.at("handshake");auto width=layout.at("word_bits").get<unsigned>();std::vector<bool> bits(width);
    std::set<string> owned;
    for(auto key:{"request_valid","request_epoch","request_seq"}){auto n=pin(h,key);if(n!="-")owned.insert(n);}
    for(const auto& name:h.value("request_payload",J::array()))owned.insert(name.get<string>());
    for(const auto& f:layout.at("fields"))if(f.at("role")=="data"&&owned.contains(f.at("name").get<string>()))
        for(unsigned i=0;i<f.at("width").get<unsigned>();i++)bits[f.at("offset").get<unsigned>()+i]=true;
    string result;for(unsigned n=(width+3)/4;n;n--){unsigned x=0;for(unsigned j=0;j<4&&4*(n-1)+j<width;++j)
        if(bits[4*(n-1)+j])x|=1u<<j;result+="0123456789abcdef"[x];}
    return result;
}
// Confirm the separately emitted independent F06 trailer, not just the
// external vector's own key list. Raw checked is intentionally zero: the
// physical sampler deferred comparison without inventing RM results.
bool offline_floor(const audit::Result& raw,const golden::CaptureResult& result){
    if(raw.obligations.size()!=result.obligations.size()||!raw.fields.empty())return false;
    for(const auto& r:raw.obligations){
        auto row=std::find_if(result.obligations.begin(),result.obligations.end(),[&](const auto& o){
            return o.channel==r.channel&&o.beat==r.beat&&o.name==r.name;});
        if(row==result.obligations.end()||r.required!=row->required||r.missed!=r.required||r.checked||r.unknown||r.diff||
           r.unreached!=row->unreached||r.waived!=row->waived||r.mask!=row->mask||r.reason!=row->reason)return false;
    }
    return !raw.obligations.empty();
}
struct OfflineOutcome {J report;bool pass=false;};
OfflineOutcome finish_offline(const golden::Vectors& vectors,const fs::path& capture,const fs::path& rawPath,
    const string& captureDigest,const J& l,const golden::RunIdentity& run,bool explicit_simulator,
    const golden::ProcessCapture& physical,int rc,const string& receiptError,const string& identityError,
    const std::optional<string>& deferred={}){
            golden::CaptureResult comparison;
            audit::Result raw;
            raw.verdict="UNVERIFIED";raw.reason="original bounded transcript unavailable";
            bool floor=false,originalVerified=false;
            if(!physical.overflow){
                std::ifstream stream(capture,std::ios::binary);comparison=golden::compare_capture(vectors,stream,run,l.at("clock").at("name").get<string>(),l.at("handshake").at("mode")=="fixed_latency",deferred);
                std::ifstream rawStream(capture,std::ios::binary);string digest;
                raw=audit::read(rawStream,&digest);
                originalVerified=!captureDigest.empty()&&digest==captureDigest&&sha256_file(capture)==digest&&sha256_file(rawPath)==digest;
                floor=offline_floor(raw,comparison);
            }else comparison.report=J{{"schema","svut.golden.capture-result.v1"},{"audit","INVALID"},{"issues",J::array({J{{"kind","CAPTURE_LIMIT"},{"reason","original transcript exceeded 128MiB; no truncated evidence certified"}}})}};
            auto& final=comparison.report;
            final["formal_signoff"]=false;
            final["qualification"]=explicit_simulator?"explicit_harness_limited":"canonical_stamped_offline_golden_limited";
            final["golden_sha256"]=vectors.file_sha256;
            final["canonical_binding"]=vectors.identity;
            final["raw_capture_sha256"]=captureDigest.empty()?J(nullptr):J(captureDigest);
            final["raw_capture"]=captureDigest.empty()?J(nullptr):J(sv::utf8(rawPath.filename()));
            final["raw_audit"]=audit::as_json(raw);
            final["independent_floor_match"]=floor;
            final["raw_log_verified"]=originalVerified;
            final["runtime_receipt_valid"]=receiptError.empty();
            final["runtime_receipt_error"]=receiptError.empty()?J(nullptr):J(receiptError);
            final["identity_error"]=identityError.empty()?J(nullptr):J(identityError);
            final["timeout"]=physical.timeout;
            final["capture_overflow"]=physical.overflow;
            final["raw_capture_truncated"]=physical.overflow;
            const bool properRaw=raw.offline_pending&&raw.offline_capture_complete&&raw.saw_terminal&&
                raw.verdict=="INCOMPLETE"&&raw.sources.empty()&&raw.events.complete()&&raw.events.run==run.run&&raw.events.task==run.task;
            const bool pass=comparison.complete&&comparison.physical_identity_verified&&properRaw&&floor&&originalVerified&&receiptError.empty()&&identityError.empty()&&!rc&&!physical.timeout&&!raw.timeout;
            // A diagnostic match is not allowed to repair physical/SVA/tool
            // failure. Exact original evidence plus the independent floor
            // are required before combining the matcher with E01 judgment.
            if(!pass){
                if(raw.verdict=="INVALID"||physical.overflow||!originalVerified||!identityError.empty()||final.value("physical_identity_mismatch",false))final["audit"]="INVALID";
                else if(raw.verdict=="FAIL"||rc||physical.timeout||raw.timeout)final["audit"]="FAIL";
                else if((!properRaw||!floor||!receiptError.empty())&&final.at("audit")!="INVALID")final["audit"]="INCOMPLETE";
                if(final.at("audit")=="COMPLETE")final["audit"]="INCOMPLETE";
            }
            audit::Result combined=raw;combined.obligations=comparison.obligations;combined.verdict=final.at("audit").get<string>();
            combined.reason=pass?"independent offline golden comparisons complete; limited qualification":"offline golden or original physical evidence is incomplete or failed";
            if(!pass)combined.sources.push_back({"F08",combined.verdict,0,1});
            judge::Context ctx;ctx.qualification="LIMITED";ctx.expected_event_run=run.run;ctx.expected_event_task=run.task;
            ctx.execution=physical.timeout||raw.timeout?judge::Execution::Timeout:rc?judge::Execution::Failed:judge::Execution::Success;
            final["judgment"]=J::parse(judge::evaluate(combined,ctx).json());
            final["combined_audit"]=audit::as_json(combined);
    return {std::move(final),pass};
}
constexpr const char* build_stamp=".svut-scenario-build.json";
J verified_build(const fs::path& cwd){
    const auto path=cwd/build_stamp;
    if(!fs::is_regular_file(fs::symlink_status(path)))bad("missing canonical scenario build proof; run make comp using the current svut (unresolved inputs or incomplete C/DPI dependency closure cannot be certified)");
    const auto proof=ir::parse(read(path,256*1024),"scenario build proof");
    if(proof.value("schema",string{})!="svut.scenario.build.v1")bad("unknown scenario build proof; rebuild");
    const auto input=proof.at("inputs");
    const auto args=input.at("argv").get<Args>();
    const auto current=scenario_build_snapshot(cwd,args);
    if(current.empty()||ir::parse(current,"current scenario compile inputs")!=input)
        bad("canonical scenario build inputs changed or cannot be proven (RTL/includes/defines/RM/rules/IR/DPI); rebuild");
    const auto executable=cwd/"uvsim";
    if(!fs::is_regular_file(fs::symlink_status(executable)))bad("canonical simulator must be a regular compiled executable");
    const auto binary=executable_id(executable),key=proof.at("cache_key").get<string>();
    if(binary.empty()||proof.at("binary_id").get<string>()!=binary||
       proof.at("binary_sha256").get<string>()!=sha256_file(executable)||!native_cache_material_matches(cwd,key,binary,args))
        bad("canonical scenario build executable/stamp changed; rebuild");
    return proof;
}
}
string scenario_build_snapshot(const fs::path& cwd,const Args& command) try{
    if(!fs::is_regular_file(cwd/"../svut.project.json")||!fs::is_regular_file(cwd/"../tb/env/dut_scenario.svh"))return {};
    if(command.empty()||command.size()>4096)return {};
    for(const auto& arg:command)if(arg.size()>4096)return {};
    auto project=fs::canonical(cwd/"..");auto binding=scenarios::binding(project);
    auto key=scenario_build_key(cwd,command);if(key.empty())return {};
    // binding() also verifies all reviewed IR material and the saved source
    // inventory. Capture the real current document, not its claimed identity.
    auto out=J{{"argv",command},{"ir_sha256",binding.layout.at("ir_sha256")},
        {"compile_identity",binding.layout.at("compile_identity")},
        {"source_inventory_sha256",binding.layout.at("source_inventory_sha256")},{"graph_key",key}}.dump();
    return out.size()<=200*1024?out:string{};
}catch(const std::exception&){return {};}
bool scenario_build_matches(const fs::path& cwd,const string& snapshot,const string& key,const string& binary)try{
    if(snapshot.empty()||key.empty()||binary.empty())return false;
    auto proof=verified_build(cwd);auto original=proof.at("inputs"),requested=ir::parse(snapshot,"scenario compile snapshot");
    // The strict graph and .uvs-key deliberately exclude compile logfile
    // paths. Keep the real original argv in the receipt, but do not trigger
    // recompilation solely because a new run uses another LOG_DIR.
    original.erase("argv");requested.erase("argv");
    return original==requested&&proof.at("cache_key").get<string>()==key&&proof.at("binary_id").get<string>()==binary;
}catch(const std::exception&){return false;}
void clear_scenario_build_stamp(const fs::path& cwd){
    fs::remove(cwd/build_stamp);
}
void record_scenario_build(const fs::path& cwd,const string& snapshot,const string& key,const string& binary){
    if(snapshot.empty()||key.empty()||binary.empty()||!native_cache_matches(cwd,key,binary))return;
    const auto data=J{{"schema","svut.scenario.build.v1"},{"inputs",ir::parse(snapshot,"actual compile snapshot")},
        {"cache_key",key},{"binary_id",binary},{"binary_sha256",sha256_file(cwd/"uvsim")}}.dump(2)+"\n";
    // Publish with one rename on this filesystem after all proof fields have
    // been written and closed. No cache-only invocation may invent a receipt.
    std::random_device r;fs::path staging;
    for(int n=0;n<32;++n){auto candidate=cwd/(".svut-scenario-build-"+std::to_string(r()));if(fs::create_directory(candidate)){staging=candidate;break;}}
    if(staging.empty())bad("cannot stage canonical scenario compile proof");
    try{auto file=staging/"proof";write_new(file,data);fs::rename(file,cwd/build_stamp);fs::remove(staging);}
    catch(...){std::error_code ec;fs::remove_all(staging,ec);throw;}
}
namespace {
J trial_scope(const J& observed,const J& layout,const string& binary,const J& proof,bool explicit_simulator){
    if(!trust::valid(observed)||observed.at("project_id").get<string>().empty()||
       observed.at("parameter_id").get<string>().empty())bad("R04 actual source scope unavailable");
    for(const auto& problem:observed.at("problems")){
        // An explicitly selected local actual harness is LIMITED, and its
        // run does not require UVS. Everything else remains a scope blocker.
        if(!explicit_simulator||
           (problem!="uvs 工具未找到"&&problem!="外部场景驱动仅激励回放，非正式签核"))
            bad("R04 unresolved source/tool scope: "+problem.get<string>());
    }
    auto stable=observed;stable.erase("version");stable["categories"].erase("scenario");
    return J{{"schema","svut.scenario.trial.scope.v1"},{"source",stable},
        {"project_id",layout.at("project_id")},{"compile_identity",layout.at("compile_identity")},
        {"ir_sha256",layout.at("ir_sha256")},{"parameter_identity",layout.at("parameter_identity")},
        {"seed",layout.at("seed")},{"simulator_sha256",binary},
        {"build_proof_sha256",explicit_simulator?J(nullptr):J(sha256(proof.dump()))}};
}
bool scenario_wait_timeout(const fs::path& log){
    constexpr std::string_view marker="[S13] Bounded wait_ready timed out";
    std::ifstream in(log,std::ios::binary);std::array<char,4096> bytes{};string tail;
    while(in){
        in.read(bytes.data(),bytes.size());auto n=in.gcount();if(n<=0)break;
        tail.append(bytes.data(),static_cast<size_t>(n));
        if(tail.find(marker)!=string::npos)return true;
        if(tail.size()>marker.size())tail.erase(0,tail.size()-marker.size());
    }return false;
}
int scenario_run_impl(const Args& args,const std::optional<string>& deferred,J* returnReceipt,const ScenarioTrial* trial=nullptr){
    try{
        if(args.size()<4)bad("svut scenario run PROJECT BUNDLE --audit NEW.json [--golden VECTORS] [--sim EXECUTABLE] [--case TC]");
        auto project=fs::canonical(sv::path_from_utf8(args[2]));auto bundle=fs::canonical(sv::path_from_utf8(args[3]));
        fs::path simulator=project/"sim/uvsim",audit,goldenPath,rawPath;
#ifdef _WIN32
        simulator=project/"sim/uvsim.exe";
#endif
        string testcase="tc_sanity";bool explicit_simulator=false;std::set<string> options;
        for(size_t i=4;i<args.size();++i){auto key=args[i];if(!options.insert(key).second||++i==args.size())bad("duplicate/missing scenario run option: "+key);
            if(key=="--audit")audit=fs::absolute(sv::path_from_utf8(args[i]));else if(key=="--golden")goldenPath=fs::canonical(sv::path_from_utf8(args[i]));else if(key=="--sim"){simulator=fs::absolute(sv::path_from_utf8(args[i]));explicit_simulator=true;}else if(key=="--case")testcase=args[i];else bad("unknown scenario run option: "+key);}
        if(audit.empty()||fs::exists(audit))bad("new --audit output required");
        if(deferred&&!goldenPath.empty())bad("deferred capture cannot supply preexisting golden");
        if(!goldenPath.empty()||deferred){
            rawPath=audit;rawPath+=".f08.log";
            if(fs::exists(rawPath)||fs::is_symlink(fs::symlink_status(rawPath)))bad("new F08 raw capture path required");
        }
        if(testcase=="all"||testcase.empty()||!std::all_of(testcase.begin(),testcase.end(),sv::word))bad("one explicit testcase required");
        if(!fs::is_regular_file(simulator))bad("compile formal simulator before scenario run");
        // Revalidate the exact current IR and both data files; never trust a
        // user-supplied layout checksum, width, row count, or seed.
        auto product=scenarios::verify(project,bundle);
        const auto gapApplication=coverage_gap::application(project,bundle);
        if(!gapApplication.is_null()&&gapApplication.at("layout_sha256")!=product.layout.at("layout_sha256"))
            bad("coverage gap application layout differs from actual replay");
        const bool eventProgram=product.layout.at("schema_minor")==1;
        // Retain original, bounded physical evidence for opted-in static
        // coverage projects. Ordinary legacy S13 behavior stays byte-for-byte
        // (no new capture/receipt fields or return qualification).
        const bool retainCoverage=!eventProgram&&!trial&&goldenPath.empty()&&!deferred&&
            coverage::enabled(ir::load(project));
        if(retainCoverage){
            rawPath=audit;rawPath+=".coverage.log";
            if(fs::exists(rawPath)||fs::is_symlink(fs::symlink_status(rawPath)))bad("new C01/C02 raw capture path required");
        }

        if(trial){
            if(eventProgram||!goldenPath.empty()||deferred)bad("R04 trial requires static native stimulus without offline golden");
            rawPath=audit;rawPath+=".r04.log";
            if(fs::exists(rawPath)||fs::is_symlink(fs::symlink_status(rawPath)))bad("new R04 original capture path required");
        }
        if(eventProgram){
            if(!goldenPath.empty()||deferred)bad("dynamic handshake plans are not static F07/F08/F11 golden input");
            if(!fs::is_regular_file(project/"tb/env/dut_scenario_events.svh")||product.program.empty())
                bad("actual event VM missing; regenerate/review canonical environment");
            rawPath=audit;rawPath+=".s05.log";
            if(fs::exists(rawPath)||fs::is_symlink(fs::symlink_status(rawPath)))bad("new S05 raw capture path required");
        }
        if(!fs::is_regular_file(project/"tb/env/dut_scenario.svh"))bad("formal scenario replay decoder missing; regenerate/review the project");
        std::optional<golden::Vectors> vectors;J deferredIdentity;
        if(!goldenPath.empty()||deferred){
            const auto mode=product.layout.at("handshake").at("mode").get<string>();
            if(mode!="ordered_tagged"&&mode!="ordered_untagged"&&mode!="fixed_latency")
                bad("F08 production requires authoritative single-domain ACCEPT/COMPLETE/CANCEL keys");
            if(deferred){
                deferredIdentity=golden::binding(project,bundle);deferredIdentity.erase("ports");
                if(read(project/"tb/env/dut_scb.sv",4*1024*1024).find("comparison_binding_kind")==string::npos)
                    bad("F11 deferred physical capture missing; regenerate/review canonical environment");
            }else vectors=golden::load(project,bundle,goldenPath);
            if(read(project/"tb/env/dut_scb.sv",4*1024*1024).find("[SVUT_F08_BEGIN_V1]")==string::npos)
                bad("F08 physical capture missing; regenerate/review the canonical environment");
        }
        J proof;
        if(!explicit_simulator)proof=verified_build(project/"sim");
        const auto simulator_sha=sha256_file(simulator);
        Temp tmp;auto memh=tmp.path/scenarios::memh_name,receipt=tmp.path/"actual.json";
        write_new(memh,product.memh);const auto& l=product.layout;const auto& h=l.at("handshake");
        Args command={sv::utf8(simulator),"+TC="+testcase,
            "+SVUT_SCENARIO_MEMH="+sv::utf8(memh),"+SVUT_SCENARIO_AUDIT="+sv::utf8(receipt),
            "+SVUT_SCENARIO_LAYOUT="+l.at("layout_sha256").get<string>(),
            "+SVUT_SCENARIO_INTERFACE="+l.at("compiled_interface_sha256").get<string>(),
            "+SVUT_SCENARIO_ROWS="+l.at("total_cycles").dump(),
            "+SVUT_SCENARIO_WIDTH="+l.at("word_bits").dump(),
            "+SVUT_SCENARIO_HASH="+l.at("runtime_fnv64").get<string>(),
            "+SVUT_SCENARIO_BUDGET="+l.at("maximum_runtime_ticks").dump(),
            "+SVUT_SCENARIO_REQ_VALID="+pin(h,"request_valid"),
            "+SVUT_SCENARIO_REQ_READY="+pin(h,"request_ready"),
            "+SVUT_SCENARIO_RSP_READY="+pin(h,"response_ready"),
            "+SVUT_SCENARIO_FLUSH="+pin(h,"flush"),
            "+SVUT_SCENARIO_REQ_MASK="+request_mask(l),
            "+SVUT_EVENT_RUN="+sv::utf8(tmp.path.filename()),
            "+SVUT_EVENT_TASK="+testcase+"_"+l.at("seed").get<string>()};
        fs::path program;
        if(eventProgram){
            program=tmp.path/scenarios::program_name;write_new(program,product.program);
            const auto& p=l.at("program");
            command.push_back("+SVUT_SCENARIO_PROGRAM="+sv::utf8(program));
            command.push_back("+SVUT_SCENARIO_PROGRAM_ID="+p.at("program_sha256").get<string>());
            command.push_back("+SVUT_SCENARIO_PROGRAM_WORDS="+p.at("words").dump());
            command.push_back("+SVUT_SCENARIO_PROGRAM_HASH="+p.at("runtime_fnv64").get<string>());
            command.push_back("+SVUT_SCENARIO_RSP_VALID="+pin(h,"response_valid"));
        }
        if(!explicit_simulator){command.push_back("-fixed_seed");command.push_back(l.at("seed").get<string>());}
        const golden::RunIdentity run{sv::utf8(tmp.path.filename()),testcase+"_"+l.at("seed").get<string>()};
        const bool offline=vectors.has_value()||deferred.has_value();
        if(offline){
            const auto& identity=deferred?deferredIdentity:vectors->identity;
            command.push_back("+SVUT_OFFLINE_GOLDEN");
            command.push_back("+SVUT_GOLDEN_PARAM="+identity.at("parameter_set_id").get<string>());
            command.push_back("+SVUT_GOLDEN_SCENE="+identity.at("scene_layout_sha256").get<string>());
            if(deferred){command.push_back("+SVUT_OFFLINE_SCRIPT");command.push_back("+SVUT_SCRIPT_PLAN_SHA="+*deferred);}
            else command.push_back("+SVUT_GOLDEN_SHA="+vectors->file_sha256);
        }
        // U04 uses the actual verified scenario directory, not any unrelated
        // exported .stim files. This identity receipt remains stimulus-only;
        // it is not an E01 formal result or a new Studio launch route.
        trust::Request trustRequest;
        trustRequest.project=project;trustRequest.bundle=bundle;trustRequest.simulator=simulator;
        trustRequest.explicitHarness=explicit_simulator;trustRequest.profile="scenario/0/0";
        trustRequest.cases={testcase};
        for(const auto* key:{"PATH","DEFINES","INC_DIRS","EXTRA_ARGS","VERBOSITY","VERDI_HOME","LD_LIBRARY_PATH",
                            "WAVE","COV","MAKEFLAGS","GNUMAKEFLAGS","MFLAGS","MAKEFILES","SKIP_COMP","MAKEOVERRIDES","SVUT"})
            if(const auto* value=std::getenv(key))trustRequest.environment[key]=value;
        if(const auto* own=std::getenv("SVUT");own&&*own)trustRequest.cli=own;
#ifdef __linux__
        {std::error_code ec;auto path=fs::read_symlink("/proc/self/exe",ec);if(!ec)trustRequest.cli=sv::utf8(path);}
#endif
        if(!explicit_simulator){
            trustRequest.compileArgs=proof.at("inputs").at("argv").get<Args>();
            trustRequest.originalCompileKey=proof.at("cache_key").get<string>();
            trustRequest.originalBinaryDigest=sha256(proof.at("binary_id").get<string>());
        }
        auto trustPre=trustRequest;trustPre.observeBuild=false;
        const auto trustBefore=trust::capture(trustPre).identity;
        J frozenScope;
        if(trial){
            frozenScope=trial_scope(trustBefore,l,simulator_sha,proof,explicit_simulator);
            if(!trial->expected_scope.is_null()&&frozenScope!=trial->expected_scope){
                if(returnReceipt)*returnReceipt=J{{"status","STALE"},{"error","actual source/tool/parameter scope changed before simulator launch"},{"trial_scope",frozenScope},{"launched",false}};
                return 1;
            }
        }
        int rc;
        golden::ProcessCapture physical;
        auto capture=tmp.path/(trial?"r04-capture.log":eventProgram?"s05-capture.log":"f08-capture.log");
        {
            ScopedDirectory cwd(project/"sim");
            if(trial){
                using namespace std::chrono;
                auto remaining=duration_cast<milliseconds>(trial->deadline-steady_clock::now());
                if(remaining<=milliseconds(0)){
                    if(returnReceipt)*returnReceipt=J{{"status","BUDGET_EXHAUSTED"},{"launched",false}};
                    return 1;
                }
                physical=golden::capture_process(command,capture,std::min(remaining,milliseconds(600000)),trial->byte_limit);
                rc=physical.exit_code;
            }else if(offline||eventProgram||retainCoverage){physical=golden::capture_process(command,capture);rc=physical.exit_code;}
            else rc=execute(command);
        }
        // Retain the exact original bounded transcript even when the
        // physical DUT failed before the S13 completion receipt.
        string captureDigest;
        if(offline||eventProgram||trial||retainCoverage){
            if(fs::file_size(capture)>golden::capture_limit)bad("original transcript exceeds bounded capture");
            captureDigest=sha256_file(capture);
            if(!fs::copy_file(capture,rawPath,fs::copy_options::none)||sha256_file(rawPath)!=captureDigest)
                bad("unable to persist identical original raw capture");
        }
        J actual;string receiptError,identityError;
        try{
            if(sha256_file(memh)!=l.at("memh_sha256").get<string>())bad("actual run input changed");
            actual=ir::parse(read(receipt,64*1024),"actual scenario run receipt");
            if(eventProgram){
                if(sha256_file(program)!=l.at("program").at("program_sha256").get<string>()||
                   actual.value("schema",string{})!="svut.scenario.run.v2"||actual.at("layout_sha256")!=l.at("layout_sha256")||
                   actual.at("program_sha256")!=l.at("program").at("program_sha256")||actual.at("rows")!=l.at("total_cycles")||
                   !actual.at("ticks").is_number_unsigned()||actual.at("ticks")>l.at("maximum_runtime_ticks"))
                    bad("actual event program or stop receipt disagrees with reviewed input");
            }else if(actual.value("schema",string{})!="svut.scenario.run.v1"||
               actual.at("layout_sha256")!=l.at("layout_sha256")||
               actual.at("runtime_fnv64")!=l.at("runtime_fnv64")||
               actual.at("rows")!=l.at("total_cycles")||
               !actual.at("ticks").is_number_unsigned()||actual.at("ticks")<l.at("total_cycles")||
               actual.at("ticks")>l.at("maximum_runtime_ticks")||!actual.at("accepted").is_number_unsigned()||actual.at("accepted")>actual.at("ticks"))
                bad("runtime replay receipt contradicts reviewed scenario");
        }catch(const std::exception& e){
            if(!offline&&!eventProgram&&!trial&&!retainCoverage)throw;
            receiptError=e.what();
            actual=J{{"schema",eventProgram?"svut.scenario.run.v2":"svut.scenario.run.v1"},{"layout_sha256",l.at("layout_sha256")},
                {"receipt_missing_or_invalid",true}};
        }
        // Reopen product and project after execution; no success if the
        // formal input moved while the compiled backend was executing.
        try{
            if(scenarios::verify(project,bundle).layout!=l)bad("scenario identity changed during run");
            if(coverage_gap::application(project,bundle)!=gapApplication)bad("coverage gap application changed during run");
            if(sha256_file(simulator)!=simulator_sha)bad("simulator executable changed during replay");
            if(!explicit_simulator&&verified_build(project/"sim")!=proof)bad("canonical build proof changed during replay");
            if(vectors&&sha256_file(goldenPath)!=vectors->file_sha256)bad("original golden vector changed during replay");
        }catch(const std::exception& e){if(!offline&&!eventProgram&&!trial&&!retainCoverage)throw;identityError=e.what();}
        actual["build_profile"]=explicit_simulator?"explicit_external_harness":"canonical_stamped_uvs";
        actual["simulator_sha256"]=simulator_sha;
        actual["build_graph_sha256"]=explicit_simulator?J(nullptr):proof.at("inputs").at("graph_key");
        actual["qualification"]="stimulus_only";
        actual["process_exit"]=rc;actual["execution"]=rc?"failed":"completed";
        actual["seed"]=l.at("seed");actual["scenario_seed"]=l.at("seed");
        actual["backend_seed_requested"]=explicit_simulator?J(nullptr):l.at("seed");
        actual["backend_seed_observed"]=nullptr; // No backend-specific seed receipt here.
        actual["project_id"]=l.at("project_id");
        actual["compile_identity"]=l.at("compile_identity");
        actual["verification_scope"]="stimulus_replay_receipt; formal F06 verdict requires backend audit";
        try{
            const auto trustAfter=trust::capture(trustRequest);
            actual["trustIdentity"]=trust::run_proof(run.run,trustBefore,trustAfter.identity,trustAfter.build);
            if(trial&&trial_scope(trustAfter.identity,l,simulator_sha,proof,explicit_simulator)!=frozenScope)
                bad("R04 actual source/tool/parameter scope changed during simulation");
        }catch(const std::exception& e){if(!offline&&!eventProgram&&!trial&&!retainCoverage)throw;identityError=e.what();}
        if(trial){
            audit::Result raw;raw.verdict="UNVERIFIED";raw.reason="original bounded physical transcript unavailable";
            bool originalVerified=false;
            if(!physical.overflow){
                std::ifstream stream(rawPath,std::ios::binary);string digest;
                raw=audit::read(stream,&digest);
                originalVerified=!captureDigest.empty()&&digest==captureDigest&&sha256_file(capture)==digest&&sha256_file(rawPath)==digest;
            }
            const bool waitTimeout=rc&&scenario_wait_timeout(rawPath);
            const bool scope=originalVerified&&receiptError.empty()&&identityError.empty()&&!rc&&!physical.timeout&&!physical.overflow&&
                !raw.timeout&&!waitTimeout&&raw.events.complete()&&raw.saw_terminal&&raw.events.run==run.run&&raw.events.task==run.task;
            actual["trial_scope"]=frozenScope;actual["trial_scope_verified"]=scope;
            actual["raw_audit"]=audit::as_json(raw);actual["capture_sha256"]=captureDigest;
            actual["capture_file"]=sv::utf8(rawPath.filename());actual["run_id"]=run.run;actual["task_id"]=run.task;
            actual["raw_log_verified"]=originalVerified;actual["capture_timeout"]=physical.timeout||raw.timeout||waitTimeout;
            actual["capture_overflow"]=physical.overflow;actual["runtime_receipt_error"]=receiptError;
            actual["identity_error"]=identityError;actual["qualification"]="shrink_trial_limited";actual["formal_signoff"]=false;
            actual["launched"]=true;actual["execution"]=scope?"completed":"failed";
            judge::Context ctx;ctx.qualification="LIMITED";ctx.expected_event_run=run.run;ctx.expected_event_task=run.task;
            ctx.execution=physical.timeout||raw.timeout||waitTimeout?judge::Execution::Timeout:rc?judge::Execution::Failed:judge::Execution::Success;
            if(!scope&&raw.verdict=="COMPLETE"){raw.verdict="INVALID";raw.reason="R04 original runtime proof incomplete";}
            actual["judgment"]=J::parse(judge::evaluate(raw,ctx).json());
            if(!scope||raw.verdict!="COMPLETE")rc=1;
        }else if(eventProgram){
            audit::Result raw;raw.verdict="UNVERIFIED";raw.reason="original bounded physical transcript unavailable";
            scenario_receipt::Result schedule;
            schedule.report={{"status","UNVERIFIED"},{"reason","PHYSICAL_PROOF_UNVERIFIED"},{"prefix_verified",false}};
            bool originalVerified=false;
            if(!physical.overflow){
                std::ifstream stream(rawPath,std::ios::binary);string digest;
                raw=audit::read(stream,&digest);
                originalVerified=!captureDigest.empty()&&digest==captureDigest&&sha256_file(capture)==digest&&sha256_file(rawPath)==digest;
                std::ifstream trace(rawPath,std::ios::binary);
                schedule=scenario_receipt::review(product,trace,actual,raw,run.run,run.task);
                originalVerified=originalVerified&&sha256_file(rawPath)==digest;
            }
            const bool valid=schedule.verified&&originalVerified&&receiptError.empty()&&identityError.empty()&&!physical.overflow;
            const bool pass=valid&&schedule.complete&&raw.verdict=="COMPLETE"&&!rc&&!physical.timeout&&!raw.timeout;
            actual["schedule"]=std::move(schedule.report);
            actual["raw_audit"]=audit::as_json(raw);
            actual["capture_file"]=sv::utf8(rawPath.filename());actual["capture_sha256"]=captureDigest;
            actual["run_id"]=run.run;actual["task_id"]=run.task;
            actual["capture_overflow"]=physical.overflow;actual["capture_timeout"]=physical.timeout;
            actual["raw_log_verified"]=originalVerified;actual["runtime_receipt_error"]=receiptError;actual["identity_error"]=identityError;
            actual["qualification"]="handshake_event_limited";
            actual["verification_scope"]="actual S05 wire events, original P08/F06/E03; backend qualification limited";
            actual["formal_signoff"]=false;
            if(!valid){
                actual["schedule"]["prefix_verified"]=false;
                actual["schedule"]["status"]="UNVERIFIED";
                actual["schedule"]["reason"]="PHYSICAL_PROOF_UNVERIFIED";
                // The original raw prefix is retained for diagnosis, but
                // its stale/invalid applicability cannot credit coverage or
                // make an independently replayed resource trace current.
                if(actual["schedule"].contains("cover"))
                    for(auto& item:actual["schedule"]["cover"]){item["hit"]=false;item["physical_event"]=nullptr;}
                if(actual["schedule"].contains("parallel"))actual["schedule"]["parallel"]["proof_verified"]=false;
                raw.verdict="INVALID";raw.reason="dynamic event plan source, actual wire trace or original receipt cannot be proven";
                raw.sources.push_back({"S05","SCENE_PHYSICAL_PROOF_UNVERIFIED",0,1});
            }else if(!schedule.complete&&raw.verdict=="COMPLETE"){
                raw.verdict="FAIL";raw.reason="actual bounded event plan stopped";
                raw.sources.push_back({"S05","SCENE_STOPPED",0,1});
            }
            judge::Context ctx;ctx.qualification="LIMITED";ctx.expected_event_run=run.run;ctx.expected_event_task=run.task;
            ctx.execution=physical.timeout||raw.timeout?judge::Execution::Timeout:rc?judge::Execution::Failed:judge::Execution::Success;
            actual["judgment"]=J::parse(judge::evaluate(raw,ctx).json());
            actual["execution"]=pass?"completed":"failed";rc=pass?0:1;
        }else if(retainCoverage){
            audit::Result raw;raw.verdict="UNVERIFIED";raw.reason="original bounded physical transcript unavailable";
            bool originalVerified=false;
            if(!physical.overflow){
                std::ifstream stream(rawPath,std::ios::binary);string digest;
                raw=audit::read(stream,&digest);
                originalVerified=!captureDigest.empty()&&digest==captureDigest&&sha256_file(capture)==digest&&sha256_file(rawPath)==digest;
            }
            const bool scope=originalVerified&&receiptError.empty()&&identityError.empty()&&!physical.timeout&&!physical.overflow&&
                !raw.timeout&&raw.events.complete()&&raw.saw_terminal&&raw.events.run==run.run&&raw.events.task==run.task;
            actual["raw_audit"]=audit::as_json(raw);actual["capture_sha256"]=captureDigest;
            actual["capture_file"]=sv::utf8(rawPath.filename());actual["run_id"]=run.run;actual["task_id"]=run.task;
            actual["raw_log_verified"]=originalVerified;actual["capture_timeout"]=physical.timeout||raw.timeout;
            actual["capture_overflow"]=physical.overflow;actual["runtime_receipt_error"]=receiptError;actual["identity_error"]=identityError;
            actual["qualification"]="stimulus_coverage_limited";actual["formal_signoff"]=false;
            actual["coverage_capture_scope_verified"]=scope;
            judge::Context ctx;ctx.qualification="LIMITED";ctx.expected_event_run=run.run;ctx.expected_event_task=run.task;
            ctx.execution=physical.timeout||raw.timeout?judge::Execution::Timeout:rc?judge::Execution::Failed:judge::Execution::Success;
            if(!scope&&raw.verdict=="COMPLETE"){raw.verdict="INVALID";raw.reason="coverage capture scope unverified";}
            actual["judgment"]=J::parse(judge::evaluate(raw,ctx).json());
            // Stimulus replay isn't formal sign-off: original verdict retained.
            // A malformed/incomplete capture cannot be reported as a valid run.
            if(!scope||raw.verdict!="COMPLETE"||rc){actual["execution"]="failed";rc=1;}
        }else if(vectors){
            auto outcome=finish_offline(*vectors,capture,rawPath,captureDigest,l,run,explicit_simulator,physical,rc,receiptError,identityError);
            actual["golden_match"]=outcome.pass;actual["f08"]=std::move(outcome.report);
            actual["qualification"]="offline_golden_limited";
            actual["verification_scope"]="independent F08 offline golden comparison; backend qualification remains LIMITED";
            actual["execution"]=outcome.pass?"completed":"failed";
            if(!outcome.pass)rc=1;
        }else if(deferred){
            audit::Result raw;raw.verdict="UNVERIFIED";raw.reason="original bounded transcript unavailable";
            bool originalVerified=false;string inputError;
            if(!physical.overflow){
                std::ifstream stream(rawPath,std::ios::binary);string digest;
                raw=audit::read(stream,&digest);
                originalVerified=!captureDigest.empty()&&digest==captureDigest&&sha256_file(capture)==digest&&sha256_file(rawPath)==digest;
                try{
                    std::ifstream inputs(rawPath,std::ios::binary);
                    (void)golden::script_input_evidence(project,bundle,inputs,run,*deferred);
                }catch(const std::exception& e){inputError=e.what();}
            }
            const bool properRaw=raw.offline_pending&&raw.offline_capture_complete&&raw.saw_terminal&&
                raw.verdict=="INCOMPLETE"&&raw.sources.empty()&&raw.events.complete()&&raw.events.run==run.run&&raw.events.task==run.task;
            const bool pending=properRaw&&originalVerified&&receiptError.empty()&&identityError.empty()&&inputError.empty()&&
                !rc&&!physical.timeout&&!physical.overflow&&!raw.timeout;
            actual["status"]=pending?"CAPTURED_PENDING":"CAPTURE_FAILED";
            actual["golden_match"]=false;actual["formal_signoff"]=false;
            actual["qualification"]="script_golden_pending_limited";
            actual["verification_scope"]="actual input-only physical capture; approved script comparison not yet executed";
            actual["comparison_binding_kind"]="script_plan";actual["comparison_binding_sha256"]=*deferred;
            actual["raw_audit"]=audit::as_json(raw);
            actual["capture_sha256"]=captureDigest;actual["capture_file"]=sv::utf8(rawPath.filename());
            actual["capture_overflow"]=physical.overflow;actual["capture_timeout"]=physical.timeout;
            actual["input_evidence_error"]=inputError;actual["identity_error"]=identityError;actual["runtime_receipt_error"]=receiptError;
            actual["run_id"]=run.run;actual["task_id"]=run.task;
            actual["simulator_path"]=sv::utf8(fs::canonical(simulator));
            actual["build_proof_sha256"]=explicit_simulator?J(nullptr):J(sha256(proof.dump()));
            actual["execution"]=pending?"pending_comparison":"failed";
            rc=pending?0:1;
        }
        if(!gapApplication.is_null()){
            // Do not bind a result to an approval that changed while the
            // simulator was running. The original raw evidence stays intact.
            actual["coverage_gap_application"]=identityError.empty()?gapApplication:J(nullptr);
        }
        write_new(audit,actual.dump(2)+"\n");
        if(returnReceipt)*returnReceipt=actual;else std::cout<<actual.dump(2)<<'\n';return rc?1:0;
    }catch(const std::exception& e){
        if(returnReceipt)*returnReceipt=J{{"status","CAPTURE_FAILED"},{"golden_match",false},{"formal_signoff",false},{"error",e.what()}};
        else std::cerr<<"[ERROR] scenario run: "<<e.what()<<'\n';
        return 1;
    }
}
} // internal launcher
int scenario_run(const Args& args){return scenario_run_impl(args,{},nullptr);}
J scenario_run_trial(const Args& args,const ScenarioTrial& limits){
    if(!limits.byte_limit||limits.byte_limit>golden::capture_limit)bad("invalid R04 capture cap");
    J receipt;scenario_run_impl(args,{},&receipt,&limits);return receipt;
}
J scenario_run_deferred(const Args& args,const string& plan_sha256){
    if(plan_sha256.size()!=64||plan_sha256.find_first_not_of("0123456789abcdef")!=string::npos)
        bad("invalid F11 deferred plan digest");
    J receipt;scenario_run_impl(args,plan_sha256,&receipt);return receipt;
}
J verify_deferred_capture(const fs::path& project,const fs::path& bundle,const fs::path& receipt,const fs::path& raw,
        const string& receipt_sha256,const string& raw_sha256,const string& plan_sha256){
    if(!fs::is_regular_file(fs::symlink_status(receipt))||!fs::is_regular_file(fs::symlink_status(raw))||
       fs::file_size(raw)>golden::capture_limit||sha256_file(receipt)!=receipt_sha256||sha256_file(raw)!=raw_sha256)
        bad("F11 original capture/receipt is missing or changed");
    auto actual=ir::parse(read(receipt,8*1024*1024),"F11 immutable capture receipt");
    auto scene=scenarios::verify(project,bundle);auto l=scene.layout;
    if(actual.at("status")!="CAPTURED_PENDING"||actual.at("golden_match")!=false||actual.at("formal_signoff")!=false||
       actual.at("capture_sha256")!=raw_sha256||actual.at("comparison_binding_kind")!="script_plan"||
       actual.at("comparison_binding_sha256")!=plan_sha256||actual.at("project_id")!=l.at("project_id")||
       actual.at("compile_identity")!=l.at("compile_identity")||actual.at("layout_sha256")!=l.at("layout_sha256")||
       actual.at("runtime_fnv64")!=l.at("runtime_fnv64")||actual.at("rows")!=l.at("total_cycles")||
       actual.at("seed")!=l.at("seed")||actual.at("capture_overflow")!=false||actual.at("capture_timeout")!=false||
       actual.at("process_exit")!=0||actual.at("runtime_receipt_error")!=""||actual.at("input_evidence_error")!=""||
       actual.at("identity_error")!="")bad("F11 original capture receipt does not authorize deferred comparison");
    const golden::RunIdentity run{actual.at("run_id").get<string>(),actual.at("task_id").get<string>()};
    if(!trust::valid_run(actual.at("trustIdentity"),run.run))bad("F11 original run provenance is invalid");
    auto simulator=sv::path_from_utf8(actual.at("simulator_path").get<string>());
    if(!fs::is_regular_file(fs::symlink_status(simulator))||fs::canonical(simulator)!=simulator||
       sha256_file(simulator)!=actual.at("simulator_sha256").get<string>())
        bad("F11 original simulator changed");
    const auto profile=actual.at("build_profile");
    if(profile=="canonical_stamped_uvs"){
        if(sha256(verified_build(project/"sim").dump())!=actual.at("build_proof_sha256").get<string>())
            bad("F11 original verified simulator build changed");
    }else if(profile!="explicit_external_harness")bad("F11 unknown original simulator profile");
    std::ifstream stream(raw,std::ios::binary);string digest;
    auto audited=audit::read(stream,&digest);
    if(digest!=raw_sha256||audited.verdict!="INCOMPLETE"||!audited.offline_pending||!audited.offline_capture_complete||
       !audited.saw_terminal||!audited.sources.empty()||!audited.events.complete()||
       audited.events.run!=run.run||audited.events.task!=run.task||audit::as_json(audited)!=actual.at("raw_audit"))
        bad("F11 independent original physical audit no longer matches captured pending receipt");
    std::ifstream input(raw,std::ios::binary);
    (void)golden::script_input_evidence(project,bundle,input,run,plan_sha256);
    return actual;
}
J finish_deferred_capture(const fs::path& project,const fs::path& bundle,const fs::path& receipt,const fs::path& raw,
        const fs::path& vectorsFile,const string& receipt_sha256,const string& raw_sha256,const string& plan_sha256){
    auto actual=verify_deferred_capture(project,bundle,receipt,raw,receipt_sha256,raw_sha256,plan_sha256);
    auto scene=scenarios::verify(project,bundle);
    auto vectors=golden::load(project,bundle,vectorsFile);
    const golden::RunIdentity run{actual.at("run_id").get<string>(),actual.at("task_id").get<string>()};
    auto outcome=finish_offline(vectors,raw,raw,raw_sha256,scene.layout,run,
        actual.at("build_profile")=="explicit_external_harness",golden::ProcessCapture{0,false,false},0,"","",plan_sha256);
    if(sha256_file(vectorsFile)!=vectors.file_sha256||sha256_file(receipt)!=receipt_sha256||sha256_file(raw)!=raw_sha256)
        bad("F11 original capture/golden changed during final comparison");
    return J{{"status",outcome.report.at("audit")},{"formal_signoff",false},{"golden_match",outcome.pass},
        {"qualification","script_golden_limited"},{"capture_sha256",raw_sha256},{"capture_receipt_sha256",receipt_sha256},
        {"comparison_binding_sha256",plan_sha256},{"f08",std::move(outcome.report)}};
}
}
