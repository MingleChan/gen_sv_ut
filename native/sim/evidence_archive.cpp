#include "sim/evidence_archive.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <random>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
namespace svut::evidence_bundle {
namespace fs=std::filesystem;using std::string;using V=std::string_view;
namespace {
[[noreturn]] void bad(const char* msg){throw std::runtime_error(msg);}
string lower(V x){string out(x);for(char& c:out)if(c>='A'&&c<='Z')c+='a'-'A';return out;}
bool device(V x){
    auto q=lower(x.substr(0,x.find('.')));
    return q=="con"||q=="prn"||q=="aux"||q=="nul"||
        (q.size()==4&&(q.starts_with("com")||q.starts_with("lpt"))&&q[3]>='1'&&q[3]<='9');
}
bool linklike(const fs::path& p){
    if(fs::is_symlink(fs::symlink_status(p)))return true;
#ifdef _WIN32
    auto flags=GetFileAttributesW(p.c_str());return flags!=INVALID_FILE_ATTRIBUTES&&(flags&FILE_ATTRIBUTE_REPARSE_POINT);
#else
    return false;
#endif
}
void little(std::ostream& out,std::uint32_t x,unsigned n){
    for(unsigned i=0;i<n;++i)out.put(char((x>>(8*i))&255));
}
std::uint32_t crc(V bytes){
    static const auto table=[](){std::array<std::uint32_t,256> a{};for(unsigned i=0;i<256;++i){auto x=i;for(int k=0;k<8;++k)x=(x>>1)^(0xedb88320U&-(x&1));a[i]=x;}return a;}();
    std::uint32_t x=~0U;for(unsigned char c:bytes)x=table[(x^c)&255]^(x>>8);return ~x;
}
struct Entry {V name,bytes;std::uint32_t crc,offset;};
}
bool safe_name(V path){
    if(path.empty()||path.size()>1024||path.front()=='/'||path.back()=='/'||
        path.find_first_of("\\:<>|?*\"")!=V::npos||
        std::any_of(path.begin(),path.end(),[](unsigned char c){return c<32||c>=127;}))return false;
    try{sv::check_utf8(path,"archive name");}catch(...){return false;}
    while(!path.empty()){
        auto n=path.find('/');auto part=path.substr(0,n);
        if(part.empty()||part=="."||part==".."||part.size()>240||part.back()=='.'||part.back()==' '||part.front()==' '||device(part))return false;
        if(n==V::npos)break;path.remove_prefix(n+1);
    }return true;
}
bool path_linklike(const fs::path& p){return linklike(p);}
PathState beneath_status(const fs::path& root,V name)try{
    if(!safe_name(name)||!fs::is_directory(fs::symlink_status(root))||linklike(root))return PathState::Unsafe;
    auto base=fs::canonical(root);auto p=base;
    auto relative=sv::path_from_utf8(string(name));auto it=relative.begin();
    while(it!=relative.end()){
        p/=*it++;auto state=fs::symlink_status(p);
        if(linklike(p))return PathState::Unsafe;
        if(state.type()==fs::file_type::not_found)return PathState::Missing;
        if(it!=relative.end()&&!fs::is_directory(state))return PathState::Unsafe;
        if(it==relative.end()&&!fs::is_regular_file(state))return PathState::Unsafe;
    }
    return fs::canonical(p)==p?PathState::Regular:PathState::Unsafe;
}catch(...){return PathState::Unsafe;}
fs::path regular_beneath(const fs::path& root,V name){
    if(beneath_status(root,name)!=PathState::Regular)bad("missing or unsafe evidence file");
    return fs::canonical(root)/sv::path_from_utf8(string(name));
}
string bounded_read(const fs::path& p,std::size_t max){
    if(!fs::is_regular_file(fs::symlink_status(p))||linklike(p)||fs::file_size(p)>max)bad("missing/oversized/nonregular input");
    auto n=fs::file_size(p);std::ifstream in(p,std::ios::binary);if(!in)bad("unreadable input");
    string s(std::size_t(n),'\0');if(n&&!in.read(s.data(),std::streamsize(n)))bad("short read");
    if(in.peek()!=std::char_traits<char>::eof()||in.bad()||fs::file_size(p)!=n||linklike(p))bad("input changed while reading");
    return s;
}
void write_zip(const fs::path& output,const Images& images){
    if(images.empty()||images.size()>entry_limit)bad("archive entry limit");
    auto dest=fs::absolute(output).lexically_normal();auto parent=dest.parent_path();
    if(!fs::is_directory(fs::symlink_status(parent))||fs::canonical(parent)!=parent||linklike(parent)||
       fs::symlink_status(dest).type()!=fs::file_type::not_found)bad("new output in safe existing directory required");
    std::set<string> names;std::uint64_t total=0;
    for(const auto& [n,s]:images){
        if(!safe_name(n)||!names.insert(lower(n)).second||s.size()>archive_limit-total)bad("archive names or byte limit");
        total+=s.size();
    }
    for(const auto& n:names)for(auto at=n.find('/');at!=string::npos;at=n.find('/',at+1))
        if(names.contains(n.substr(0,at)))bad("archive file/directory collision");
    fs::path stage;std::random_device rand;
    for(int i=0;i<16;++i){auto p=parent/(".svut-evidence-stage-"+std::to_string(rand())+"-"+std::to_string(rand()));
        if(fs::create_directory(p)){stage=std::move(p);break;}}
    if(stage.empty())bad("cannot reserve evidence stage");
#ifndef _WIN32
    fs::permissions(stage,fs::perms::owner_all,fs::perm_options::replace);
#endif
    auto archive=stage/"bundle.zip";
    try{
        std::ofstream out(archive,std::ios::binary|std::ios::trunc);if(!out)bad("cannot stage archive");
        constexpr std::uint32_t utf8=0x800,date=33; // 1980-01-01, zero time
        std::vector<Entry> entries;
        for(const auto& [n,s]:images){
            auto offset=out.tellp();if(offset<0||std::uint64_t(offset)>UINT32_MAX)bad("ZIP32 limit");
            auto c=crc(s);entries.push_back({n,s,c,std::uint32_t(offset)});
            little(out,0x04034b50,4);little(out,20,2);little(out,utf8,2);little(out,0,2);little(out,0,2);little(out,date,2);
            little(out,c,4);little(out,std::uint32_t(s.size()),4);little(out,std::uint32_t(s.size()),4);little(out,std::uint32_t(n.size()),2);little(out,0,2);
            out.write(n.data(),std::streamsize(n.size()));out.write(s.data(),std::streamsize(s.size()));if(!out)bad("archive write failed");
        }
        auto start=out.tellp();if(start<0)bad("archive directory offset");
        for(const auto& e:entries){
            little(out,0x02014b50,4);little(out,20,2);little(out,20,2);little(out,utf8,2);little(out,0,2);little(out,0,2);little(out,date,2);
            little(out,e.crc,4);little(out,std::uint32_t(e.bytes.size()),4);little(out,std::uint32_t(e.bytes.size()),4);little(out,std::uint32_t(e.name.size()),2);
            for(int i=0;i<4;++i)little(out,0,2);little(out,0,4);little(out,e.offset,4);out.write(e.name.data(),std::streamsize(e.name.size()));
        }
        auto end=out.tellp();if(end<start)bad("archive directory size");
        little(out,0x06054b50,4);little(out,0,2);little(out,0,2);little(out,std::uint32_t(entries.size()),2);little(out,std::uint32_t(entries.size()),2);
        little(out,std::uint32_t(end-start),4);little(out,std::uint32_t(start),4);little(out,0,2);out.close();if(!out)bad("archive close failed");
#ifdef _WIN32
        if(!MoveFileW(archive.c_str(),dest.c_str()))bad("cannot publish without replacing output");
#else
        fs::permissions(archive,fs::perms::owner_read|fs::perms::owner_write,fs::perm_options::replace);
        fs::create_hard_link(archive,dest);fs::remove(archive);
#endif
        fs::remove(stage);
    }catch(...){std::error_code ec;fs::remove(archive,ec);fs::remove(stage,ec);throw;}
}
}
