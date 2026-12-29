#include "sim/parameter_sweep.hpp"
#include "sim/cache_explain.hpp"
#include "sim/bitfield.hpp"
#include "sim/backend.hpp"
#include "sim/golden_vectors.hpp"
#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/generic_scenario.hpp"
#include "core/elastic_protocol.hpp"
#include "core/sva_rules.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace svut::sweep {
namespace {
using J=Json;using sim::Args;using std::string;namespace fs=std::filesystem;
constexpr uintmax_t mib=1024*1024, maxConfig=8*mib, maxLog=4*mib;
[[noreturn]] void bad(const string& s){throw std::invalid_argument("E07: "+s);}
bool hex(const string& s,size_t n=64){return s.size()==n&&s.find_first_not_of("0123456789abcdef")==string::npos;}
string digest(const J& j){return sha256(j.dump());}
uint64_t now_ns(){return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count());}
string nonce(){std::random_device r;return sha256(std::to_string(r())+":"+std::to_string(r())+":"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())).substr(0,32);}
bool ident(const string& s){return !s.empty()&&s.size()<=80&&sv::alpha(s[0])&&std::all_of(s.begin(),s.end(),sv::word);}
string token(const J& j,const string& key){auto s=j.at(key).get<string>();if(!ident(s))bad("invalid identifier "+key);return s;}
string read(const fs::path& p,uintmax_t cap=maxConfig){
    if(!fs::is_regular_file(fs::symlink_status(p))||fs::file_size(p)>cap)bad("missing or oversized physical file "+sv::utf8(p));
    std::ifstream f(p,std::ios::binary);if(!f)bad("cannot open "+sv::utf8(p));string s((std::istreambuf_iterator<char>(f)),{});
    if(f.bad()||s.size()>cap)bad("incomplete read");return s;
}
J json(const fs::path& p,uintmax_t cap=maxConfig){return ir::parse(read(p,cap),sv::utf8(p));}
void write_new(const fs::path& p,const string& bytes){
#ifdef _WIN32
    auto* f=_wfopen(p.c_str(),L"wbx");
#else
    auto* f=std::fopen(p.c_str(),"wbx");
#endif
    if(!f)bad("cannot create exclusive file "+sv::utf8(p));
    size_t n=std::fwrite(bytes.data(),1,bytes.size(),f);auto rc=std::fclose(f);
    if(n!=bytes.size()||rc)bad("failed to write full file "+sv::utf8(p));
}
void write_json(const fs::path& p,const J& j){write_new(p,j.dump(2)+"\n");}
void directory(const fs::path& p){
    if(!fs::exists(fs::symlink_status(p))&&!fs::create_directory(p))bad("cannot create "+sv::utf8(p));
    if(!fs::is_directory(fs::symlink_status(p)))bad("physical directory required: "+sv::utf8(p));
}
void keys(const J& j,std::initializer_list<const char*> allowed){
    if(!j.is_object())bad("object required");std::set<string> names;for(auto k:allowed)names.insert(k);
    for(auto& [k,v]:j.items()){(void)v;if(!names.contains(k))bad("unexpected field "+k);}
}
uint64_t uintstr(const string& s){
    uint64_t n=0;auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||s.size()>32||r.ec!=std::errc{}||r.ptr!=s.data()+s.size())bad("exact unsigned 64-bit decimal required");
    return n;
}
string number(const J& j){
    if(!j.is_string())bad("parameter and seed values must be exact decimal strings");
    auto s=j.get<string>();int64_t n{};auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||n<-1000000000||n>1000000000)bad("bounded decimal parameter required");
    return std::to_string(n);
}
unsigned bounded(const J& j,const char* name,unsigned max,bool allowZero=false){
    const auto& v=j.at(name);if(!v.is_number_unsigned())bad(string(name)+" must be unsigned integer");
    auto n=v.get<uint64_t>();if((!allowZero&&!n)||n>max)bad(string(name)+" outside bounds");return static_cast<unsigned>(n);
}
fs::path physical(const string& s){
    auto p=sv::path_from_utf8(s);if(!p.is_absolute())bad("absolute executable required");
    p=fs::canonical(p);if(sim::executable_id(p).empty())bad("cannot identify tool "+s);return p;
}
fs::path exe_path(){
#ifdef _WIN32
    std::wstring b(32768,L'\0');auto n=GetModuleFileNameW(nullptr,b.data(),static_cast<DWORD>(b.size()));
    if(!n||n>=b.size())bad("cannot resolve running CLI");b.resize(n);return fs::canonical(fs::path(b));
#else
    return fs::canonical("/proc/self/exe");
#endif
}
J tool_binding(const J& backend) {
    const auto kind=backend.at("kind").get<string>();J result={{"kind",kind}};
    if(kind=="icarus"){
        keys(backend,{"kind","compiler","runtime","iverilog_base"});
        auto compiler=physical(backend.at("compiler").get<string>()),runtime=physical(backend.at("runtime").get<string>());
        auto base=fs::canonical(sv::path_from_utf8(backend.at("iverilog_base").get<string>()));
        if(!fs::is_directory(fs::symlink_status(base)))bad("physical Icarus component directory required");
        J files=J::object();uintmax_t total=0;
        for(auto& e:fs::recursive_directory_iterator(base)){
            if(e.is_symlink()||(!e.is_directory()&&!e.is_regular_file()))bad("unsupported toolchain entry");
            if(e.is_regular_file()){
                total+=e.file_size();if(total>256*mib||files.size()>=4096)bad("toolchain closure outside bounds");
                files[sv::utf8(e.path().lexically_relative(base))]=sha256_file(e.path());
            }
        }
        if(files.empty())bad("empty Icarus component directory");
        result.update({{"compiler",sv::utf8(compiler)},{"compiler_sha256",sim::executable_id(compiler)},
            {"runtime",sv::utf8(runtime)},{"runtime_sha256",sim::executable_id(runtime)},
            {"iverilog_base",sv::utf8(base)},{"component_sha256",digest(files)}});
    }else if(kind=="uvs"){
        keys(backend,{"kind","compiler","make"});
        for(auto name:{"compiler","make"}){
            auto p=physical(backend.at(name).get<string>());result[name]=sv::utf8(p);result[string(name)+"_sha256"]=sim::executable_id(p);
        }
    }else bad("backend must explicitly select icarus or uvs");
    result["launcher_sha256"]=sim::executable_id(exe_path());return result;
}
void validate_project(const J& p){
    auto base=fs::canonical(sv::path_from_utf8(p.at("project").get<string>()));ProjectTree t(base);
    auto doc=ir::load(base);
    if(doc.at("project_id")!=p.at("project_id")||J(sha256_file(base/ir::filename))!=p.at("project_ir_sha256")||
       J(sha256_file(base/state_file))!=p.at("state_sha256"))bad("base project changed after preview");
    ir::check_editor_sources(t,doc,false);t.verify();
    if(tool_binding(p.at("spec").at("backend"))!=p.at("tools"))bad("tools changed after preview");
}
J load_plan(const fs::path& session,bool historical=false){
    if(!fs::is_directory(fs::symlink_status(session)))bad("session must be a physical directory");
    auto p=json(session/"plan.json",64*mib);
    auto sha=p.at("plan_sha256").get<string>();p.erase("plan_sha256");
    if(!hex(sha)||digest(p)!=sha||p.at("schema")!="svut.parameter-sweep.plan.v1"||
       (!historical&&p.at("session")!=J(sv::utf8(fs::canonical(session)))))bad("plan identity or session path changed");
    if(historical&&!sv::path_from_utf8(p.at("session").get<string>()).is_absolute())bad("original session identity unavailable");
    if(p.contains("seed_spellings")){
        const auto& raw=p.at("seed_spellings");
        if(!raw.is_object()||raw.size()!=p.at("spec").at("seeds").size())bad("original seed spelling inventory mismatch");
        for(const auto& normalized:p.at("spec").at("seeds"))
            if(std::to_string(uintstr(raw.at(normalized.get<string>()).get<string>()))!=normalized.get<string>())bad("original seed spelling value mismatch");
        for(const auto& task:p.at("tasks"))
            if(task.at("seed_raw")!=raw.at(task.at("seed").get<string>()))bad("task original seed spelling mismatch");
    }else for(const auto& task:p.at("tasks"))if(task.contains("seed_raw"))bad("unbound original seed spelling");
    p["plan_sha256"]=sha;return p;
}
std::map<string,string> params(const J& j){std::map<string,string> out;if(!j.is_object())bad("parameter values object required");
    for(auto&[k,v]:j.items()){if(!ident(k))bad("invalid parameter name");out[k]=number(v);}return out;}
J values(const J& doc){for(const auto& set:doc.at("parameter_sets"))if(set.at("id")==doc.at("dut").at("parameter_set_id"))return set.at("values");bad("active parameter set missing");}
const J& named(const J& rows,const string& name){for(const auto& r:rows)if(r.at("name")==J(name))return r;bad("unknown item "+name);}
const J& variant(const J& c,const string& group){
    const auto& v=c.at("variants");if(v.contains(group))return v.at(group);if(v.contains("default"))return v.at("default");bad("no explicitly selected recipe for "+group);
}
bool matches(const J& filter,const string& group,const string& c,const string& seed){
    return (!filter.contains("group")||filter.at("group")==J(group))&&(!filter.contains("case")||filter.at("case")==J(c))&&(!filter.contains("seed")||filter.at("seed")==J(seed));
}

struct Lock {
#ifdef _WIN32
    HANDLE file=INVALID_HANDLE_VALUE;
#else
    int file=-1;
#endif
    explicit Lock(const fs::path& p){
#ifdef _WIN32
        file=CreateFileW(p.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file==INVALID_HANDLE_VALUE)bad("matrix already running or lock unavailable");
#else
        file=open(p.c_str(),O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600);
        if(file<0||flock(file,LOCK_EX|LOCK_NB)){if(file>=0)close(file);bad("matrix already running or lock unavailable");}
#endif
    }
    ~Lock(){
#ifdef _WIN32
        CloseHandle(file);
#else
        flock(file,LOCK_UN);close(file);
#endif
    }
};
bool run_active(const fs::path& session){
    const auto path=session/"execution.lock";
#ifdef _WIN32
    auto f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(f==INVALID_HANDLE_VALUE){auto e=GetLastError();if(e==ERROR_FILE_NOT_FOUND)return false;
        if(e==ERROR_SHARING_VIOLATION)return true;bad("cannot inspect matrix execution lock");}
    CloseHandle(f);return false;
#else
    auto f=open(path.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if(f<0){if(errno==ENOENT)return false;bad("cannot inspect matrix execution lock");}
    const int rc=flock(f,LOCK_SH|LOCK_NB);const int code=errno;
    if(!rc)flock(f,LOCK_UN);close(f);
    if(rc&&code!=EWOULDBLOCK&&code!=EAGAIN)bad("cannot inspect matrix execution lock");
    return rc!=0;
#endif
}
struct Process {int exit_code=1;bool cancelled=false,timeout=false,overflow=false;};
#ifdef _WIN32
std::wstring quote(const string& s){
    auto w=sv::path_from_utf8(s).wstring();std::wstring r=L"\"";size_t n=0;
    for(auto c:w){if(c==L'\\'){++n;continue;}r.append(c==L'"'?2*n+1:n,L'\\');n=0;r+=c;}
    return r.append(2*n,L'\\')+L"\"";
}
#endif
template<class Cancel> Process process(const Args& args,const fs::path& cwd,const fs::path& log,unsigned timeout,Cancel cancel){
    if(args.empty()||!fs::is_regular_file(sv::path_from_utf8(args.front())))bad("unavailable physical executable");
    if(cancel())return {1,true,false,false};
    Process r;const auto start=std::chrono::steady_clock::now();
    auto check=[&]{
        std::error_code ec;auto size=fs::file_size(log,ec);
        r.cancelled=cancel();r.timeout=std::chrono::steady_clock::now()-start>std::chrono::seconds(timeout);
        r.overflow=!ec&&size>maxLog;return r.cancelled||r.timeout||r.overflow;
    };
#ifdef _WIN32
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
    HANDLE out=CreateFileW(log.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&security,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(out==INVALID_HANDLE_VALUE)bad("cannot create process log");
    HANDLE job=CreateJobObjectW(nullptr,nullptr);if(!job){CloseHandle(out);bad("cannot create process Job");}
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};lim.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;si.hStdOutput=out;si.hStdError=out;si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};std::wstring command;for(const auto& a:args){if(!command.empty())command+=L" ";command+=quote(a);}
    if(!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&lim,sizeof(lim))||
       !CreateProcessW(sv::path_from_utf8(args[0]).c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,cwd.c_str(),&si,&pi)){
        CloseHandle(out);CloseHandle(job);bad("cannot start matrix subprocess");}
    CloseHandle(out);
    if(!AssignProcessToJobObject(job,pi.hProcess)||ResumeThread(pi.hThread)==DWORD(-1)){
        TerminateProcess(pi.hProcess,1);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);CloseHandle(job);bad("unable to isolate subprocess Job");}
    CloseHandle(pi.hThread);
    while(WaitForSingleObject(pi.hProcess,25)==WAIT_TIMEOUT)if(check()){TerminateJobObject(job,1);break;}
    WaitForSingleObject(pi.hProcess,INFINITE);DWORD code=1;GetExitCodeProcess(pi.hProcess,&code);r.exit_code=static_cast<int>(code);
    CloseHandle(pi.hProcess);CloseHandle(job);
#else
    const int out=open(log.c_str(),O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);if(out<0)bad("cannot create process log");
    std::vector<char*> argv;for(const auto& a:args)argv.push_back(const_cast<char*>(a.c_str()));argv.push_back(nullptr);
    const auto pid=fork();
    if(pid==0){if(setpgid(0,0)||chdir(cwd.c_str())||dup2(out,STDOUT_FILENO)<0||dup2(out,STDERR_FILENO)<0)_exit(126);
        close(out);execv(argv[0],argv.data());_exit(127);}
    close(out);if(pid<0)bad("cannot fork matrix subprocess");(void)setpgid(pid,pid);
    int result=0;
    for(;;){
        auto w=waitpid(pid,&result,WNOHANG);if(w==pid)break;
        if(w<0&&errno!=EINTR){kill(-pid,SIGKILL);bad("waitpid failed");}
        if(check()){kill(-pid,SIGTERM);std::this_thread::sleep_for(std::chrono::milliseconds(100));kill(-pid,SIGKILL);
            while(waitpid(pid,&result,0)<0&&errno==EINTR){}break;}
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    // The launcher owns this process group, never a PID from a user file.
    // Do not leave a compiler/simulator grandchild on a normal tool exit.
    (void)kill(-pid,SIGKILL);
    r.exit_code=WIFEXITED(result)?WEXITSTATUS(result):128+WTERMSIG(result);
#endif
    if(!r.cancelled&&!r.timeout){std::error_code ec;auto n=fs::file_size(log,ec);r.overflow=r.overflow||(!ec&&n>maxLog);}
    if(r.overflow){std::error_code ec;fs::resize_file(log,maxLog,ec);}
    return r;
}
string process_state(const Process& p,const string& failure){return p.cancelled?"CANCELLED":p.timeout?"TIMEOUT":p.overflow?"INVALID":p.exit_code?failure:"";}
uintmax_t disk_bytes(const fs::path& session){
    uintmax_t n=0;
    std::error_code ec;
    for(fs::recursive_directory_iterator it(session,fs::directory_options::none,ec),end;it!=end;it.increment(ec)){
        if(ec){if(ec==std::errc::no_such_file_or_directory){ec.clear();continue;}bad("cannot check session disk budget");}
        auto st=it->symlink_status(ec);
        if(ec){if(ec==std::errc::no_such_file_or_directory){ec.clear();continue;}bad("cannot check session file");}
        if(fs::is_symlink(st))bad("symlink inside matrix evidence");
        if(fs::is_regular_file(st)){auto size=it->file_size(ec);if(ec){if(ec==std::errc::no_such_file_or_directory){ec.clear();continue;}bad("cannot size session file");}
            n+=size;if(n>1024ull*1024*mib)bad("matrix disk upper bound");}
    }return n;
}
struct Pin {string name,id;unsigned width;bool input;};
struct Pins{std::vector<Pin> data;string clock,reset,edge,polarity;};
Pins pins(const J& doc) {
    Pins result;const auto& clock=doc.at("clock_domains").at(0);const auto& reset=doc.at("resets").at(0);
    if(clock.at("port_id").is_null()||reset.at("port_id").is_null())bad("L1 requires physical clock/reset");
    if(elastic::enabled(doc)||!sva::identity(doc).empty())bad("L1 is restricted to ordinary physical cycle checks, not P08/SVA qualification");
    result.clock=clock.at("name").get<string>();result.reset=reset.at("name").get<string>();
    result.edge=clock.at("edge").get<string>();result.polarity=reset.at("polarity").get<string>();
    for(const auto& p:doc.at("ports")){
        auto name=p.at("name").get<string>();if(name==result.clock||name==result.reset)continue;
        auto d=p.at("direction").get<string>(),decl=p.at("declaration").get<string>();
        auto pos=decl.rfind(name);
        if((d!="input"&&d!="output")||!ident(name)||pos==string::npos||!sv::trim(std::string_view(decl).substr(pos+name.size())).empty()||
           (decl.find("logic")==string::npos&&decl.find("wire")==string::npos&&decl.find("reg")==string::npos&&decl.find("bit")==string::npos))
            bad("L1 unsupported packed port "+name);
        auto w=p.at("width").at("bits");
        if(!w.is_number_unsigned()||w.get<unsigned>()==0||w.get<unsigned>()>scenario::max_width)bad("L1 unresolved/unsupported port width");
        result.data.push_back({name,p.at("id").get<string>(),w.get<unsigned>(),d=="input"});
    }
    if(result.data.empty())bad("empty physical pin set");return result;
}
string bits(const string& value,const Pin& p,uint64_t seed) {
    scenario::Word word;
    if(value=="seed_low")word=scenario::Word(seed); // explicit low bits, not silent literal overflow
    else word=scenarios::literal_bits(value,{p.name,p.id,"data",p.width,0,false});
    string v=word.to_string();return v.substr(v.size()-p.width);
}
string hex_bits(const scenario::Word& w,unsigned width){string s;for(unsigned n=(width+3)/4;n;--n){unsigned k=0;for(unsigned b=0;b<4;++b)if((n-1)*4+b<width&&w[(n-1)*4+b])k|=1u<<b;s+="0123456789abcdef"[k];}return s;}
string hx(const string& b){scenario::Word w(b);return hex_bits(w,static_cast<unsigned>(b.size()));}
struct Rows {J vectors;string runtime,scene;size_t checks=0;};
Rows rows(const J& recipe,const Pins& pins,uint64_t seed,const J& doc){
    if(!recipe.is_array()||recipe.empty()||recipe.size()>65536)bad("explicit bounded cycle recipe array required");
    Rows out;out.vectors=J{{"schema","svut.e07.cycle-vectors.v1"},{"project_id",doc.at("project_id")},{"parameter_set_id",doc.at("dut").at("parameter_set_id")},{"seed",std::to_string(seed)},{"rows",J::array()}};
    for(const auto& r:recipe){
        keys(r,{"reset","drive","expect"});bool reset=r.at("reset").get<bool>();
        if(!r.at("drive").is_object()||!r.at("expect").is_object())bad("cycle drive/expect objects required");
        out.runtime+=reset?"1":"0";out.scene+=reset?"reset=1":"active=1";
        J row={{"reset",reset},{"drive",J::object()},{"expect",J::object()}};size_t input=0,expects=0;
        for(auto& p:pins.data){
            if(p.input){
                if(!r.at("drive").contains(p.name))bad("every input needs explicit drive: "+p.name);
                auto text=bits(r.at("drive").at(p.name).get<string>(),p,seed);
                out.runtime+=" "+hx(text);out.scene+=" pin."+p.name+"=0b"+text;
                row["drive"][p.name]={{"port_id",p.id},{"width",p.width},{"bits",text}};++input;
            }else{
                const auto& spec=r.at("expect");string mask(p.width,'0'),expect(p.width,'0');
                if(spec.contains(p.name)){
                    auto e=spec.at(p.name);keys(e,{"value","mask","width"});
                    if(e.contains("width")&&e.at("width")!=p.width)bad("explicit expected width differs from canonical port "+p.name);
                    expect=bits(e.at("value").get<string>(),p,seed);mask=bits(e.at("mask").get<string>(),p,seed);
                    if(mask.find('1')==string::npos)bad("zero mask cannot count as verification");
                    ++expects;++out.checks;row["expect"][p.name]={{"port_id",p.id},{"width",p.width},{"expected_bits",expect},{"mask",mask}};
                }
                out.runtime+=" "+hx(expect)+" "+hx(mask);
            }
        }
        if(input!=r.at("drive").size()||expects!=r.at("expect").size())bad("unknown/nonowned drive or expectation port");
        out.runtime+="\n";out.scene+="\n";out.vectors["rows"].push_back(std::move(row));
    }
    if(!out.checks)bad("at least one independently expected physical output required");return out;
}
string harness(const J& doc,const Pins& p){
    auto top=doc.at("dut").at("module").get<string>();if(!ident(top)||!ident(p.clock)||!ident(p.reset))bad("invalid top or control port");
    bool neg=p.edge=="negedge";auto idle=neg?"1":"0",edge=neg?"0":"1";
    string s="`timescale 1ns/1ps\nmodule svut_e07_light;\nreg e07_clk="+string(idle)+", e07_reset=1'b"+(p.polarity=="low"?"1":"0")+";\ninteger fd, rc, count, i, reset_bit, checks, diff; string path, run_id;\n";
    size_t total=0;
    for(const auto& a:p.data){s+=(a.input?"reg ":"wire ")+string("[")+std::to_string(a.width-1)+":0] p_"+a.name+";\n";
        if(!a.input)s+="reg ["+std::to_string(a.width-1)+":0] expected_"+a.name+", mask_"+a.name+";\n";++total;}
    auto effective=values(doc);s+=top+" #(";bool comma=false;for(auto&[k,v]:effective.items()){if(comma)s+=",";comma=true;s+="."+k+"("+v.get<string>()+")";}
    if(!comma){s.resize(s.size()-2);s+=" dut("; }else s+=") dut(";
    s+="."+p.clock+"(e07_clk),."+p.reset+"(e07_reset)";
    for(const auto& a:p.data)s+=" ,."+a.name+"(p_"+a.name+")";s+=");\n";
    s+="initial begin\n checks=0; diff=0;\n if(!$value$plusargs(\"E07_ROWS=%s\",path)||!$value$plusargs(\"E07_COUNT=%d\",count)||!$value$plusargs(\"E07_RUN=%s\",run_id)||count<1||count>65536) $fatal(1,\"E07 missing binding\");\n fd=$fopen(path,\"r\");if(fd==0)$fatal(1,\"E07 rows unavailable\");\n $display(\"[SVUT_E07_BEGIN_V1] RUN=%s ROWS=%0d\",run_id,count);\n for(i=0;i<count;i=i+1) begin\n rc=$fscanf(fd,\"%d\",reset_bit); if(rc!=1||reset_bit<0||reset_bit>1)$fatal(1,\"E07 malformed reset\");\n";
    s+=" e07_reset="+string(p.polarity=="low"?"!reset_bit":"reset_bit")+";\n";
    for(const auto& a:p.data)if(a.input)s+=" rc=$fscanf(fd,\"%h\",p_"+a.name+");if(rc!=1)$fatal(1,\"E07 missing drive\");\n";
        else s+=" rc=$fscanf(fd,\"%h %h\",expected_"+a.name+",mask_"+a.name+");if(rc!=2)$fatal(1,\"E07 missing expectation\");\n";
    s+=" #5; e07_clk="+string(edge)+"; #1;\n";
    for(const auto& a:p.data)if(!a.input){
        // Raw actual bits are always emitted. Native checker independently
        // compares each selected bit against the reviewed width/mask/vector.
        s+=" if(mask_"+a.name+"!='0)begin\n checks=checks+1; if((p_"+a.name+"&mask_"+a.name+")!==(expected_"+a.name+"&mask_"+a.name+"))diff=diff+1;\n";
        s+=" $display(\"[SVUT_E07_CHECK_V1] TICK=%0d FIELD="+a.name+" ACTUAL=%b\",i,p_"+a.name+");\n end\n";
    }
    s+=" #4; e07_clk="+string(idle)+";\n end\n rc=$fgetc(fd);while(rc==32||rc==9||rc==13||rc==10)rc=$fgetc(fd);if(rc!=-1)$fatal(1,\"E07 trailing rows\"); $fclose(fd);\n $display(\"[SVUT_E07_END_V1] RUN=%s ROWS=%0d CHECKED=%0d DIFF=%0d\",run_id,count,checks,diff);\n if(diff!=0)$fatal(1,\"E07 output mismatch\"); $finish; end\nendmodule\n";
    return s;
}
J descriptors(const J& spec,const J& doc){
    J out=J::array();if(!spec.contains("bitfields"))return out;
    if(!spec.at("bitfields").is_array()||spec.at("bitfields").size()>128)bad("bounded bitfield declaration array required");
    bitfield::Context ctx{doc.at("project_id").get<string>(),doc.at("dut").at("parameter_set_id").get<string>(),{}};
    const auto effective=values(doc);for(const auto&[k,v]:effective.items()){auto s=v.get<string>();ctx.parameters[k]=std::stoll(s);}
    for(const auto& b:spec.at("bitfields")){
        keys(b,{"target","sv","port"});auto def=bitfield::parse_sv(b.at("sv").get<string>(),b.at("target").get<string>(),ctx);
        const auto& port=named(doc.at("ports"),b.at("port").get<string>());
        if(def.state!=bitfield::State::ready||port.at("width").at("bits")!=def.width)bad("bitfield width/parameter mismatch "+def.reason);
        out.push_back(J::parse(bitfield::export_descriptor(def)));
    }return out;
}
J expected_checks(const J& vectors,const string& run,const string& log,int exitCode){
    std::map<std::pair<unsigned,string>,J> expected;
    unsigned i=0;for(const auto& row:vectors.at("rows")){for(const auto& [name,e]:row.at("expect").items())expected[{i,name}]=e;++i;}
    const auto count=expected.size();size_t checked=0,diff=0;bool begin=false,end=false;J first=nullptr;
    std::istringstream lines(log);for(string line;std::getline(lines,line);){
        if(line.ends_with('\r'))line.pop_back();
        if(line.starts_with("[SVUT_E07_BEGIN_V1]")){
            if(begin||end||line!="[SVUT_E07_BEGIN_V1] RUN="+run+" ROWS="+std::to_string(i))bad("invalid or duplicate physical start receipt");begin=true;
        }else if(line.starts_with("[SVUT_E07_CHECK_V1]")){
            if(!begin||end)bad("out-of-order physical receipt");
            std::istringstream parts(line);string prefix,t,f,a,extra;
            if(!(parts>>prefix>>t>>f>>a)||(parts>>extra)||!t.starts_with("TICK=")||!f.starts_with("FIELD=")||!a.starts_with("ACTUAL="))bad("malformed physical check");
            auto tick=uintstr(t.substr(5));if(tick>UINT32_MAX)bad("physical tick overflow");
            auto key=std::make_pair(static_cast<unsigned>(tick),f.substr(6));auto it=expected.find(key);
            if(it==expected.end())bad("missing or duplicate independent obligation receipt");
            auto actual=a.substr(7),bits=it->second.at("expected_bits").get<string>(),mask=it->second.at("mask").get<string>();
            if(actual.size()!=bits.size()||actual.find_first_not_of("01xz")!=string::npos)bad("actual physical width/four-state parse mismatch");
            bool same=true;for(size_t b=0;b<bits.size();++b)if(mask[b]=='1'&&bits[b]!=actual[b])same=false;
            if(!same){++diff;if(first.is_null())first={{"tick",tick},{"field",key.second},{"actual",actual},{"expected",bits},{"mask",mask}};}
            expected.erase(it);++checked;
        }else if(line.starts_with("[SVUT_E07_END_V1]")){
            if(!begin||end||line!="[SVUT_E07_END_V1] RUN="+run+" ROWS="+std::to_string(i)+" CHECKED="+std::to_string(checked)+" DIFF="+std::to_string(diff))
                bad("physical terminal receipt diverges from independently checked evidence");end=true;
        }
    }
    if(!begin||!end||!expected.empty()||checked!=count||(!diff&&exitCode)||(!exitCode&&diff))
        bad("incomplete physical execution/obligation receipt");
    return {{"checked",checked},{"required",count},{"diff",diff},{"first_diff",first}};
}
fs::path group_path(const fs::path& session,const J& group){auto id=group.at("group_id").get<string>();if(!hex(id,32))bad("invalid group identity");return session/"groups"/id;}
fs::path task_path(const fs::path& session,const J& task){auto id=task.at("task_id").get<string>();if(!hex(id))bad("invalid task identity");return session/"tasks"/id;}
std::vector<fs::path> attempts(const fs::path& folder){
    std::vector<fs::path> dirs;if(!fs::exists(fs::symlink_status(folder)))return dirs;
    if(!fs::is_directory(fs::symlink_status(folder)))bad("task directory is not physical");
    for(const auto& e:fs::directory_iterator(folder)){
        auto name=sv::utf8(e.path().filename());if(!e.is_directory()||e.is_symlink()||!name.starts_with("attempt-")||name.size()!=15||
           name.substr(8).find_first_not_of("0123456789")!=string::npos)
            bad("unexpected attempt directory entry");
        dirs.push_back(e.path());
    }
    std::sort(dirs.begin(),dirs.end());for(size_t i=0;i<dirs.size();++i){
        auto num=std::to_string(i+1);if(sv::utf8(dirs[i].filename())!="attempt-"+string(7-num.size(),'0')+num)bad("noncontiguous attempt history");
    }return dirs;
}
string local_rel(const fs::path& p,const fs::path& session){return sv::utf8(p.lexically_relative(session));}
J artifact_inventory(const fs::path& dir){
    J files=J::object();size_t n=0;uintmax_t total=0;
    for(auto& e:fs::recursive_directory_iterator(dir)){
        if(e.is_symlink())bad("symbolic link in task evidence");if(!e.is_regular_file())continue;
        auto name=local_rel(e.path(),dir);if(name=="result.json")continue;
        if(++n>1024||(total+=e.file_size())>256*mib)bad("task evidence exceeds bound");
        files[name]=sha256_file(e.path());
    }return files;
}
J terminal(const fs::path& dir,const J& p,const J& task){
    auto r=json(dir/"result.json");auto saved=r.at("result_sha256");r.erase("result_sha256");
    if(saved!=J(digest(r))||r.at("plan_sha256")!=p.at("plan_sha256")||r.at("task_id")!=task.at("task_id")||
       r.at("group_id")!=task.at("group_id")||r.at("seed")!=task.at("seed")||r.at("artifacts")!=artifact_inventory(dir))
        bad("attempt identity or evidence changed");
    r["result_sha256"]=saved;return r;
}
J task_status(const fs::path& session,const J& p,const J& t){
    J row=t;
    if(t.at("filtered").get<bool>()){row["state"]="FILTERED";return row;}
    auto dirs=attempts(task_path(session,t));row["attempts"]=J::array();
    for(const auto& a:dirs){
        J record={{"attempt",local_rel(a,session)}};
        try{
            if(fs::exists(fs::symlink_status(a/"result.json"))){auto r=terminal(a,p,t);record["state"]=r.at("state");
                J brief=J::object();for(auto key:{"state","qualification","checked","diff","first_diff","native_cache_key","cache_decision","error","runtime_sha256","result_sha256"})
                    if(r.contains(key))brief[key]=r.at(key);
                record["result"]=std::move(brief);}
            else record["state"]="INTERRUPTED_OR_RUNNING";
        }catch(const std::exception& e){record["state"]="INVALID";record["error"]=e.what();}
        row["attempts"].push_back(record);
    }
    row["state"]=dirs.empty()?"PENDING":row["attempts"].back().at("state");
    if(!dirs.empty()){
        row["attempt"]=local_rel(dirs.back(),session);
        // Never turn a prior invalid receipt into a trusted successful retry.
        for(const auto& a:row["attempts"])if(a.at("state")=="INVALID"){row["state"]="INVALID";break;}
    }
    return row;
}
bool resumable(const string& s){return s=="PENDING"||s=="CANCELLED"||s=="INTERRUPTED_OR_RUNNING";}
void publish_result(const fs::path& dir,const J& p,const J& task,J r){
    r["ended_ns"]=std::to_string(now_ns());r["schema"]="svut.parameter-sweep.result.v1";r["plan_sha256"]=p.at("plan_sha256");r["task_id"]=task.at("task_id");
    r["group_id"]=task.at("group_id");r["seed"]=task.at("seed");r["formal_pass"]=false;
    r["artifacts"]=artifact_inventory(dir);r["result_sha256"]=digest(r);
    if(!sim::cache_atomic_write(dir/"result.json",r.dump(2)+"\n"))bad("cannot publish atomic task result");
}
J parameter_doc(const J& p,const J& group,const fs::path& project){
    auto base=sv::path_from_utf8(p.at("project").get<string>());auto id=group.at("group_id").get<string>();
    auto v=params(group.at("requested"));
    auto preview=ir::rebuild_variant(base,{},v,id);
    if(J(digest(preview))!=group.at("declaration_sha256"))bad("variant elaboration changed after preview");
    if(fs::exists(fs::symlink_status(project))){
        auto d=ir::load(project);ProjectTree tree(project);ir::check_editor_sources(tree,d,false);
        auto seal=json(project.parent_path()/"variant.json");
        if(seal.at("group_id")!=group.at("group_id")||seal.at("plan_sha256")!=p.at("plan_sha256")||
           seal.at("ir_sha256")!=J(sha256_file(project/ir::filename))||seal.at("state_sha256")!=J(sha256_file(project/state_file)))bad("group project seal changed");
        if(d.at("project_id")!=preview.at("project_id")||d.at("ports")!=preview.at("ports")||values(d)!=values(preview)||
           J(ir::compile_fingerprint(d))!=d.at("dut").at("compile_identity"))bad("group project provenance mismatch");
        return d;
    }
    auto d=ir::rebuild_variant(base,project,v,id);
    write_json(project.parent_path()/"variant.json",{{"group_id",group.at("group_id")},{"plan_sha256",p.at("plan_sha256")},
        {"ir_sha256",sha256_file(project/ir::filename)},{"state_sha256",sha256_file(project/state_file)}});
    return d;
}
Args light_compile(const J& doc,const J& tools,const fs::path& wrapper){
    Args args={tools.at("compiler").get<string>(),"-B",tools.at("iverilog_base").get<string>(),"-g2012","-s","svut_e07_light","-o","uvsim"};
    std::set<string> inc;
    for(const auto& dir:doc.at("dut").at("include_dirs"))inc.insert(dir.get<string>());
    for(const auto& file:doc.at("sources"))if(file.at("kind")=="rtl")inc.insert(sv::utf8(sv::path_from_utf8(file.at("path").get<string>()).parent_path()));
    for(const auto& d:inc)args.push_back("-I"+d);
    for(const auto& d:doc.at("dut").at("defines"))args.push_back("-D"+d.get<string>());
    for(const auto& id:doc.at("dut").at("source_order"))
        for(const auto& file:doc.at("sources"))if(file.at("id")==id)args.push_back(file.at("path").get<string>());
    args.push_back(sv::utf8(wrapper));return args;
}
J verify_cache(const fs::path& build,const Args& command){
    auto r=sim::cache_explanation(build);const auto key=r.at("current").at("key").get<string>();
    auto bin=sim::executable_id(build/"uvsim");
    if(!hex(key)||bin.empty()||!sim::native_cache_matches(build,key,bin)||
       (!command.empty()&&!sim::native_cache_material_matches(build,key,bin,command)))
        bad("actual E02 compile evidence unavailable or changed");
    const auto decision=r.at("decision").get<string>();if(decision!="HIT"&&decision!="REBUILT")bad("native compilation did not certify reusable artifact");
    return {{"native_cache_key",key},{"binary_sha256",bin},{"cache_decision",decision},{"cache_receipt",r}};
}
J formal_vectors(const fs::path& project,const fs::path& attempt,const J& recipe,const string& seed){
    keys(recipe,{"scene","golden","tc"});auto source=recipe.at("scene").get<string>();
    auto bundle=scenarios::compile(project,source,seed);scenarios::publish(attempt/"scenario",bundle);
    auto bind=golden::binding(project,attempt/"scenario");const auto ports=bind.at("ports");
    bind.erase("ports");bind["rows"]=J::array();const auto n=uintstr(seed);
    if(!recipe.at("golden").is_array()||recipe.at("golden").empty()||recipe.at("golden").size()>65536)bad("independent F08 golden recipe required");
    for(const auto& r:recipe.at("golden")){
        keys(r,{"field","channel","epoch","input_seq","beat","value","mask","width"});auto port=J::object();
        for(const auto& v:ports)if(v.at("field")==r.at("field"))port=v;
        if(port.empty())bad("unknown golden field");auto w=port.at("width").get<unsigned>();
        if(w>scenario::max_width||(r.contains("width")&&r.at("width")!=w))bad("golden width differs from selected parameter set");
        Pin pin{port.at("field").get<string>(),port.at("port_id").get<string>(),w,false};
        auto b=bits(r.at("value").get<string>(),pin,n),m=bits(r.at("mask").get<string>(),pin,n);
        if(m.find('1')==string::npos)bad("zero verification mask");
        auto row=port;row.update({{"param_group",bind.at("parameter_set_id")},{"channel",r.at("channel")},
           {"epoch",std::to_string(uintstr(r.at("epoch").get<string>()))},{"input_seq",std::to_string(uintstr(r.at("input_seq").get<string>()))},
           {"beat",std::to_string(uintstr(r.at("beat").get<string>()))},{"state","required"},{"mask",m},{"expected_bits",b},{"waiver_reason",nullptr}});
        bind["rows"].push_back(std::move(row));
    }
    write_json(attempt/"golden.json",bind);auto verified=golden::load(project,attempt/"scenario",attempt/"golden.json");
    return {{"golden_sha256",verified.file_sha256},{"scenario_layout_sha256",bundle.layout.at("layout_sha256")}};
}
struct Execution {
    const fs::path session;const J p;const string run;
    std::mutex resources;uintmax_t reservations=0;
    bool cancelled()const{std::error_code ec;return fs::is_regular_file(fs::symlink_status(session/("cancel-"+run),ec))&&!ec;}
    uintmax_t reserve() {
        std::lock_guard<std::mutex> lock(resources);
        const auto& b=p.at("spec").at("budget");
        auto size=uintmax_t(b.at("disk_per_task_mib").get<unsigned>())*mib;
        auto limit=uintmax_t(b.at("disk_mib").get<unsigned>())*mib;
        auto used=disk_bytes(session);
        if(size>limit||used>limit-size||reservations>limit-size-used||fs::space(session).available<reservations+size)return 0;
        reservations+=size;return size;
    }
    void release(uintmax_t n){std::lock_guard<std::mutex> lock(resources);reservations-=n;}
    void run_group(const J& group){
        const auto root=group_path(session,group);
        for(const auto& task:p.at("tasks")){
            if(task.at("group_id")!=group.at("group_id")||task.at("filtered"))continue;
            auto ts=task_status(session,p,task);auto state=ts.at("state").get<string>();if(!resumable(state))continue;
            const auto folder=task_path(session,task);directory(folder);
            auto dirs=attempts(folder);if(dirs.size()>=9999999)bad("attempt history limit");
            auto num=std::to_string(dirs.size()+1);auto attempt=folder/("attempt-"+string(7-num.size(),'0')+num);
            directory(attempt);auto taskid=task.at("task_id").get<string>();
            J result={{"state","INVALID"},{"qualification","NONE"},{"run_id",run},{"attempt_id",sha256(run+taskid+num)},{"checked",0},{"diff",0},{"started_ns",std::to_string(now_ns())}};
            write_json(attempt/"start.json",{{"run_id",run},{"task_id",taskid},{"plan_sha256",p.at("plan_sha256")},{"started_ns",result.at("started_ns")}});
            auto reserved=uintmax_t(0);bool diskStop=false;
            try{
                if(cancelled())result["state"]="CANCELLED";
                else if(!group.at("blocked").is_null()){result["state"]="INVALID";result["error"]=group.at("blocked");}
                else if(!task.at("preflight_error").is_null()){result["state"]="INVALID";result["error"]=task.at("preflight_error");}
                else if(!p.at("forecast").at("effective_jobs").get<unsigned>()||(reserved=reserve())==0)result["state"]="BUDGET_BLOCKED";
                else {
                    // Recheck source fingerprints before touching a group and
                    // after its actual execution. No success on drift.
                    validate_project(p);directory(root);auto project=root/"project";
                    auto doc=parameter_doc(p,group,project);result["project_id"]=doc.at("project_id");
                    result["parameter_set_id"]=doc.at("dut").at("parameter_set_id");
                    result["parameter_values"]=values(doc);result["compile_identity"]=doc.at("dut").at("compile_identity");
                    auto desc=descriptors(p.at("spec"),doc);write_json(attempt/"bitfields.json",desc);
                    auto c=task.at("case").get<string>(),g=group.at("name").get<string>(),seed=task.at("seed").get<string>();
                    const auto& recipe=variant(named(p.at("spec").at("cases"),c),g);
                    auto timeout=p.at("spec").at("budget").at("timeout_seconds").get<unsigned>();
                    auto lastDisk=std::chrono::steady_clock::time_point{};
                    auto cancel=[&]() noexcept {
                        if(cancelled()||diskStop)return true;
                        const auto now=std::chrono::steady_clock::now();
                        if(now-lastDisk<std::chrono::milliseconds(200))return false;
                        lastDisk=now;
                        try{diskStop=disk_bytes(session)>uintmax_t(p.at("spec").at("budget").at("disk_mib").get<unsigned>())*mib;}
                        catch(...){diskStop=true;}
                        return diskStop;
                    };
                    auto tools=p.at("tools");
                    if(tools.at("kind")=="icarus"){
                        auto pp=pins(doc);auto vr=rows(recipe,pp,uintstr(seed),doc);
                        if(task.at("vector_semantic_sha256")!=J(digest(vr.vectors)))bad("reviewed width/vector/mask semantic digest mismatch");
                        const auto compilerVersion=process({tools.at("compiler").get<string>(),"-B",tools.at("iverilog_base").get<string>(),"-V"},attempt,attempt/"compiler-version.log",10,cancel);
                        const auto runtimeVersion=process({tools.at("runtime").get<string>(),"-M",tools.at("iverilog_base").get<string>(),"-V"},attempt,attempt/"runtime-version.log",10,cancel);
                        if(compilerVersion.cancelled||runtimeVersion.cancelled)bad("version probe cancelled");
                        if(compilerVersion.exit_code||runtimeVersion.exit_code||compilerVersion.timeout||runtimeVersion.timeout||compilerVersion.overflow||runtimeVersion.overflow||
                           !read(attempt/"compiler-version.log").starts_with("Icarus Verilog version 12.0 ")||
                           !read(attempt/"runtime-version.log").starts_with("Icarus Verilog runtime version 12.0 "))
                            bad("exact E04 Icarus 12.0 profile not observed");
                        result["capability"]=backend::declare("icarus","12.0",{"-g2012"});result["capability"]["verified_executable"]=true;
                        write_json(attempt/"vectors.json",vr.vectors);write_new(attempt/"rows.txt",vr.runtime);
                        result["vectors_sha256"]=sha256_file(attempt/"vectors.json");
                        result["runtime_rows_sha256"]=sha256_file(attempt/"rows.txt");
                        auto build=root/"light-build";directory(build);auto wrapper=build/"harness.sv";
                        auto authored=harness(doc,pp);
                        if(fs::exists(fs::symlink_status(wrapper))){if(read(wrapper)!=authored)bad("generated light harness changed");}
                        else write_new(wrapper,authored);
                        auto command=light_compile(doc,tools,wrapper);
                        Args compile={sv::utf8(exe_path()),"uvs","compile"};compile.insert(compile.end(),command.begin(),command.end());
                        auto cp=process(compile,build,attempt/"compile.log",timeout,cancel);
                        auto state=process_state(cp,"COMPILE_ERROR");
                        if(!state.empty())result["state"]=state;
                        else {
                            auto cache=verify_cache(build,command);result.update(cache);result.erase("cache_receipt");write_json(attempt/"cache.json",cache);
                            auto rid=result.at("attempt_id").get<string>();
                            Args launch={tools.at("runtime").get<string>(),"-M",tools.at("iverilog_base").get<string>(),sv::utf8(build/"uvsim"),
                                "+E07_ROWS=rows.txt","+E07_COUNT="+std::to_string(vr.vectors.at("rows").size()),"+E07_RUN="+rid};
                            write_json(attempt/"launch.json",{{"argv",launch},{"compiler_argv",command},{"tools",tools}});
                            result["physical_started_ns"]=std::to_string(now_ns());auto pr=process(launch,attempt,attempt/"runtime.log",timeout,cancel);result["physical_ended_ns"]=std::to_string(now_ns());
                            auto failure=process_state(pr,"FAIL");
                            if(pr.cancelled||pr.timeout||pr.overflow)result["state"]=failure;
                            else {
                                auto evidence=expected_checks(vr.vectors,rid,read(attempt/"runtime.log",maxLog),pr.exit_code);
                                if(result.at("runtime_rows_sha256")!=J(sha256_file(attempt/"rows.txt"))||result.at("vectors_sha256")!=J(sha256_file(attempt/"vectors.json"))||
                                   !sim::native_cache_material_matches(build,cache.at("native_cache_key").get<string>(),cache.at("binary_sha256").get<string>(),command))
                                    bad("actual runtime inputs or E02 identity changed");
                                result.update(evidence);result["qualification"]="L1";result["state"]=evidence.at("diff")==0?"SMOKE_PASS":"FAIL";
                                result["runtime_sha256"]=sha256_file(attempt/"runtime.log");result["backend"]="Icarus physical four-state cycle checks; no formal signoff";
                            }
                        }
                    }else{
                        auto evidence=formal_vectors(project,attempt,recipe,seed);result.update(evidence);
                        auto build=project/"sim";
                        Args compile={tools.at("make").get<string>(),"--no-print-directory","comp","UVS="+tools.at("compiler").get<string>(),"SVUT="+sv::utf8(exe_path())};
                        auto cp=process(compile,build,attempt/"compile.log",timeout,cancel);
                        auto state=process_state(cp,"COMPILE_ERROR");if(!state.empty())result["state"]=state;
                        else {
                            auto cache=verify_cache(build,{});result.update(cache);result.erase("cache_receipt");write_json(attempt/"cache.json",cache);
                            auto tc=recipe.value("tc",string("tc_sanity"));if(!ident(tc))bad("invalid managed testcase");
                            Args launch={sv::utf8(exe_path()),"scenario","run",sv::utf8(project),sv::utf8(attempt/"scenario"),
                                "--audit",sv::utf8(attempt/"audit.json"),"--golden",sv::utf8(attempt/"golden.json"),"--case",tc};
                            write_json(attempt/"launch.json",{{"argv",launch},{"compiler_argv",compile},{"tools",tools}});
                            result["physical_started_ns"]=std::to_string(now_ns());auto pr=process(launch,attempt,attempt/"runtime.log",timeout,cancel);result["physical_ended_ns"]=std::to_string(now_ns());
                            if(pr.cancelled||pr.timeout||pr.overflow)result["state"]=process_state(pr,"FAIL");
                            else {
                                auto a=json(attempt/"audit.json",64*mib);
                                if(a.at("build_profile")!="canonical_stamped_uvs"||!sim::native_cache_matches(build,cache.at("native_cache_key").get<string>(),cache.at("binary_sha256").get<string>()))bad("canonical build provenance changed");
                                const bool passed=!pr.exit_code&&a.value("golden_match",false)&&a.at("f08").at("raw_log_verified")==true;
                                result["qualification"]="OFFLINE_GOLDEN_LIMITED";result["state"]=passed?"SMOKE_PASS":"FAIL";result["audit"]=a;
                                result["runtime_sha256"]=sha256_file(attempt/"runtime.log");
                            }
                        }
                    }
                    validate_project(p);(void)parameter_doc(p,group,project);
                    if(disk_bytes(session)>uintmax_t(p.at("spec").at("budget").at("disk_mib").get<unsigned>())*mib){
                        result["state"]="BUDGET_BLOCKED";result["error"]="actual disk allocation exceeded elected budget";
                    }
                }
            }catch(const std::exception& e){result["state"]=cancelled()?"CANCELLED":"INVALID";result["qualification"]="NONE";result["error"]=e.what();}
            if(diskStop){result["state"]="BUDGET_BLOCKED";result["qualification"]="NONE";result["error"]="actual disk budget exceeded or unavailable during physical execution";}
            if(reserved)release(reserved);publish_result(attempt,p,task,std::move(result));
        }
    }
};
} // namespace

Json plan(const fs::path& requestedProject,const fs::path& specfile,const fs::path& requestedSession){
    auto project=fs::canonical(requestedProject),session=fs::weakly_canonical(fs::absolute(requestedSession));
    if(fs::exists(fs::symlink_status(session))||session==project||session.lexically_relative(project).empty()||
       (!session.lexically_relative(project).empty()&&*session.lexically_relative(project).begin()!=".."))
        bad("new session directory outside base project required");
    if(!fs::is_directory(session.parent_path()))bad("session parent must exist");
    auto spec=json(specfile);keys(spec,{"schema","groups","cases","seeds","backend","budget","filter","bitfields"});
    if(spec.at("schema")!="svut.parameter-sweep.v1")bad("unknown plan schema");
    for(auto key:{"groups","cases","seeds"})if(!spec.at(key).is_array()||spec.at(key).empty()||spec.at(key).size()>128)
        bad("bounded nonempty matrix "+string(key)+" required");
    if(spec.at("groups").size()*spec.at("cases").size()*spec.at("seeds").size()>10000)bad("matrix task count exceeds bound");
    std::set<string> names,cases,seeds;for(auto& g:spec["groups"]){keys(g,{"name","values"});auto name=token(g,"name");if(!names.insert(name).second)bad("duplicate group");g["values"]=params(g.at("values"));}
    for(auto& c:spec["cases"]){keys(c,{"name","variants"});auto name=token(c,"name");if(!cases.insert(name).second||!c.at("variants").is_object())bad("duplicate or malformed case");
        for(auto&[k,v]:c.at("variants").items()){(void)v;if(k!="default"&&!names.contains(k))bad("unknown case group "+k);}}
    // Preserve exact authored seed spellings while retaining the existing
    // normalized execution, distinct-numeric-seed and cache-key semantics.
    J raw_seeds=J::object();
    for(auto& s:spec["seeds"]){
        const auto original=s.get<string>();s=std::to_string(uintstr(original));
        if(!seeds.insert(s.get<string>()).second)bad("duplicate normalized seed");
        raw_seeds[s.get<string>()]=original;
    }
    if(spec.contains("filter")){keys(spec.at("filter"),{"exclude"});auto& ex=spec["filter"]["exclude"];if(!ex.is_array()||ex.size()>10000)bad("bounded exclude list required");
        for(auto& f:ex){keys(f,{"group","case","seed"});if(f.empty())bad("empty filter would exclude all tasks");
            if(f.contains("group")&&!names.contains(f.at("group").get<string>()))bad("unknown filter group");
            if(f.contains("case")&&!cases.contains(f.at("case").get<string>()))bad("unknown filter case");
            if(f.contains("seed")){f["seed"]=std::to_string(uintstr(f.at("seed").get<string>()));if(!seeds.contains(f.at("seed").get<string>()))bad("unknown filter seed");}}}
    const auto& b=spec.at("budget");keys(b,{"jobs","license_slots","memory_mib","memory_per_job_mib","disk_mib","disk_per_task_mib","timeout_seconds"});
    auto jobs=bounded(b,"jobs",64),license=bounded(b,"license_slots",64,true),mem=bounded(b,"memory_mib",1048576),
         per=bounded(b,"memory_per_job_mib",1048576),disk=bounded(b,"disk_mib",1048576),perdisk=bounded(b,"disk_per_task_mib",1048576);
    (void)bounded(b,"timeout_seconds",3600);unsigned effective=std::min({jobs,license,mem/per,static_cast<unsigned>(spec.at("groups").size())});
    J p={{"schema","svut.parameter-sweep.plan.v1"},{"status","WAIT_APPROVAL"},{"session",sv::utf8(session)},{"project",sv::utf8(project)},
        {"project_id",ir::load(project).at("project_id")},{"project_ir_sha256",sha256_file(project/ir::filename)},{"state_sha256",sha256_file(project/state_file)},
        {"nonce",nonce()},{"spec",spec},{"seed_spellings",raw_seeds},{"tools",tool_binding(spec.at("backend"))},{"groups",J::array()},{"tasks",J::array()}};
    validate_project(p);std::set<string> normalized;unsigned excluded=0,total=0,invalid=0;uint64_t cycleBudget=0;
    for(const auto& group:spec.at("groups")){
        auto name=group.at("name").get<string>();auto id=sha256(p.at("nonce").get<string>()+name+group.at("values").dump()).substr(0,32);
        J row={{"name",name},{"group_id",id},{"requested",group.at("values")},{"blocked",nullptr}};J definition;
        try{
            definition=ir::rebuild_variant(project,{},params(group.at("values")),id);
            row["declaration_sha256"]=digest(definition);row["values"]=values(definition);row["ports"]=definition.at("ports");
            row["bitfields"]=descriptors(spec,definition);
        }catch(const std::exception& e){row["blocked"]=e.what();}
        if(row.at("blocked").is_null()&&!normalized.insert(row.at("values").dump()).second)bad("duplicate effective parameter combination");
        p["groups"].push_back(row);
        for(auto& c:spec.at("cases"))for(auto& seed:spec.at("seeds")){
            auto tc=c.at("name").get<string>(),s=seed.get<string>();bool skip=false;
            if(spec.contains("filter"))for(const auto& f:spec.at("filter").at("exclude"))if(matches(f,name,tc,s)){skip=true;break;}
            // Every selected case must have an explicit group recipe or an
            // explicit "default". Never guess what to run in a new width.
            J task={{"group",name},{"group_id",id},{"case",tc},{"seed",s},{"seed_raw",raw_seeds.at(s)},
                {"task_id",digest(J::array({p.at("nonce"),id,tc,s}))},{"filtered",skip},{"preflight_error",nullptr}};
            if(!skip){
                const auto& recipe=variant(c,name);
                if(!row.at("blocked").is_null()){++invalid;task["preflight_error"]=row.at("blocked");}
                else if(p.at("tools").at("kind")=="icarus"){
                    cycleBudget+=recipe.size();if(cycleBudget>1000000)bad("total reviewed cycle count exceeds bound");
                    try{auto vr=rows(recipe,pins(definition),uintstr(s),definition);task["vector_semantic_sha256"]=digest(vr.vectors);task["verification_obligations"]=vr.checks;}
                    catch(const std::exception& e){++invalid;task["preflight_error"]=e.what();}
                }else task["validation"]="F08 binding checked after private canonical project materialization";
            }
            p["tasks"].push_back(std::move(task));
            ++total;excluded+=skip;
        }
    }
    p["forecast"]={{"total",total},{"selected",total-excluded},{"filtered",excluded},{"preflight_invalid",invalid},{"effective_jobs",effective},
        {"license_slots",license},{"reserved_memory_mib",effective*uint64_t(per)},
        {"estimated_disk_mib",(total-excluded)*uint64_t(perdisk)},{"disk_budget_mib",disk},
        {"resource_scope","scheduler reservations and actual session disk checks; no claim of full OS memory containment"}};
    p["plan_sha256"]=digest(p);validate_project(p);
    if(!fs::create_directory(session))bad("cannot exclusively create session");
    try{write_json(session/"plan.json",p);}catch(...){std::error_code ec;fs::remove_all(session,ec);throw;}
    return p;
}

namespace {
Json status_impl(const fs::path& requested,bool historical){
    if(historical&&!fs::is_directory(fs::symlink_status(requested)))bad("physical historical matrix archive required");
    const auto session=fs::canonical(requested);auto p=load_plan(session,historical);
    J summary={{"smoke_pass",0},{"formal_pass",0},{"compile_error",0},{"fail",0},{"filtered",0},{"budget_blocked",0},
        {"invalid",0},{"pending",0},{"cancelled",0},{"timeout",0},{"interrupted_or_running",0}};
    J tasks=J::array(),groups=p.at("groups"),matrix=J::array();
    for(const auto& task:p.at("tasks")){
        auto r=task_status(session,p,task);auto state=r.at("state").get<string>();std::transform(state.begin(),state.end(),state.begin(),[](char c){return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));});
        if(!summary.contains(state))bad("invalid task state");summary[state]=summary[state].get<unsigned>()+1;
        tasks.push_back(std::move(r));
    }
    for(auto& g:groups){
        auto id=g.at("group_id");g["project"]=local_rel(group_path(session,g)/"project",session);g["native_cache_key"]=nullptr;g["cold_builds"]=0;g["cache_hits"]=0;
        J cells=J::array();
        for(auto& c:p.at("spec").at("cases")){
            J cell={{"case",c.at("name")},{"seeds",J::array()},{"successes",0},{"filtered",0},{"state","PENDING"}};
            bool failed=false,pending=false;size_t considered=0;
            for(auto& t:tasks)if(t.at("group_id")==id&&t.at("case")==c.at("name")){
                auto state=t.at("state").get<string>();cell["seeds"].push_back({{"seed",t.at("seed")},{"state",state},{"task_id",t.at("task_id")}});
                if(state=="FILTERED")cell["filtered"]=cell["filtered"].get<unsigned>()+1;
                else {++considered;if(state=="SMOKE_PASS")cell["successes"]=cell["successes"].get<unsigned>()+1;
                    else if(state=="PENDING"||state=="INTERRUPTED_OR_RUNNING"||state=="CANCELLED"||state=="BUDGET_BLOCKED")pending=true;else failed=true;}
                if(t.contains("attempts"))for(auto& a:t.at("attempts"))if(a.contains("result")){
                    auto& r=a.at("result");if(r.contains("native_cache_key")){
                        g["native_cache_key"]=r.at("native_cache_key");
                        auto k=r.at("cache_decision")=="HIT"?"cache_hits":"cold_builds";g[k]=g[k].get<unsigned>()+1;
                    }
                }
            }
            cell["state"]=!considered?"FILTERED":failed?"FAIL":pending?"INCOMPLETE":cell.at("successes")==considered?"SMOKE_PASS":"INCOMPLETE";
            cells.push_back(std::move(cell));
        }
        matrix.push_back({{"group",g.at("name")},{"group_id",id},{"cells",cells}});
    }
    return {{"schema","svut.parameter-sweep.status.v1"},{"plan_sha256",p.at("plan_sha256")},{"forecast",p.at("forecast")},
        {"groups",groups},{"tasks",tasks},{"summary",summary},{"matrix",matrix},
        {"started",fs::is_regular_file(fs::symlink_status(session/"active.json"))},{"run_active",historical?false:run_active(session)},
        {"qualification","limited results are never formal signoff"}};
}
} // namespace
Json status(const fs::path& requested){return status_impl(requested,false);}
Json inspect_archive(const fs::path& requested){return status_impl(requested,true);}
int cli(const sim::Args& args){
    if(args.size()==6&&args[1]=="plan"&&args[4]=="--session"){
        std::cout<<plan(sv::path_from_utf8(args[2]),sv::path_from_utf8(args[3]),sv::path_from_utf8(args[5])).dump(2)<<'\n';return 0;
    }
    if(args.size()<3)bad("Usage: svut parameter-sweep plan PROJECT SPEC.json --session NEW_DIR | run/resume SESSION --approve SHA | cancel/status SESSION");
    auto session=fs::canonical(sv::path_from_utf8(args[2]));auto p=load_plan(session);
    if(args.size()==3&&args[1]=="status"){std::cout<<svut::sweep::status(session).dump(2)<<'\n';return 0;}
    if(args.size()==3&&args[1]=="cancel"){
        auto a=json(session/"active.json");auto run=a.at("run_id").get<string>();if(!hex(run,32)||a.at("plan_sha256")!=p.at("plan_sha256"))bad("invalid active execution");
        if(fs::exists(fs::symlink_status(session/("run-"+run+".json"))))bad("matrix execution has ended");
        auto marker=session/("cancel-"+run);if(!fs::exists(fs::symlink_status(marker)))write_json(marker,{{"run_id",run},{"plan_sha256",p.at("plan_sha256")}});
        std::cout<<J({{"status","CANCEL_REQUESTED"},{"run_id",run}}).dump()<<'\n';return 0;
    }
    if(args.size()!=5||(args[1]!="run"&&args[1]!="resume")||args[3]!="--approve"||J(args[4])!=p.at("plan_sha256"))bad("explicit exact review digest required");
    Lock lock(session/"execution.lock");validate_project(p);
    (void)svut::sweep::status(session);
    if(args[1]=="run"&&fs::exists(fs::symlink_status(session/"active.json")))bad("existing matrix must be explicitly resumed");
    if(args[1]=="resume"&&!fs::exists(fs::symlink_status(session/"active.json")))bad("matrix has not started");
    // Durable immutable run/task receipts, fresh scoped cancellation token.
    auto run=nonce();if(!sim::cache_atomic_write(session/"active.json",J({{"run_id",run},{"plan_sha256",p.at("plan_sha256")}}).dump()+"\n"))bad("cannot publish active run");
    directory(session/"groups");directory(session/"tasks");
    Execution exec{session,p,run};std::atomic<size_t> next=0;std::mutex failures;std::vector<string> errors;
    auto worker=[&]{for(;;){auto i=next.fetch_add(1);if(i>=p.at("groups").size())return;try{exec.run_group(p.at("groups")[i]);}
      catch(const std::exception& e){std::lock_guard<std::mutex> guard(failures);errors.push_back(e.what());}}};
    auto jobs=std::max(1u,p.at("forecast").at("effective_jobs").get<unsigned>());std::vector<std::thread> pool;
    for(unsigned i=0;i<jobs;++i)pool.emplace_back(worker);for(auto& t:pool)t.join();
    write_json(session/("run-"+run+".json"),{{"plan_sha256",p.at("plan_sha256")},{"run_id",run},{"errors",errors},{"cancelled",exec.cancelled()}});
    auto s=svut::sweep::status(session);std::cout<<s.dump(2)<<'\n';
    return errors.empty()&&p.at("forecast").at("selected").get<unsigned>()>0&&s.at("summary").at("smoke_pass")==p.at("forecast").at("selected")?0:1;
}
} // namespace svut::sweep
