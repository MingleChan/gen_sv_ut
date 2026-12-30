#include "sim/backend.hpp"
#include "sim/table_check.hpp"
#include "sim/blueprint_profiles.hpp"
#include "sim/judge.hpp"
#include "core/project_ir.hpp"
#include "core/auxiliary_ir.hpp"
#include "core/generic_scenario.hpp"
#include "core/project_ir_sources.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <cstdint>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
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
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace svut::backend {
namespace {
using J=Json; using std::string; using sim::Args; namespace fs=std::filesystem;
constexpr const char* marker="[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1";
constexpr const char* end_marker="[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1";
constexpr std::size_t max_log=4*1024*1024;
const Args icarus_flags={"-g2012","-grelative-include"};
const Args verilator_flags={"--binary","--timing","--assert","-Wno-fatal","-CFLAGS","-std=c++20","-j","1"};
const Args verilator_class_flags={"--binary","-CFLAGS","-std=c++20","-Wno-fatal","-j","1"};
const Args columns={"class","virtual_interface","mailbox","clocking","four_state","sva","coverage","waveform","exit_code"};
[[noreturn]] void bad(const string& why){throw std::invalid_argument(why);}
bool ident(const string& s){return !s.empty() && sv::alpha(s[0]) && std::all_of(s.begin(),s.end(),sv::word);}
bool decimal(const string& s){return !s.empty()&&s.size()<=20&&s.find_first_not_of("0123456789")==string::npos;}
int level(const string& s){if(s.size()!=2||s[0]!='L'||s[1]<'0'||s[1]>'3')bad("level must be L0, L1, L2 or L3");return s[1]-'0';}
bool eligible(const J& capability,const string& required){
    return capability.at("level_ceiling").is_string()&&
       level(capability.at("level_ceiling").get<string>())>=level(required);
}
string read(const fs::path& file,std::size_t limit=max_log) {
    if(!fs::is_regular_file(file)||fs::file_size(file)>limit)bad("missing or oversized backend evidence");
    std::ifstream in(file,std::ios::binary);string result(std::istreambuf_iterator<char>(in),{});
    if(in.bad()||result.size()>limit)bad("backend evidence read failed");
    return result;
}
void write(const fs::path& p,const string& bytes) {
#ifdef _WIN32
    auto* f=_wfopen(p.c_str(),L"wbx");
#else
    auto* f=std::fopen(p.c_str(),"wbx");
#endif
    if(!f)bad("cannot create private backend artifact");
    const auto count=std::fwrite(bytes.data(),1,bytes.size(),f);auto rc=std::fclose(f);
    if(count!=bytes.size()||rc)bad("cannot write complete backend artifact");
}
struct Directory {
    fs::path path,old;bool entered=false;
    Directory():old(fs::current_path()) {
        std::random_device r;
        for(int n=0;n<32;n++){
            auto p=fs::temp_directory_path()/("svut-e04-"+std::to_string(r())+"-"+std::to_string(r()));
            if(!fs::create_directory(p))continue;
            path=p;
#ifndef _WIN32
            fs::permissions(path,fs::perms::owner_all,fs::perm_options::replace);
#endif
            break;
        }
        if(path.empty())bad("cannot create isolated backend run directory");
    }
    // Only backend CLI process (including Studio subprocess) changes its own
    // working directory; no GUI process or shared project cwd is modified.
    void enter(){fs::current_path(path);entered=true;}
    ~Directory(){std::error_code ec;if(entered)fs::current_path(old,ec);fs::remove_all(path,ec);}
};
struct Process {int rc=-1;bool timeout=false;string output;};
// The Studio table dialog owns a private launch directory. Honour its
// stop request in the same place as the process-group timeout, so no
// compiler/runtime survives an abandoned receipt.
bool stopped(const fs::path& marker){
    if(marker.empty())return false;
    std::error_code error;
    return fs::exists(marker,error)||error;
}
#ifdef _WIN32
std::wstring quote(const string& a) {
    std::wstring out=L"\"";size_t slashes=0;
    for(auto c:sv::path_from_utf8(a).wstring()){
        if(c==L'\\'){++slashes;continue;}
        out.append(c==L'"'?slashes*2+1:slashes,L'\\');slashes=0;out+=c;
    }
    return out.append(slashes*2,L'\\')+L"\"";
}
Process command(const Args& args,const fs::path& capture,int seconds,const fs::path& cancel={}) {
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
    HANDLE file=CreateFileW(capture.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&security,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)bad("cannot open private process transcript");
    HANDLE job=CreateJobObjectW(nullptr,nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!job||!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits))){
        CloseHandle(file);if(job)CloseHandle(job);bad("cannot bound backend subprocess");
    }
    STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;
    HANDLE input=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    si.hStdInput=input;si.hStdOutput=si.hStdError=file;
    std::wstring line;for(const auto& a:args){if(!line.empty())line+=L' ';line+=quote(a);}
    PROCESS_INFORMATION pi{};
    bool launched=CreateProcessW(nullptr,line.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);
    CloseHandle(file);if(input!=INVALID_HANDLE_VALUE)CloseHandle(input);
    if(!launched){CloseHandle(job);bad("backend process cannot launch");}
    if(!AssignProcessToJobObject(job,pi.hProcess)){
        TerminateProcess(pi.hProcess,1);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);CloseHandle(job);
        bad("cannot isolate backend subprocess");
    }
    ResumeThread(pi.hThread);CloseHandle(pi.hThread);
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);
    Process result;
    for(;;){
        auto wait=WaitForSingleObject(pi.hProcess,30);
        if(wait==WAIT_OBJECT_0){DWORD rc=1;GetExitCodeProcess(pi.hProcess,&rc);result.rc=static_cast<int>(rc);break;}
        std::error_code statError;
        const auto capturedSize=fs::file_size(capture,statError);
        if(wait!=WAIT_TIMEOUT||std::chrono::steady_clock::now()>=end||statError||capturedSize>max_log||stopped(cancel)){
            TerminateJobObject(job,1);WaitForSingleObject(pi.hProcess,2000);result.timeout=true;break;
        }
    }
    CloseHandle(pi.hProcess);CloseHandle(job);
    if(fs::file_size(capture)<=max_log)result.output=read(capture);
    return result;
}
#else
Process command(const Args& args,const fs::path& capture,int seconds,const fs::path& cancel={}) {
    int fd=open(capture.c_str(),O_WRONLY|O_CREAT|O_EXCL,0600);
    if(fd<0)bad("cannot open private process transcript");
    std::vector<char*> argv;for(const auto& arg:args)argv.push_back(const_cast<char*>(arg.c_str()));argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;posix_spawnattr_t attr;
    auto error=posix_spawn_file_actions_init(&actions);
    if(error){close(fd);bad("cannot initialize process capture");}
    error=posix_spawnattr_init(&attr);
    if(error){posix_spawn_file_actions_destroy(&actions);close(fd);bad("cannot initialize process group");}
    if(!error)error=posix_spawn_file_actions_adddup2(&actions,fd,STDOUT_FILENO);
    if(!error)error=posix_spawn_file_actions_adddup2(&actions,fd,STDERR_FILENO);
    if(!error)error=posix_spawn_file_actions_addopen(&actions,STDIN_FILENO,"/dev/null",O_RDONLY,0);
    if(!error)error=posix_spawn_file_actions_addclose(&actions,fd);
    if(!error)error=posix_spawnattr_setpgroup(&attr,0);
    if(!error)error=posix_spawnattr_setflags(&attr,POSIX_SPAWN_SETPGROUP);
    pid_t child=0;
    if(!error)error=posix_spawn(&child,args.front().c_str(),&actions,&attr,argv.data(),environ);
    posix_spawn_file_actions_destroy(&actions);posix_spawnattr_destroy(&attr);close(fd);
    if(error)bad("backend process cannot launch: "+std::to_string(error));
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);
    int status=0;Process result;
    for(;;){
        auto poll=waitpid(child,&status,WNOHANG);
        if(poll==child){result.rc=WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);
            // A compiler wrapper must not leave a descendant writing evidence.
            kill(-child,SIGKILL);break;}
        std::error_code statError;
        const auto capturedSize=fs::file_size(capture,statError);
        if((poll<0&&errno!=EINTR)||std::chrono::steady_clock::now()>=end||statError||capturedSize>max_log||stopped(cancel)){
            kill(-child,SIGKILL);while(waitpid(child,&status,0)<0&&errno==EINTR){}
            result.timeout=true;break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    if(fs::file_size(capture)<=max_log)result.output=read(capture);
    return result;
}
#endif
string observed_version(const Process& p,const string& prefix) {
    if(p.rc||p.timeout)return {};
    std::istringstream lines(p.output);string line;
    while(std::getline(lines,line))if(line.starts_with(prefix)){
        const auto tail=line.substr(prefix.size());const auto end=tail.find_first_of(" \t\r");
        const auto token=tail.substr(0,end);
        // Only the observed exact stable release belongs to this matrix.
        if(token=="12.0"&&sv::trim(tail)!="12.0 (stable) ()"&&sv::trim(tail)!="12.0 (stable)")return token+"-unverified-build";
        return token;
    }
    return {};
}
string mask(unsigned bits) {
    string value((bits+3)/4,'f');if(bits%4)value.front()="0123456789abcdef"[(1u<<(bits%4))-1];return value;
}
void obligation(std::ostringstream& s,const string& field,unsigned bits,const string& required,
                const string& checked,const string& unknown,const string& diff) {
    s<<"$display(\"[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD="<<field
     <<" REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK="
     <<mask(bits)<<" REASON=-\", "<<required<<","<<checked<<","<<required<<"-"<<checked<<","<<unknown<<","<<diff<<");\n";
}
struct Pin {string name,dir,id;unsigned bits=0;};
struct Design {
    fs::path project;
    J doc;string doc_sha,top,clock,reset,edge,polarity;
    std::vector<Pin> ports;std::map<string,string> params;
    std::map<fs::path,string> reviewed,rtl;
    std::vector<fs::path> ordered,include;
    Args defines;
    J ignored=J::array();
    const Pin& by_name(const string& name,const string& dir,unsigned width=0) const {
        for(const auto& p:ports)if(p.name==name){
            if(p.dir!=dir||(width&&p.bits!=width))bad("quick profile incompatible port "+name);
            return p;
        }
        bad("quick profile missing port "+name);
    }
    const Pin& by_id(const J& id,const string& dir,unsigned width=0) const {
        if(!id.is_string())bad("quick profile physical port binding must be a string");
        for(const auto& p:ports)if(p.id==id.get<string>())return by_name(p.name,dir,width);
        bad("quick profile has unresolved physical port binding");
    }
    void recheck() const {
        if(sha256_file(project/ir::filename)!=doc_sha)bad("canonical project changed during quick run");
        ProjectTree tree(project);ir::check_editor_sources(tree,doc,false);tree.verify();
        for(const auto& [path,digest]:reviewed)if(!fs::is_regular_file(path)||sha256_file(path)!=digest)
            bad("reviewed source changed during quick run");
    }
};
Design load_design(const fs::path& project,const string& blueprint={}) {
    Design d;d.project=fs::canonical(project);ProjectTree tree(d.project);
    auto raw=tree.bytes(ir::filename);if(!raw)bad("reviewed E06 canonical project is required");
    d.doc_sha=sha256(*raw);d.doc=ir::parse(*raw,ir::filename);ir::validate(d.doc,ir::filename);
    ir::check_editor_sources(tree,d.doc,false);tree.verify();
    const auto& doc=d.doc;const auto& dut=doc.at("dut");
    std::optional<blueprint_profiles::Definition> known;
    if(!blueprint.empty()) {
        if(!blueprint_profiles::known(blueprint))bad("unknown internal Blueprint route");
        known=blueprint_profiles::definition(blueprint);
        blueprint_profiles::verify_ir(*known,doc);
    }
    if(aux_ir::active(doc)&&(!known||!known->auxiliary()))
        bad("lightweight profile cannot model configured auxiliary adapters");
    if(doc.at("schema_minor")!=0||dut.at("compile_identity").get<string>()!=ir::compile_fingerprint(doc))
        bad("unknown minor or canonical compile fingerprint mismatch");
    if(doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1)bad("lightweight adapter needs one physical clock and reset");
    const auto& clk=doc.at("clock_domains")[0];const auto& rst=doc.at("resets")[0];
    d.clock=clk.at("name");d.reset=rst.at("name");d.edge=clk.at("edge");d.polarity=rst.at("polarity");
    d.top=dut.at("module");
    if(!ident(d.top)||!ident(d.clock)||!ident(d.reset)||clk.at("port_id").is_null()||rst.at("port_id").is_null()||
       (d.edge!="posedge"&&d.edge!="negedge")||(d.polarity!="low"&&d.polarity!="high"))
        bad("unresolved physical clock/reset or module");
    for(const auto& p:doc.at("ports")){
        auto width=p.at("width").at("bits");if(!width.is_number_unsigned()||!width.get<unsigned>()||width.get<uint64_t>()>256)
            bad("profile only supports explicit 1..256 bit scalar/packed ports");
        Pin pin{p.at("name"),p.at("direction"),p.at("id"),width.get<unsigned>()};
        if(!ident(pin.name)||(pin.dir!="input"&&pin.dir!="output"))bad("profile cannot bind unsupported/inout port");
        d.ports.push_back(pin);
    }
    if(d.by_id(clk.at("port_id"),"input",1).name!=d.clock||d.by_id(rst.at("port_id"),"input",1).name!=d.reset)
        bad("clock/reset identity mismatch");
    bool found=false;
    for(const auto& set:doc.at("parameter_sets"))if(set.at("id")==dut.at("parameter_set_id")){
        found=true;
        for(const auto& [name,val]:set.at("values").items()){
            const auto text=val.is_string()?val.get<string>():val.dump();
            if(!ident(name)||!decimal(text))bad("lightweight profile supports nonnegative decimal parameter overrides only");
            d.params.emplace(name,text);
        }
    }
    if(!found)bad("missing selected parameter set");
    std::map<string,fs::path> sources;
    for(const auto& source:doc.at("sources")){
        auto path=fs::canonical(d.project/sv::path_from_utf8(source.at("path").get<string>()));
        auto id=source.at("id").get<string>();
        if(!source.at("sha256").is_string())bad("source proof unavailable");
        if(doc.at("ownership").at(id).at("kind")=="external"){
            d.reviewed[path]=source.at("sha256");
            if(source.at("kind")=="rtl"||source.at("kind")=="header")d.rtl[path]=source.at("sha256");
        }
        sources.emplace(id,path);
    }
    for(const auto& id:dut.at("source_order")){
        auto file=sources.at(id.get<string>());if(!d.rtl.contains(file))bad("unknown ordered RTL");
        // An HDL file is data, not an argument/preprocessor option.
        if(file.extension()!=".sv"&&file.extension()!=".v")bad("unsupported HDL source for quick profile");
        d.ordered.push_back(file);
    }
    if(d.ordered.empty())bad("ordered canonical RTL missing");
    // The only extra compiled project sources are the managed adapter assets
    // of an explicitly known, exact typed Blueprint. Ordinary quick still
    // refuses auxiliary configurations. Include each actual source in the
    // same dependency/SHA recheck as real DUT HDL.
    if(known)for(const auto& name:blueprint_profiles::adapters(*known)){
        unsigned matched=0;
        for(const auto& source:doc.at("sources"))if(source.at("path")==name){
            ++matched;
            const auto path=sources.at(source.at("id").get<string>());
            if(path!=d.project/sv::path_from_utf8(name)||d.rtl.contains(path))
                bad("changed or duplicate managed Blueprint adapter source");
            const auto sha=source.at("sha256").get<string>();
            d.rtl.emplace(path,sha);d.reviewed.emplace(path,sha);d.ordered.push_back(path);
        }
        if(matched!=1)bad("missing Blueprint adapter input inventory");
    }
    d.defines=dut.at("defines").get<Args>();
    for(const auto& def:d.defines)if(def.empty()||def.find_first_of("\r\n\0",0,3)!=string::npos)bad("invalid macro");
    for(const auto& dir:dut.at("include_dirs"))d.include.push_back(fs::canonical(d.project/sv::path_from_utf8(dir.get<string>())));
    d.recheck();return d;
}
// Generator emits a private selected light-profile bench, never modifies
// reviewed source, makes no changes to the formal class TB or formal RM.
string sig(const string& name){return "q_"+name;}
string common(const Design& d){
    std::ostringstream s;
    s<<"`timescale 1ns/1ps\nmodule svut_quick_top;\n";
    for(const auto& p:d.ports){
        s<<(p.dir=="input"?"logic ":"wire ");
        if(p.bits>1)s<<"["<<p.bits-1<<":0] ";
        s<<sig(p.name);
        if(p.dir=="input")s<<"="<<(p.name==d.reset?(d.polarity=="low"?"1'b1":"1'b0"):"'0");
        s<<";\n";
    }
    s<<"always #5 "<<sig(d.clock)<<"=~"<<sig(d.clock)<<";\n"<<d.top;
    if(!d.params.empty()){
        s<<" #(";bool first=true;for(const auto& [n,v]:d.params){if(!first)s<<", ";first=false;s<<"."<<n<<"("<<v<<")";}s<<")";
    }
    s<<" dut(";bool first=true;for(const auto& p:d.ports){if(!first)s<<",";first=false;s<<"."<<p.name<<"("<<sig(p.name)<<")";}s<<");\n";
    s<<"localparam integer N=12; integer cycle=0, errors=0;\n"
       "logic [3:0] four_state_probe=4'b10xz;\n"
       "task automatic issue(input string kind); begin errors=errors+1; "
       "$display(\"[FLOW_ISSUE] KIND=%s CYCLE=%0d\",kind,cycle); end endtask\n";
    return s.str();
}
string initial(const Design& d){
    const auto drive=d.edge=="posedge"?"negedge":"posedge";
    std::ostringstream s;
    s<<"initial begin\n"
       "$display(\""<<marker<<"\");\n";
    for(const auto& pin:d.ports)
        s<<"if($bits(dut."<<pin.name<<")!="<<pin.bits<<") begin "
           "$display(\"[FLOW_ISSUE] KIND=PORT_WIDTH FIELD="<<pin.name<<"\"); $fatal(1); end\n";
    s<<"if(four_state_probe !== 4'b10xz || four_state_probe === 4'b1000 || ^four_state_probe !== 1'bx) begin "
       "$display(\"[FLOW_ISSUE] KIND=FOUR_STATE_UNAVAILABLE\"); $fatal(1); end\n"
       "$dumpfile(\"quick.vcd\"); $dumpvars(0,svut_quick_top);\n"
       "#1 "<<sig(d.reset)<<"=1'b"<<(d.polarity=="low"?0:1)<<"; repeat(2) @("<<drive<<" "<<sig(d.clock)<<"); #1; "
       <<sig(d.reset)<<"=1'b"<<(d.polarity=="low"?1:0)<<";\n";
    return s.str();
}
string finish(const string& expected){
    return string("$display(\"")+end_marker+"\");\nif("+expected+")begin $display(\"[TB_TOP] SIMULATION PASS\"); $finish; end else begin "
      "$display(\"[TB_TOP] SIMULATION FAIL\"); $fatal(1,\"E04 quick check failed\"); end\nend\nendmodule\n";
}
string alu(Design& d,bool omit) {
    const auto& a=d.by_name("data_a_i","input"),&b=d.by_name("data_b_i","input",a.bits);
    (void)b;
    d.by_name("valid_i","input",1);d.by_name("opcode_i","input",1);d.by_name("valid_o","output",1);
    d.by_name("carry_o","output",1);d.by_name("result_o","output",a.bits);
    for(const auto& ch:d.doc.at("channels"))if(ch.at("mode")!="fixed_latency")bad("ALU profile expects fixed-latency project");
    const std::set<string> used={d.clock,d.reset,"data_a_i","data_b_i","valid_i","opcode_i","valid_o","carry_o","result_o"};
    for(const auto& p:d.ports)if(!used.contains(p.name))d.ignored.push_back(p.name);
    std::ostringstream s;s<<common(d);
    const auto drive=d.edge=="posedge"?"negedge":"posedge";
    s<<"localparam integer W="<<a.bits<<";\n"
      "integer sent=0, ck_data=0, ck_carry=0, diff_data=0, diff_carry=0, unknown_data=0, unknown_carry=0;\n"
      "logic prev_valid=0; logic [W:0] prev_expected='0;\n";
    s<<initial(d);
    // Twelve independently specified operations and bubbles; drive opposite
    // edge, compare after NBA on selected sample edge (two registered stages).
    s<<"for(cycle=0;cycle<2*N+3;cycle=cycle+1) begin\n"
       "  q_valid_i=(cycle%2==0 && sent<N);\n"
       "  if(q_valid_i) begin\n"
       "    q_opcode_i=sent%2;\n"
       "    case(sent%4) 0: begin q_data_a_i='1;q_data_b_i=1;end\n"
       "      1:begin q_data_a_i='1;q_data_b_i='0;end\n"
       "      2:begin q_data_a_i=sent+3;q_data_b_i=sent+7;end\n"
       "      3:begin q_data_a_i=sent+1;q_data_b_i=sent+9;end endcase\n"
       "  end\n"
       "  @("<<d.edge<<" "<<sig(d.clock)<<"); #1;\n"
       "  if(q_valid_o !== prev_valid) issue(\"ALU_VALID_SEQUENCE\");\n"
       "  if(prev_valid && q_valid_o===1'b1) begin\n";
    if(omit)s<<"    if(ck_carry!=0) begin\n";
    s<<"    ck_data=ck_data+1; if(^q_result_o===1'bx) unknown_data=unknown_data+1;\n"
       "    if(q_result_o!==prev_expected[W-1:0]) diff_data=diff_data+1;\n";
    if(omit)s<<"    end\n";
    s<<"    ck_carry=ck_carry+1; if(q_carry_o!==1'b0 && q_carry_o!==1'b1) unknown_carry=unknown_carry+1;\n"
       "    if(q_carry_o!==prev_expected[W]) diff_carry=diff_carry+1;\n"
       "  end\n"
       "  prev_valid=q_valid_i; if(q_valid_i) begin sent=sent+1;\n"
       "    prev_expected=q_opcode_i?{1'b0,q_data_a_i^q_data_b_i}:{1'b0,q_data_a_i}+{1'b0,q_data_b_i};end\n"
       "  @("<<drive<<" "<<sig(d.clock)<<"); #1;\nend\n"
       "if(sent!=N) issue(\"ALU_STIMULUS_COUNT\");\n";
    obligation(s,"result_o",a.bits,"N","ck_data","unknown_data","diff_data");
    obligation(s,"carry_o",1,"N","ck_carry","unknown_carry","diff_carry");
    s<<"$display(\"[SVUT_OBLIGATIONS_END_V1] COUNT=2\");\n";
    s<<finish("errors==0&&ck_data==N&&ck_carry==N&&unknown_data==0&&unknown_carry==0&&diff_data==0&&diff_carry==0");
    return s.str();
}
string rv(Design& d,bool omit) {
    const auto& channels=d.doc.at("channels");
    if(channels.size()!=1||channels[0].at("mode")!="ordered_untagged")bad("RV echo profile needs one untagged ordered physical channel");
    const auto& p=channels[0].at("protocol");
    if(p.at("request_payload").size()!=1||p.at("response_payload").size()!=1)bad("RV echo supports one equal-width payload each direction");
    const auto& req=d.by_id(p.at("request_payload")[0],"input");
    const auto& rsp=d.by_id(p.at("response_payload")[0],"output",req.bits);
    const auto reqv=sig(d.by_id(p.at("request_valid"),"input",1).name), reqr=sig(d.by_id(p.at("request_ready"),"output",1).name);
    const auto rspv=sig(d.by_id(p.at("response_valid"),"output",1).name), rspr=sig(d.by_id(p.at("response_ready"),"input",1).name);
    const auto reqd=sig(req.name),rspd=sig(rsp.name);
    const auto capacity=p.at("capacity").get<unsigned>(),waitReady=p.at("wait_ready").get<unsigned>(),
           waitAvailable=p.at("wait_available").get<unsigned>(),waitConsume=p.at("wait_consume").get<unsigned>();
    if(!capacity||capacity>1024||!waitReady||waitReady>4096||!waitAvailable||waitAvailable>4096||!waitConsume||waitConsume>4096)
        bad("RV quick profile requires bounded, positive reviewed handshake limits");
    const std::set<string> used={d.clock,d.reset,req.name,rsp.name,reqv.substr(2),reqr.substr(2),rspv.substr(2),rspr.substr(2)};
    for(const auto& port:d.ports)if(!used.contains(port.name))d.ignored.push_back(port.name);
    const auto drive=d.edge=="posedge"?"negedge":"posedge";
    std::ostringstream s;s<<common(d);
    s<<"localparam integer W="<<req.bits<<", CAP="<<capacity<<", READY_LIMIT="<<waitReady<<", AVAIL_LIMIT="<<waitAvailable
     <<", CONSUME_LIMIT="<<waitConsume<<", MAX_CYCLE="<<(12*(waitReady+waitAvailable+waitConsume+4)+8)<<";\n"
       "logic [W-1:0] expected[0:N-1],held_data; integer started[0:N-1];\n"
       "integer sent=0,popped=0,checked=0,diff=0,unknown=0,wait_req=0,offered_tick=-1,stall_cycles=0;\n"
       "logic holding=0;\n"<<initial(d);
    s<<"for(cycle=0;cycle<MAX_CYCLE && (popped<N || cycle<12);cycle=cycle+1) begin\n"
       "  "<<reqv<<"=sent<N; "<<reqd<<"=sent*37+3; "<<rspr<<"=(cycle%7>=3);\n"
       "  @("<<d.edge<<" "<<sig(d.clock)<<");\n"
       "  if(^{"<<reqr<<","<<rspv<<"}===1'bx) issue(\"RV_UNKNOWN_CONTROL\");\n"
       "  if(holding && ("<<rspv<<"!==1'b1 || "<<rspd<<"!==held_data)) issue(\"RV_STALL_UNSTABLE\");\n"
       "  holding=("<<rspv<<"===1'b1 && "<<rspr<<"===1'b0);if(holding) begin held_data="<<rspd<<";stall_cycles=stall_cycles+1;end\n"
       "  if("<<reqv<<"===1'b1 && "<<reqr<<"===1'b1) begin expected[sent]="<<reqd<<";started[sent]=cycle;sent=sent+1;wait_req=0;end\n"
       "  else if("<<reqv<<"===1'b1) begin wait_req=wait_req+1;if(wait_req>READY_LIMIT)issue(\"RV_WAIT_READY\");end\n"
       "  if("<<rspv<<"===1'b1) begin\n"
       "    if(popped>=sent) issue(\"RV_EXTRA_RESPONSE\");\n"
       "    else begin if(offered_tick<0)begin offered_tick=cycle;if(cycle-started[popped]>AVAIL_LIMIT)issue(\"RV_LATE_AVAILABLE\");end\n"
       "      if("<<rspr<<"===1'b1) begin\n";
    if(omit)s<<"        if(popped!=0)begin\n";
    s<<"        checked=checked+1; if(^"<<rspd<<"===1'bx)unknown=unknown+1; if("<<rspd<<"!==expected[popped])diff=diff+1;\n";
    if(omit)s<<"        end\n";
    s<<"        popped=popped+1;offered_tick=-1;\n"
       "      end else if(cycle-offered_tick>CONSUME_LIMIT)issue(\"RV_WAIT_CONSUME\");\n"
       "    end\n"
       "  end else if(popped<sent && cycle-started[popped]>AVAIL_LIMIT)issue(\"RV_WAIT_AVAILABLE\");\n"
       "  if(sent-popped>CAP)issue(\"RV_CAPACITY\");\n"
       "  @("<<drive<<" "<<sig(d.clock)<<"); #1;\nend\n"
       // Drain several additional physical edges to reject duplicate/extra responses.
       <<reqv<<"=0;"<<rspr<<"=1;repeat(3)begin @("<<d.edge<<" "<<sig(d.clock)<<");"
       "if("<<rspv<<"!==1'b0)issue(\"RV_EXTRA_OR_UNKNOWN_TAIL\");@("<<drive<<" "<<sig(d.clock)<<"); #1;end\n"
       "if(sent!=N||popped!=N)issue(\"RV_MISSING_TRANSFER\");"
       "if(stall_cycles==0)issue(\"RV_BACKPRESSURE_NOT_EXERCISED\");\n";
    obligation(s,rsp.name,rsp.bits,"N","checked","unknown","diff");
    s<<"$display(\"[SVUT_OBLIGATIONS_END_V1] COUNT=1\");\n";
    s<<finish("errors==0&&checked==N&&unknown==0&&diff==0");
    return s.str();
}

// Early U05 selected lightweight adapter consumes the actual verified S13
// MEMH rows, not a second hardcoded stimulus stream. Only the deliberately
// bounded absolute rows of these two blueprint profiles are supported.
struct Scene {
    J receipt;
    std::vector<std::map<string,std::uint64_t>> rows;
    std::set<string> names;
};
Scene load_scene(const Design& d,const fs::path& path){
    auto bundle=scenarios::verify(d.project,path);const auto& layout=bundle.layout;
    auto bits=layout.at("word_bits").get<unsigned>();
    Scene out;
    out.receipt={{"layout_sha256",layout.at("layout_sha256")},{"memh_sha256",layout.at("memh_sha256")},
        {"source_sha256",layout.at("source_sha256")},{"rows",layout.at("total_cycles")},{"seed",layout.at("seed")},
        {"drive","verified S13 MEMH absolute rows, independent lightweight oracle"}};
    std::istringstream input(bundle.memh);string line;
    while(std::getline(input,line)){
        if(line.empty()||line.size()!=(bits+3)/4||out.rows.size()>=128)bad("blueprint scenario rows must be bounded exact MEMH");
        auto slice=[&](unsigned width,unsigned offset){
            if(!width||width>64||offset+width>bits)bad("blueprint scenario field outside exact width");
            std::uint64_t v=0;
            for(unsigned i=0;i<width;++i){
                const auto bit=offset+i;const auto ch=line[line.size()-1-bit/4];
                const auto nib=string("0123456789abcdef").find(ch);
                if(nib==string::npos)bad("blueprint scenario non-hex MEMH row");
                if((nib>>(bit%4))&1)v|=std::uint64_t(1)<<i;
            }return v;
        };
        std::map<string,std::uint64_t> row;
        for(const auto& f:layout.at("fields")){
            auto name=f.at("name").get<string>(),role=f.at("role").get<string>();
            auto width=f.at("width").get<unsigned>(),offset=f.at("offset").get<unsigned>();
            const auto value=slice(width,offset);
            if(role=="data"){
                const auto& port=d.by_id(f.at("port_id"),"input",width);
                if(port.name!=name||(!row.emplace(name,value).second))bad("scenario declared port identity mismatch");
                out.names.insert(name);
            }else if((role=="wait_limit"&&value!=0)||(role=="reset_active"&&value!=0)||
                     (role=="drive_slot"&&value!=1)||(role=="row_present"&&value!=1))
                bad("early blueprint requires absolute active rows after actual adapter reset; no hidden wait/reset");
        }
        out.rows.push_back(std::move(row));
    }
    if(out.rows.size()!=layout.at("total_cycles").get<unsigned>()||out.rows.empty()||
       layout.at("maximum_runtime_ticks")!=layout.at("total_cycles"))bad("scene row count/runtime budget mismatch");
    return out;
}
void drive_scene(std::ostringstream& s,const Design& d,const Scene& scene){
    s<<"for(cycle=0;cycle<"<<scene.rows.size()<<";cycle=cycle+1) begin\ncase(cycle)\n";
    for(std::size_t i=0;i<scene.rows.size();++i){
        s<<i<<": begin ";
        for(const auto& [name,value]:scene.rows[i]){
            const auto& p=d.by_name(name,"input");
            s<<sig(name)<<"="<<p.bits<<"'d"<<value<<"; ";
        }s<<"end\n";
    }s<<R"SV(default: $fatal(1,"invalid scene cycle"); endcase
)SV";
}
string bind_scene_body(string body,const std::map<string,string>& bindings){
    for(const auto& [key,value]:bindings){
        const auto mark="@"+key+"@";
        std::size_t at=0;while((at=body.find(mark,at))!=body.npos){body.replace(at,mark.size(),value);at+=value.size();}
    }
    // Every template substitution is an already-reviewed identifier or numeric
    // count from the canonical scope; SystemVerilog @(...) is not a token.
    if(body.find("@EDGE@")!=body.npos||body.find("@CLK@")!=body.npos||body.find("@DRIVE@")!=body.npos)bad("unbound scene timing");
    return body;
}
string alu_scene(Design& d,const Scene& scene,bool omit) {
    const auto& a=d.by_name("data_a_i","input");
    d.by_name("data_b_i","input",a.bits);d.by_name("valid_i","input",1);d.by_name("opcode_i","input",1);
    d.by_name("valid_o","output",1);d.by_name("carry_o","output",1);d.by_name("result_o","output",a.bits);
    if(scene.names!=std::set<string>{"data_a_i","data_b_i","valid_i","opcode_i"})bad("ALU blueprint scene input set mismatch");
    for(const auto& ch:d.doc.at("channels"))if(ch.at("mode")!="fixed_latency")bad("ALU blueprint requires fixed latency");
    int offers=0;for(const auto& row:scene.rows)offers+=row.at("valid_i")!=0;
    if(offers!=12||scene.rows.back().at("valid_i"))bad("ALU blueprint scene must have 12 operations and final drain");
    const std::set<string> used={d.clock,d.reset,"data_a_i","data_b_i","valid_i","opcode_i","valid_o","carry_o","result_o"};
    for(const auto& port:d.ports)if(!used.contains(port.name))bad("ALU blueprint cannot ignore ports");
    const auto drive=d.edge=="posedge"?"negedge":"posedge";
    std::ostringstream s;s<<common(d);
    s<<"localparam integer W="<<a.bits<<R"SV(;
integer sent=0, ck_data=0, ck_carry=0, diff_data=0, diff_carry=0, unknown_data=0, unknown_carry=0;
logic prev_valid=0; logic [W:0] prev_expected='0;
)SV"<<initial(d);
    drive_scene(s,d,scene);
    s<<bind_scene_body(R"SV(
@(@EDGE@ @CLK@); #1;
if(q_valid_o !== prev_valid) issue("ALU_VALID_SEQUENCE");
if(prev_valid && q_valid_o===1'b1) begin
@OMIT_BEGIN@
ck_data=ck_data+1; if(^q_result_o===1'bx) unknown_data=unknown_data+1;
if(q_result_o!==prev_expected[W-1:0]) diff_data=diff_data+1;
@OMIT_END@
ck_carry=ck_carry+1; if(q_carry_o!==1'b0 && q_carry_o!==1'b1) unknown_carry=unknown_carry+1;
if(q_carry_o!==prev_expected[W]) diff_carry=diff_carry+1;
end
prev_valid=q_valid_i; if(q_valid_i) begin sent=sent+1;
prev_expected=q_opcode_i?{1'b0,q_data_a_i^q_data_b_i}:{1'b0,q_data_a_i}+{1'b0,q_data_b_i};end
@(@DRIVE@ @CLK@); #1;
end
if(sent!=N)issue("ALU_STIMULUS_COUNT");
$display("[ALU_BLUEPRINT_TRACE] accepted=%0d rows=%0d",sent,cycle);
)SV",{{"EDGE",d.edge},{"CLK",sig(d.clock)},{"DRIVE",drive},{"OMIT_BEGIN",omit?"if(ck_carry!=0)begin":""},{"OMIT_END",omit?"end":""}});
    obligation(s,"result_o",a.bits,"N","ck_data","unknown_data","diff_data");
    obligation(s,"carry_o",1,"N","ck_carry","unknown_carry","diff_carry");
    s<<R"SV($display("[SVUT_OBLIGATIONS_END_V1] COUNT=2");
)SV";
    s<<finish("errors==0&&ck_data==N&&ck_carry==N&&unknown_data==0&&unknown_carry==0&&diff_data==0");
    return s.str();
}
string rv_fifo_scene(Design& d,const Scene& scene,bool omit){
    const auto& channels=d.doc.at("channels");
    if(channels.size()!=1||channels[0].at("mode")!="ordered_untagged")bad("FIFO blueprint needs one ordered untagged physical channel");
    const auto& p=channels[0].at("protocol");
    if(p.at("capacity")!=3||p.at("request_payload").size()!=1||p.at("response_payload").size()!=1)
        bad("FIFO blueprint depth must be exactly 3");
    const auto& req=d.by_id(p.at("request_payload")[0],"input");
    const auto& rsp=d.by_id(p.at("response_payload")[0],"output",req.bits);
    const auto& qv=d.by_id(p.at("request_valid"),"input",1),&qr=d.by_id(p.at("request_ready"),"output",1);
    const auto& rv=d.by_id(p.at("response_valid"),"output",1),&rr=d.by_id(p.at("response_ready"),"input",1);
    const auto reqv=sig(qv.name),reqr=sig(qr.name),rspv=sig(rv.name),rspr=sig(rr.name),reqd=sig(req.name),rspd=sig(rsp.name);
    if(scene.names!=std::set<string>{qv.name,rr.name,req.name})
        bad("FIFO blueprint scene input binding mismatch");
    const std::set<string> used={d.clock,d.reset,req.name,rsp.name,qv.name,qr.name,rv.name,rr.name};
    for(const auto& port:d.ports)if(!used.contains(port.name))bad("FIFO blueprint cannot ignore ports");
    unsigned g_sent=0,g_popped=0,blocked=0,simultaneous=0,stalls=0,max_occ=0;
    for(const auto& row:scene.rows){
        const auto occ=g_sent-g_popped;
        const bool valid=occ!=0,ready=occ<3||(valid&&row.at(rr.name));
        const bool push=ready&&row.at(qv.name),pop=valid&&row.at(rr.name);
        blocked+=!ready&&row.at(qv.name);stalls+=valid&&!row.at(rr.name);simultaneous+=push&&pop;
        g_sent+=push;g_popped+=pop;max_occ=std::max(max_occ,g_sent-g_popped);
    }
    if(g_sent!=12||g_popped!=12||blocked==0||!stalls||!simultaneous||max_occ!=3)
        bad("FIFO scene does not independently exercise 12 transfers, full/block/stall, simultaneous and empty");
    const auto drive=d.edge=="posedge"?"negedge":"posedge";
    std::ostringstream s;s<<common(d);
    s<<"localparam integer W="<<req.bits<<R"SV(, CAP=3;
logic [W-1:0] golden[0:N-1],held_data; integer golden_sent=0,golden_popped=0;
integer sent=0,popped=0,checked=0,diff=0,unknown=0,blocked=0,stall=0,simultaneous=0;
logic expected_valid, expected_ready, holding=0, actual_push,actual_pop;
)SV"<<initial(d);
    drive_scene(s,d,scene);
    s<<bind_scene_body(R"SV(
@(@EDGE@ @CLK@);
expected_valid=(golden_sent!=golden_popped);expected_ready=(golden_sent-golden_popped<CAP)||(expected_valid&&@RSP_R@);
if(@REQ_R@!==expected_ready)issue("FIFO_READY_OR_CAPACITY");
if(@RSP_V@!==expected_valid)issue("FIFO_VALID_OR_EMPTY");
if(holding&&(@RSP_V@!==1'b1||@RSP_D@!==held_data))issue("FIFO_STALL_UNSTABLE");
holding=(@RSP_V@===1'b1&&@RSP_R@===1'b0);if(holding)begin held_data=@RSP_D@;stall=stall+1;end
actual_push=(@REQ_V@===1'b1&&@REQ_R@===1'b1);actual_pop=(@RSP_V@===1'b1&&@RSP_R@===1'b1);
if(@REQ_V@===1'b1&&@REQ_R@===1'b0)blocked=blocked+1;
if(actual_push)sent=sent+1;if(actual_pop)popped=popped+1;if(actual_push&&actual_pop)simultaneous=simultaneous+1;
if(expected_valid&&@RSP_R@)begin
if(actual_pop)begin
@OMIT_BEGIN@
checked=checked+1;if(^@RSP_D@===1'bx)unknown=unknown+1;
if(@RSP_D@!==golden[golden_popped])diff=diff+1;
@OMIT_END@
end golden_popped=golden_popped+1;end
if(expected_ready&&@REQ_V@)begin if(golden_sent>=N)issue("FIFO_EXTRA_EXPECTED");else begin golden[golden_sent]=@REQ_D@;golden_sent=golden_sent+1;end end
@(@DRIVE@ @CLK@); #1;
end
if(golden_sent!=N||golden_popped!=N||sent!=N||popped!=N)issue("FIFO_MISSING_OR_EXTRA");
if(blocked!=@BLOCKED@||stall!=@STALLS@||simultaneous!=@SIMULTANEOUS@)issue("FIFO_BOUNDARY_COVERAGE");
$display("[RV_BLUEPRINT_TRACE] accepted=%0d consumed=%0d blocked=%0d stall=%0d simultaneous=%0d rows=%0d",sent,popped,blocked,stall,simultaneous,cycle);
)SV",{{"EDGE",d.edge},{"CLK",sig(d.clock)},{"DRIVE",drive},{"REQ_V",reqv},{"REQ_R",reqr},{"REQ_D",reqd},
    {"RSP_V",rspv},{"RSP_R",rspr},{"RSP_D",rspd},{"BLOCKED",std::to_string(blocked)},{"STALLS",std::to_string(stalls)},
    {"SIMULTANEOUS",std::to_string(simultaneous)},{"OMIT_BEGIN",omit?"if(golden_popped!=0)begin":""},{"OMIT_END",omit?"end":""}});
    obligation(s,rsp.name,rsp.bits,"N","checked","unknown","diff");
    s<<R"SV($display("[SVUT_OBLIGATIONS_END_V1] COUNT=1");
)SV";
    s<<finish("errors==0&&checked==N&&unknown==0&&diff==0");
    return s.str();
}
} // namespace

Json declare(const string& name,const string& version,const Args& flags) {
    if(name!="uvs"&&name!="vcs"&&name!="xcelium"&&name!="verilator"&&name!="icarus")
        bad("backend must be uvs, vcs, xcelium, verilator or icarus");
    J out={{"schema","svut.backend.v1"},{"name",name},{"version",version},{"flags",flags},
        {"capabilities",J::object()},{"level_ceiling",nullptr},{"qualification","UNSUPPORTED"},
        {"formal_signoff",false},{"verified_executable",false},
        {"levels",{{"L0","static parsing and elaboration only"},{"L1","light functional smoke only"},
                    {"L2","verified subset of formal generated TB"},{"L3","qualified complete four-state and declared assertion execution"}}},
        {"limitations",J::array()}};
    auto& caps=out["capabilities"];for(const auto& c:columns)caps[c]="unverified";
    auto& why=out["limitations"];
    if(name=="icarus"&&version=="12.0"&&(flags==icarus_flags||flags==Args{"-g2012"})){
        caps={{"class","unsupported"},{"virtual_interface","unsupported"},{"mailbox","unsupported"},
              {"clocking","unsupported"},{"four_state","supported"},{"sva","unsupported"},{"coverage","unverified"},
              {"waveform","supported"},{"exit_code","supported"}};
        if(flags!=icarus_flags)caps["waveform"]="unverified";
        out["level_ceiling"]="L1";out["qualification"]="LIMITED";
        why={"Icarus 12.0: generated procedural light bench; formal virtual-interface/class TB and declared SVA not executed",
             "No commercial full-environment signoff; VCD is an actual quick-run artifact, not formal coverage",
             "Reference matrix is a tested profile, not proof of this machine's executable"};
    }else if(name=="verilator"&&version=="5.054"&&(flags==verilator_flags||flags==verilator_class_flags)){
        const bool class_profile=flags==verilator_class_flags;
        // F06 adapted class fixture and E06 timed-interface fixture used
        // separate exact feature switches. Do not transfer demonstrated
        // capabilities from one configuration into the other.
        caps["clocking"]="limited";caps["four_state"]="unsupported";caps["exit_code"]="supported";
        if(class_profile)for(const auto* key:{"class","virtual_interface","mailbox"})caps[key]="limited";
        out["level_ceiling"]="L1";out["qualification"]="LIMITED";
        why={class_profile?"W1.2/F06 generated classes after documented compatibility adaptations; no complete unmodified formal TB":
                      "E06/S13 actual generated timed interface and DUT with this exact feature switch profile; class/mailbox not tested in this profile",
             "Two-state execution cannot prove X/Z; declared SVA execution remains unverified even when --assert is present"};
    }else{
        why={"No verified version and exact compile-flag profile: unsupported for signoff and unverified for individual capabilities",
             "UVS/VCS/Xcelium require site-specific measured version, switches, complete four-state and asserted-rule execution; legacy UVS results are not E04 matrix-certified"};
    }
    return out;
}
std::optional<string> observe_commercial_version(const fs::path& path,const string& family) {
    // Fixed observed tool query per known family; no shell, custom command,
    // environment-provided answer, guessed version, or eligibility fallback.
    try {
        if(!path.is_absolute()||!fs::is_regular_file(path))return {};
        const auto real=fs::canonical(path);
        const auto before=sim::executable_id(real);
        if(before.empty())return {};
        string flag;
        if(family=="uvs")flag="-version";
        else if(family=="vcs")flag="-ID";
        else if(family=="xcelium")flag="-version";
        else return {};
        Directory tmp; // absolute capture, do not change the shared process cwd
        const auto observed=command({sv::utf8(real),flag},tmp.path/"commercial-version.txt",5);
        if(observed.rc!=0||observed.timeout||observed.output.empty()||observed.output.size()>4096||
           fs::canonical(path)!=real||sim::executable_id(real)!=before)return {};
        string normalized;
        for(size_t i=0;i<observed.output.size();++i){
            const auto c=static_cast<unsigned char>(observed.output[i]);
            if(c=='\r'&&i+1<observed.output.size()&&observed.output[i+1]=='\n')continue;
            if((c<32&&c!='\n'&&c!='\t')||c==127)return {};
            normalized.push_back(static_cast<char>(c));
        }
        while(!normalized.empty()&&(normalized.back()=='\n'||normalized.back()=='\t'||normalized.back()==' '))normalized.pop_back();
        if(normalized.empty())return {};
        auto lower=normalized;for(auto& c:lower)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
        if(lower.find("icarus verilog")!=string::npos||lower.find("verilator")!=string::npos)return {};
        // This tool's observation is only data for a separately protected,
        // exact per-run authority binding. It never grants FULL by itself.
        return normalized;
    }catch(const std::exception&){return {};}
}
Json catalog() {
    J profiles=J::array();
    profiles.push_back(declare("icarus","12.0",icarus_flags));
    profiles.push_back(declare("icarus","12.0",Args{"-g2012"}));
    profiles.push_back(declare("verilator","5.054",verilator_flags));
    profiles.push_back(declare("verilator","5.054",verilator_class_flags));
    for(const auto* name:{"uvs","vcs","xcelium"})profiles.push_back(declare(name,"unobserved",{}));
    return J{{"schema","svut.backend.matrix.v1"},{"reference_only",true},
             {"profiles",profiles},{"note","Exact registered version/flags. A matrix entry is not a live executable or run proof. Unknown site tool profiles are unverified."}};
}
namespace {
struct Quick {
    fs::path project;std::optional<fs::path> scene,evidence,table;string profile,compiler="iverilog",runtime="vvp",required="L1";
    Args flags=icarus_flags;bool omit=false,blueprint=false;
};
Quick parse_quick(const Args& args){
    if(args.size()<3)bad("Usage: svut backend quick PROJECT --profile alu|rv-echo|table [--table FILE] [--iverilog FILE --vvp FILE] [--require L1] [--flag FLAG]");
    Quick q;q.project=fs::absolute(sv::path_from_utf8(args[2]));std::set<string> used;bool explicit_flags=false;
    for(size_t i=3;i<args.size();++i){
        auto opt=args[i];if((opt!="--flag"&&!used.insert(opt).second)||++i==args.size())bad("duplicate or missing backend option "+opt);
        const auto& value=args[i];if(value.empty())bad("empty backend option");
        if(opt=="--profile")q.profile=value;
        else if(opt=="--iverilog")q.compiler=value;else if(opt=="--vvp")q.runtime=value;
        else if(opt=="--table")q.table=fs::absolute(sv::path_from_utf8(value));
        else if(opt=="--scenario")q.scene=fs::absolute(sv::path_from_utf8(value));
        else if(opt=="--evidence")q.evidence=fs::absolute(sv::path_from_utf8(value));
        else if(opt=="--require"){level(value);q.required=value;}
        else if(opt=="--flag"){if(!explicit_flags){q.flags.clear();explicit_flags=true;}q.flags.push_back(value);}
        else if(opt=="--fault"&&value=="omit-check")q.omit=true;
        else bad("unknown backend option "+opt);
    }
    if(q.profile=="table"){
        if(!q.table||q.scene||q.omit)bad("table profile requires --table FILE without --scenario or --fault");
    }else if(q.table|| (q.profile!="alu"&&q.profile!="rv-echo"))
        bad("explicit alu, rv-echo or table light oracle profile is required");
    return q;
}
struct PreparedBench{string text;std::optional<J> scene;};
PreparedBench prepare_bench(Design& d,const Quick& q){
    if(q.table){
        const auto raw=read(*q.table);
        const auto table=ir::parse(raw,"table");
        const auto plan=table_check::compile(d.doc,table);
        J receipt={{"schema","svut.table.receipt.v1"},{"sha256",sha256(raw)},{"seed","1"},
                   {"binding",table.at("binding")},{"latency",table.at("latency")},
                   {"rows",table.at("rows").size()},{"required_per_field",plan.required},{"masks",plan.masks}};
        return {common(d)+initial(d)+plan.body+finish("errors==0"),receipt};
    }
    if(q.blueprint){
        if(!q.scene)bad("known Blueprint requires its reviewed scene");
        const auto def=blueprint_profiles::definition(q.profile);
        if(def.auxiliary()){
            auto receipt=blueprint_profiles::verify_auxiliary_scene(def,d.project,*q.scene);
            return {blueprint_profiles::harness(def,d.doc),receipt};
        }
        auto scene=load_scene(d,*q.scene);
        scene.receipt["schema"]="svut.scenario.layout.v1";
        scene.receipt["drive"]="verified S13 absolute rows, independent arbiter priority oracle";
        return {blueprint_profiles::harness(def,d.doc,scene.rows),scene.receipt};
    }
    if(!q.scene)return {q.profile=="alu"?alu(d,q.omit):rv(d,q.omit),{}};
    auto scene=load_scene(d,*q.scene);
    return {q.profile=="alu"?alu_scene(d,scene,q.omit):rv_fifo_scene(d,scene,q.omit),scene.receipt};
}
void recheck_scene(const Design& d,const Quick& q,const PreparedBench& prepared){
    if(q.table){
        if(!prepared.scene||prepared.scene->at("sha256")!=sha256(read(*q.table)))
            bad("table changed during quick run");
        return;
    }
    if(!q.scene)return;
    J current;
    if(q.blueprint){
        const auto def=blueprint_profiles::definition(q.profile);
        if(def.auxiliary())current=blueprint_profiles::verify_auxiliary_scene(def,d.project,*q.scene);
        else{
            current=load_scene(d,*q.scene).receipt;
            current["schema"]="svut.scenario.layout.v1";
            current["drive"]="verified S13 absolute rows, independent arbiter priority oracle";
        }
    }else current=load_scene(d,*q.scene).receipt;
    if(!prepared.scene||current!=*prepared.scene)bad("reviewed scenario changed during actual quick run");
}
J result_for(const Quick& q){
    J r={{"schema","svut.backend.quick.v1"},{"profile",q.profile},{"requested_level",q.required},
        {"actual_level",nullptr},{"backend",declare("icarus","unobserved",q.flags)},
        {"verification_scope",q.profile=="alu"?"explicit two-register-stage ADD/XOR data/carry and valid oracle":
                     "ordered untagged echo, independent accepted-word checks and physical stalled-response stability"},
        {"not_checked",{"formal RM","formal class TB","declared SVA","formal coverage","commercial simulator","unconfigured functionality"}},
        {"fault_injection",q.omit?"omit-check":"none"},{"waveform_observed",false},{"log",""},{"audit",nullptr}};
    if(q.table)r["verification_scope"]="user table, masked fixed-latency data and valid checks; two drain cycles";
    if(q.scene)r["verification_scope"]=q.profile=="alu"?"verified S13 actual scene rows, independent pipeline data/carry/valid oracle":"verified S13 actual scene rows, independent depth-3 FIFO ready/valid/ordering model and physical boundary assertions";
    if(q.blueprint){
        r["verification_scope"]=q.profile=="round-robin-arbiter"?
            "actual S13 rows; independent round-robin, onehot, collision and mux oracle":
            "known reviewed auxiliary Blueprint plan; actual generated adapter, physical primary observer and independent architectural data oracle";
        r["not_checked"].push_back("L1 is not the full generated production class or formal SVA runtime");
    }
    return r;
}
void decision(J& result,const audit::Result& audit,judge::Context context){
    result["audit"]=audit::as_json(audit);
    result["judgment"]=J::parse(judge::evaluate(audit,context).json());
}
void reject(J& result,const string& why,judge::Execution execution=judge::Execution::NotStarted){
    audit::Result a;a.verdict="UNVERIFIED";a.reason=why;
    judge::Context c;c.execution=execution;c.qualification="UNSUPPORTED";c.smoke=false;
    decision(result,a,c);
    result["actual_level"]=nullptr;result["error"]=why;
}
std::set<fs::path> compiled_dependencies(const fs::path& dependencies,const fs::path& generated,const Design& d) {
    std::set<fs::path> actual;
    std::istringstream stream(read(dependencies));string row;
    while(std::getline(stream,row)){
        if(row.ends_with('\r'))row.pop_back();
        if(row.empty())continue;
        auto f=fs::canonical(sv::path_from_utf8(row));
        if(f!=generated&&!d.rtl.contains(f))bad("compiler used an undeclared HDL dependency: "+sv::utf8(f));
        actual.insert(f);
    }
    if(!actual.contains(generated))bad("dependency proof missing actual light bench");
    for(const auto& source:d.ordered)if(!actual.contains(source))bad("compiler dependency proof missing canonical RTL");
    for(const auto& f:actual)if(f!=generated&&sha256_file(f)!=d.rtl.at(f))bad("compiled source drift");
    // Every declared transitive HDL header must have been compiled. This is
    // deliberately conservative; macro-dependent/unproven graphs refuse smoke.
    for(const auto& [path,digest]:d.rtl)if(!actual.contains(path))bad("canonical HDL/header closure not observed by compiler");
    actual.erase(generated);return actual;
}
struct IcarusTools { fs::path compiler,runtime; string compilerId,runtimeId; };
// Shared actual executable/version/flag probe; the CLI owns the private
// directory and quick repeats the check at execution time independently.
IcarusTools inspect_icarus(const string& compiler,const string& runtime,const Args& flags,
                           const string& required,Directory& tmp,J& backend) {
    auto cc=sim::resolve_tool(tmp.old,compiler),runner=sim::resolve_tool(tmp.old,runtime);
    if(cc.empty()||runner.empty())bad(cc.empty()&&runner.empty()?
        "Icarus compiler (iverilog) and vvp runtime are required; no installation or fallback was attempted":
        cc.empty()?"Icarus compiler (iverilog) not found; select its executable; no fallback was attempted":
                   "Icarus vvp runtime not found; select its executable; no fallback was attempted");
    cc=fs::canonical(cc);runner=fs::canonical(runner);
    const auto ccId=sim::executable_id(cc),runnerId=sim::executable_id(runner);
    if(ccId.empty()||runnerId.empty())bad("cannot identify actual Icarus executable paths");
    tmp.enter();
    const auto cv=observed_version(command({sv::utf8(cc),"-V"},tmp.path/"compiler-version.txt",5),"Icarus Verilog version ");
    const auto rvv=observed_version(command({sv::utf8(runner),"-V"},tmp.path/"runtime-version.txt",5),"Icarus Verilog runtime version ");
    // Exact actual adapter flags; unknown switches never acquire eligibility.
    backend=declare("icarus",(cv.empty()||cv!=rvv)?"unverified":cv,flags);
    if(flags!=icarus_flags){
        backend["level_ceiling"]=nullptr;
        backend["qualification"]="UNSUPPORTED";
        for(auto& cap:backend["capabilities"])cap="unverified";
        backend["limitations"].push_back("Unknown actual quick-adapter feature flags; requires -g2012 -grelative-include");
    }
    backend["compiler"]={{"path",sv::utf8(cc)},{"version",cv},{"sha256",sha256_file(cc)}};
    backend["runtime"]={{"path",sv::utf8(runner)},{"version",rvv},{"sha256",sha256_file(runner)}};
    if(ccId!=sim::executable_id(cc)||runnerId!=sim::executable_id(runner))bad("backend path changed during version probe");
    backend["verified_executable"]=eligible(backend,"L1");
    if(!eligible(backend,required)||!eligible(backend,"L1"))
        bad("requested verification level or exact backend version/flags unavailable; formal signoff denied");
    return {cc,runner,ccId,runnerId};
}
J probe_icarus(const Args& args) {
    string compiler="iverilog",runtime="vvp",required="L1";std::set<string> used;
    J result={{"schema","svut.backend.probe.v1"},{"ready",false},{"formal_signoff",false},
              {"execution","NOT_STARTED"},{"reason",""},{"backend",declare("icarus","unverified",icarus_flags)}};
    try {
        for(size_t i=2;i<args.size();++i){
            const auto option=args[i];
            if(!used.insert(option).second||++i==args.size()||args[i].empty())bad("duplicate or missing probe option");
            if(option=="--iverilog")compiler=args[i];
            else if(option=="--vvp")runtime=args[i];
            else if(option=="--require"){level(args[i]);required=args[i];}
            else bad("unknown backend probe option");
        }
        result["requested_level"]=required;
        Directory tmp;
        (void)inspect_icarus(compiler,runtime,icarus_flags,required,tmp,result["backend"]);
        result["ready"]=true;
        result["reason"]="Actual tools and version/flags checked; DUT and independent checks have not run.";
    }catch(const std::exception& e){result["reason"]=e.what();}
    return result;
}
J quick(const Quick& q) {
    auto out=result_for(q);judge::Execution execution=judge::Execution::NotStarted;
    try {
        Directory tmp;
        const auto tools=inspect_icarus(q.compiler,q.runtime,q.flags,q.required,tmp,out["backend"]);
        const auto& cc=tools.compiler;const auto& runner=tools.runtime;
        const auto& ccId=tools.compilerId;const auto& runnerId=tools.runtimeId;
        auto d=load_design(q.project,q.blueprint?q.profile:string{});
        if(q.evidence){
            if((!q.scene&&!q.table)||!fs::is_directory(*q.evidence)||fs::is_symlink(fs::symlink_status(*q.evidence))||
               fs::canonical(*q.evidence)!=*q.evidence||!fs::is_empty(*q.evidence))
                bad("scenario evidence export requires an exact new empty directory");
            const auto relative=q.evidence->lexically_relative(d.project);
            if(!relative.empty()&&*relative.begin()!="..")bad("scenario evidence cannot modify the original project");
        }
        const auto prepared=prepare_bench(d,q);const auto& bench=prepared.text;
        if(prepared.scene)out[q.table?"table":"scenario"]=*prepared.scene;
        out["project"]={{"id",d.doc.at("project_id")},{"parameter_set_id",d.doc.at("dut").at("parameter_set_id")},
                        {"ir_sha256",d.doc_sha},{"compile_identity",d.doc.at("dut").at("compile_identity")},
                        {"ignored_ports",d.ignored},{"clock",d.clock},{"edge",d.edge},{"reset",d.reset},{"reset_polarity",d.polarity}};
        auto file=tmp.path/"quick.sv";write(file,bench);const auto benchSha=sha256(bench);
        out["generated_harness_sha256"]=benchSha;
        Args compile={sv::utf8(cc)};compile.insert(compile.end(),q.flags.begin(),q.flags.end());
        compile.insert(compile.end(),{"-s","svut_quick_top","-o","quick.vvp","-M","all=dependencies.txt"});
        for(const auto& dir:d.include){compile.push_back("-I");compile.push_back(sv::utf8(dir));}
        for(const auto& def:d.defines){compile.push_back("-D");compile.push_back(def);}
        for(const auto& source:d.ordered)compile.push_back(sv::utf8(source));
        compile.push_back("quick.sv");
        d.recheck();recheck_scene(d,q,prepared);execution=judge::Execution::ToolError;
        const auto cancel=q.table&&std::getenv("SVUT_TABLE_CANCEL")?q.table->parent_path()/".cancel":fs::path{};
        if(stopped(cancel))bad("table retest cancelled before compilation");
        auto compiled=command(compile,tmp.path/"compile.log",25,cancel);
        if(stopped(cancel))bad("table retest cancelled during compilation");
        out["compile_exit_code"]=compiled.rc;
        if(compiled.timeout){reject(out,"Icarus compilation exceeded bounded budget",judge::Execution::Timeout);return out;}
        if(compiled.rc){out["compile_log"]=compiled.output;reject(out,"Icarus could not compile declared lightweight design",execution);return out;}
        auto deps=compiled_dependencies(tmp.path/"dependencies.txt",file,d);
        J inventory=J::array();for(const auto& path:deps) inventory.push_back({{"path",sv::utf8(path)},{"sha256",d.rtl.at(path)}});
        out["compiled_sources"]=inventory;
        if(sha256_file(file)!=benchSha||ccId!=sim::executable_id(cc)||runnerId!=sim::executable_id(runner))
            bad("harness or backend changed after actual compile");
        const auto executable=tmp.path/"quick.vvp";
        const auto binary=sha256_file(executable);
        d.recheck();recheck_scene(d,q,prepared);
        Args runArgs={sv::utf8(runner),"quick.vvp"};
        string expectedRun,expectedTask;
        if(q.table){
            std::random_device random;
            const auto nonce=std::to_string(random())+":"+std::to_string(random());
            expectedRun="table-"+sha256(d.doc_sha+binary+nonce).substr(0,24);
            expectedTask="table_1";
            runArgs.insert(runArgs.end(),{"+SVUT_TABLE_SEED=1","+SVUT_TABLE_RUN="+expectedRun});
            out["event_identity"]={{"run_id",expectedRun},{"task_id",expectedTask}};
        }
        if(q.blueprint&&blueprint_profiles::definition(q.profile).auxiliary()){
            if(!q.evidence)bad("actual auxiliary Blueprint run requires unique report identity");
            std::random_device random;
            const auto nonce=std::to_string(random())+":"+std::to_string(random());
            const auto material=J::array({d.doc.at("project_id"),d.doc_sha,benchSha,binary,
                prepared.scene->at("layout_sha256"),sv::utf8(*q.evidence),nonce}).dump();
            expectedRun="u05-"+sha256(material).substr(0,24);
            expectedTask="task-"+sha256(J::array({expectedRun,q.profile,benchSha}).dump()).substr(0,24);
            runArgs.insert(runArgs.end(),{"+SVUT_BLUEPRINT_RUN="+expectedRun,"+SVUT_BLUEPRINT_TASK="+expectedTask});
            out["event_identity"]={{"run_id",expectedRun},{"task_id",expectedTask}};
        }
        if(stopped(cancel))bad("table retest cancelled before simulation");
        auto ran=command(runArgs,tmp.path/"run.log",25,cancel);
        if(stopped(cancel))bad("table retest cancelled during simulation");
        out["run_exit_code"]=ran.rc;out["log"]=ran.output;
        out["log_sha256"]=sha256(ran.output);
        auto audit=[&]{std::istringstream log(ran.output);return svut::audit::read(log);}();
        judge::Context context;
        context.qualification="LIMITED";context.smoke=true;
        context.execution=ran.timeout?judge::Execution::Timeout:ran.rc?judge::Execution::Failed:judge::Execution::Success;
        execution=context.execution;
        if(q.table){
            context.expected_event_run=expectedRun;
            context.expected_event_task=expectedTask;
            const auto seed="\n[SVUT_TABLE_V1] SEED=1 RUN="+expectedRun+"\n";
            const auto marker=ran.output.find(seed);
            const bool confirmed=marker!=string::npos&&ran.output.find(seed,marker+1)==string::npos;
            out["table"]["seed_observed"]=confirmed;
            if((!confirmed||!audit.events.complete()||audit.events.run!=expectedRun||
                audit.events.task!=expectedTask)&&!ran.timeout&&!ran.rc){
                audit.verdict="INVALID";audit.reason="missing table seed or observed event identity";
            }
        }
        // Project-scoped E01 auxiliary identities/counts and physical event
        // closure remain mandatory for the special light route.
        if(q.blueprint){
            context.expected_event_run=expectedRun;context.expected_event_task=expectedTask;
            judge::bind_project(context,d.project);
            out["auxiliary_scope"]=judge::auxiliary_scope(context);
        }
        try {
            d.recheck();recheck_scene(d,q,prepared);(void)compiled_dependencies(tmp.path/"dependencies.txt",file,d);
            if(sha256_file(file)!=benchSha||sha256_file(executable)!=binary||ccId!=sim::executable_id(cc)||runnerId!=sim::executable_id(runner))
                bad("harness/binary/backend changed while running");
        } catch(const std::exception& e) {context.reasons.push_back(e.what());}
        bool wave=false;
        if(fs::is_regular_file(tmp.path/"quick.vcd")&&fs::file_size(tmp.path/"quick.vcd")<=32*1024*1024) {
            auto data=read(tmp.path/"quick.vcd",32*1024*1024);
            wave=data.find("$timescale")!=string::npos&&data.find("$var")!=string::npos&&data.find("$enddefinitions")!=string::npos;
        }
        out["waveform_observed"]=wave;
        if(q.evidence){
            if(!fs::is_empty(*q.evidence))bad("scenario evidence export directory changed while running");
            write(*q.evidence/"simulation.log",ran.output);write(*q.evidence/"golden-light.sv",bench);
            out["exported_evidence"]={{"simulation.log",sha256(ran.output)},{"golden-light.sv",benchSha}};
            if(wave){
                const auto data=read(tmp.path/"quick.vcd",32*1024*1024);
                write(*q.evidence/"quick.vcd",data);out["exported_evidence"]["quick.vcd"]=sha256(data);
            }
        }
        // This producer's minimum independent obligations and physical
        // traffic cannot be replaced with a terminal PASS or empty log.
        std::map<string,unsigned> expected;
        std::map<string,string> masks;
        string channel="quick";
        bool auxiliary_complete=true;
        if(q.blueprint){
            const auto def=blueprint_profiles::definition(q.profile);
            for(const auto& rule:def.obligations.at("required")){
                const auto field=rule.at("field").get<string>();
                expected.emplace(field,rule.at("count").get<unsigned>());
                masks.emplace(field,rule.at("mask").get<string>());
            }
            if(def.auxiliary()){
                channel="default";
                const auto n=prepared.scene->at("rows").get<unsigned>();
                const auto& e=audit.elastic;
                auxiliary_complete=e&&e->offered==n&&e->accepted==n&&e->available==n&&e->completed==n&&
                    !e->cancelled&&!e->pending&&audit.events.complete()&&
                    audit.events.run==expectedRun&&audit.events.task==expectedTask;
                if(!def.csr.empty()){
                    auto commands=0u;for(const auto& phase:def.plan.at("phases"))commands+=phase.at("commands").size();
                    auxiliary_complete=auxiliary_complete&&audit.auxiliary_receipts.size()==1;
                    for(const auto& a:audit.auxiliary_receipts)
                        auxiliary_complete=auxiliary_complete&&a.kind=="APB4"&&a.started==commands&&a.completed==commands&&
                            !a.cancelled&&!a.pending&&!a.errors&&a.data==n;
                }
                if(!def.responders.empty()){
                    // Exactly one known SRAM adapter observes one actual
                    // write and one actual read per completed request.
                    auxiliary_complete=auxiliary_complete&&audit.auxiliary_receipts.size()==1;
                    for(const auto& a:audit.auxiliary_receipts)
                        auxiliary_complete=auxiliary_complete&&a.kind=="SRAM"&&a.started==2*n&&a.completed==2*n&&
                            !a.cancelled&&!a.pending&&!a.errors;
                }
            }
        }else if(q.table){
            masks=prepared.scene->at("masks").get<std::map<string,string>>();
            for(const auto& item:masks)
                expected.emplace(item.first,prepared.scene->at("required_per_field").get<unsigned>());
        }else if(q.profile=="alu")expected={{"result_o",12},{"carry_o",12}};
        else expected.emplace(d.by_id(d.doc.at("channels")[0].at("protocol").at("response_payload")[0],"output").name,12);
        bool complete_inventory=audit.obligations.size()==expected.size()&&auxiliary_complete;
        for(const auto& rule:audit.obligations){
            auto it=expected.find(rule.name);
            if(it==expected.end()||rule.channel!=channel||rule.beat!=0||rule.required!=it->second||rule.waived||rule.unreached||
               ((q.blueprint||q.table)&&rule.mask!=masks.at(rule.name)))
                complete_inventory=false;
            else expected.erase(it);
        }
        if(!audit.lightweight_backend||!complete_inventory||!expected.empty()||!wave){
            // Preserve actual negative evidence; a missing proof cannot
            // promote any result. If a simulator lied about success, reject.
            if(audit.verdict!="FAIL"&&audit.verdict!="INVALID"){
                audit.verdict="INVALID";audit.reason="missing generated light-profile identity, obligation inventory or waveform";
            }
        }
        if(q.omit&&audit.verdict=="COMPLETE"){audit.verdict="INVALID";audit.reason="diagnostic fault injection unexpectedly escaped";}
        if(context.reasons.empty()&&audit.lightweight_backend&&complete_inventory&&expected.empty()&&wave&&
           !ran.timeout&&audit.verdict!="INVALID")out["actual_level"]="L1";
        decision(out,audit,context);
        J prov={{"schema","svut.backend.provenance.v1"},{"backend",out.at("backend")},
            {"profile",q.profile},{"blueprint",q.blueprint},{"level_ceiling",out.at("backend").at("level_ceiling")},
            {"actual_level",out.at("actual_level")},{"qualification",out.at("judgment").at("qualification")},
            {"smoke",true},{"log_sha256",out.at("log_sha256")}};
        out["provenance"]=prov;
        if(q.evidence){
            const auto provBytes=prov.dump(2)+"\n";
            write(*q.evidence/"simulation.log.provenance.json",provBytes);
            out["exported_evidence"]["simulation.log.provenance.json"]=sha256(provBytes);
        }
        return out;
    }catch(const std::exception& e) {
        reject(out,e.what(),execution);return out;
    }
}
} // namespace

Json quick_preview(const Args& args){
    auto q=parse_quick(args);auto d=load_design(q.project);auto prepared=prepare_bench(d,q);
    auto out=result_for(q);
    out["generated_harness"]=prepared.text;out["generated_harness_sha256"]=sha256(prepared.text);
    if(prepared.scene)out[q.table?"table":"scenario"]=*prepared.scene;
    d.recheck();recheck_scene(d,q,prepared);
    return out;
}
Json quick_json(const Args& args){return quick(parse_quick(args));}
namespace {
Quick known_blueprint(const fs::path& project,const fs::path& scene,const string& id){
    if(!blueprint_profiles::known(id))bad("unknown internal extended Blueprint profile");
    Quick q;q.project=fs::absolute(project);q.scene=fs::absolute(scene);q.profile=id;q.blueprint=true;
    return q;
}
}
Json blueprint_preview(const fs::path& project,const fs::path& scene,const string& id){
    const auto q=known_blueprint(project,scene,id);
    auto d=load_design(q.project,id);const auto prepared=prepare_bench(d,q);
    auto out=result_for(q);out["generated_harness"]=prepared.text;
    out["generated_harness_sha256"]=sha256(prepared.text);out["scenario"]=*prepared.scene;
    d.recheck();recheck_scene(d,q,prepared);return out;
}
Json blueprint_run(const fs::path& project,const fs::path& scene,const string& id,
                   const string& compiler,const string& runtime,const fs::path& evidence){
    auto q=known_blueprint(project,scene,id);q.compiler=compiler;q.runtime=runtime;q.evidence=fs::absolute(evidence);
    return quick(q);
}
int cli(const Args& args) {
    if(args.size()==2&&args[1]=="matrix"){std::cout<<catalog().dump(2)<<'\n';return 0;}
    if(args.size()>=2&&args[1]=="probe"){
        auto result=probe_icarus(args);
        std::cout<<result.dump(2,' ',false,J::error_handler_t::replace)<<'\n';
        return result.at("ready").get<bool>()?0:1;
    }
    if(args.size()<3)bad("Usage: svut backend declare NAME --version VERSION --flag FLAG | quick PROJECT --profile PROFILE");
    if(args[1]=="table-layout"&&args.size()==3){
        const auto d=load_design(sv::path_from_utf8(args[2]));
        const auto spec=table_check::layout(d.doc);
        J columns=J::array();
        for(const auto& c:spec.columns)
            columns.push_back({{"name",c.name},{"bits",c.bits},{"input",c.input},{"signed",c.is_signed}});
        std::cout<<J{{"binding",spec.binding},{"columns",columns}}.dump(2)<<'\n';
        return 0;
    }
    if(args[1]=="declare"){
        string version="unobserved",required;Args flags;std::set<string> seen;
        for(size_t i=3;i<args.size();++i){
            auto key=args[i];if((key!="--flag"&&!seen.insert(key).second)||++i==args.size())bad("missing or duplicate matrix option");
            if(key=="--version")version=args[i];else if(key=="--flag")flags.push_back(args[i]);
            else if(key=="--require"){required=args[i];level(required);}else bad("unknown matrix option "+key);
        }
        auto out=declare(args[2],version,flags);bool accepted=required.empty()||eligible(out,required);
        out["requested_level"]=required.empty()?J(nullptr):J(required);
        out["request_eligible"]=accepted&&!required.empty();
        std::cout<<out.dump(2)<<'\n';return accepted?0:1;
    }
    if(args[1]=="quick"){
        auto q=parse_quick(args);auto out=quick(q);
        const bool passed=out.at("judgment").at("smoke_pass").get<bool>();
        std::cout<<out.dump(2,' ',false,J::error_handler_t::replace)<<'\n';return passed?0:1;
    }
    bad("unknown backend operation");
}
} // namespace svut::backend
