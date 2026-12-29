// Compile the actual production embedded template include and assembler.
// Independently compare every resulting byte to the canonical native tree.
#include "core/embedded_templates.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace fs=std::filesystem;
namespace {
std::string read(const fs::path& file) {
    std::ifstream input(file,std::ios::binary);
    if(!input)throw std::runtime_error("cannot read template file");
    std::string raw(std::istreambuf_iterator<char>{input},{});
    if(input.bad())throw std::runtime_error("template file read error");
    std::string normalized;normalized.reserve(raw.size());
    for(std::size_t i=0;i<raw.size();++i){
        if(raw[i]!='\r')normalized.push_back(raw[i]);
        else {
            normalized.push_back('\n');
            if(i+1<raw.size()&&raw[i+1]=='\n')++i;
        }
    }
    return normalized;
}
std::string utf8(const fs::path& path) {
    const auto name=path.generic_u8string();
    return {name.begin(),name.end()};
}
}
int main(int argc,char** argv)try{
    if(argc!=2)throw std::runtime_error("usage: embedded_template_bytes NATIVE_TEMPLATES");
    std::u8string encoded;
    for(unsigned char c:std::string_view(argv[1]))encoded.push_back(static_cast<char8_t>(c));
    const fs::path root(encoded);
    std::map<std::string,std::string> expected;
    for(const auto& item:fs::recursive_directory_iterator(root))
        if(item.is_regular_file()&&item.path().extension()==".tpl"){
            const auto name=utf8(item.path().lexically_relative(root).replace_extension());
            if(!expected.emplace(name,read(item.path())).second)throw std::runtime_error("duplicate source template");
        }
    if(expected.empty())throw std::runtime_error("empty source templates");
    std::size_t bytes=0,count=0;
    auto wanted=expected.cbegin();
    for(const auto& embedded:svut::embedded_templates::sources()){
        if(wanted==expected.cend()||embedded.name!=wanted->first)
            throw std::runtime_error("embedded template identity/order mismatch");
        if(embedded.text!=wanted->second)throw std::runtime_error("embedded bytes differ: "+wanted->first);
        bytes+=embedded.text.size();++count;++wanted;
    }
    if(wanted!=expected.cend())throw std::runtime_error("missing embedded template");
    std::cout<<count<<" exact compiled template bodies, "<<bytes<<" bytes\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
