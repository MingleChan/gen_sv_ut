#include "sim/sequence_shrink.hpp"
#include "sim/scenario_run.hpp"
#include "sim/golden_process.hpp"
#include "sim/audit.hpp"
#include "sim/trust_identity.hpp"
#include "core/scenario_shrink.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace svut::sim {
namespace {
using J=nlohmann::json;using Selection=shrink::Selection;
using Clock=std::chrono::steady_clock;
constexpr std::uintmax_t disk_limit=512ull*1024*1024;
constexpr std::uintmax_t evidence_reserve=8ull*1024*1024; // next immutable receipt/record and final summary
constexpr unsigned max_shrink_rows=4096,max_attempts=256;
[[noreturn]] void bad(const string& why){throw std::invalid_argument(why);}
bool regular(const fs::path& p){return fs::is_regular_file(fs::symlink_status(p));}
bool inside(const fs::path& p,const fs::path& root){
    auto relative=p.lexically_relative(root);return p==root||(!relative.empty()&&!relative.is_absolute()&&*relative.begin()!="..");
}
string read_small(const fs::path& p,std::size_t bound){
    if(!regular(p)||fs::file_size(p)>bound)bad("missing or oversized regular shrink input");
    std::ifstream s(p,std::ios::binary);string result((std::istreambuf_iterator<char>(s)),{});
    if(s.bad()||result.size()>bound)bad("incomplete shrink input");return result;
}
void save_new(const fs::path& p,const string& content){
#ifdef _WIN32
    auto* file=_wfopen(p.c_str(),L"wbx");
#else
    auto* file=std::fopen(p.c_str(),"wbx");
#endif
    if(!file)bad("refusing to overwrite shrink evidence: "+sv::utf8(p));
    auto n=std::fwrite(content.data(),1,content.size(),file);auto rc=std::fclose(file);
    if(n!=content.size()||rc){std::error_code ec;fs::remove(p,ec);bad("failed writing shrink evidence");}
}
unsigned uint_arg(const string& s,unsigned minimum,unsigned maximum){
    unsigned n=0;auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||n<minimum||n>maximum)
        bad("shrink budget must be unsigned decimal in allowed range");
    return n;
}
struct Signature {
    J value;
    std::uint64_t absolute=0;
};
std::optional<Signature> actual_first_signature(const audit::Result& raw,const J& scope){
    if(raw.verdict!="FAIL"||raw.timeout||!raw.saw_terminal||!raw.events.complete()||
       !raw.events.first||raw.sources.empty()||!raw.elastic)return {};
    const auto& e=*raw.events.first;const auto& cause=raw.sources.front();
    // Never substitute an absolute cycle or a transaction number for the
    // sampled source tick. Both must be actual attributable E03 events.
    if(!e.epoch||!e.tick||!e.input_seq||!e.beat||*e.tick<*e.input_seq||e.domain.empty()||
       e.channel.empty()||e.field.empty()||cause.source.empty()||
       (cause.kind!=e.kind&&cause.kind!=e.result))return {};
    if(raw.first&&(raw.first->kind!=e.result||raw.first->channel!=e.channel||raw.first->field!=e.field))return {};
    // For compared bits require the actual complete field witness. Other
    // attributed failure types without a concrete relative key are refused.
    if(e.kind=="COMPARE"&&(!e.width||!e.expected||!e.actual||!e.mask))return {};
    const auto& source=scope.at("source");
    J sig={{"source",cause.source},{"kind",e.kind},{"result",e.result},{"domain",e.domain},
       {"channel",e.channel},{"field",e.field},{"epoch",*e.epoch},{"beat",*e.beat},
       {"parameter_set_id",source.at("parameter_id")},{"parameter_sha256",scope.at("parameter_identity")},
       {"relative_ticks",*e.tick-*e.input_seq},{"width",e.width?J(*e.width):J(nullptr)},
       {"expected",e.expected?J(*e.expected):J(nullptr)},{"actual",e.actual?J(*e.actual):J(nullptr)},
       {"mask",e.mask?J(*e.mask):J(nullptr)}};
    return Signature{std::move(sig),*e.tick};
}
struct Attempt {
    string status,id,bundle,reason;
    J signature;
    std::optional<std::uint64_t> absolute;
};
enum class Decision { Match, Reject, Unknown, Stop };
struct TrialResult { Decision decision;std::vector<Attempt> attempts; };
struct Search {
    fs::path project,originPath,planPath,output,simulator;
    string testcase,planHash,simulatorHash;
    bool explicitHarness=false;
    scenarios::Bundle origin;
    shrink::Plan plan;
    std::map<string,string> inputHashes;
    unsigned attemptLimit=0,attemptCount=0;
    Clock::time_point started,deadline;
    std::uintmax_t diskUsed=0;
    bool stale=false,budgetStop=false;
    string stopReason;
    J scope,signature;
    std::uint64_t baselineTick=0;
    J attempts=J::array();
    Selection best;
    string bestBundle="original";
    std::vector<string> confirmed;
    std::map<string,Decision> evaluated;
    unsigned legalFinal=0,definitiveFinal=0;
    J finalBlocked=J::array();

    bool current(){
        try{
            if(!regular(simulator)||sha256_file(simulator)!=simulatorHash||sha256_file(planPath)!=planHash)return false;
            for(const auto& [name,digest]:inputHashes)
                if(!regular(originPath/name)||sha256_file(originPath/name)!=digest)return false;
            return scenarios::verify(project,originPath).layout==origin.layout;
        }catch(...){return false;}
    }
    bool budget(std::uintmax_t bytes=0){
        if(stale)return false;
        if(attemptCount>=attemptLimit){budgetStop=true;stopReason="ATTEMPT_LIMIT";return false;}
        if(Clock::now()>=deadline){budgetStop=true;stopReason="TIME_LIMIT";return false;}
        if(diskUsed>=disk_limit||bytes>disk_limit-diskUsed||disk_limit-diskUsed-bytes<evidence_reserve){
            budgetStop=true;stopReason="EVIDENCE_LIMIT";return false;
        }
        return true;
    }
    void archive(const string& planBytes){
        if(!fs::create_directory(output/"original"))bad("original evidence destination exists");
        for(const auto& [name,digest]:inputHashes){
            auto target=output/"original"/name;
            if(!fs::copy_file(originPath/name,target,fs::copy_options::none)||sha256_file(target)!=digest)
                bad("cannot retain exact original scene");
            diskUsed+=fs::file_size(target);
        }
        if(scenarios::verify(project,output/"original").layout!=origin.layout)bad("archived scene identity changed");
        save_new(output/"plan.json",planBytes);diskUsed+=planBytes.size();
    }
    static string key(const Selection& s){
        string k;k.reserve(s.size());for(bool b:s)k+=b?'1':'0';return k;
    }
    Attempt trial(const Selection& selected,bool baseline){
        Attempt outcome;
        if(!current()){stale=true;stopReason="ORIGINAL_INPUT_CHANGED";outcome.status="STALE";outcome.reason=stopReason;return outcome;}
        if(!budget()){outcome.status="BUDGET_EXHAUSTED";outcome.reason=stopReason;return outcome;}
        auto kept=shrink::kept_rows(plan,selected);
        scenarios::Bundle product;
        try{product=baseline?origin:shrink::materialize(project,origin,kept);}
        catch(const std::exception& e){
            if(!current()){stale=true;stopReason="ORIGINAL_INPUT_CHANGED";outcome.status="STALE";}
            else outcome.status="UNVERIFIED";
            outcome.reason=e.what();return outcome;
        }
        auto bytes=product.source.size()+product.memh.size()+product.layout.dump(2).size();
        if(!budget(bytes)){outcome.status="BUDGET_EXHAUSTED";outcome.reason=stopReason;return outcome;}
        std::ostringstream tag;tag<<"attempt-"<<std::setw(4)<<std::setfill('0')<<attemptCount+1;
        outcome.id=tag.str();auto folder=output/outcome.id;
        if(!fs::create_directory(folder))bad("attempt evidence path exists");
        outcome.bundle=outcome.id+"/bundle";
        scenarios::publish(folder/"bundle",product);diskUsed+=bytes;
        auto receiptPath=folder/"receipt.json";auto rawPath=fs::path(receiptPath);rawPath+=".r04.log";
        Args command{"scenario","run",sv::utf8(project),sv::utf8(folder/"bundle"),"--case",testcase,"--audit",sv::utf8(receiptPath)};
        if(explicitHarness){command.push_back("--sim");command.push_back(sv::utf8(simulator));}
        const auto begin=Clock::now();
        ++attemptCount; // Actual trial invocation, also conservatively count a prelaunch refusal.
        const auto receipt=scenario_run_trial(command,ScenarioTrial{deadline,std::min(golden::capture_limit,disk_limit-diskUsed-evidence_reserve),scope});
        string captureFile;
        if(regular(rawPath)){captureFile=outcome.id+"/receipt.json.r04.log";diskUsed+=fs::file_size(rawPath);}
        if(regular(receiptPath))diskUsed+=fs::file_size(receiptPath);
        if(!current()||receipt.value("status",string{})=="STALE"||!receipt.value("identity_error",string{}).empty()){
            stale=true;stopReason="ACTUAL_SOURCE_OR_TOOL_CHANGED";outcome.status="STALE";outcome.reason=stopReason;
        }else if(receipt.value("status",string{})=="BUDGET_EXHAUSTED"){
            budgetStop=true;stopReason="TIME_LIMIT";outcome.status="BUDGET_EXHAUSTED";outcome.reason=stopReason;
        }else if(receipt.value("capture_timeout",false)){
            outcome.status="TIMEOUT";outcome.reason="actual simulator/handshake timeout cannot establish same signature";
        }else if(!receipt.value("trial_scope_verified",false)||!receipt.value("raw_log_verified",false)||captureFile.empty()||
                 receipt.value("capture_overflow",false)){
            outcome.status="UNVERIFIED";outcome.reason=receipt.value("error",string("incomplete or failed physical trial evidence"));
        }else {
            try{
                const auto& observedScope=receipt.at("trial_scope");
                if(!scope.is_null()&&observedScope!=scope){stale=true;stopReason="ACTUAL_SOURCE_OR_TOOL_CHANGED";outcome.status="STALE";outcome.reason=stopReason;}
                else{
                    const auto& proof=receipt.at("trustIdentity");auto run=receipt.at("run_id").get<string>(),task=receipt.at("task_id").get<string>();
                    if(!trust::valid_run(proof,run)||!proof.at("finish_reasons").empty()||
                       receipt.at("scenario_seed")!=origin.layout.at("seed")||receipt.at("layout_sha256")!=product.layout.at("layout_sha256"))
                        bad("inconsistent actual trial provenance");
                    const auto digest=receipt.at("capture_sha256").get<string>();
                    std::ifstream file(rawPath,std::ios::binary);string examined;
                    const auto raw=audit::read(file,&examined);
                    if(examined!=digest||sha256_file(rawPath)!=digest||audit::as_json(raw)!=receipt.at("raw_audit")||
                       raw.events.run!=run||raw.events.task!=task||!raw.events.complete()||!raw.saw_terminal||
                       receipt.at("judgment").at("formal_pass")!=false||receipt.at("judgment").at("audit")!=raw.verdict)
                        bad("original raw trial proof cannot be independently recovered");
                    if(scope.is_null())scope=observedScope;
                    if(raw.verdict=="COMPLETE"){outcome.status="PASS";outcome.reason="actual candidate does not fail";}
                    else if(auto result=actual_first_signature(raw,observedScope)){
                        outcome.signature=result->value;outcome.absolute=result->absolute;
                        outcome.status=signature.is_null()?"BASELINE_FAILURE":outcome.signature==signature?"TARGET_MATCH":"OTHER_FAILURE";
                    }else {outcome.status="UNVERIFIED";outcome.reason="actual failure lacks exact attributable field/rule, beat or relative physical event identity";}
                }
            }catch(const std::exception& e){outcome.status="UNVERIFIED";outcome.reason=e.what();}
        }
        J row={{"id",outcome.id},{"bundle",outcome.bundle},{"rows",kept.size()},{"kept_rows",kept},
            {"status",outcome.status},{"reason",outcome.reason},{"signature",outcome.signature},
            {"absolute_tick",outcome.absolute?J(*outcome.absolute):J(nullptr)},
            {"capture_file",captureFile.empty()?J(nullptr):J(captureFile)},
            {"receipt_file",regular(receiptPath)?J(outcome.id+"/receipt.json"):J(nullptr)},
            {"receipt",receipt},{"elapsed_ms",std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-begin).count()}};
        // Source evidence is immutable and retained even when a trial fails.
        auto record=row.dump(2)+"\n";diskUsed+=record.size();
        save_new(folder/"attempt.json",record);
        row.erase("receipt");row.erase("kept_rows");row["record_file"]=outcome.id+"/attempt.json";
        attempts.push_back(std::move(row));
        return outcome;
    }

    TrialResult probe(const Selection& selected){
        auto k=key(selected);if(auto i=evaluated.find(k);i!=evaluated.end())return {i->second,{}};
        if(!budget())return {Decision::Stop,{}};
        auto first=trial(selected,false);
        if(stale||budgetStop)return {Decision::Stop,{first}};
        if(first.status=="TARGET_MATCH"){
            if(!budget())return {Decision::Stop,{first}};
            auto second=trial(selected,false);
            if(stale||budgetStop)return {Decision::Stop,{first,second}};
            if(second.status=="TARGET_MATCH"){evaluated[k]=Decision::Match;return {Decision::Match,{first,second}};}
            // A first matching run is never enough. If the confirmation
            // changes signature, times out or loses proof, no local-minimality
            // certificate may be inferred from this unstable candidate.
            evaluated[k]=Decision::Unknown;return {Decision::Unknown,{first,second}};
        }
        auto decision=first.status=="PASS"||first.status=="OTHER_FAILURE"?Decision::Reject:Decision::Unknown;
        evaluated[k]=decision;return {decision,{first}};
    }
    void choose(const Selection& s,const TrialResult& p){
        if(p.decision!=Decision::Match||p.attempts.size()!=2)bad("unconfirmed candidate selection");
        best=s;bestBundle=p.attempts.back().bundle;
        confirmed={p.attempts[0].id,p.attempts[1].id};
    }
    bool baseline(){
        best=shrink::original(plan);
        auto first=trial(best,true);
        if(first.status!="BASELINE_FAILURE")return false;
        signature=first.signature;baselineTick=*first.absolute;
        auto second=trial(best,true);
        if(second.status!="TARGET_MATCH")return false;
        confirmed={first.id,second.id};bestBundle="original";
        return true;
    }
    bool reduce(){
        unsigned grain=2;
        // ddmin complements; preserving dependency closure is mandatory.
        for(;;){
            auto candidates=shrink::removable(plan,best);if(candidates.empty())break;
            if(!budget())return false;
            grain=std::min(grain,static_cast<unsigned>(candidates.size()));
            const auto size=(candidates.size()+grain-1)/grain;
            bool smaller=false;
            for(std::size_t i=0;i<candidates.size();i+=size){
                std::vector<unsigned> chunk(candidates.begin()+i,candidates.begin()+std::min(candidates.size(),i+size));
                auto next=shrink::erase(plan,best,chunk);if(!next)continue;
                auto p=probe(*next);
                if(p.decision==Decision::Stop)return false;
                if(p.decision==Decision::Match){choose(*next,p);grain=std::max(2u,grain>1?grain-1:2u);smaller=true;break;}
            }
            if(smaller)continue;
            if(grain==candidates.size())break;
            grain=std::min(static_cast<unsigned>(candidates.size()),grain*2);
        }
        // A separate single-unit deletion sweep certifies only the actual
        // local criterion, not a global minimum. Timeout/unverified trials
        // are indeterminate; they never prove minimality.
        for(;;){
            legalFinal=0;definitiveFinal=0;finalBlocked=J::array();bool smaller=false;
            for(auto unit:shrink::removable(plan,best)){
                string blocked;auto next=shrink::erase(plan,best,{unit},&blocked);
                if(!next){finalBlocked.push_back({{"fragment",plan.fragments[unit].id},{"reason",blocked}});continue;}
                ++legalFinal;auto p=probe(*next);
                if(p.decision==Decision::Stop)return false;
                if(p.decision==Decision::Match){choose(*next,p);smaller=true;break;}
                if(p.decision==Decision::Reject)++definitiveFinal;
            }
            if(!smaller)return definitiveFinal==legalFinal;
        }
    }
    J report(string status,bool local){
        auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-started).count();
        auto kept=shrink::kept_rows(plan,best);
        return {{"schema","svut.scenario.shrink.result.v1"},{"status",status},{"reason",stopReason},
            {"seed",origin.layout.at("seed")},{"formal_signoff",false},{"qualification","LIMITED"},
            {"original_rows",plan.rows},{"original_bundle","original"},{"best_rows",kept.size()},
            {"baseline_signature",signature},{"baseline_absolute_tick",signature.is_null()?J(nullptr):J(baselineTick)},
            {"local_minimal",local&&!stale&&!budgetStop},{"local_criterion","all legal single-unit dependency-closure deletions definitively rejected by the two matching actual runs criterion; not global minimum"},
            {"single_deletion_legal",legalFinal},{"single_deletion_definitive",definitiveFinal},{"blocked_single_deletions",finalBlocked},
            {"best",{{"bundle",bestBundle},{"kept_rows",kept},{"signature",confirmed.size()>=2?signature:J(nullptr)},{"confirmed_attempts",confirmed},{"current_applicability",!stale&&confirmed.size()>=2}}},
            {"scope",scope},{"budget",{{"attempts_used",attemptCount},{"attempts_limit",attemptLimit},{"elapsed_ms",elapsed},
                {"seconds_limit",std::chrono::duration_cast<std::chrono::seconds>(deadline-started).count()},
                {"bytes_used",diskUsed},{"bytes_limit",disk_limit},{"exhausted",budgetStop}}},{"attempts",attempts}};
    }
};
}
int sequence_shrink(const Args& args){
    try{
        if(args.size()<4||args[0]!="scenario"||args[1]!="shrink")bad("usage: svut scenario shrink PROJECT BUNDLE --plan PLAN.json --output NEW_DIR --attempts N --seconds N [--case TC] [--sim EXE]");
        Search search;search.project=fs::canonical(sv::path_from_utf8(args[2]));search.originPath=fs::canonical(sv::path_from_utf8(args[3]));
        search.testcase="tc_sanity";unsigned seconds=0;fs::path requestedOutput;
        std::set<string> seen;
        for(std::size_t i=4;i<args.size();++i){
            auto flag=args[i];if(!seen.insert(flag).second||++i==args.size())bad("missing/duplicate shrink option");
            auto value=args[i];
            if(flag=="--plan")search.planPath=fs::canonical(sv::path_from_utf8(value));
            else if(flag=="--output")requestedOutput=fs::absolute(sv::path_from_utf8(value)).lexically_normal();
            else if(flag=="--attempts")search.attemptLimit=uint_arg(value,2,max_attempts);
            else if(flag=="--seconds")seconds=uint_arg(value,1,3600);
            else if(flag=="--case")search.testcase=value;
            else if(flag=="--sim"){search.simulator=fs::canonical(sv::path_from_utf8(value));search.explicitHarness=true;}
            else bad("unknown shrink option: "+flag);
        }
        if(search.planPath.empty()||requestedOutput.empty()||!search.attemptLimit||!seconds||search.testcase.empty()||search.testcase=="all"||
           !std::all_of(search.testcase.begin(),search.testcase.end(),sv::word))bad("explicit plan, output, budgets and one testcase required");
        if(!search.explicitHarness){
            search.simulator=search.project/"sim/uvsim";
#ifdef _WIN32
            search.simulator+=".exe";
#endif
        }
        if(!regular(search.simulator))bad("compile actual canonical simulator or explicitly select local harness before shrink");
        search.output=fs::canonical(requestedOutput.parent_path())/requestedOutput.filename();
        if(inside(search.output,search.project)||inside(search.output,search.originPath)||
           fs::exists(search.output)||fs::is_symlink(fs::symlink_status(search.output)))bad("shrink requires a new evidence directory outside project and original bundle");
        search.started=Clock::now();search.deadline=search.started+std::chrono::seconds(seconds);
        search.origin=scenarios::verify(search.project,search.originPath);
        if(search.origin.layout.at("total_cycles").get<unsigned>()>max_shrink_rows)bad("R04 explicit fragment evidence currently bounded to 4096 concrete rows");
        auto planBytes=read_small(search.planPath,2*1024*1024);search.planHash=sha256(planBytes);
        search.plan=shrink::parse(search.origin,ir::parse(planBytes,"reviewed shrink plan"));
        for(const auto* n:{scenarios::layout_name,scenarios::source_name,scenarios::memh_name}){
            if(!regular(search.originPath/n))bad("original scene must be regular file inventory");
            search.inputHashes[n]=sha256_file(search.originPath/n);
        }
        search.simulatorHash=sha256_file(search.simulator);
        if(!search.current())bad("original scene, plan or simulator changed before shrink");
        if(!fs::create_directory(search.output))bad("cannot create new shrink evidence directory");
        search.archive(planBytes);
        const bool stable=search.baseline();
        bool local=false;if(stable)local=search.reduce();
        if(!search.current()){search.stale=true;search.stopReason="ORIGINAL_INPUT_CHANGED";}
        const string status=search.stale?"STALE":!stable?"BASELINE_UNVERIFIED":search.budgetStop?"BUDGET_EXHAUSTED":"DONE";
        auto report=search.report(status,local);
        auto bytes=report.dump(2)+"\n";save_new(search.output/"report.json",bytes);
        std::cout<<bytes;return stable&&!search.stale?0:1;
    }catch(const std::exception& e){std::cerr<<"[ERROR] scenario shrink: "<<e.what()<<'\n';return 1;}
}
}
