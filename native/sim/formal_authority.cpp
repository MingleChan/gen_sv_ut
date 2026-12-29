#include "sim/formal_authority.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
#ifdef __linux__
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <unistd.h>
#endif

namespace svut::formal_authority {
namespace detail {
// Data types have TU-private use; operations that can read/match the
// protected file remain in the anonymous namespace, not a public API.
#ifdef __linux__
struct Identity {
    dev_t device{};
    ino_t inode{};
    mode_t mode{};
    uid_t owner{};
    gid_t group{};
    off_t size{};
    timespec modified{},changed{};
};
#endif
struct ProtectedPolicy {
    std::map<std::string,std::string> records; // exact canonical Binding JSON -> independently assigned ID
    std::string digest;
#ifdef __linux__
    std::array<Identity,4> identities;
#endif
};
}
namespace {
using detail::ProtectedPolicy;
#ifdef __linux__
using detail::Identity;
#endif
using J=Json;
using V=std::string_view;
constexpr V schema="svut.qualified-runs.v1";
constexpr std::size_t max_records=32768,max_registry_bytes=16u*1024u*1024u;

[[noreturn]] void bad(V message){throw std::invalid_argument(std::string(message));}
void exact_keys(const J& value,std::initializer_list<V> fields){
    if(!value.is_object()||value.size()!=fields.size())bad("authority object has incorrect fields");
    for(const auto key:fields)if(!value.contains(std::string(key)))bad("authority object missing required field");
}
bool clean(V value,std::size_t limit){
    return !value.empty()&&value.size()<=limit&&std::none_of(value.begin(),value.end(),
        [](unsigned char c){return c<0x20||c==0x7f;});
}
void require_text(V value,std::size_t limit){
    if(!clean(value,limit))bad("empty, oversized or control-bearing authority field");
}
bool hex_digest(V value){
    return value.size()==64&&std::all_of(value.begin(),value.end(),[](char c){
        return (c>='0'&&c<='9')||(c>='a'&&c<='f');
    });
}
bool canonical_absolute(V path){
    if(!clean(path,4096))return false;
    // The provider never dereferences any path from a binding. Require a
    // single canonical lexical spelling; actual filesystem identity and
    // canonical resolution remain the caller's observed-execution duty.
    std::size_t begin=0;
#ifdef _WIN32
    // Windows has no trusted site provider. Retain a strict generic-drive
    // spelling for portable binding readback; do not grant from this path.
    if(path.size()>=3&&((path[0]>='A'&&path[0]<='Z')||(path[0]>='a'&&path[0]<='z'))&&
        path[1]==':'&&path[2]=='/')begin=2;
#endif
    if(path[begin]!='/'||path.size()<=begin+1||path.back()=='/')return false;
    while(begin<path.size()){
        const auto end=path.find('/',begin+1);
        const auto part=path.substr(begin+1,end==V::npos?V::npos:end-begin-1);
        if(part.empty()||part=="."||part=="..")return false;
        if(end==V::npos)break;
        begin=end;
    }
    return true;
}
bool commercial(V backend){return backend=="uvs"||backend=="vcs"||backend=="xcelium";}
bool execution_value(V value){
    return value=="NOT_STARTED"||value=="RUNNING"||value=="SUCCESS"||value=="FAILED"||
        value=="TIMEOUT"||value=="CANCELLED"||value=="TOOL_ERROR";
}
void validate(const Binding& b){
    for(const auto* p:{&b.project,&b.log,&b.tool})
        if(!canonical_absolute(*p))bad("authority path is not canonical absolute");
    for(const auto* p:{&b.run_id,&b.testcase,&b.backend})require_text(*p,512);
    for(const auto* p:{&b.version,&b.profile})require_text(*p,4096);
    if(b.seed.empty()||b.seed.size()>128||!std::all_of(b.seed.begin(),b.seed.end(),
            [](char c){return c>='0'&&c<='9';}))bad("authority seed must retain exact decimal text");
    for(const auto* p:{&b.tool_sha256,&b.argv_sha256,&b.inputs_sha256,&b.raw_sha256})
        if(!hex_digest(*p))bad("authority digest must be lowercase SHA-256");
    if(!execution_value(b.execution))bad("unknown authority execution state");
}
bool observed_material(const Binding& b){
    // Known lightweight or unknown backend cannot be elevated even by a
    // protected record. A site's valid record also needs actual material.
    return commercial(b.backend)&&b.execution=="SUCCESS"&&b.version!="unobserved"&&
        b.version!="unknown"&&b.version!="unavailable"&&b.profile!="unobserved"&&
        b.profile!="unknown"&&b.profile!="unavailable";
}
std::string member(const J& j,const char* key){
    if(!j.at(key).is_string())bad("authority binding field must be string");
    return j.at(key).get<std::string>();
}
Decision deny(std::string reason){return {false,std::move(reason),{}, {}};}

#ifdef __linux__
constexpr char fixed_path[]="/etc/svut/qualified-runs.v1.json";
struct FD {
    int fd=-1;
    explicit FD(int value=-1):fd(value){}
    ~FD(){if(fd>=0)close(fd);}
    FD(const FD&)=delete;
    FD& operator=(const FD&)=delete;
};
// Kernel statx FD mount identity, without importing a newer glibc statx
// symbol or requiring recent userspace headers on the EL7 toolchain. Linux
// UAPI struct statx is a 256-byte buffer; stx_mask at 0x00 and stx_mnt_id
// at 0x90. STATX_MNT_ID (Linux >= 5.8) must be actually returned by the
// kernel. An unsupported syscall/mask is deliberately not a trust claim.
std::uint64_t mount_identity(const FD& file){
#if defined(SYS_statx) || (defined(__x86_64__) && !defined(__ILP32__))
#ifdef SYS_statx
    constexpr long number=SYS_statx;
#else
    constexpr long number=332; // Linux x86-64 syscall ABI, old headers
#endif
    constexpr unsigned want_mount_id=0x00001000;
    constexpr int empty_path=0x1000; // AT_EMPTY_PATH
    struct alignas(8) MountStat {
        std::uint32_t mask{};
        std::array<unsigned char,140> before_mount{};
        std::uint64_t mount{};
        std::array<unsigned char,104> after_mount{};
    };
    static_assert(sizeof(MountStat)==256&&offsetof(MountStat,mount)==0x90);
    MountStat observed{};
    if(file.fd<0||syscall(number,file.fd,"",empty_path|AT_SYMLINK_NOFOLLOW,want_mount_id,&observed)!=0||
       !(observed.mask&want_mount_id)||!observed.mount)
        bad("trusted namespace mount identity unavailable; formal site authority denied");
    return observed.mount;
#else
    (void)file;
    bad("trusted namespace mount identity unsupported on this Linux architecture");
#endif
}
// Unprivileged user/mount namespaces can manufacture apparent uid-0
// files. Accept only the recognized Linux initial user namespace. Read
// actual kernel procfs (not a look-alike file), check the real process
// directory and namespace FD, and deny unsupported kernels/layouts.
// This assumes the deployed process/binary/kernel itself is trusted.
void require_initial_user_namespace(){
    constexpr long procfs_magic=0x9fa0,nsfs_magic=0x6e736673;
    constexpr ino_t initial_user_namespace_inode=static_cast<ino_t>(0xeffffffdULL);
    auto filesystem_type=[](const FD& file,long expected){
        struct statfs info{};
        return file.fd>=0&&fstatfs(file.fd,&info)==0&&info.f_type==expected;
    };
    const int dirflags=O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC;
    const FD proc(open("/proc",dirflags));
    if(!filesystem_type(proc,procfs_magic))bad("trusted initial user namespace cannot be verified (procfs)");
    const auto pid=std::to_string(getpid());
    std::array<char,64> target{};
    const auto len=readlinkat(proc.fd,"self",target.data(),target.size());
    if(len<1||static_cast<std::size_t>(len)>=target.size()||V(target.data(),static_cast<std::size_t>(len))!=pid)
        bad("trusted initial user namespace cannot be verified (process identity)");
    const FD task(openat(proc.fd,pid.c_str(),dirflags));
    const FD map(task.fd<0?-1:openat(task.fd,"uid_map",O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK));
    const FD namespaces(task.fd<0?-1:openat(task.fd,"ns",dirflags));
    if(!filesystem_type(task,procfs_magic)||!filesystem_type(map,procfs_magic)||
       !filesystem_type(namespaces,procfs_magic))
        bad("trusted initial user namespace cannot be verified (UID map or namespace directory)");
    // A process-controlled bind overlay of a genuine procfs file or
    // directory can retain PROC_SUPER_MAGIC. Kernel mount IDs distinguish
    // it from the actual process path beneath our observed procfs mount.
    const auto mount=mount_identity(proc);
    if(mount_identity(task)!=mount||mount_identity(map)!=mount||mount_identity(namespaces)!=mount)
        bad("trusted namespace mount identity differs; procfs overlay cannot grant formal PASS");
    std::array<char,256> bytes{};
    std::size_t used=0;
    for(;;){
        if(used==bytes.size())bad("UID map not initial");
        const auto n=read(map.fd,bytes.data()+used,bytes.size()-used);
        if(n<0){if(errno==EINTR)continue;bad("cannot read UID map");}
        if(n==0)break;
        used+=static_cast<std::size_t>(n);
    }
    unsigned long long inside=0,outside=0,count=0;std::string extra;
    std::istringstream value(std::string(bytes.data(),used));
    if(!(value>>inside>>outside>>count)||inside!=0||outside!=0||count!=4294967295ULL||(value>>extra))
        bad("trusted initial user namespace required; mapped namespace cannot grant formal PASS");
    // The user entry must also be the real proc namespace symlink: a
    // bind-mounted NSFS descriptor itself is not a kernel proc symlink.
    constexpr V initial_link="user:[4026531837]";
    std::array<char,64> ns_link{};
    const auto user_len=readlinkat(namespaces.fd,"user",ns_link.data(),ns_link.size());
    if(user_len!=static_cast<ssize_t>(initial_link.size())||
       V(ns_link.data(),static_cast<std::size_t>(user_len))!=initial_link)
        bad("trusted initial kernel namespace symlink unavailable or not initial");
    const FD user(openat(namespaces.fd,"user",O_RDONLY|O_CLOEXEC));
    struct stat info{};
    if(!filesystem_type(user,nsfs_magic)||
        fstat(user.fd,&info)!=0||info.st_ino!=initial_user_namespace_inode)
        bad("trusted initial user namespace required; namespace identity unavailable or not initial");
}
Identity stat_identity(const struct stat& info){
    return {info.st_dev,info.st_ino,info.st_mode,info.st_uid,info.st_gid,info.st_size,info.st_mtim,info.st_ctim};
}
bool same_time(const timespec& a,const timespec& b){return a.tv_sec==b.tv_sec&&a.tv_nsec==b.tv_nsec;}
bool same_identity(const Identity& a,const Identity& b){
    return a.device==b.device&&a.inode==b.inode&&a.mode==b.mode&&a.owner==b.owner&&a.group==b.group&&
        a.size==b.size&&same_time(a.modified,b.modified)&&same_time(a.changed,b.changed);
}
void protected_mode(const struct stat& info,bool directory,V description){
    if(directory?!S_ISDIR(info.st_mode):!S_ISREG(info.st_mode))
        bad(std::string(description)+" is not the required regular file/directory");
    if(info.st_uid!=0||(info.st_mode&(S_IWGRP|S_IWOTH)))
        bad(std::string(description)+" is not independently root-owned and write-protected");
}
Identity descriptor(const FD& fd,bool directory,V description){
    if(fd.fd<0)bad(std::string(description)+" is unavailable (missing, symlink or inaccessible)");
    struct stat value{};
    if(fstat(fd.fd,&value)!=0)bad(std::string(description)+" cannot be verified");
    protected_mode(value,directory,description);
    return stat_identity(value);
}
Identity entry(int parent,const char* name,bool directory,V description){
    struct stat value{};
    if(fstatat(parent,name,&value,AT_SYMLINK_NOFOLLOW)!=0)bad(std::string(description)+" is unavailable");
    protected_mode(value,directory,description);
    return stat_identity(value);
}
struct ProtectedBytes {
    std::array<Identity,4> identities;
    std::string bytes;
};
ProtectedBytes read_protected(){
    // Descriptor-relative traversal: no symlink in any component; reject
    // special files before opening, then repeat all checks after reading.
    const int directory_flags=O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC;
    const FD root(open("/",directory_flags));
    const auto r=descriptor(root,true,"site root");
    const FD etc(openat(root.fd,"etc",directory_flags));
    const auto e=descriptor(etc,true,"site /etc");
    const FD site(openat(etc.fd,"svut",directory_flags));
    const auto s=descriptor(site,true,"site /etc/svut");
    const auto listed=entry(site.fd,"qualified-runs.v1.json",false,"site registry");
    if(listed.size<0||static_cast<unsigned long long>(listed.size)>max_registry_bytes)
        bad("site registry exceeds byte limit");
    const FD file(openat(site.fd,"qualified-runs.v1.json",O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK));
    const auto f=descriptor(file,false,"site registry");
    if(!same_identity(listed,f))bad("site registry replaced while opening");
    std::string bytes;bytes.reserve(static_cast<std::size_t>(f.size));
    std::array<char,16384> chunk{};
    for(;;){
        const auto got=read(file.fd,chunk.data(),chunk.size());
        if(got<0){if(errno==EINTR)continue;bad("site registry read failed");}
        if(got==0)break;
        if(static_cast<std::size_t>(got)>max_registry_bytes-bytes.size())bad("site registry exceeds byte limit");
        bytes.append(chunk.data(),static_cast<std::size_t>(got));
    }
    if(bytes.size()!=static_cast<std::size_t>(f.size))bad("site registry changed during read");
    if(!same_identity(f,descriptor(file,false,"site registry"))||
       !same_identity(f,entry(site.fd,"qualified-runs.v1.json",false,"site registry"))||
       !same_identity(s,descriptor(site,true,"site /etc/svut"))||
       !same_identity(s,entry(etc.fd,"svut",true,"site /etc/svut"))||
       !same_identity(e,descriptor(etc,true,"site /etc"))||
       !same_identity(e,entry(root.fd,"etc",true,"site /etc"))||
       !same_identity(r,descriptor(root,true,"site root")))
        bad("protected site registry hierarchy changed during read");
    // Also ensure the traversed root is still the live pathname.
    struct stat current_root{};
    if(lstat("/",&current_root)!=0||!same_identity(r,stat_identity(current_root)))
        bad("site root changed during read");
    return {{r,e,s,f},std::move(bytes)};
}
#endif
#ifdef __linux__
ProtectedPolicy read_policy(){
    const auto file=read_protected();
    J doc;
    try{doc=ir::parse(file.bytes,fixed_path);}
    catch(const std::exception&){bad("protected site registry malformed");}
    exact_keys(doc,{"schema","records"});
    if(doc.at("schema")!=J(std::string(schema))||!doc.at("records").is_array()||doc.at("records").size()>max_records)
        bad("protected site registry schema or bounds invalid");
    ProtectedPolicy policy;
    std::set<std::string> ids;
    for(const auto& record:doc.at("records")){
        exact_keys(record,{"record_id","grant","binding"});
        const auto id=member(record,"record_id");require_text(id,512);
        if(record.at("grant")!="FULL")bad("invalid protected record grant");
        const auto binding=parse_binding(record.at("binding"));
        if(!observed_material(binding))bad("protected record lacks commercial successful observed material");
        if(!ids.insert(id).second)bad("duplicate protected record identity");
        if(!policy.records.emplace(binding_json(binding).dump(),id).second)bad("duplicate protected run binding");
    }
    policy.digest=sha256(file.bytes);policy.identities=file.identities;
    return policy;
}
bool policy_current(const ProtectedPolicy& policy){
    try{
        const auto file=read_protected();
        for(std::size_t i=0;i<file.identities.size();++i)
            if(!same_identity(file.identities[i],policy.identities[i]))return false;
        return sha256(file.bytes)==policy.digest;
    }catch(const std::exception&){return false;}
}
#endif
Decision match_policy(const Binding& b,const ProtectedPolicy& policy){
    if(!commercial(b.backend))return deny("backend cannot qualify for formal PASS");
    if(!observed_material(b))return deny("site authority requires successful actual observed execution material");
    const auto found=policy.records.find(binding_json(b).dump());
    if(found==policy.records.end())return deny("no exact protected site run authorization");
    return {true,"exact independently protected site run authorization",found->second,policy.digest};
}
}

struct SiteSnapshot::State {ProtectedPolicy policy;};

Json binding_json(const Binding& b){
    validate(b);
    return J{{"project",b.project},{"log",b.log},{"run_id",b.run_id},{"testcase",b.testcase},{"seed",b.seed},
        {"backend",b.backend},{"version",b.version},{"profile",b.profile},{"tool",b.tool},
        {"tool_sha256",b.tool_sha256},{"argv_sha256",b.argv_sha256},{"inputs_sha256",b.inputs_sha256},
        {"raw_sha256",b.raw_sha256},{"execution",b.execution}};
}
Binding parse_binding(const Json& doc){
    exact_keys(doc,{"project","log","run_id","testcase","seed","backend","version","profile","tool",
        "tool_sha256","argv_sha256","inputs_sha256","raw_sha256","execution"});
    Binding b{member(doc,"project"),member(doc,"log"),member(doc,"run_id"),member(doc,"testcase"),
        member(doc,"seed"),member(doc,"backend"),member(doc,"version"),member(doc,"profile"),member(doc,"tool"),
        member(doc,"tool_sha256"),member(doc,"argv_sha256"),member(doc,"inputs_sha256"),
        member(doc,"raw_sha256"),member(doc,"execution")};
    validate(b);
    return b;
}
SiteSnapshot load_site(){
    SiteSnapshot result;
#ifdef __linux__
    try{
        require_initial_user_namespace();
        auto state=std::make_shared<SiteSnapshot::State>();
        state->policy=read_policy();
        require_initial_user_namespace();
        result.state_=std::move(state);
        result.unavailable_reason_.clear();
    }catch(const std::exception& e){
        result.unavailable_reason_=e.what();
        result.state_.reset();
    }
#else
    result.unavailable_reason_="trusted site authority provider unavailable on this platform";
#endif
    return result;
}
Decision authorize(const Binding& b,const SiteSnapshot& site){
    try{
        validate(b);
        if(!commercial(b.backend))return deny("backend cannot qualify for formal PASS");
        if(!observed_material(b))return deny("site authority requires successful actual observed execution material");
        if(!site.state_)return deny(site.unavailable_reason_);
        return match_policy(b,site.state_->policy);
    }catch(const std::exception&){return deny("malformed or incomplete observed run binding");}
}
bool still_current(const SiteSnapshot& site){
#ifdef __linux__
    if(!site.state_)return false;
    try{
        require_initial_user_namespace();
        const bool current=policy_current(site.state_->policy);
        require_initial_user_namespace();
        return current;
    }catch(const std::exception&){return false;}
#else
    (void)site;
    return false;
#endif
}
Decision authorize(const Binding& b){
    // Fast deny unsupported/malformed input without touching the provider.
    try{
        validate(b);
        if(!commercial(b.backend))return deny("backend cannot qualify for formal PASS");
        if(!observed_material(b))return deny("site authority requires successful actual observed execution material");
    }catch(const std::exception&){return deny("malformed or incomplete observed run binding");}
    const auto site=load_site();
    auto result=authorize(b,site);
    if(result.approved&&!still_current(site))return deny("protected site authority changed during authorization");
    return result;
}
}
