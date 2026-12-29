#include "sim/backend.hpp"
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <iostream>
#include <random>
namespace fs=std::filesystem;
#define CHECK(x) do{if(!(x))throw std::runtime_error("actual version observer: " #x);}while(false)
int main(){
    const auto dir=fs::temp_directory_path()/("svut-version-observer-"+std::to_string(std::random_device{}()));
    CHECK(fs::create_directory(dir));
    struct Cleanup{fs::path path;~Cleanup(){std::error_code e;fs::remove_all(path,e);}} cleanup{dir};
    auto script=[&](const char* name,const char* body){auto p=dir/name;std::ofstream f(p);f<<body;f.close();
        fs::permissions(p,fs::perms::owner_all,fs::perm_options::replace);return p;};
    using svut::backend::observe_commercial_version;
    const auto exact=script("controlled-uvs", "#!/bin/sh\n[ \"$1\" = -version ] || exit 9\nprintf 'UVS controlled fixture 1.2\\r\\nBuild exact\\r\\n'\n");
    const auto version=observe_commercial_version(exact,"uvs");
    CHECK(version&&*version=="UVS controlled fixture 1.2\nBuild exact");
    CHECK(!observe_commercial_version(exact,"unknown"));
    CHECK(!observe_commercial_version(exact.filename(),"uvs"));
    const auto open=script("controlled-open","#!/bin/sh\nprintf 'Icarus Verilog version 12.0\\n'\n");
    CHECK(!observe_commercial_version(open,"uvs"));
    const auto nonzero=script("controlled-nonzero","#!/bin/sh\necho 'UVS controlled output'\nexit 2\n");
    CHECK(!observe_commercial_version(nonzero,"uvs"));
    const auto changing=script("controlled-changing","#!/bin/sh\necho '# changed' >> \"$0\"\necho 'UVS controlled output'\n");
    CHECK(!observe_commercial_version(changing,"uvs"));
    std::cout<<"Controlled version observer mechanism only, not commercial qualification: PASS\n";
}
