#include "sim/script_golden.hpp"
#include "sim/script_process.hpp"
#include "sim/scenario_run.hpp"
#include "sim/golden_vectors.hpp"
#include "sim/golden_process.hpp"
#include "core/generic_scenario.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>

namespace svut::script_golden {
namespace {
namespace fs=std::filesystem;using J=nlohmann::json;using std::string;using std::string_view;
using sim::Args;using sim::EnvMap;
constexpr std::uintmax_t plan_limit=1024*1024,script_limit=4*1024*1024,input_limit=16*1024*1024,
    golden_limit=64*1024*1024,request_limit=64*1024*1024,stderr_limit=1024*1024;
[[noreturn]] void bad(const string& reason){throw std::invalid_argument("F11: "+reason);}
void require(bool ok,const string& reason){if(!ok)bad(reason);}
bool digest(const string& s){return s.size()==64&&s.find_first_not_of("0123456789abcdef")==s.npos;}
std::uint64_t decimal(string_view value,const char* label){
    std::uint64_t n=0;auto parsed=std::from_chars(value.data(),value.data()+value.size(),n);
    require(!value.empty()&&parsed.ec==std::errc{}&&parsed.ptr==value.data()+value.size(),string("invalid decimal ")+label);return n;
}
string clean(const J& j,const char* name,std::size_t bound=4096){
    auto s=j.get<string>();require(s.size()<=bound&&s.find('\0')==s.npos&&s.find_first_of("\r\n")==s.npos,string("invalid ")+name);
    sv::check_utf8(s,name);return s;
}
void keys(const J& j,const std::set<string>& allowed){
    require(j.is_object()&&j.size()==allowed.size(),"unexpected document keys");
    for(const auto& [k,v]:j.items())require(allowed.contains(k),"unexpected key "+k);
}
string nonce(){
    std::random_device random;string value;
    for(unsigned i=0;i<8;++i){auto n=static_cast<std::uint32_t>(random());for(unsigned k=0;k<8;++k){value+="0123456789abcdef"[n&15];n>>=4;}}
    return value;
}
string path(const fs::path& p){return sv::utf8(p);}
fs::path file_path(const J& j){return sv::path_from_utf8(clean(j,"path",8192));}
fs::path canonical_file(const fs::path& p){
    const auto result=fs::canonical(p);
    require(fs::is_regular_file(fs::symlink_status(result)),"not a regular selected file "+path(result));
    return result;
}
bool absent(const fs::path& p){
    std::error_code ec;auto s=fs::symlink_status(p,ec);
    return s.type()==fs::file_type::not_found;
}
void new_file(const fs::path& p,string_view bytes){
    require(absent(p),"refusing to overwrite "+path(p));
#ifdef _WIN32
    auto* f=_wfopen(p.c_str(),L"wbx");
#else
    auto* f=std::fopen(p.c_str(),"wbx");
#endif
    require(f!=nullptr,"cannot exclusively create "+path(p));
    const auto count=std::fwrite(bytes.data(),1,bytes.size(),f);const auto close=std::fclose(f);
    if(count!=bytes.size()||close){std::error_code ec;fs::remove(p,ec);bad("incomplete new file "+path(p));}
#ifndef _WIN32
    fs::permissions(p,fs::perms::owner_read|fs::perms::owner_write,fs::perm_options::replace);
#endif
}
string bounded_read(const fs::path& p,std::uintmax_t limit){
    require(fs::is_regular_file(fs::symlink_status(p))&&fs::file_size(p)<=limit,"missing, replaced or oversized "+path(p));
    const auto before=events::file_identity(path(p));
    const auto size=fs::file_size(p);std::ifstream in(p,std::ios::binary);string bytes(static_cast<std::size_t>(size),'\0');
    if(size)in.read(bytes.data(),static_cast<std::streamsize>(size));
    require(static_cast<std::uintmax_t>(in.gcount())==size&&in.peek()==std::char_traits<char>::eof()&&!in.bad()&&
        events::file_identity(path(p))==before,"file changed during read "+path(p));
    return bytes;
}
string checked_hash(const fs::path& p,std::uintmax_t limit){
    require(fs::is_regular_file(fs::symlink_status(p))&&fs::file_size(p)<=limit,"missing, replaced or oversized "+path(p));
    const auto id=events::file_identity(path(p));const auto sha=sha256_file(p);
    require(events::file_identity(path(p))==id,"file changed during digest "+path(p));return sha;
}
J load(const fs::path& p,std::uintmax_t limit=plan_limit){return ir::parse(bounded_read(p,limit),path(p));}
void save(const fs::path& p,const J& j){new_file(p,j.dump(2)+"\n");}
J report(const string& status,const string& reason=""){
    J j={{"status",status},{"formal_signoff",false},{"golden_match",false}};
    if(!reason.empty())j["error"]=reason;return j;
}
EnvMap script_environment(const fs::path& cwd){
    EnvMap env;
#ifdef _WIN32
    if(const char* win=std::getenv("SystemRoot");win&&*win){
        env["SystemRoot"]=win;env["PATH"]=string(win)+"\\System32";
    }
    if(const char* drive=std::getenv("SystemDrive");drive&&*drive)env["SystemDrive"]=drive;
    env["TEMP"]=path(cwd);env["TMP"]=path(cwd);env["USERPROFILE"]=path(cwd);
#else
    env["PATH"]="/usr/bin:/bin";env["LANG"]="C.UTF-8";env["LC_ALL"]="C.UTF-8";
    env["HOME"]=path(cwd);env["TMPDIR"]=path(cwd);
#endif
    return env;
}
struct Options{
    std::map<string,string> values;
    Options(const Args& args,std::size_t first,const std::set<string>& allowed){
        for(auto i=first;i<args.size();++i){
            auto k=args[i];require(allowed.contains(k)&&i+1<args.size()&&!values.contains(k),"unknown/duplicate/missing option "+k);
            values.emplace(std::move(k),args[++i]);
        }
    }
    string get(const string& name)const{auto at=values.find(name);require(at!=values.end()&&!at->second.empty(),"missing "+name);return at->second;}
    string value(const string& name,const string& fallback)const{auto it=values.find(name);return it==values.end()?fallback:it->second;}
};
Args user_args(const J& data){
    require(data.is_array()&&data.size()<=128,"arguments must be bounded JSON array");
    Args args;std::size_t bytes=0;for(const auto& v:data){
        auto arg=clean(v,"literal argument");bytes+=arg.size();require(bytes<=64*1024,"argument bytes exceed limit");
        args.push_back(std::move(arg));
    }return args;
}
J project_identity(const fs::path& project){return scenarios::binding(project).layout;}
struct Session{
    fs::path dir,project;J data;string sha;
    explicit Session(const fs::path& parent,const std::optional<fs::path>& projectOverride={}){
        dir=fs::canonical(parent);require(fs::is_directory(dir),"missing session directory");
        auto bytes=bounded_read(dir/"session.json",request_limit);data=ir::parse(bytes,"F11 session");sha=sha256(bytes);
        keys(data,{"schema","session","project","nonce","seed","project_binding"});
        require(data.at("schema")=="svut.script-golden.session.v1"&&data.at("session")==path(dir),"unknown/moved script session");
        require(digest(data.at("nonce").get<string>()),"invalid session nonce");
        (void)decimal(data.at("seed").get<string>(),"seed");
        project=fs::canonical(projectOverride?*projectOverride:file_path(data.at("project")));
        require(project_identity(project)==data.at("project_binding"),"reviewed canonical project changed or cannot be resolved");
    }
    fs::path at(const string& filename)const{return dir/sv::path_from_utf8(filename);}
    void unchanged()const{
        require(checked_hash(at("session.json"),request_limit)==sha&&project_identity(project)==data.at("project_binding"),
            "original project or script session changed");
    }
};
struct Plan{
    J value,request;
    string sha,phase;
    fs::path requestPath,originalScript,stagedScript,interpreter,work;
    Args argv;
    EnvMap environment;
    unsigned timeout=0;std::uintmax_t output=0;
};
Args ordered_argv(const fs::path& interpreter,const fs::path& staged,const string& phase,const fs::path& request,const string& requestSha,const Args& extra){
    Args argv={path(interpreter),"-I","-S","-B",path(staged),"--svut-phase",phase,
        "--svut-request",path(request),"--svut-request-sha256",requestSha,"--"};
    argv.insert(argv.end(),extra.begin(),extra.end());return argv;
}
J plan_response(const Plan& p){
    auto j=report("WAIT_APPROVAL");j["plan_sha256"]=p.sha;j["plan"]=p.value;return j;
}
Plan make_plan(const Session& session,const string& phase,const Options& options,J request,J dependencies){
    session.unchanged();require(phase=="input"||phase=="compare","unknown script phase");
    auto chosenScript=sv::path_from_utf8(options.get("--script")),chosenPython=sv::path_from_utf8(options.get("--python"));
    require(chosenScript.is_absolute()&&chosenPython.is_absolute(),"explicit absolute Python script and interpreter paths required");
    auto original=canonical_file(chosenScript);auto interpreter=canonical_file(chosenPython);
    require(original.extension()==".py","explicit Python .py script required");
    auto scriptBytes=bounded_read(original,script_limit);
    require(!scriptBytes.empty(),"empty Python script");
    const auto scriptDigest=sha256(scriptBytes),interpreterDigest=checked_hash(interpreter,128ull*1024*1024);
    const auto extra=user_args(ir::parse(options.get("--args"),"ordered script arguments"));
    const auto timeout=decimal(options.value("--timeout","30"),"script timeout");
    const auto maximum=phase=="input"?input_limit:golden_limit;
    const auto output=decimal(options.value("--max-output",std::to_string(maximum)),"script output limit");
    require(timeout>=1&&timeout<=600&&output>=1024&&output<=maximum,"script timeout/output limit outside allowed range");
    auto work=session.at(phase+"-work"),staged=session.at(phase+"-script.py"),requestFile=session.at(phase+"-request.json");
    require(absent(session.at(phase+"-plan.json"))&&absent(staged)&&absent(requestFile)&&absent(work),"script phase already planned");
    require(fs::create_directory(work),"cannot create new script work directory");
#ifndef _WIN32
    fs::permissions(work,fs::perms::owner_all,fs::perm_options::replace);
#endif
    new_file(staged,scriptBytes);
    request["schema"]="svut.script-golden.request.v1";request["phase"]=phase;request["nonce"]=nonce();
    auto requestBytes=request.dump(2)+"\n";require(requestBytes.size()<=request_limit,"script request exceeds bound");new_file(requestFile,requestBytes);
    const auto requestSha=sha256(requestBytes);const auto environment=script_environment(work);
    auto argv=ordered_argv(interpreter,staged,phase,requestFile,requestSha,extra);
    J plan={{"schema","svut.script-golden.plan.v1"},{"phase",phase},{"session",path(session.dir)},
        {"session_sha256",session.sha},{"nonce",request.at("nonce")},{"request_path",path(requestFile)},{"request_sha256",requestSha},
        {"script",{{"path",path(original)},{"sha256",scriptDigest},{"staged_path",path(staged)}}},
        {"interpreter",{{"path",path(interpreter)},{"sha256",interpreterDigest}}},
        {"argv",argv},{"user_args",extra},{"environment",environment},{"cwd",path(work)},{"timeout",timeout},
        {"max_output",output},{"stderr_limit",stderr_limit},{"dependencies",std::move(dependencies)},
        {"execution_policy","one approved local Python execution; isolated interpreter environment, not an OS security sandbox"}};
    const auto bytes=plan.dump(2)+"\n";require(bytes.size()<=plan_limit,"plan too large");new_file(session.at(phase+"-plan.json"),bytes);
    return {std::move(plan),std::move(request),sha256(bytes),phase,requestFile,original,staged,interpreter,work,
        std::move(argv),environment,static_cast<unsigned>(timeout),output};
}
Plan review_plan(const Session& session,const string& phase,const string& wanted){
    session.unchanged();require(digest(wanted),"explicit exact plan digest approval required");
    auto planFile=session.at(phase+"-plan.json");auto bytes=bounded_read(planFile,plan_limit);
    require(sha256(bytes)==wanted,"approved plan digest mismatch");
    auto plan=ir::parse(bytes,"F11 exact script plan");
    keys(plan,{"schema","phase","session","session_sha256","nonce","request_path","request_sha256","script","interpreter",
        "argv","user_args","environment","cwd","timeout","max_output","stderr_limit","dependencies","execution_policy"});
    require(plan.at("schema")=="svut.script-golden.plan.v1"&&plan.at("phase")==phase&&
        plan.at("session")==path(session.dir)&&plan.at("session_sha256")==session.sha&&
        plan.at("execution_policy")=="one approved local Python execution; isolated interpreter environment, not an OS security sandbox",
        "plan is not bound to original session/phase");
    auto work=session.at(phase+"-work"),requestFile=session.at(phase+"-request.json"),staged=session.at(phase+"-script.py");
    require(fs::is_directory(fs::symlink_status(work))&&fs::canonical(work)==work&&plan.at("cwd")==path(work)&&
        plan.at("request_path")==path(requestFile),"plan paths differ from created session paths");
    auto script=plan.at("script"),interpreterData=plan.at("interpreter");keys(script,{"path","sha256","staged_path"});keys(interpreterData,{"path","sha256"});
    auto original=file_path(script.at("path")),interpreter=file_path(interpreterData.at("path"));
    require(original.extension()==".py"&&canonical_file(original)==original&&canonical_file(interpreter)==interpreter&&script.at("staged_path")==path(staged),
        "approved script/interpreter changed or is not the selected canonical executable");
    require(J(checked_hash(original,script_limit))==script.at("sha256")&&J(checked_hash(staged,script_limit))==script.at("sha256")&&
        J(checked_hash(interpreter,128ull*1024*1024))==interpreterData.at("sha256"),"approved script/staged bytes or interpreter fingerprint changed");
    auto requestBytes=bounded_read(requestFile,request_limit);const auto requestSha=sha256(requestBytes);
    require(J(requestSha)==plan.at("request_sha256"),"approved request changed");
    auto request=ir::parse(requestBytes,"F11 approved request");
    require(request.at("schema")=="svut.script-golden.request.v1"&&request.at("phase")==phase&&request.at("nonce")==plan.at("nonce")&&
        digest(request.at("nonce").get<string>()),"approved request phase/nonce changed");
    const auto extra=user_args(plan.at("user_args"));auto argv=ordered_argv(interpreter,staged,phase,requestFile,requestSha,extra);
    const auto environment=script_environment(work);
    require(plan.at("argv")==J(argv)&&plan.at("environment")==J(environment),"approved executable arguments/environment changed");
    require(plan.at("timeout").is_number_unsigned()&&plan.at("max_output").is_number_unsigned()&&plan.at("stderr_limit")==stderr_limit,
        "invalid approved process bounds");
    auto timeout=plan.at("timeout").get<std::uint64_t>(),output=plan.at("max_output").get<std::uint64_t>();
    require(timeout>=1&&timeout<=600&&output>=1024&&output<=(phase=="input"?input_limit:golden_limit),"approved process bounds out of range");
    return {std::move(plan),std::move(request),wanted,phase,requestFile,original,staged,interpreter,work,
        std::move(argv),environment,static_cast<unsigned>(timeout),output};
}
J process_json(const ProcessResult& r){
    return J{{"exit_code",r.exit_code},{"timeout",r.timeout},{"stdout_overflow",r.stdout_overflow},{"stderr_overflow",r.stderr_overflow},
        {"cancelled",r.cancelled},{"orphaned",r.orphaned},{"stdout_bytes",r.stdout_bytes},{"stderr_bytes",r.stderr_bytes}};
}
struct Executed{J response,proof;};
Executed execute_plan(const Session& session,const Plan& plan){
    const auto phase=plan.phase;const auto approval=session.at(phase+"-approval.json"),out=session.at(phase+"-stdout.json"),err=session.at(phase+"-stderr.log");
    require(absent(approval)&&absent(out)&&absent(err)&&absent(session.at(phase+"-result.json")),
        "already consumed this one-time approval or output path occupied");
    // Explicit one-time approval is reserved atomically before any process
    // creation. Failed execution cannot reuse the same confirmation.
    J approved={{"schema","svut.script-golden.approval.v1"},{"session_sha256",session.sha},{"phase",phase},
        {"nonce",plan.value.at("nonce")},{"plan_sha256",plan.sha},{"consumed",true}};
    save(approval,approved);const auto approvalSha=checked_hash(approval,plan_limit);
    auto resultPath=session.at(phase+"-result.json");
    J proof={{"plan_sha256",plan.sha},{"approval_sha256",approvalSha}};
    try{
        // Verify after reservation and again after execution. Never launch
        // bytes different from the approved script/interpreter and argv.
        auto checked=review_plan(session,phase,plan.sha);
        const auto process=execute_script(checked.argv,checked.work,checked.environment,out,err,checked.timeout,checked.output,stderr_limit);
        proof["process"]=process_json(process);
        proof["stdout_sha256"]=checked_hash(out,checked.output);proof["stderr_sha256"]=checked_hash(err,stderr_limit);
        require(checked_hash(approval,plan_limit)==approvalSha,"approval receipt changed");
        (void)review_plan(session,phase,plan.sha);
        require(process.exit_code==0&&!process.timeout&&!process.stdout_overflow&&!process.stderr_overflow&&!process.cancelled&&!process.orphaned,
            "approved Python process failed, timed out, was cancelled, left a child or exceeded output limit");
        auto response=load(out,checked.output);
        keys(response,{"schema","nonce","request_sha256",phase=="input"?"scene_source":"golden"});
        require(response.at("schema")=="svut.script-golden.response.v1"&&response.at("nonce")==plan.value.at("nonce")&&
            response.at("request_sha256")==plan.value.at("request_sha256"),"script response is stale or does not originate from the approved request");
        return {std::move(response),std::move(proof)};
    }catch(const std::exception& e){
        auto failed=report("SCRIPT_FAILED",e.what());failed["script_execution"]=proof;
        if(absent(resultPath))save(resultPath,failed);
        throw;
    }
}
void verify_phase_result(const Session& session,const string& phase,const J& result){
    const auto& proof=result.at("script_execution");const auto plan=review_plan(session,phase,proof.at("plan_sha256").get<string>());
    auto approval=session.at(phase+"-approval.json"),out=session.at(phase+"-stdout.json"),err=session.at(phase+"-stderr.log");
    require(J(checked_hash(approval,plan_limit))==proof.at("approval_sha256")&&J(checked_hash(out,plan.output))==proof.at("stdout_sha256")&&
        J(checked_hash(err,stderr_limit))==proof.at("stderr_sha256"),"approved execution evidence changed");
    const auto& process=proof.at("process");
    keys(process,{"exit_code","timeout","stdout_overflow","stderr_overflow","cancelled","orphaned","stdout_bytes","stderr_bytes"});
    require(process.at("exit_code")==0&&process.at("timeout")==false&&process.at("stdout_overflow")==false&&
        process.at("stderr_overflow")==false&&process.at("cancelled")==false&&process.at("orphaned")==false&&
        process.at("stdout_bytes")==fs::file_size(out)&&process.at("stderr_bytes")==fs::file_size(err),
        "original approved execution was not completed cleanly or transcript size changed");
    auto response=load(out,plan.output);
    keys(response,{"schema","nonce","request_sha256",phase=="input"?"scene_source":"golden"});
    require(response.at("schema")=="svut.script-golden.response.v1"&&response.at("nonce")==plan.value.at("nonce")&&
        response.at("request_sha256")==plan.value.at("request_sha256"),"original approved response identity changed");

    const J approved=load(approval);keys(approved,{"schema","session_sha256","phase","nonce","plan_sha256","consumed"});
    require(approved.at("schema")=="svut.script-golden.approval.v1"&&approved.at("session_sha256")==session.sha&&
        approved.at("phase")==phase&&approved.at("nonce")==plan.value.at("nonce")&&approved.at("plan_sha256")==plan.sha&&approved.at("consumed")==true,
        "approved execution receipt is inconsistent");
}
J verified_input(const Session& session){
    const auto result=load(session.at("input-result.json"),request_limit);
    require(result.at("status")=="INPUT_READY"&&result.at("formal_signoff")==false&&result.at("golden_match")==false,"successful generated inputs required");
    verify_phase_result(session,"input",result);
    auto response=load(session.at("input-stdout.json"),input_limit);
    const auto replay=scenarios::compile(session.project,response.at("scene_source").get<string>(),session.data.at("seed").get<string>());
    auto bundle=scenarios::verify(session.project,session.at("bundle"));
    require(bundle.layout.value("schema_minor",99u)==0,"F11 requires a static verified S13 bundle; dynamic event plans need independent physical binding");
    require(bundle.layout==replay.layout&&bundle.memh==replay.memh&&bundle.source==replay.source&&
        result.at("layout_sha256")==bundle.layout.at("layout_sha256")&&result.at("memh_sha256")==bundle.layout.at("memh_sha256"),
        "approved generated S13 bundle changed");
    return result;
}
J verified_capture(const Session& session){
    (void)verified_input(session);
    const auto planFile=session.at("capture-plan.json"),indexFile=session.at("capture-index.json");
    const auto plan=load(planFile,request_limit),index=load(indexFile);
    keys(index,{"schema","capture_plan_sha256","receipt_sha256","raw_sha256"});
    require(index.at("schema")=="svut.script-golden.capture-index.v1"&&index.at("capture_plan_sha256")==J(checked_hash(planFile,request_limit))&&
        plan.at("schema")=="svut.script-golden.capture-plan.v1"&&plan.at("session_sha256")==session.sha&&
        plan.at("input_result_sha256")==J(checked_hash(session.at("input-result.json"),request_limit)),"original capture plan/index changed");
    auto actual=sim::verify_deferred_capture(session.project,session.at("bundle"),session.at("capture.json"),session.at("capture.json.f08.log"),
        index.at("receipt_sha256").get<string>(),index.at("raw_sha256").get<string>(),index.at("capture_plan_sha256").get<string>());
    require(actual.at("simulator_path")==plan.at("simulator").at("path")&&actual.at("simulator_sha256")==plan.at("simulator").at("sha256")&&
        actual.at("layout_sha256")==plan.at("layout_sha256")&&actual.at("seed")==plan.at("seed")&&
        actual.at("task_id")==plan.at("case").get<string>()+"_"+plan.at("seed").get<string>(),"actual original physical run differs from capture plan");
    return index;
}
J comparison_request(const Session& session,const J& index){
    const auto receipt=load(session.at("capture.json"),request_limit);
    std::ifstream log(session.at("capture.json.f08.log"),std::ios::binary);
    return golden::script_input_evidence(session.project,session.at("bundle"),log,
        {receipt.at("run_id").get<string>(),receipt.at("task_id").get<string>()},index.at("capture_plan_sha256").get<string>());
}
void verify_compare_plan(const Session& session,const Plan& plan){
    const auto index=verified_capture(session);
    require(plan.value.at("dependencies")==index,"approved compare is not bound to original actual capture");
    auto original=comparison_request(session,index);
    original["schema"]="svut.script-golden.request.v1";original["phase"]="compare";original["nonce"]=plan.value.at("nonce");
    require(plan.request==original,"approved input-only request differs from original physical evidence");
}
const std::vector<string> manifestFiles={
    "session.json","input-plan.json","input-request.json","input-script.py","input-approval.json","input-stdout.json","input-stderr.log","input-result.json",
    "bundle/scenario.layout.json","bundle/scenario.stim","bundle/scenario.memh","capture-plan.json","capture-index.json","capture.json","capture.json.f08.log",
    "compare-plan.json","compare-request.json","compare-script.py","compare-approval.json","compare-stdout.json","compare-stderr.log","compare-result.json","golden.json"};
J manifest_material(const Session& session){
    J files=J::object();
    for(const auto& name:manifestFiles){
        const auto p=session.at(name);if(absent(p))continue;
        require(fs::canonical(p)==p,"script session artifact replaced by symlink");
        files[name]=checked_hash(p,name=="capture.json.f08.log"?golden::capture_limit:request_limit);
    }
    return J{{"schema","svut.script-golden.manifest.v1"},{"session_sha256",session.sha},{"files",files}};
}
void publish_manifest(const Session& session){
    auto material=manifest_material(session);material["manifest_sha256"]=sha256(material.dump());save(session.at("manifest.json"),material);
}
J command_plan_input(const Args& args){
    require(args.size()>=3,"script-golden plan-input PROJECT --session NEW_DIR --python ABS --script ABS --args JSON_ARRAY --seed RAW");
    Options opts(args,3,{"--session","--python","--script","--args","--seed","--timeout","--max-output"});
    auto project=fs::canonical(sv::path_from_utf8(args[2])),dir=fs::absolute(sv::path_from_utf8(opts.get("--session"))).lexically_normal();
    const auto seed=opts.get("--seed");(void)decimal(seed,"seed");
    auto identity=project_identity(project);
    // Validate chosen files/args before creating an output session.
    (void)canonical_file(sv::path_from_utf8(opts.get("--python")));(void)bounded_read(canonical_file(sv::path_from_utf8(opts.get("--script"))),script_limit);
    (void)user_args(ir::parse(opts.get("--args"),"literal script arguments"));
    require(absent(dir)&&fs::create_directory(dir),"new script session required");
    dir=fs::canonical(dir);
#ifndef _WIN32
    fs::permissions(dir,fs::perms::owner_all,fs::perm_options::replace);
#endif
    save(dir/"session.json",J{{"schema","svut.script-golden.session.v1"},{"session",path(dir)},{"project",path(project)},
        {"nonce",nonce()},{"seed",seed},{"project_binding",identity}});
    Session session(dir);
    auto plan=make_plan(session,"input",opts,J{{"seed",seed},{"project_binding",identity}},J::object());
    return plan_response(plan);
}
J command_generate(const Args& args){
    require(args.size()>=3,"script-golden generate SESSION --approve PLAN_SHA");
    Session session(sv::path_from_utf8(args[2]));Options opts(args,3,{"--approve"});
    const auto plan=review_plan(session,"input",opts.get("--approve"));
    require(plan.request.at("seed")==session.data.at("seed")&&plan.request.at("project_binding")==session.data.at("project_binding")&&
        plan.value.at("dependencies")==J::object(),"input request differs from original project/session");
    auto executed=execute_plan(session,plan);
    try{
        auto sceneSource=executed.response.at("scene_source").get<string>();
        require(!sceneSource.empty()&&sceneSource.size()<=input_limit,"empty or oversized pre-generated stimulus");
        session.unchanged();
        auto bundle=scenarios::compile(session.project,sceneSource,session.data.at("seed").get<string>());
        require(bundle.layout.value("schema_minor",99u)==0,"Approved script generated a dynamic event plan; F11 static binding cannot certify it");
        scenarios::publish(session.at("bundle"),bundle);auto reviewed=scenarios::verify(session.project,session.at("bundle"));
        auto result=report("INPUT_READY");result["bundle"]=path(session.at("bundle"));
        result["layout_sha256"]=reviewed.layout.at("layout_sha256");result["memh_sha256"]=reviewed.layout.at("memh_sha256");
        result["script_execution"]=executed.proof;save(session.at("input-result.json"),result);return result;
    }catch(const std::exception& e){
        auto result=report("INVALID",e.what());result["script_execution"]=executed.proof;
        if(absent(session.at("input-result.json")))save(session.at("input-result.json"),result);return result;
    }
}
J command_capture(const Args& args){
    require(args.size()>=3,"script-golden capture SESSION [--case TC] [--sim EXE]");
    Session session(sv::path_from_utf8(args[2]));Options opts(args,3,{"--case","--sim"});
    (void)verified_input(session);
    auto bundle=scenarios::verify(session.project,session.at("bundle"));const auto testcase=opts.value("--case","tc_sanity");
    require(!testcase.empty()&&testcase!="all"&&std::all_of(testcase.begin(),testcase.end(),sv::word),"one explicit case required");
#ifdef _WIN32
    auto defaultSim=session.project/"sim/uvsim.exe";
#else
    auto defaultSim=session.project/"sim/uvsim";
#endif
    const auto chosen=opts.value("--sim","");
    auto simulator=canonical_file(chosen.empty()?defaultSim:sv::path_from_utf8(chosen));
    J plan={{"schema","svut.script-golden.capture-plan.v1"},{"session_sha256",session.sha},
        {"input_result_sha256",checked_hash(session.at("input-result.json"),request_limit)},{"nonce",nonce()},
        {"layout_sha256",bundle.layout.at("layout_sha256")},{"seed",bundle.layout.at("seed")},{"case",testcase},
        {"simulator",{{"path",path(simulator)},{"sha256",checked_hash(simulator,512ull*1024*1024)},{"explicit",!chosen.empty()}}}};
    save(session.at("capture-plan.json"),plan);const auto planSha=checked_hash(session.at("capture-plan.json"),request_limit);
    Args launch={"scenario","run",path(session.project),path(session.at("bundle")),"--audit",path(session.at("capture.json")),"--case",testcase};
    if(!chosen.empty()){launch.push_back("--sim");launch.push_back(path(simulator));}
    auto capture=sim::scenario_run_deferred(launch,planSha);
    if(capture.at("status")!="CAPTURED_PENDING")return capture;
    const auto raw=session.at("capture.json.f08.log");
    J index={{"schema","svut.script-golden.capture-index.v1"},{"capture_plan_sha256",planSha},
        {"receipt_sha256",checked_hash(session.at("capture.json"),request_limit)},{"raw_sha256",checked_hash(raw,golden::capture_limit)}};
    save(session.at("capture-index.json"),index);(void)verified_capture(session);return capture;
}
J command_plan_compare(const Args& args){
    require(args.size()>=3,"script-golden plan-compare SESSION --python ABS --script ABS --args JSON_ARRAY");
    Session session(sv::path_from_utf8(args[2]));Options opts(args,3,{"--python","--script","--args","--timeout","--max-output"});
    const auto index=verified_capture(session);
    auto plan=make_plan(session,"compare",opts,comparison_request(session,index),index);return plan_response(plan);
}
J command_compare(const Args& args){
    require(args.size()>=3,"script-golden compare SESSION --approve PLAN_SHA");
    Session session(sv::path_from_utf8(args[2]));Options opts(args,3,{"--approve"});
    auto plan=review_plan(session,"compare",opts.get("--approve"));verify_compare_plan(session,plan);
    auto executed=execute_plan(session,plan);
    J result;
    try{
        verify_compare_plan(session,plan);auto index=verified_capture(session);
        auto vectors=executed.response.at("golden");require(vectors.is_object(),"script golden output must be JSON object");
        auto bytes=vectors.dump(2)+"\n";require(bytes.size()<=golden_limit,"golden output exceeds bound");
        new_file(session.at("golden.json"),bytes);
        result=sim::finish_deferred_capture(session.project,session.at("bundle"),session.at("capture.json"),session.at("capture.json.f08.log"),
            session.at("golden.json"),index.at("receipt_sha256").get<string>(),index.at("raw_sha256").get<string>(),index.at("capture_plan_sha256").get<string>());
        verify_compare_plan(session,plan);
    }catch(const std::exception& e){result=report("INVALID",e.what());}
    result["script_execution"]=executed.proof;save(session.at("compare-result.json"),result);publish_manifest(session);return result;
}
J command_verify(const Args& args){
    require(args.size()==3||args.size()==4,"script-golden verify SESSION [PROJECT]");
    std::optional<fs::path> override;if(args.size()==4)override=sv::path_from_utf8(args[3]);
    Session session(sv::path_from_utf8(args[2]),override);
    auto index=verified_capture(session);
    auto result=load(session.at("compare-result.json"),request_limit);
    verify_phase_result(session,"compare",result);
    auto plan=review_plan(session,"compare",result.at("script_execution").at("plan_sha256").get<string>());
    verify_compare_plan(session,plan);
    auto original=load(session.at("manifest.json"),request_limit);auto material=manifest_material(session);
    material["manifest_sha256"]=sha256(material.dump());
    require(original==material,"script session immutable artifact manifest differs");
    if(result.contains("f08")){
        auto recomputed=sim::finish_deferred_capture(session.project,session.at("bundle"),session.at("capture.json"),session.at("capture.json.f08.log"),
            session.at("golden.json"),index.at("receipt_sha256").get<string>(),index.at("raw_sha256").get<string>(),index.at("capture_plan_sha256").get<string>());
        auto originalResult=result;originalResult.erase("script_execution");
        require(recomputed==originalResult,"original script golden result differs from native independent comparison");
    }
    auto verified=report("VERIFIED");verified["differences"]=J::array();verified["original_status"]=result.at("status");return verified;
}
} // namespace
int cli(const Args& args){
    try{
        require(args.size()>=2,"script-golden plan-input | generate | capture | plan-compare | compare | verify");
        J result;const auto& action=args[1];
        if(action=="plan-input")result=command_plan_input(args);
        else if(action=="generate")result=command_generate(args);
        else if(action=="capture")result=command_capture(args);
        else if(action=="plan-compare")result=command_plan_compare(args);
        else if(action=="compare")result=command_compare(args);
        else if(action=="verify")result=command_verify(args);
        else bad("unknown script-golden command");
        const auto status=result.at("status").get<string>();
        std::cout<<result.dump(2)<<'\n';
        return status=="WAIT_APPROVAL"||status=="INPUT_READY"||status=="CAPTURED_PENDING"||status=="VERIFIED"||
            (status=="COMPLETE"&&result.value("golden_match",false))?0:1;
    }catch(const std::exception& e){
        auto failed=report("INVALID",e.what());failed["differences"]=J::array({e.what()});
        // Keep failed process proof as the actual persisted terminal result.
        if(args.size()>=3&&(args[1]=="generate"||args[1]=="compare")){
            try{
                const auto session=fs::canonical(sv::path_from_utf8(args[2]));const auto phase=args[1]=="generate"?"input":"compare";
                const auto resultPath=session/(string(phase)+"-result.json");
                if(fs::is_regular_file(fs::symlink_status(resultPath))){
                    auto result=load(resultPath,request_limit);
                    if(result.at("status")=="SCRIPT_FAILED")failed=result;
                }
            }catch(const std::exception&){}
        }
        std::cout<<failed.dump(2)<<'\n';return 1;
    }
}
} // namespace svut::script_golden
