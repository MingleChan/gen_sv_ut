#include "sim/golden_process.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <csignal>
#include <array>
#include <chrono>
#include <thread>
#include <system_error>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif
namespace svut::golden {
using namespace std::chrono_literals;
namespace { volatile std::sig_atomic_t stopRequested=0; }
void cancel_captures(int){stopRequested=1;}
bool cancelled(){return stopRequested!=0;}
#ifdef _WIN32
namespace {
struct Handle {
    HANDLE value=nullptr;
    explicit Handle(HANDLE v=nullptr):value(v){}
    ~Handle(){close();}
    void close(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);value=nullptr;}
    operator HANDLE()const{return value;}
};
std::wstring quote(const std::string& arg){
    std::wstring out=L"\"",wide=sv::path_from_utf8(arg).wstring();size_t n=0;
    for(auto c:wide){if(c==L'\\'){++n;continue;}out.append(c==L'"'?2*n+1:n,L'\\');n=0;out+=c;}
    return out.append(2*n,L'\\')+L'"';
}
[[noreturn]] void os_bad(const char* message){throw std::system_error(GetLastError(),std::system_category(),message);}
}
ProcessCapture capture_process(const svut::sim::Args& command,const std::filesystem::path& output,
        std::chrono::milliseconds timeout,std::uintmax_t byte_limit){
    if(cancelled())throw std::runtime_error("simulation cancelled");
    if(timeout<=0ms||timeout>600s||!byte_limit||byte_limit>capture_limit)
        throw std::invalid_argument("invalid bounded simulator capture budget");
    if(command.empty())throw std::invalid_argument("missing simulator argv");
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle log(CreateFileW(output.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(log.value==INVALID_HANDLE_VALUE)os_bad("new F08 capture");
    Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(input.value==INVALID_HANDLE_VALUE)os_bad("F08 simulator stdin");
    Handle reader,writer;
    if(!CreatePipe(&reader.value,&writer.value,&sa,65536)||!SetHandleInformation(reader,HANDLE_FLAG_INHERIT,0))os_bad("F08 capture pipe");
    Handle job(CreateJobObjectW(nullptr,nullptr));if(!job.value)os_bad("F08 job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};lim.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&lim,sizeof(lim)))os_bad("F08 job limit");
    std::wstring line;for(auto& arg:command){if(!line.empty())line+=L' ';line+=quote(arg);}
    STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;si.hStdOutput=writer;si.hStdError=writer;si.hStdInput=input;
    PROCESS_INFORMATION pi{};
    if(!CreateProcessW(nullptr,line.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED,nullptr,nullptr,&si,&pi))os_bad("F08 simulator launch");
    Handle process(pi.hProcess),thread(pi.hThread);
    writer.close();
    if(!AssignProcessToJobObject(job,process)){TerminateProcess(process,1);os_bad("F08 simulator job ownership");}
    if(ResumeThread(thread)==DWORD(-1)){TerminateJobObject(job,1);os_bad("F08 simulator resume");}
    auto deadline=std::chrono::steady_clock::now()+timeout;
    ProcessCapture result;std::array<char,65536> buffer{};std::uintmax_t total=0;
    bool done=false,eof=false;
    while(!done||!eof){
        result.timeout=cancelled()||std::chrono::steady_clock::now()>=deadline;
        if(result.overflow||result.timeout){TerminateJobObject(job,1);WaitForSingleObject(process,5000);break;}
        DWORD avail=0;
        if(!eof&&!PeekNamedPipe(reader,nullptr,0,nullptr,&avail,nullptr)){
            if(GetLastError()==ERROR_BROKEN_PIPE)eof=true;
            else {TerminateJobObject(job,1);os_bad("F08 capture pipe peek");}
        }
        if(avail){
            DWORD count=0;
            if(!ReadFile(reader,buffer.data(),std::min<DWORD>(avail,static_cast<DWORD>(buffer.size())),&count,nullptr)){
                TerminateJobObject(job,1);os_bad("F08 capture pipe read");
            }
            if(!count)eof=true;
            const auto retain=static_cast<DWORD>(std::min<std::uintmax_t>(count,byte_limit-total));
            DWORD pos=0;
            while(pos<retain){DWORD wrote=0;if(!WriteFile(log,buffer.data()+pos,retain-pos,&wrote,nullptr)||!wrote){
                    TerminateJobObject(job,1);os_bad("F08 capture write");}pos+=wrote;}
            total+=retain;result.overflow=count!=retain;
            continue;
        }
        if(!done){
            DWORD wait=WaitForSingleObject(process,25);
            if(wait==WAIT_OBJECT_0){
                DWORD rc=1;if(!GetExitCodeProcess(process,&rc))os_bad("F08 simulator result");
                result.exit_code=static_cast<int>(rc);done=true;
                JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
                if(!QueryInformationJobObject(job,JobObjectBasicAccountingInformation,&accounting,sizeof(accounting),nullptr))os_bad("F08 job accounting");
                if(accounting.ActiveProcesses){TerminateJobObject(job,1);result.exit_code=1;}
            }else if(wait!=WAIT_TIMEOUT){TerminateJobObject(job,1);os_bad("F08 simulator wait");}
        }else if(!eof)std::this_thread::sleep_for(10ms);
    }
    if(result.overflow||result.timeout)result.exit_code=1;
    return result;
}
#else
namespace {
struct Fd{int fd=-1;~Fd(){reset();}void reset(){if(fd>=0)close(fd);fd=-1;}};
[[noreturn]] void os_bad(int error,const char* what){throw std::system_error(error,std::generic_category(),what);}
}
ProcessCapture capture_process(const svut::sim::Args& command,const std::filesystem::path& output,
        std::chrono::milliseconds timeout,std::uintmax_t byte_limit){
    if(cancelled())throw std::runtime_error("simulation cancelled");
    if(timeout<=0ms||timeout>600s||!byte_limit||byte_limit>capture_limit)
        throw std::invalid_argument("invalid bounded simulator capture budget");
    if(command.empty())throw std::invalid_argument("missing simulator argv");
    Fd log{open(output.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600)};
    if(log.fd<0)os_bad(errno,"new F08 capture");
    Fd input{open("/dev/null",O_RDONLY|O_CLOEXEC)};
    if(input.fd<0)os_bad(errno,"F08 simulator stdin");
    int ends[2];if(pipe(ends))os_bad(errno,"F08 capture pipe");
    Fd reader{ends[0]},writer{ends[1]};
    if(fcntl(reader.fd,F_SETFD,FD_CLOEXEC)<0||fcntl(writer.fd,F_SETFD,FD_CLOEXEC)<0||
       fcntl(reader.fd,F_SETFL,O_NONBLOCK)<0)os_bad(errno,"F08 capture pipe flags");
    std::vector<char*> argv;for(auto& arg:command)argv.push_back(const_cast<char*>(arg.c_str()));argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;posix_spawnattr_t attr;
    int error=posix_spawn_file_actions_init(&actions);if(error)os_bad(error,"F08 spawn actions");
    error=posix_spawnattr_init(&attr);if(error){posix_spawn_file_actions_destroy(&actions);os_bad(error,"F08 spawn attributes");}
    if(!error)error=posix_spawn_file_actions_adddup2(&actions,writer.fd,STDOUT_FILENO);
    if(!error)error=posix_spawn_file_actions_adddup2(&actions,writer.fd,STDERR_FILENO);
    if(!error)error=posix_spawn_file_actions_adddup2(&actions,input.fd,STDIN_FILENO);
    if(!error)error=posix_spawnattr_setpgroup(&attr,0);
    if(!error)error=posix_spawnattr_setflags(&attr,POSIX_SPAWN_SETPGROUP);
    pid_t pid=0;
    if(!error)error=posix_spawnp(&pid,argv.front(),&actions,&attr,argv.data(),environ);
    posix_spawnattr_destroy(&attr);posix_spawn_file_actions_destroy(&actions);
    if(error)os_bad(error,"F08 simulator launch");
    writer.reset();
    bool done=false,eof=false;
    auto kill_wait=[&](){kill(-pid,SIGKILL);if(!done){int status=0;while(waitpid(pid,&status,0)<0&&errno==EINTR){};done=true;}};
    auto deadline=std::chrono::steady_clock::now()+timeout;
    ProcessCapture result;std::array<char,65536> buffer{};std::uintmax_t total=0;
    while(!done||!eof){
        result.timeout=cancelled()||std::chrono::steady_clock::now()>=deadline;
        if(result.overflow||result.timeout){kill_wait();break;}
        if(!eof){
            auto count=read(reader.fd,buffer.data(),buffer.size());
            if(count==0)eof=true;
            else if(count>0){
                const auto retain=std::min<std::uintmax_t>(count,byte_limit-total);
                std::uintmax_t pos=0;
                while(pos<retain){
                    auto wrote=write(log.fd,buffer.data()+pos,retain-pos);
                    if(wrote<0&&errno==EINTR)continue;
                    if(wrote<=0){auto ec=errno;kill_wait();os_bad(ec?ec:EIO,"F08 capture write");}
                    pos+=wrote;
                }
                total+=retain;result.overflow=std::uintmax_t(count)!=retain;
                continue;
            }else if(errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR){auto ec=errno;kill_wait();os_bad(ec,"F08 capture read");}
        }
        if(!done){
            int status=0;pid_t reaped=waitpid(pid,&status,WNOHANG);
            if(reaped==pid){
                done=true;result.exit_code=WIFEXITED(status)?WEXITSTATUS(status):(WIFSIGNALED(status)?128+WTERMSIG(status):1);
                // Detached descendants cannot continue producing unbound
                // bytes after the simulator that was launched has exited.
                if(kill(-pid,0)==0||errno==EPERM){kill(-pid,SIGKILL);result.exit_code=1;}
            }else if(reaped<0&&errno!=EINTR){auto ec=errno;kill_wait();os_bad(ec,"F08 simulator wait");}
        }
        if(!eof){
            pollfd wait{reader.fd,POLLIN|POLLHUP,0};
            if(poll(&wait,1,25)<0&&errno!=EINTR){auto ec=errno;kill_wait();os_bad(ec,"F08 capture poll");}
        }else if(!done)std::this_thread::sleep_for(25ms);
    }
    if(result.overflow||result.timeout)result.exit_code=1;
    return result;
}
#endif
}
