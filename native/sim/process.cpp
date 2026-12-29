#include "sim/sim.hpp"
#include "core/sv_text.hpp"
#include <cstdio>
#include <memory>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace svut::sim {
#ifdef _WIN32
// CreateProcessW receives one command line. Quote backslashes before quotes
// and at argument boundaries using the Microsoft CRT argv convention.
static std::wstring quote(const string& arg) {
    std::wstring text=L"\"";
    size_t n=0;
    const auto wide=sv::path_from_utf8(arg).wstring();
    for (auto c : wide) {
        if (c==L'\\') { ++n; continue; }
        text.append(c==L'"'?2*n+1:n,L'\\');
        n=0;
        text+=c;
    }
    return text.append(2*n,L'\\')+L'"';
}

int execute(const Args& command,string*) {
    std::wstring line;
    for (const auto& arg : command) {
        if (!line.empty()) line+=L' ';
        line+=quote(arg);
    }
    STARTUPINFOW start{};
    start.cb=sizeof(start);
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(nullptr,line.data(),nullptr,nullptr,TRUE,0,nullptr,nullptr,&start,&child))
        throw std::system_error(GetLastError(),std::system_category(),command.front());
    CloseHandle(child.hThread);
    DWORD rc=1;
    if (WaitForSingleObject(child.hProcess,INFINITE)==WAIT_OBJECT_0)
        GetExitCodeProcess(child.hProcess,&rc);
    CloseHandle(child.hProcess);
    return static_cast<int>(rc);
}
#else
int execute(const Args& command,string* tail) {
    std::vector<char*> argv;
    for (const auto& arg : command) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    // Parallel workers get private anonymous files, avoiding interleaved
    // simulator transcripts and pipe backpressure. Keep a short error tail.
    auto closeFile=[](FILE* f){ std::fclose(f); };
    std::unique_ptr<FILE,decltype(closeFile)> file(tail?std::tmpfile():nullptr,closeFile);
    if (tail && !file) throw std::system_error(errno,std::generic_category(),"tmpfile");
    posix_spawn_file_actions_t actions;
    int error=posix_spawn_file_actions_init(&actions);
    if (error) throw std::system_error(error,std::generic_category());
    if (file) {
        error=posix_spawn_file_actions_adddup2(&actions,fileno(file.get()),STDOUT_FILENO);
        if (!error) error=posix_spawn_file_actions_adddup2(&actions,fileno(file.get()),STDERR_FILENO);
    }
    pid_t pid{};
    if (!error) error=posix_spawnp(&pid,argv.front(),&actions,nullptr,argv.data(),environ);
    posix_spawn_file_actions_destroy(&actions);
    if (error) throw std::system_error(error,std::generic_category(),command.front());
    int status;
    while (waitpid(pid,&status,0)<0)
        if (errno!=EINTR) throw std::system_error(errno,std::generic_category(),"waitpid");
    if (file) {
        if (std::fseek(file.get(),-4096,SEEK_END)) std::rewind(file.get());
        char bytes[4096];
        tail->assign(bytes,std::fread(bytes,1,sizeof(bytes),file.get()));
    }
    return WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);
}
#endif

int run(const Args& args) {
    if (args.size()==2 && args[0]=="report") { report(sv::path_from_utf8(args[1])); return 0; }
    if ((args.size()==11 || args.size()==13) && args[0]=="regress") return regress(args);
    if (args.size()>=2 && args[0]=="compile") return compile({args.begin()+1,args.end()});
    throw std::invalid_argument("Invalid uvs command. Run svut --help");
}
} // namespace svut::sim
