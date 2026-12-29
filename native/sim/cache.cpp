#include "sim/cache_explain.hpp"
#include "sim/scenario_run.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <cstdio>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/file.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace svut::sim {
namespace {
using J=CacheJson;
constexpr auto lockName=".svut-compile.lock";
constexpr auto manifestName=".svut-cache-manifest.json";
constexpr auto latestName=".svut-cache-last.json";
constexpr auto receiptDir=".svut-cache-decisions";
constexpr std::size_t maxManifest=8*1024*1024,maxReceipt=32*1024*1024;
thread_local fs::path ownedLock;
[[noreturn]] void bad(const string& why){throw std::runtime_error(why);}
bool hex(const string& s){return s.size()==64&&s.find_first_not_of("0123456789abcdef")==string::npos;}
bool regular(const fs::path& p){std::error_code ec;return fs::is_regular_file(fs::symlink_status(p,ec))&&!ec;}
string nonce(){std::random_device r;return std::to_string(r())+"-"+std::to_string(r())+"-"+std::to_string(r());}
string digest(const J& j){return sha256(j.dump());}
fs::path normalize(const fs::path& p){return fs::weakly_canonical(fs::absolute(p));}
J read_json(const fs::path& p,std::size_t max){
    if(!regular(p)||fs::file_size(p)>max)bad("missing, nonregular, or oversized cache evidence");
    std::ifstream f(p,std::ios::binary);string bytes(std::istreambuf_iterator<char>(f),{});
    if(!f||f.bad()||bytes.size()>max)bad("cannot read cache evidence");
    return J::parse(bytes);
}
bool exists_any(const fs::path& p){std::error_code ec;return fs::exists(fs::symlink_status(p,ec));}
void directory(const fs::path& p) {
    if(!exists_any(p)&&!fs::create_directory(p))bad("cannot create cache evidence directory");
    if(!fs::is_directory(fs::symlink_status(p)))bad("cache evidence directory is not a physical directory");
}
void write_new(const fs::path& p,const string& bytes){
#ifdef _WIN32
    auto* f=_wfopen(p.c_str(),L"wbx");
#else
    auto* f=std::fopen(p.c_str(),"wbx");
#endif
    if(!f)bad("cannot exclusively create cache evidence");
    const auto n=std::fwrite(bytes.data(),1,bytes.size(),f);
    auto rc=std::fclose(f);
    if(n!=bytes.size()||rc){std::error_code ec;fs::remove(p,ec);bad("cannot publish complete cache evidence");}
}
fs::path private_dir(const fs::path& cwd,const string& prefix) {
    for(int n=0;n<32;++n){
        auto p=cwd/(prefix+nonce());
        if(fs::create_directory(p)){
#ifndef _WIN32
            fs::permissions(p,fs::perms::owner_all,fs::perm_options::replace);
#endif
            return p;
        }
    }
    bad("cannot create private compile staging directory");
}
void atomic_replace(const fs::path& stage,const fs::path& target) {
#ifdef _WIN32
    if(!MoveFileExW(stage.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        bad("cannot atomically publish cache evidence");
#else
    fs::rename(stage,target);
#endif
}
void atomic_write(const fs::path& target,const string& bytes) {
    const auto dir=private_dir(target.parent_path(),".svut-cache-tmp-");
    try{
        auto file=dir/"evidence";write_new(file,bytes);
        // Rename replaces the directory entry, never follows a target
        // symlink (and the temporary itself was created exclusively).
        atomic_replace(file,target);fs::remove(dir);
    }catch(...){std::error_code ec;fs::remove_all(dir,ec);throw;}
}
struct Lock {
    fs::path file;
#ifdef _WIN32
    HANDLE handle=INVALID_HANDLE_VALUE;
#else
    int fd=-1;
#endif
    explicit Lock(const fs::path& cwd):file(normalize(cwd)/lockName){
        if(!ownedLock.empty())bad("nested native compile lock");
#ifdef _WIN32
        SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
        handle=CreateFileW(file.c_str(),GENERIC_READ|GENERIC_WRITE,0,&security,OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(handle==INVALID_HANDLE_VALUE)bad("another native compile is active or lock is unavailable");
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(handle,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))){
            CloseHandle(handle);handle=INVALID_HANDLE_VALUE;bad("unsafe compile lock path");
        }
#else
        // Pass the descriptor through exec: if the native driver is killed
        // before its real compiler exits, the compiler still holds the lock.
        fd=::open(file.c_str(),O_RDWR|O_CREAT|O_NOFOLLOW,0600);
        struct stat st{};
        if(fd<0||::fstat(fd,&st)||!S_ISREG(st.st_mode)||::flock(fd,LOCK_EX|LOCK_NB)){
            if(fd>=0)::close(fd);
            fd=-1;bad("another native compile is active or lock is unavailable");
        }
#endif
        ownedLock=file;
    }
    ~Lock(){
        ownedLock.clear();
#ifdef _WIN32
        if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);
#else
        // Closing rather than explicit LOCK_UN also protects descendants
        // inheriting our open file description until they really exit.
        if(fd>=0)::close(fd);
#endif
    }
};
struct FreshOutput {
    fs::path output,stage,old;
    bool previous=false,committed=false;
    explicit FreshOutput(const fs::path& cwd):output(cwd/"uvsim"),stage(private_dir(cwd,".svut-build-stage-")),old(stage/"previous-uvsim"){
        if(exists_any(output)){
            if(!regular(output))bad("previous uvsim is not a physical regular file");
            fs::rename(output,old);previous=true;
        }
    }
    bool fresh()const{
        if(!regular(output)||executable_id(output).empty())return false;
        if(previous&&fs::equivalent(output,old))return false;
        return true;
    }
    void success(){committed=true;}
    ~FreshOutput(){
        std::error_code ec;
        if(!committed){
            // Preserve previous user artifact on failure, but its native
            // stamp was invalidated before launching the compiler. Never
            // publish a partial replacement as a new verified executable.
            if(exists_any(output)){
                fs::rename(output,stage/"failed-uvsim",ec);
                if(ec)return; // keep recoverable stage; do not delete data
            }
            if(previous){fs::rename(old,output,ec);if(ec)return;}
        }
        fs::remove_all(stage,ec);
    }
};
bool manifest_valid(const J& manifest)try{
    if(manifest.at("schema")!="svut.cache.inputs.v1"||!manifest.at("complete").get<bool>()||
       !manifest.at("unproven").empty()||!manifest.at("inputs").is_object())return false;
    const auto key=manifest.at("key").get<string>();
    return hex(key)&&key==digest(J{{"schema","svut.cache.inputs.v1"},{"inputs",manifest.at("inputs")}});
}catch(const std::exception&){return false;}
struct Previous {string state="MISSING";J data=nullptr;};
Previous previous(const fs::path& cwd)try{
    const auto path=cwd/manifestName;
    if(!exists_any(path))return {};
    auto p=read_json(path,maxManifest);
    const auto proof=p.at("proof_sha256").get<string>();
    auto payload=p;payload.erase("proof_sha256");
    if(p.at("schema")!="svut.cache.build.v1"||!manifest_valid(p.at("manifest"))||
       !p.at("binary_id").is_string()||p.at("binary_id").get<string>().empty()||!hex(proof)||proof!=digest(payload))return {"INVALID",nullptr};
    return {"VALID",std::move(p)};
}catch(const std::exception&){return {"INVALID",nullptr};}
string pointer_escape(const string& text){
    string out;
    for(char c:text)if(c=='~')out+="~0";else if(c=='/')out+="~1";else out+=c;
    return out;
}
// Deterministic complete JSON differences, not a best-effort sample. Every
// removed/added subtree and changed leaf carries both values. For arrays
// compare positional records; for large added subtrees retain full values.
void difference(J& result,const J* before,const J* after,const string& field){
    if(before&&after&&*before==*after)return;
    if(result.size()>=65536)bad("cache differences exceed evidence bound");
    if(before&&after&&before->is_object()&&after->is_object()){
        std::set<string> keys;
        for(const auto& [key,value]:before->items())keys.insert(key);
        for(const auto& [key,value]:after->items())keys.insert(key);
        for(const auto& key:keys){
            auto a=before->find(key),b=after->find(key);
            difference(result,a==before->end()?nullptr:&*a,b==after->end()?nullptr:&*b,field+"/"+pointer_escape(key));
        }
    }else if(before&&after&&before->is_array()&&after->is_array()){
        for(size_t i=0;i<std::max(before->size(),after->size());++i)
            difference(result,i<before->size()?&(*before)[i]:nullptr,i<after->size()?&(*after)[i]:nullptr,field+"/"+std::to_string(i));
    }else result.push_back({{"field",field},{"before",before?*before:J(nullptr)},{"after",after?*after:J(nullptr)},
                            {"operation",!before?"added":!after?"removed":"changed"}});
}
J differences(const J& old,const J& current){
    J out=J::array();if(old.is_null())return out;
    const auto& a=old.at("inputs");const auto& b=current.at("inputs");
    // Human-relevant stable cause before derived graph hash. Within each
    // category pointer order is stable. The derived digest remains in full diff.
    const std::array priorities={"sources","filelists","expanded_filelists","source_order","tool","compile_args",
        "macros","parameters","generator","recipe","include_dirs","dpi_include_dirs","library_dirs","environment","runtime_policy",
        "expanded_graph_sha256"};
    std::set<string> seen;
    auto compare=[&](const string& key){
        seen.insert(key);auto x=a.find(key),y=b.find(key);
        difference(out,x==a.end()?nullptr:&*x,y==b.end()?nullptr:&*y,"/inputs/"+pointer_escape(key));
    };
    for(auto* key:priorities)compare(key);
    std::set<string> rest;for(const auto& [k,v]:a.items())if(!seen.contains(k))rest.insert(k);
    for(const auto& [k,v]:b.items())if(!seen.contains(k))rest.insert(k);
    for(const auto& key:rest)compare(key);
    return out;
}
J inspect(const fs::path& cwd,const Args& command,const EnvMap& extra,const string* actualScenario=nullptr){
    const auto current=cache_inputs(cwd,command,extra);
    const auto old=previous(cwd);
    const auto binary=regular(cwd/"uvsim")?executable_id(cwd/"uvsim"):string{};
    const auto prior=old.state=="VALID"?old.data.at("manifest"):J(nullptr);
    const auto priorBinary=old.state=="VALID"?old.data.at("binary_id").get<string>():string{};
    J diff=differences(prior,current);
    if(old.state=="VALID"&&priorBinary!=binary)
        diff.push_back({{"field","/artifact/binary_id"},{"before",priorBinary},{"after",binary},{"operation","changed"}});
    string reason="UNCHANGED_VERIFIED";
    if(!compile_lock_available(cwd))reason="COMPILE_LOCKED";
    else if(!current.at("complete").get<bool>())reason="INPUT_UNPROVEN";
    else if(old.state=="MISSING")reason="NO_PREVIOUS_MANIFEST";
    else if(old.state=="INVALID")reason="INVALID_PREVIOUS_MANIFEST";
    else if(current.at("key")!=prior.at("key"))reason="INPUT_CHANGED";
    else if(binary.empty()||priorBinary!=binary)reason="BINARY_CHANGED";
    else if(!native_cache_matches(cwd,current.at("key").get<string>(),binary))reason="STAMP_INVALID";
    else {
        auto scenario=actualScenario?*actualScenario:scenario_build_snapshot(cwd,command);
        if(!scenario.empty()&&!scenario_build_matches(cwd,scenario,current.at("key").get<string>(),binary))
            reason="SCENARIO_PROOF_INVALID";
    }
    J result={{"schema","svut.cache.decision.v1"},{"decision",reason=="UNCHANGED_VERIFIED"?"HIT":"REBUILD_REQUIRED"},
        {"reason",reason},{"current",current},{"previous",prior},{"previous_binary_id",priorBinary},
        {"current_binary_id",binary},{"differences",diff},{"first_change",diff.empty()?J(nullptr):diff.front()},
        {"inspection_only",true}};
    result["decision_id"]=digest(result);return result;
}
bool valid_receipt(const J& r,const string& expected)try{
    if(!hex(expected)||r.at("schema")!="svut.cache.decision.v1"||r.at("decision_id").get<string>()!=expected||
       r.at("inspection_only")!=false)return false;
    auto payload=r;payload.erase("decision_id");return digest(payload)==expected;
}catch(const std::exception&){return false;}
void prune_receipts(const fs::path& dir,const string& justWritten){
    // Only our validated id-addressed files may be pruned; no links or arbitrary
    // files. Leave the last 16 decisions and at most 64MiB of older receipts.
    std::vector<std::pair<fs::file_time_type,fs::path>> entries;
    for(const auto& entry:fs::directory_iterator(dir)){
        const auto p=entry.path();const auto name=sv::utf8(p.filename()),id=sv::utf8(p.stem());
        if(name!=id+".json"||!hex(id)||!regular(p))continue;
        try{if(valid_receipt(read_json(p,maxReceipt),id))entries.emplace_back(fs::last_write_time(p),p);}catch(const std::exception&){}
    }
    std::sort(entries.begin(),entries.end(),[](const auto&a,const auto&b){return a.first>b.first||(a.first==b.first&&a.second>b.second);});
    std::uintmax_t bytes=0;unsigned count=0;
    for(const auto& [time,p]:entries){
        auto n=fs::file_size(p);
        ++count;
        if(sv::utf8(p.stem())!=justWritten&&(count>16||bytes+n>64*1024*1024)){
            std::error_code ec;fs::remove(p,ec);
        }else bytes+=n;
    }
}
void publish_decision(const fs::path& cwd,J result) {
    result.erase("decision_id");
    result["inspection_only"]=false;
    result["nonce"]=nonce();const auto id=digest(result);result["decision_id"]=id;
    auto data=result.dump(2)+"\n";
    if(data.size()>maxReceipt)bad("cache receipt exceeds evidence budget");
    auto dir=cwd/receiptDir;directory(dir);
    write_new(dir/(id+".json"),data);
    // Latest is only a pointer; immutable exact ID is how Studio binds output
    // to the actual compile invocation and cannot accidentally show next run.
    atomic_write(cwd/latestName,J{{"schema","svut.cache.latest.v1"},{"decision_id",id}}.dump()+"\n");
    prune_receipts(dir,id);
    J summary={{"schema","svut.cache.marker.v1"},{"decision",result.at("decision")},{"reason",result.at("reason")},
               {"decision_id",id},{"first_change",result.at("first_change").is_null()?J(nullptr):result.at("first_change").at("field")}};
    std::cout<<"[SVUT_CACHE_V1] "<<summary.dump()<<"\n";
    std::cout.flush();
}
void record_manifest(const fs::path& cwd,const J& manifest,const string& binary,const Args& observedCommand){
    if(!manifest_valid(manifest)||binary.empty())bad("cannot publish unproven compile manifest");
    J record={{"schema","svut.cache.build.v1"},{"manifest",manifest},{"binary_id",binary},
              {"observed_compile_argv",observedCommand}};
    record["proof_sha256"]=digest(record);
    auto data=record.dump(2)+"\n";if(data.size()>maxManifest)bad("compile dependency manifest exceeds evidence budget");
    atomic_write(cwd/manifestName,data);
}
} // namespace

bool compile_lock_available(const fs::path& cwd)try{
    auto p=normalize(cwd)/lockName;
    if(p==ownedLock)return true;
    if(!exists_any(p))return true;
    if(!regular(p))return false;
#ifdef _WIN32
    auto file=CreateFileW(p.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    BY_HANDLE_FILE_INFORMATION info{};
    bool result=GetFileInformationByHandle(file,&info)&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
    CloseHandle(file);return result;
#else
    int fd=::open(p.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)return false;
    struct stat st{};bool available=!::fstat(fd,&st)&&S_ISREG(st.st_mode)&&!::flock(fd,LOCK_SH|LOCK_NB);
    ::close(fd);return available;
#endif
}catch(const std::exception&){return false;}

bool cache_atomic_write(const fs::path& target,const string& bytes)try{
    atomic_write(target,bytes);return true;
}catch(const std::exception&){return false;}

bool native_cache_matches(const fs::path& cwd,const string& key,const string& binaryId)try{
    if(key.empty()||binaryId.empty()||!compile_lock_available(cwd)||!regular(cwd/"uvsim")||
       executable_id(cwd/"uvsim")!=binaryId)return false;
    const auto p=previous(cwd);
    return p.state=="VALID"&&p.data.at("manifest").at("key").get<string>()==key&&p.data.at("binary_id").get<string>()==binaryId&&
           stamp_matches(cwd,key,binaryId);
}catch(const std::exception&){return false;}

bool native_cache_material_matches(const fs::path& cwd,const string& originalKey,const string& binaryId,
                                   const Args& argv,const EnvMap& runtimeEnv)try{
    if(!native_cache_matches(cwd,originalKey,binaryId))return false;
    const auto saved=previous(cwd);
    if(saved.state!="VALID"||saved.data.at("manifest").at("key").get<string>()!=originalKey)return false;
    const auto live=cache_inputs(cwd,argv,runtimeEnv);
    if(!manifest_valid(live))return false;
    auto before=saved.data.at("manifest").at("inputs"),now=live.at("inputs");
    // The actual Make compiler environment is retained, hashed, in the
    // original manifest and key. The independent runtime caller may not have
    // Make's exported library path (or may have a different runtime path).
    // Don't invent an effective compile environment or reissue a new key.
    // Expanded argv/graphs, actual compiler executable, literal data, sources,
    // generator, selected parameters and all other material must still match.
    before.erase("environment");now.erase("environment");
    return before==now&&native_cache_matches(cwd,originalKey,binaryId);
}catch(const std::exception&){return false;}

CacheJson cache_decision(const fs::path& cwd,const Args& command,const EnvMap& extraEnv) {
    return inspect(normalize(cwd),command,extraEnv);
}
CacheJson cache_explanation(const fs::path& cwd,const string& requested){
    const auto root=normalize(cwd);
    string id=requested;
    if(id.empty()){
        auto latest=read_json(root/latestName,4096);
        if(latest.at("schema")!="svut.cache.latest.v1")bad("invalid cache latest pointer");
        id=latest.at("decision_id").get<string>();
    }
    if(!hex(id))bad("invalid cache decision ID");
    const auto dir=root/receiptDir;
    if(!fs::is_directory(fs::symlink_status(dir)))bad("cache receipt directory unavailable");
    auto result=read_json(dir/(id+".json"),maxReceipt);
    if(!valid_receipt(result,id))bad("cache decision receipt failed integrity verification");
    return result;
}
int cache_cli(const Args& args) {
    if((args.size()!=3&&args.size()!=5)||args[1]!="explain"||(args.size()==5&&args[3]!="--decision"))
        throw std::invalid_argument("Usage: svut cache explain SIM_DIRECTORY [--decision ID]");
    std::cout<<cache_explanation(sv::path_from_utf8(args[2]),args.size()==5?args[4]:string{}).dump(2)<<"\n";return 0;
}

int compile(const Args& command) {
    const auto cwd=normalize(fs::current_path());
    const auto stamp=cwd/".uvs-key",output=cwd/"uvsim";
    // Nonblocking kernel lock. A contender cannot overwrite the running
    // compile's receipt/manifest or stage. No stale lock after process death.
    Lock guard(cwd);
    auto scenario=scenario_build_snapshot(cwd,command);
    auto result=inspect(cwd,command,{},&scenario);
    if(result.at("decision")=="HIT"){
        const auto checked=cache_inputs(cwd,command);
        const auto key=checked.at("key").get<string>();
        if(checked==result.at("current")&&native_cache_matches(cwd,key,result.at("current_binary_id").get<string>())){
            // Preserve the original observed compiler argv on a verified
            // HIT. A pre-v3 cache still reuses its binary, but does not claim
            // exact original invocation material that it never recorded.
            const auto saved=previous(cwd);
            result["requested_compile_argv"]=command;
            if(saved.state=="VALID"&&saved.data.contains("observed_compile_argv"))
                result["observed_compile_argv"]=saved.data.at("observed_compile_argv");
            std::cout<<"UVS inputs unchanged, reusing uvsim\n";
            publish_decision(cwd,result);return 0;
        }
        // If evidence changed while deciding, never reuse a previously
        // inspected build. Capture the actual fresh inputs for a cold compile.
        scenario=scenario_build_snapshot(cwd,command);
        result=inspect(cwd,command,{},&scenario);
        if(result.at("decision")=="HIT"){result["decision"]="REBUILD_REQUIRED";result["reason"]="INPUT_CHANGED_DURING_PROBE";}
    }
    const auto manifest=result.at("current");
    const auto key=manifest.at("key").get<string>();
    // An input graph must match before and after compilation before a native
    // manifest or S13 proof is issued. Old proof is unavailable immediately.
    fs::remove(stamp);clear_scenario_build_stamp(cwd);
    try{
        FreshOutput staged(cwd);
        for(size_t i=1;i+1<command.size();++i)if(command[i]=="-covdir"){
            std::error_code ignored;
            const auto covdir=fs::weakly_canonical(cwd/sv::path_from_utf8(command[i+1]));
            const auto relative=covdir.lexically_relative(cwd);
            if(relative.empty()||relative=="."||relative.is_absolute()||*relative.begin()=="..")
                bad("coverage cleanup must stay within the physical sim directory");
            fs::remove_all(covdir,ignored);
            fs::remove_all(covdir.parent_path()/".comp_base.cdb",ignored);
        }
        result["observed_compile_argv"]=command;
        result["requested_compile_argv"]=command;
        const int rc=execute(command);
        result["compile_exit_code"]=rc;
        if(rc){
            result["decision"]="ERROR";result["error"]="compiler exited nonzero ("+std::to_string(rc)+")";
            publish_decision(cwd,result);return rc;
        }
        if(!staged.fresh())bad("Compiler did not publish a fresh executable uvsim");
        const auto built=executable_id(output);
        if(built.empty())bad("Compiler did not publish a fresh executable uvsim");
        if(!scenario.empty()&&scenario_build_snapshot(cwd,command)!=scenario)
            bad("Canonical scenario inputs changed during compilation; rebuild");
        auto after=cache_inputs(cwd,command);
        if(!key.empty()){
            if(after.at("key")!=key)bad("Compilation inputs changed during build. Rebuild before simulation");
            // All three must agree; .uvs-key is last native compile commit
            // marker, S13 proof follows inside the same exclusive lock.
            record_manifest(cwd,manifest,built,command);
            if(!write_stamp(cwd,key,built))bad("Unable to publish compilation cache stamp");
            record_scenario_build(cwd,scenario,key,built);
            if(!native_cache_matches(cwd,key,built))bad("Published compilation cache proof did not verify");
            result["decision"]="REBUILT";
        }else result["decision"]="REBUILT_UNPROVEN";
        result["published_binary_id"]=built;
        publish_decision(cwd,result);
        staged.success();return 0;
    }catch(const std::exception& e){
        std::error_code ec;fs::remove(stamp,ec);
        try{clear_scenario_build_stamp(cwd);}catch(const std::exception&){}
        result["decision"]="ERROR";result["error"]=e.what();
        try{publish_decision(cwd,result);}catch(const std::exception&){}
        throw;
    }
}
} // namespace svut::sim
