// Managed F09 bridge, generated from a reviewed model ABI/port/dependency
// binding. The model is trusted local user code, NOT an OS sandbox. Preview
// and Studio project opening never execute this translation unit or dlopen.
#include "svut_dpi_model_abi.h"
#include "svut_dpi_sha256.h"
#include <svdpi.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <functional>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <dlfcn.h>
#include <link.h>
#include <elf.h>
#include <limits.h>
#endif
namespace {
constexpr uint32_t in_bits=@@F09_INPUT_BITS@@,out_bits=@@F09_OUTPUT_BITS@@;
constexpr unsigned in_words=(in_bits+31)/32,out_words=(out_bits+31)/32;
constexpr const char* signature=@@F09_C_SIGNATURE@@;
constexpr const char* platform=@@F09_C_PLATFORM@@;
constexpr const char* binding=@@F09_C_BINDING@@;
struct Decl {const char* path;const char* sha;};
const Decl model_decl={@@F09_C_LIBRARY@@,@@F09_C_LIBRARY_SHA@@};
const Decl all_deps[]={
@@F09_C_DEPENDENCIES@@    {nullptr,nullptr}
};
constexpr uint64_t file_limit=128ull*1024*1024, inventory_limit=256ull*1024*1024;
std::mutex gate;
thread_local const char* last_error="";
thread_local char last_receipt[2048]{};
thread_local bool receipt_pending=false;
std::string run_id,task_id;
uint64_t receipt_seq=0;
const svut_dpi_model_v1* api=nullptr;
bool bound=false;
struct Failure {const char* code;};
[[noreturn]] void fail(const char* code){throw Failure{code};}
bool token(const char* t){if(!t||!*t)return false;size_t n=0;for(;*t;++t){unsigned char c=*t;if(++n>256||!(c>='0'&&c<='9'||c>='a'&&c<='z'||c>='A'&&c<='Z'||c=='_'||c=='.'||c=='-'))return false;}return true;}
int error(const char* code){last_error=code;receipt_pending=false;return 1;}
void operation(){last_error="";if(receipt_pending)fail("UNCONSUMED_RECEIPT");}
int exception(){try{throw;}catch(const Failure& e){return error(e.code);}catch(...){return error("CALLBACK_EXCEPTION");}}
std::string base_name(std::string p){auto i=p.find_last_of("/\\");return i==p.npos?p:p.substr(i+1);}
std::string lower(std::string s){for(char& c:s)if(c>='A'&&c<='Z')c+=32;return s;}
std::string key(std::string s){
#ifdef _WIN32
    std::replace(s.begin(),s.end(),'/','\\');return lower(std::move(s));
#else
    return s;
#endif
}
// Pin the actual files while checking the exact consumed byte digest. On
// Linux dlopen references the opened descriptor, not a mutable pathname;
// Windows opens with no write/delete sharing and holds the handle until the
// model unloads. External code is user-selected/trusted; this is not a
// security sandbox and cannot constrain a plugin's own later dynamic loads.
struct Pinned {
    Decl expected;
#ifdef _WIN32
    HANDLE file=INVALID_HANDLE_VALUE;
    using Lib=HMODULE;Lib library=nullptr;
    BY_HANDLE_FILE_INFORMATION initial{};
    std::wstring wide;
    static std::wstring widen(const std::string& s){int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.c_str(),-1,nullptr,0);if(!n)fail("PATH_ENCODING");std::wstring w(size_t(n),L'\0');if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.c_str(),-1,&w[0],n))fail("PATH_ENCODING");w.resize(size_t(n-1));return w;}
    static std::string narrow(const std::wstring& s){int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.c_str(),-1,nullptr,0,nullptr,nullptr);if(!n)fail("PATH_ENCODING");std::string t(size_t(n),0);if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.c_str(),-1,&t[0],n,nullptr,nullptr))fail("PATH_ENCODING");t.resize(size_t(n-1));return t;}
#else
    int file=-1;
    using Lib=void*;Lib library=nullptr;
    struct stat initial{};
#endif
    std::vector<unsigned char> bytes;
    explicit Pinned(Decl d,uint64_t budget=file_limit):expected(d){
        try {
#ifdef _WIN32
            wide=widen(d.path);file=CreateFileW(wide.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            if(file==INVALID_HANDLE_VALUE||!GetFileInformationByHandle(file,&initial)||initial.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))fail("MODEL_FILE");
            uint64_t size=(uint64_t(initial.nFileSizeHigh)<<32)|initial.nFileSizeLow;if(!size||size>std::min(file_limit,budget))fail("MODEL_SIZE");bytes.resize(size_t(size));
            for(size_t pos=0;pos<bytes.size();){DWORD got=0,n=DWORD(std::min<size_t>(65536,bytes.size()-pos));if(!ReadFile(file,bytes.data()+pos,n,&got,nullptr)||!got)fail("MODEL_READ");pos+=got;}
#else
            char canonical[PATH_MAX];if(!realpath(d.path,canonical)||std::string(canonical)!=d.path)fail("MODEL_PATH");
            file=open(d.path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);if(file<0||fstat(file,&initial)||!S_ISREG(initial.st_mode))fail("MODEL_FILE");
            if(initial.st_size<=0||uint64_t(initial.st_size)>std::min(file_limit,budget))fail("MODEL_SIZE");bytes.resize(size_t(initial.st_size));
            for(size_t pos=0;pos<bytes.size();){ssize_t n=pread(file,bytes.data()+pos,std::min<size_t>(65536,bytes.size()-pos),off_t(pos));if(n<0&&errno==EINTR)continue;if(n<=0)fail("MODEL_READ");pos+=size_t(n);}
#endif
            if(picosha2::hash256_hex_string(bytes)!=d.sha)fail("MODEL_HASH");unchanged();
        } catch(...) {close_file();throw;}
    }
    void unchanged()const {
#ifdef _WIN32
        BY_HANDLE_FILE_INFORMATION s{};if(!GetFileInformationByHandle(file,&s)||s.dwVolumeSerialNumber!=initial.dwVolumeSerialNumber||s.nFileIndexHigh!=initial.nFileIndexHigh||s.nFileIndexLow!=initial.nFileIndexLow||s.nFileSizeHigh!=initial.nFileSizeHigh||s.nFileSizeLow!=initial.nFileSizeLow||CompareFileTime(&s.ftLastWriteTime,&initial.ftLastWriteTime)!=0)fail("MODEL_CHANGED");
#else
        struct stat s{},path{};if(fstat(file,&s)||stat(expected.path,&path)||s.st_dev!=initial.st_dev||s.st_ino!=initial.st_ino||path.st_dev!=s.st_dev||path.st_ino!=s.st_ino||s.st_size!=initial.st_size||s.st_mtim.tv_sec!=initial.st_mtim.tv_sec||s.st_mtim.tv_nsec!=initial.st_mtim.tv_nsec||s.st_ctim.tv_sec!=initial.st_ctim.tv_sec||s.st_ctim.tv_nsec!=initial.st_ctim.tv_nsec)fail("MODEL_CHANGED");
#endif
    }
    void digest_again()const{
        unchanged();picosha2::hash256_one_by_one h;std::array<unsigned char,65536> buffer{};
#ifdef _WIN32
        LARGE_INTEGER pos{};if(!SetFilePointerEx(file,pos,nullptr,FILE_BEGIN))fail("MODEL_READ");
        uint64_t size=(uint64_t(initial.nFileSizeHigh)<<32)|initial.nFileSizeLow,read_total=0;
        while(read_total<size){DWORD n=DWORD(std::min<uint64_t>(buffer.size(),size-read_total)),got=0;if(!ReadFile(file,buffer.data(),n,&got,nullptr)||!got)fail("MODEL_READ");h.process(buffer.data(),buffer.data()+got);read_total+=got;}
#else
        uint64_t size=uint64_t(initial.st_size),read_total=0;
        while(read_total<size){ssize_t got=pread(file,buffer.data(),std::min<uint64_t>(buffer.size(),size-read_total),off_t(read_total));if(got<0&&errno==EINTR)continue;if(got<=0)fail("MODEL_READ");h.process(buffer.data(),buffer.data()+got);read_total+=uint64_t(got);}
#endif
        h.finish();if(picosha2::get_hash_hex_string(h)!=expected.sha)fail("MODEL_HASH");unchanged();
    }
    template<class T> T get(uint64_t off)const{if(off>bytes.size()||sizeof(T)>bytes.size()-size_t(off))fail("BINARY_FORMAT");T out{};std::memcpy(&out,bytes.data()+size_t(off),sizeof(T));return out;}
    std::string name(uint64_t off,uint64_t limit)const{if(off>=bytes.size()||limit>bytes.size()-size_t(off))fail("DEPENDENCY_FORMAT");const char* p=reinterpret_cast<const char*>(bytes.data()+size_t(off));const void* q=std::memchr(p,0,size_t(limit));if(!q||q==p)fail("DEPENDENCY_FORMAT");std::string n(p,static_cast<const char*>(q));if(n.size()>255||n.find_first_of("/\\:\\")!=std::string::npos)fail("DEPENDENCY_NAME");return n;}
    std::vector<std::string> needed()const {
        std::vector<std::string> result;
#ifdef _WIN32
        auto dos=get<IMAGE_DOS_HEADER>(0);if(dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<=0)fail("BINARY_FORMAT");
        auto nt=get<IMAGE_NT_HEADERS64>(uint64_t(dos.e_lfanew));if(nt.Signature!=IMAGE_NT_SIGNATURE||nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||! (nt.FileHeader.Characteristics&IMAGE_FILE_DLL)||nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC||!nt.FileHeader.NumberOfSections||nt.FileHeader.NumberOfSections>128)fail("BINARY_ARCH");
        auto section_off=uint64_t(dos.e_lfanew)+4+sizeof(IMAGE_FILE_HEADER)+nt.FileHeader.SizeOfOptionalHeader;
        auto rva=[&](uint32_t address)->uint64_t{for(unsigned i=0;i<nt.FileHeader.NumberOfSections;++i){auto s=get<IMAGE_SECTION_HEADER>(section_off+i*sizeof(IMAGE_SECTION_HEADER));if(address>=s.VirtualAddress&&uint64_t(address)-s.VirtualAddress<s.SizeOfRawData)return uint64_t(s.PointerToRawData)+address-s.VirtualAddress;}fail("BINARY_FORMAT");};
        auto di=nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];if(di.VirtualAddress){auto off=rva(di.VirtualAddress);bool end=false;for(unsigned i=0;i<1024;++i){auto d=get<IMAGE_IMPORT_DESCRIPTOR>(off+i*sizeof(IMAGE_IMPORT_DESCRIPTOR));if(!d.Name){end=true;break;}auto n=rva(d.Name);result.push_back(name(n,std::min<uint64_t>(256,bytes.size()-size_t(n))));}if(!end)fail("DEPENDENCY_FORMAT");}
        // Delay-imports are deliberately unsupported in the first explicit
        // ABI profile: the library must declare load-time dependency closure.
        if(nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress)fail("DEPENDENCY_DELAY_IMPORT");
#else
        auto e=get<Elf64_Ehdr>(0);if(std::memcmp(e.e_ident,ELFMAG,SELFMAG)||e.e_ident[EI_CLASS]!=ELFCLASS64||e.e_ident[EI_DATA]!=ELFDATA2LSB||e.e_machine!=EM_X86_64||e.e_type!=ET_DYN||e.e_phentsize!=sizeof(Elf64_Phdr)||!e.e_phnum||e.e_phnum>256)fail("BINARY_ARCH");
        if(e.e_phoff>bytes.size()||uint64_t(e.e_phnum)*sizeof(Elf64_Phdr)>bytes.size()-size_t(e.e_phoff))fail("BINARY_FORMAT");
        std::vector<Elf64_Phdr> ph;for(unsigned i=0;i<e.e_phnum;++i)ph.push_back(get<Elf64_Phdr>(e.e_phoff+i*sizeof(Elf64_Phdr)));
        uint64_t str_addr=0,str_size=0;std::vector<uint64_t> offsets;bool end=false;
        for(const auto& p:ph)if(p.p_type==PT_DYNAMIC){if(p.p_offset>bytes.size()||p.p_filesz>bytes.size()-size_t(p.p_offset)||p.p_filesz/sizeof(Elf64_Dyn)>131072)fail("DEPENDENCY_FORMAT");for(uint64_t j=0;j<p.p_filesz/sizeof(Elf64_Dyn);++j){auto d=get<Elf64_Dyn>(p.p_offset+j*sizeof(Elf64_Dyn));if(d.d_tag==DT_NULL){end=true;break;}if(d.d_tag==DT_NEEDED)offsets.push_back(d.d_un.d_val);if(d.d_tag==DT_STRTAB)str_addr=d.d_un.d_ptr;if(d.d_tag==DT_STRSZ)str_size=d.d_un.d_val;}}
        uint64_t str_off=0;for(const auto& p:ph)if(p.p_type==PT_LOAD&&str_addr>=p.p_vaddr&&str_addr-p.p_vaddr<p.p_filesz){if(p.p_offset>bytes.size()||str_addr-p.p_vaddr>bytes.size()-size_t(p.p_offset))fail("BINARY_FORMAT");str_off=p.p_offset+(str_addr-p.p_vaddr);break;}
        if(!end||!str_off||!str_size||str_off>bytes.size()||str_size>bytes.size()-str_off||offsets.size()>1024)fail("DEPENDENCY_FORMAT");
        for(auto o:offsets){if(o>=str_size)fail("DEPENDENCY_FORMAT");result.push_back(name(str_off+o,str_size-o));}
#endif
        return result;
    }
    std::string actual_path()const{
#ifdef _WIN32
        wchar_t path[32768];DWORD n=GetModuleFileNameW(library,path,DWORD(sizeof(path)/sizeof(path[0])));if(!n||n>=sizeof(path)/sizeof(path[0]))fail("MODEL_LOADER_PATH");return narrow(std::wstring(path,n));
#else
        struct link_map* m=nullptr;if(dlinfo(library,RTLD_DI_LINKMAP,&m)!=0||!m||!m->l_name)fail("MODEL_LOADER_PATH");char path[PATH_MAX];if(!realpath(m->l_name,path))fail("MODEL_LOADER_PATH");return path;
#endif
    }
    void load(){if(library)return;unchanged();
#ifdef _WIN32
        library=LoadLibraryExW(wide.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!library)fail("MODEL_LOAD");if(key(actual_path())!=key(expected.path))fail("MODEL_LOADER_PATH");
#else
        std::string fd="/proc/self/fd/"+std::to_string(file);library=dlopen(fd.c_str(),RTLD_NOW|RTLD_LOCAL);
        if(!library)fail("MODEL_LOAD");if(actual_path()!=expected.path)fail("MODEL_LOADER_PATH");
#endif
        unchanged();
    }
    bool owns(void* address)const{
        if(!address)return false;
#ifdef _WIN32
        HMODULE actual=nullptr;
        return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(address),&actual)&&actual==library;
#else
        Dl_info info{};char path[PATH_MAX];return dladdr(address,&info)&&info.dli_fname&&realpath(info.dli_fname,path)&&std::string(path)==expected.path;
#endif
    }
    void* symbol(const char* n)const{
#ifdef _WIN32
        return reinterpret_cast<void*>(GetProcAddress(library,n));
#else
        return dlsym(library,n);
#endif
    }
    void close_file(){
#ifdef _WIN32
        if(file!=INVALID_HANDLE_VALUE){CloseHandle(file);file=INVALID_HANDLE_VALUE;}
#else
        if(file>=0){close(file);file=-1;}
#endif
    }
    ~Pinned(){if(library){
#ifdef _WIN32
        FreeLibrary(library);
#else
        dlclose(library);
#endif
    }close_file();}
};
std::vector<std::unique_ptr<Pinned>> pinned;
using Modules=std::map<std::string,std::string>;
Modules modules(){Modules all;
#ifdef _WIN32
    HANDLE h=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,GetCurrentProcessId());if(h==INVALID_HANDLE_VALUE)fail("LOADER_CLOSURE");MODULEENTRY32W e{};e.dwSize=sizeof(e);if(!Module32FirstW(h,&e)){CloseHandle(h);fail("LOADER_CLOSURE");}do{auto p=Pinned::narrow(e.szExePath);all.emplace(key(p),p);}while(Module32NextW(h,&e));CloseHandle(h);
#else
    dl_iterate_phdr([](struct dl_phdr_info* info,size_t,void* data){auto& a=*static_cast<Modules*>(data);if(info->dlpi_name&&*info->dlpi_name){char path[PATH_MAX];if(realpath(info->dlpi_name,path))a.emplace(path,path);else a.emplace(info->dlpi_name,info->dlpi_name);}return 0;},&all);
#endif
    return all;
}
bool system_name(std::string n){
#ifdef _WIN32
    n=lower(n);if(n.compare(0,4,"api-")==0||n.compare(0,4,"ext-")==0)return n.size()>4&&n.size()<128&&n.substr(n.size()-4)==".dll";
    static const char* names[]={"kernel32.dll","kernelbase.dll","ntdll.dll","ucrtbase.dll","msvcrt.dll","advapi32.dll","user32.dll","bcrypt.dll","ole32.dll","shell32.dll","ws2_32.dll","vcruntime140.dll","vcruntime140_1.dll","msvcp140.dll"};
#else
    static const char* names[]={"libc.so.6","libm.so.6","libstdc++.so.6","libgcc_s.so.1","libpthread.so.0","libdl.so.2","librt.so.1","ld-linux-x86-64.so.2"};
#endif
    for(auto s:names)if(n==s)return true;return false;
}
bool system_path(std::string p){if(!system_name(base_name(p))){
#ifndef _WIN32
    // Realpath resolves e.g. libstdc++.so.6 -> libstdc++.so.6.0.xx.
    auto n=base_name(p);if(n.find("libstdc++.so.6.")!=0&&n.find("libc-")!=0&&n.find("libm-")!=0&&n.find("libpthread-")!=0&&n.find("libdl-")!=0&&n.find("librt-")!=0&&n.find("ld-")!=0)return false;
#else
    return false;
#endif
    }
#ifdef _WIN32
    wchar_t w[32768];auto n=GetSystemDirectoryW(w,DWORD(sizeof(w)/sizeof(w[0])));if(!n||n>=sizeof(w)/sizeof(w[0]))return false;auto root=lower(Pinned::narrow(std::wstring(w,n)))+"\\";p=lower(p);return p.compare(0,root.size(),root)==0;
#else
    return p.find("/lib64/")==0||p.find("/usr/lib64/")==0||p.find("/lib/x86_64-linux-gnu/")==0||p.find("/usr/lib/x86_64-linux-gnu/")==0;
#endif
}
void load_model(){if(api)return;
#ifdef _WIN32
    if(std::string(platform)!="windows-x64"||sizeof(void*)!=8)fail("MODEL_PLATFORM");
#else
    if(std::string(platform)!="linux-x86_64"||sizeof(void*)!=8)fail("MODEL_PLATFORM");
#endif
    // Validate the full explicit library/dependency byte inventory before
    // any dlopen/LoadLibrary call (constructor execution). No implicit
    // non-system dependency, path search, ambient fallback, or later query.
    std::vector<std::unique_ptr<Pinned>> files;files.emplace_back(new Pinned(model_decl));uint64_t inventory=files[0]->bytes.size();
    std::map<std::string,unsigned> by_name;for(const Decl* d=all_deps;d->path;++d){auto n=key(base_name(d->path));if(system_name(n)||by_name.count(n))fail("DEPENDENCY_DUPLICATE");by_name[n]=unsigned(files.size());files.emplace_back(new Pinned(*d,inventory_limit-inventory));inventory+=files.back()->bytes.size();}
    std::vector<unsigned> order;std::set<unsigned> done,active;
    std::function<void(unsigned)> visit=[&](unsigned i){if(done.count(i))return;if(!active.insert(i).second)fail("DEPENDENCY_CYCLE");for(const auto& name:files.at(i)->needed()){
        if(system_name(name))continue;auto p=by_name.find(key(name));if(p==by_name.end())fail("DEPENDENCY_UNDECLARED");visit(p->second);
    }active.erase(i);done.insert(i);order.push_back(i);};
    visit(0);if(done.size()!=files.size())fail("DEPENDENCY_UNUSED");
    auto before=modules();for(const auto& item:before){auto k=key(base_name(item.second));auto p=by_name.find(k);if(p!=by_name.end()&&key(item.second)!=key(files.at(p->second)->expected.path))fail("DEPENDENCY_AMBIENT_COLLISION");}
    // Walk explicit transitive dependencies first. The dynamic loader must
    // actually map each declared file, and never a differently resolved copy.
    for(unsigned i:order){files[i]->load();auto now=modules();for(const auto& m:now){if(before.count(m.first))continue;bool reviewed=false;for(auto& f:files)if(key(m.second)==key(f->expected.path)){reviewed=true;break;}if(!reviewed&&!system_path(m.second))fail("DEPENDENCY_RESOLVED_UNDECLARED");}}
    for(const auto& f:files)f->unchanged();
    auto exported=files[0]->symbol("svut_dpi_query_v1");if(!exported)fail("ABI_EXPORT");
    if(!files[0]->owns(exported))fail("ABI_EXPORT_ORIGIN");
    auto q=reinterpret_cast<svut_dpi_query_v1_fn>(exported);
    const auto* t=q();if(!t||t->struct_size!=sizeof(svut_dpi_model_v1)||t->abi_version!=SVUT_DPI_ABI_VERSION||t->word_bits!=32||t->flags!=0||t->input_bits!=in_bits||t->output_bits!=out_bits||!t->signature||std::strncmp(signature,t->signature,129)!=0||!t->create||!t->reset||!t->step||!t->destroy)fail("ABI_SIGNATURE");
    // A dependency must not accidentally substitute its query/export, and
    // callbacks may execute only in the explicitly reviewed code closure.
    auto covered=[&](void* p){for(const auto& f:files)if(f->owns(p))return true;return false;};
    if(!covered(reinterpret_cast<void*>(t->create))||!covered(reinterpret_cast<void*>(t->reset))||
       !covered(reinterpret_cast<void*>(t->step))||!covered(reinterpret_cast<void*>(t->destroy)))fail("ABI_CALLBACK_ORIGIN");
    // Retain dependency handles until all model instances are closed.
    for(unsigned i:order){pinned.push_back(std::move(files[i]));pinned.back()->bytes.clear();pinned.back()->bytes.shrink_to_fit();}
    api=t;
}
void verify_loaded(bool hash_bytes=false){for(const auto& f:pinned){if(hash_bytes)f->digest_again();else f->unchanged();}}
struct Token {uint64_t id;};
struct Instance {void* model=nullptr;Token* token=nullptr;bool initialized=false,pending=false;uint64_t epoch=0,input=0,steps=0;};
std::vector<std::unique_ptr<Token>> tokens;
std::map<void*,Instance> instances;
uint32_t padding(unsigned bits){return bits%32?((uint32_t{1}<<(bits%32))-1):~uint32_t{0};}
void receipt(const char* op,const Instance& x,bool has_key=false){if(!bound)return;std::string epoch=has_key?"\""+std::to_string(x.epoch)+"\"":"null",input=has_key?"\""+std::to_string(x.input)+"\"":"null";
    const int n=std::snprintf(last_receipt,sizeof(last_receipt),"[SVUT_DPI_V1] {\"schema\":\"svut.dpi.receipt.v1\",\"run_id\":\"%s\",\"task_id\":\"%s\",\"binding_sha256\":\"%s\",\"receipt_seq\":\"%llu\",\"op\":\"%s\",\"instance\":\"%llu\",\"steps\":\"%llu\",\"epoch\":%s,\"input_seq\":%s}",run_id.c_str(),task_id.c_str(),binding,static_cast<unsigned long long>(++receipt_seq),op,static_cast<unsigned long long>(x.token->id),static_cast<unsigned long long>(x.steps),epoch.c_str(),input.c_str());
    if(n<=0||size_t(n)>=sizeof(last_receipt))fail("RECEIPT_SIZE");receipt_pending=true;
}
Instance& instance(void* handle){auto it=instances.find(handle);if(it==instances.end())fail("STALE_HANDLE");return it->second;}
}
extern "C" int svut_dpi_bind(const char* run,const char* task){try{std::lock_guard<std::mutex> l(gate);operation();if(!token(run)||!token(task)||(!bound&&!tokens.empty())||(bound&&(run_id!=run||task_id!=task)))fail("RUN_IDENTITY");if(!bound){run_id=run;task_id=task;bound=true;}return 0;}catch(...){return exception();}}
extern "C" void* svut_dpi_create(int* status){try{std::lock_guard<std::mutex> l(gate);operation();if(!status)fail("NULL_STATUS");*status=1;if(tokens.size()>=65536)fail("INSTANCE_BUDGET");load_model();verify_loaded();void* m=nullptr;if(api->create(&m)||!m)fail("CREATE_STATUS");verify_loaded();for(const auto& x:instances)if(x.second.model==m)fail("DUPLICATE_INSTANCE");
    std::unique_ptr<Token> t(new Token{tokens.size()+1});auto* issued=t.get();tokens.push_back(std::move(t));Instance x;x.model=m;x.token=issued;instances.emplace(issued,x);receipt("BEGIN",instances.at(issued));*status=0;return issued;
}catch(...){if(status)*status=1;exception();return nullptr;}}
extern "C" int svut_dpi_reset(void* handle){try{std::lock_guard<std::mutex> l(gate);operation();auto& x=instance(handle);verify_loaded(true);if(api->reset(x.model))fail("RESET_STATUS");verify_loaded(true);x.initialized=true;x.pending=false;receipt("RESET",x);return 0;}catch(...){return exception();}}
extern "C" int svut_dpi_set_input_identity(void* handle,unsigned long long epoch,unsigned long long seq){try{std::lock_guard<std::mutex> l(gate);operation();auto& x=instance(handle);if(!bound||!x.initialized||x.pending)fail("INPUT_IDENTITY");x.pending=true;x.epoch=epoch;x.input=seq;return 0;}catch(...){return exception();}}
extern "C" int svut_dpi_step(void* handle,const svLogicVecVal* input,svLogicVecVal* output){try{std::lock_guard<std::mutex> l(gate);operation();auto& x=instance(handle);if(!x.initialized||!input||!output||(bound&&!x.pending))fail("STEP_STATE");
    std::array<svut_dpi_word_v1,in_words> in{};std::array<svut_dpi_word_v1,out_words> out{};
    for(unsigned i=0;i<in_words;++i)in[i]={input[i].aval,input[i].bval};if((in.back().aval|in.back().bval)&~padding(in_bits))fail("INPUT_PADDING");
    verify_loaded();if(api->step(x.model,in_bits,in.data(),out_bits,out.data()))fail("STEP_STATUS");verify_loaded();if((out.back().aval|out.back().bval)&~padding(out_bits))fail("OUTPUT_PADDING");
    for(unsigned i=0;i<out_words;++i){output[i].aval=out[i].aval;output[i].bval=out[i].bval;}if(x.steps==std::numeric_limits<uint64_t>::max())fail("STEP_BUDGET");++x.steps;receipt("STEP",x,true);x.pending=false;return 0;
}catch(...){if(output)for(unsigned i=0;i<out_words;++i){auto mask=i+1==out_words?padding(out_bits):~uint32_t{0};output[i].aval=mask;output[i].bval=mask;}return exception();}}
extern "C" int svut_dpi_destroy(void* handle){try{std::lock_guard<std::mutex> l(gate);operation();auto& x=instance(handle);if(x.pending&&bound)fail("PENDING_STEP");verify_loaded(true);auto copy=x;instances.erase(handle);if(api->destroy(copy.model))fail("DESTROY_STATUS");verify_loaded(true);receipt("END",copy);return 0;}catch(...){return exception();}}
// The native bridge creates the exact byte record. The real SV RM consumes
// each record once and $displays it so vendor -logfile captures it (C
// stdio is not guaranteed to be in that log). Returned storage remains
// thread-local and valid until its next native operation.
extern "C" const char* svut_dpi_take_receipt(){if(!receipt_pending)return "";receipt_pending=false;return last_receipt;}
extern "C" const char* svut_dpi_error(){return last_error;}
