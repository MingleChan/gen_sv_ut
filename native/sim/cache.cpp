#include "sim/sim.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <fstream>
#include <iostream>
#ifdef __linux__
#include <sys/stat.h>
#include <sys/vfs.h>
#include <time.h>
#include <unistd.h>
#endif

namespace svut::sim {
namespace {
// Only memoize an already computed digest on local Linux filesystems with
// high-resolution inode change times. A writer can restore mtime, not ctime.
// Do not certify changes in the current clock tick, or follow symlinks.
string revision(const fs::path& path, bool settled=true) {
#ifdef __linux__
    struct stat file{};
    struct statfs volume{};
    timespec now{};
    if (::lstat(path.c_str(),&file) || !S_ISREG(file.st_mode) || ::access(path.c_str(),X_OK) ||
        ::statfs(path.c_str(),&volume) || ::clock_gettime(CLOCK_REALTIME_COARSE,&now)) return {};
    switch (volume.f_type) {
        case 0xef53:     // ext
        case 0x58465342: // XFS
        case 0x9123683e: // btrfs
        case 0x01021994: // tmpfs
        case 0x794c7630: // overlayfs
            break;
        default: return {};
    }
    const auto& c=file.st_ctim;
    if (!c.tv_nsec || (settled && (c.tv_sec>now.tv_sec ||
        (c.tv_sec==now.tv_sec && c.tv_nsec>=now.tv_nsec)))) return {};
    return std::to_string(file.st_dev)+":"+std::to_string(file.st_ino)+":"+
           std::to_string(file.st_size)+":"+std::to_string(c.tv_sec)+":"+std::to_string(c.tv_nsec)+":"+
           std::to_string(file.st_mtim.tv_sec)+":"+std::to_string(file.st_mtim.tv_nsec);
#else
    (void)path;
    (void)settled;
    return {};
#endif
}

string read_stamp(const fs::path& stamp) {
    if (!fs::is_regular_file(fs::symlink_status(stamp))) return {};
    std::ifstream in(stamp,std::ios::binary);
    string saved(129,'\0');
    in.read(saved.data(),saved.size());
    if (!in.eof() || in.bad() || (in.gcount()!=64 && in.gcount()!=128)) return {};
    saved.resize(in.gcount());
    return saved;
}
} // namespace

int compile(const Args& command) {
    const fs::path stamp=".uvs-key", output="uvsim";
    const auto cwd=fs::current_path();
    const auto key=fingerprint(cwd,command);
    const auto saved=key.empty()?string{}:read_stamp(stamp);
    const auto version=saved.size()==128?revision(output):string{};
    const bool known=!version.empty() && saved.substr(64)==sha256(key+saved.substr(0,64)+version);
    const auto before=known?string{}:executable_id(output);
    if (known || (!saved.empty() && !before.empty() && saved.substr(0,64)==sha256(key+before))) {
        std::cout<<"UVS inputs unchanged, reusing uvsim\n";
        return 0;
    }
    fs::remove(stamp);
    for (size_t i=1;i+1<command.size();++i) {
        if (command[i]=="-covdir") {
            std::error_code ignored;
            const auto covdir=cwd/sv::path_from_utf8(command[i+1]);
            fs::remove_all(covdir,ignored);
            fs::remove_all(covdir.parent_path()/".comp_base.cdb",ignored);
        }
    }
    const int rc=execute(command);
    if (rc) return rc;
    const auto initial=revision(output,false);
    const auto built=executable_id(output);
    if (built.empty() || (!key.empty() && built==before))
        throw std::runtime_error("Compiler did not publish a fresh executable uvsim");
    if (!key.empty()) {
        if (fingerprint(cwd,command)!=key)
            throw std::runtime_error("Compilation inputs changed during build. Rebuild before simulation");
        const auto digest=sha256(key+built);
        const auto current=revision(output);
        std::ofstream out(stamp,std::ios::binary);
        out<<digest;
        if (!current.empty() && current==initial) out<<sha256(key+digest+current);
    }
    return 0;
}
} // namespace svut::sim
