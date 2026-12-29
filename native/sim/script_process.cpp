#include "sim/script_process.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <thread>
#include <system_error>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <cstddef>
#if defined(__linux__) && defined(__x86_64__)
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <linux/sched.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif
#include <sys/wait.h>
#include <unistd.h>
#endif
namespace svut::script_golden {
using namespace std::chrono_literals;
namespace fs=std::filesystem;
#ifdef _WIN32
namespace {
struct Handle {
    HANDLE value=nullptr;
    explicit Handle(HANDLE v=nullptr):value(v){}
    ~Handle(){close();}
    void close(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);value=nullptr;}
    operator HANDLE()const{return value;}
};
[[noreturn]] void os_bad(const char* what){throw std::system_error(GetLastError(),std::system_category(),what);}
std::wstring wide(const std::string& s){return sv::path_from_utf8(s).wstring();}
std::wstring quote(const std::string& arg){
    std::wstring out=L"\"",w=wide(arg);size_t n=0;
    for(auto c:w){if(c==L'\\'){++n;continue;}out.append(c==L'"'?2*n+1:n,L'\\');n=0;out+=c;}
    return out.append(2*n,L'\\')+L'"';
}
struct Channel {
    Handle read,write,file;
    bool eof=false;
    std::uintmax_t bytes=0,limit;
    explicit Channel(const fs::path& p,std::uintmax_t cap):limit(cap){
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        file.value=CreateFileW(p.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file.value==INVALID_HANDLE_VALUE)os_bad("new script transcript");
        if(!CreatePipe(&read.value,&write.value,&sa,65536)||!SetHandleInformation(read,HANDLE_FLAG_INHERIT,0))
            os_bad("script pipe");
    }
    bool drain(bool& overflow){
        if(eof)return false;DWORD avail=0;
        if(!PeekNamedPipe(read,nullptr,0,nullptr,&avail,nullptr)){
            if(GetLastError()==ERROR_BROKEN_PIPE){eof=true;return false;}os_bad("script pipe peek");
        }
        if(!avail)return false;
        std::array<char,65536> buffer{};DWORD count=0;
        if(!ReadFile(read,buffer.data(),std::min<DWORD>(avail,buffer.size()),&count,nullptr)){
            if(GetLastError()==ERROR_BROKEN_PIPE){eof=true;return false;}os_bad("script pipe read");
        }
        if(!count){eof=true;return false;}
        const auto retain=static_cast<DWORD>(std::min<std::uintmax_t>(count,limit-bytes));
        DWORD pos=0;while(pos<retain){DWORD done=0;if(!WriteFile(file,buffer.data()+pos,retain-pos,&done,nullptr)||!done)os_bad("script transcript write");pos+=done;}
        bytes+=retain;overflow=count!=retain;return true;
    }
};
struct AttributeList {
    LPPROC_THREAD_ATTRIBUTE_LIST value=nullptr;
    explicit AttributeList(HANDLE* handles){
        SIZE_T size=0;InitializeProcThreadAttributeList(nullptr,1,0,&size);
        if(!size)os_bad("script attribute size");
        value=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(HeapAlloc(GetProcessHeap(),0,size));
        if(!value)throw std::bad_alloc();
        if(!InitializeProcThreadAttributeList(value,1,0,&size)){HeapFree(GetProcessHeap(),0,value);value=nullptr;os_bad("script process attributes");}
        if(!UpdateProcThreadAttribute(value,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,3*sizeof(HANDLE),nullptr,nullptr)){
            DeleteProcThreadAttributeList(value);HeapFree(GetProcessHeap(),0,value);value=nullptr;os_bad("script explicit handle inheritance");
        }
    }
    ~AttributeList(){if(value){DeleteProcThreadAttributeList(value);HeapFree(GetProcessHeap(),0,value);}}
};
}
ProcessResult execute_script(const sim::Args& command,const fs::path& cwd,const sim::EnvMap& environment,
        const fs::path& stdoutFile,const fs::path& stderrFile,unsigned timeout,std::uintmax_t stdoutLimit,std::uintmax_t stderrLimit){
    if(command.empty()||!timeout||!stdoutLimit||!stderrLimit)throw std::invalid_argument("invalid script process limits/argv");
    Channel out(stdoutFile,stdoutLimit),err(stderrFile,stderrLimit);
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(input.value==INVALID_HANDLE_VALUE)os_bad("script input");
    Handle job(CreateJobObjectW(nullptr,nullptr));if(!job.value)os_bad("script job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))os_bad("script job limits");
    std::wstring cmd;for(const auto& arg:command){if(!cmd.empty())cmd+=L' ';cmd+=quote(arg);}
    std::wstring env;for(const auto& [key,value]:environment){env+=wide(key)+L"="+wide(value);env.push_back(L'\0');}env.push_back(L'\0');
    if(environment.empty())env.push_back(L'\0');
    HANDLE allowed[]={input.value,out.write.value,err.write.value};AttributeList attrs(allowed);
    STARTUPINFOEXW start{};start.StartupInfo.cb=sizeof(start);start.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    start.StartupInfo.hStdInput=input;start.StartupInfo.hStdOutput=out.write;start.StartupInfo.hStdError=err.write;start.lpAttributeList=attrs.value;
    PROCESS_INFORMATION pi{};auto executable=wide(command[0]);
    if(!CreateProcessW(executable.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT|EXTENDED_STARTUPINFO_PRESENT,
                      env.data(),cwd.c_str(),&start.StartupInfo,&pi))os_bad("approved Python launch");
    Handle process(pi.hProcess),thread(pi.hThread);out.write.close();err.write.close();
    if(!AssignProcessToJobObject(job,process)){TerminateProcess(process,1);os_bad("script process job ownership");}
    if(ResumeThread(thread)==DWORD(-1)){TerminateJobObject(job,1);os_bad("script process resume");}
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(timeout);
    ProcessResult result;bool done=false;
    while(!done||!out.eof||!err.eof){
        result.timeout=std::chrono::steady_clock::now()>=deadline;
        if(result.timeout||result.stdout_overflow||result.stderr_overflow){TerminateJobObject(job,1);WaitForSingleObject(process,5000);break;}
        bool activity=out.drain(result.stdout_overflow);activity=err.drain(result.stderr_overflow)||activity;
        if(!done){
            auto wait=WaitForSingleObject(process,activity?0:20);
            if(wait==WAIT_OBJECT_0){
                DWORD code=1;if(!GetExitCodeProcess(process,&code))os_bad("script process exit");result.exit_code=static_cast<int>(code);done=true;
                JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
                if(!QueryInformationJobObject(job,JobObjectBasicAccountingInformation,&accounting,sizeof(accounting),nullptr))os_bad("script job accounting");
                if(accounting.ActiveProcesses){TerminateJobObject(job,1);result.orphaned=true;}
            }else if(wait!=WAIT_TIMEOUT)os_bad("script process wait");
        }else if(!activity&&(!out.eof||!err.eof))std::this_thread::sleep_for(10ms);
    }
    result.stdout_bytes=out.bytes;result.stderr_bytes=err.bytes;
    if(result.timeout||result.stdout_overflow||result.stderr_overflow||result.orphaned)result.exit_code=1;
    return result;
}
#else
namespace {
struct Fd {int fd=-1;~Fd(){reset();}void reset(){if(fd>=0)close(fd);fd=-1;}};
[[noreturn]] void os_bad(int e,const char* what){throw std::system_error(e,std::generic_category(),what);}
struct Channel {
    Fd readFd,writeFd,file;
    bool eof=false;std::uintmax_t bytes=0,limit;
    explicit Channel(const fs::path& p,std::uintmax_t cap):limit(cap){
        file.fd=open(p.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
        if(file.fd<0)os_bad(errno,"new script transcript");
        int ends[2];if(pipe(ends))os_bad(errno,"script pipe");
        readFd.fd=ends[0];writeFd.fd=ends[1];
        if(fcntl(readFd.fd,F_SETFD,FD_CLOEXEC)<0||fcntl(writeFd.fd,F_SETFD,FD_CLOEXEC)<0||
           fcntl(readFd.fd,F_SETFL,O_NONBLOCK)<0)os_bad(errno,"script pipe flags");
    }
    bool drain(bool& overflow){
        if(eof)return false;std::array<char,65536> buffer{};
        auto count=read(readFd.fd,buffer.data(),buffer.size());
        if(count==0){eof=true;return false;}
        if(count<0){if(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR)return false;os_bad(errno,"script pipe read");}
        const auto retain=std::min<std::uintmax_t>(count,limit-bytes);std::uintmax_t pos=0;
        while(pos<retain){
            auto wrote=write(file.fd,buffer.data()+pos,retain-pos);
            if(wrote<0&&errno==EINTR)continue;
            if(wrote<=0)os_bad(errno?errno:EIO,"script transcript write");
            pos+=wrote;
        }
        bytes+=retain;overflow=std::uintmax_t(count)!=retain;return true;
    }
};
volatile sig_atomic_t cancelled=0;
void interrupt(int){cancelled=1;}
struct SignalScope {
    struct sigaction oldInt{},oldTerm{};
    SignalScope(){
        cancelled=0;struct sigaction sa{};sa.sa_handler=interrupt;sigemptyset(&sa.sa_mask);
        if(sigaction(SIGINT,&sa,&oldInt))os_bad(errno,"script SIGINT");
        if(sigaction(SIGTERM,&sa,&oldTerm)){auto e=errno;sigaction(SIGINT,&oldInt,nullptr);os_bad(e,"script SIGTERM");}
    }
    ~SignalScope(){sigaction(SIGTERM,&oldTerm,nullptr);sigaction(SIGINT,&oldInt,nullptr);}
};
struct WorkingDirectory{
    fs::path old;
    explicit WorkingDirectory(const fs::path& path):old(fs::current_path()){fs::current_path(path);}
    ~WorkingDirectory(){std::error_code e;fs::current_path(old,e);}
};
// This is a narrow inherited process-group containment filter, not a
// filesystem/network/IPC sandbox. Approved Python retains local user
// authority. The native launcher never starts a stored arbitrary command.
bool contain_process_group(){
#if defined(__linux__) && defined(__x86_64__) && defined(PR_SET_NO_NEW_PRIVS) && defined(PR_SET_SECCOMP) && defined(SECCOMP_MODE_FILTER) && defined(__NR_setsid) && defined(__NR_setpgid) && defined(__NR_clone)
    // Linux x86-64 UAPI bits, inclusive of NEWCGROUP added after older
    // CentOS headers. Old build hosts must not accidentally permit newer
    // namespace flags or clone3 when this binary runs on a newer kernel.
    constexpr std::uint32_t namespaceFlags=0x00020000U|0x02000000U|0x04000000U|
        0x08000000U|0x10000000U|0x20000000U|0x40000000U;
#ifdef __NR_clone3
    constexpr std::uint32_t clone3_nr=__NR_clone3;
#else
    constexpr std::uint32_t clone3_nr=435U;
#endif
#ifdef __NR_unshare
    constexpr std::uint32_t unshare_nr=__NR_unshare;
#else
    constexpr std::uint32_t unshare_nr=272U;
#endif
#ifdef __NR_setns
    constexpr std::uint32_t setns_nr=__NR_setns;
#else
    constexpr std::uint32_t setns_nr=308U;
#endif
    // x86-64 only, fail closed on alternate ABI. clone3 supplies flags by
    // userspace pointer; return ENOSYS so ordinary glibc child methods can
    // fall back to the filterable legacy clone, not bypass namespace checks.
    sock_filter filter[]={
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,arch)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AUDIT_ARCH_X86_64,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,nr)),
        BPF_JUMP(BPF_JMP|BPF_JSET|BPF_K,0x40000000U,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|ENOSYS),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,__NR_setsid,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,__NR_setpgid,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,unshare_nr,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,setns_nr,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,clone3_nr,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|ENOSYS),
#if defined(__NR_prctl) && defined(PR_SET_PDEATHSIG)
        // The direct interpreter cannot clear its bound parent-death signal.
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,__NR_prctl,0,4),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,args)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,PR_SET_PDEATHSIG,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,nr)),
#endif
        // Legacy clone namespace bits on x86-64 are in lower arg0 word.
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,__NR_clone,0,3),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,args)),
        BPF_JUMP(BPF_JMP|BPF_JSET|BPF_K,namespaceFlags,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW)
    };
    sock_fprog program{static_cast<unsigned short>(sizeof(filter)/sizeof(filter[0])),filter};
    return prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)==0&&prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&program)==0;
#else
    return false; // do not run approved code without inherited containment
#endif
}
[[noreturn]] void child_failure(const char* message,std::size_t size){
    (void)write(STDERR_FILENO,message,size);_exit(125);
}
}

ProcessResult execute_script(const sim::Args& command,const fs::path& cwd,const sim::EnvMap& environment,
        const fs::path& stdoutFile,const fs::path& stderrFile,unsigned timeout,std::uintmax_t stdoutLimit,std::uintmax_t stderrLimit){
    if(command.empty()||!timeout||!stdoutLimit||!stderrLimit)throw std::invalid_argument("invalid script process limits/argv");
    Channel out(stdoutFile,stdoutLimit),err(stderrFile,stderrLimit);
    Fd input{open("/dev/null",O_RDONLY|O_CLOEXEC)};if(input.fd<0)os_bad(errno,"script input");
    std::vector<char*> argv;for(const auto& arg:command)argv.push_back(const_cast<char*>(arg.c_str()));argv.push_back(nullptr);
    std::vector<std::string> envStorage;for(const auto& [key,value]:environment)envStorage.push_back(key+"="+value);
    std::vector<char*> env;for(auto& entry:envStorage)env.push_back(entry.data());env.push_back(nullptr);
    SignalScope signals;WorkingDirectory directory(cwd);
    // The script CLI is a separate single-threaded process. fork is needed
    // here to establish a private process group and install the inherited
    // seccomp policy BEFORE approved Python bytes are allowed to execute.
    const auto parent=getpid();pid_t pid=fork();
    if(pid<0)os_bad(errno,"approved Python fork");
    if(pid==0){
        if(dup2(out.writeFd.fd,STDOUT_FILENO)<0||dup2(err.writeFd.fd,STDERR_FILENO)<0||dup2(input.fd,STDIN_FILENO)<0){
            constexpr char reason[]="F11 cannot establish child standard streams\n";child_failure(reason,sizeof(reason)-1);
        }
        if(setpgid(0,0)){
            constexpr char reason[]="F11 cannot own approved Python process group\n";child_failure(reason,sizeof(reason)-1);
        }
#if defined(__linux__) && defined(__x86_64__) && defined(PR_SET_PDEATHSIG)
        // Direct interpreter also dies if its supervising CLI abruptly exits.
        if(prctl(PR_SET_PDEATHSIG,SIGKILL)!=0||getppid()!=parent){
            constexpr char reason[]="F11 cannot bind child to supervising process\n";child_failure(reason,sizeof(reason)-1);
        }
#endif
        if(!contain_process_group()){
            constexpr char reason[]="F11 process-group containment unavailable; approved script not executed\n";child_failure(reason,sizeof(reason)-1);
        }
        execve(argv.front(),argv.data(),env.data());
        constexpr char reason[]="F11 cannot exec approved interpreter\n";child_failure(reason,sizeof(reason)-1);
    }
    // Establish the group immediately as well; child verifies this before
    // enabling the filter. EACCES just means child already executed; its
    // pre-exec code established the group itself.
    if(setpgid(pid,pid)!=0&&errno!=EACCES&&errno!=ESRCH){
        auto error=errno;kill(pid,SIGKILL);int status=0;while(waitpid(pid,&status,0)<0&&errno==EINTR){}
        os_bad(error,"approved Python process group");
    }
    out.writeFd.reset();err.writeFd.reset();
    bool done=false;
    auto kill_wait=[&](){kill(-pid,SIGKILL);if(!done){int status=0;while(waitpid(pid,&status,0)<0&&errno==EINTR){};done=true;}};
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(timeout);
    ProcessResult result;
    try{
        while(!done||!out.eof||!err.eof){
            result.timeout=std::chrono::steady_clock::now()>=deadline;result.cancelled=cancelled!=0;
            if(result.timeout||result.cancelled||result.stdout_overflow||result.stderr_overflow){kill_wait();break;}
            bool activity=out.drain(result.stdout_overflow);activity=err.drain(result.stderr_overflow)||activity;
            if(!done){
                int status=0;auto reaped=waitpid(pid,&status,WNOHANG);
                if(reaped==pid){
                    done=true;result.exit_code=WIFEXITED(status)?WEXITSTATUS(status):(WIFSIGNALED(status)?128+WTERMSIG(status):1);
                    if(kill(-pid,0)==0||errno==EPERM){kill(-pid,SIGKILL);result.orphaned=true;}
                }else if(reaped<0&&errno!=EINTR)os_bad(errno,"script process wait");
            }
            if(!activity){
                pollfd wait[2]={{out.eof?-1:out.readFd.fd,POLLIN|POLLHUP,0},{err.eof?-1:err.readFd.fd,POLLIN|POLLHUP,0}};
                if(poll(wait,2,20)<0&&errno!=EINTR)os_bad(errno,"script pipe poll");
            }
        }
    }catch(...){kill_wait();throw;}
    result.stdout_bytes=out.bytes;result.stderr_bytes=err.bytes;
    if(result.timeout||result.cancelled||result.stdout_overflow||result.stderr_overflow||result.orphaned)result.exit_code=1;
    return result;
}
#endif
}
