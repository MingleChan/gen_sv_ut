#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <iostream>
#include <map>
int main(int argc,char** argv){
    try{
        if(argc<5)throw std::invalid_argument("base output variant-id NAME=VALUE...");
        std::map<std::string,std::string> values;
        for(int i=4;i<argc;++i){std::string a=argv[i];auto p=a.find('=');if(p==a.npos||!values.emplace(a.substr(0,p),a.substr(p+1)).second)throw std::invalid_argument("bad override");}
        auto result=svut::ir::rebuild_variant(svut::sv::path_from_utf8(argv[1]),svut::sv::path_from_utf8(argv[2]),values,argv[3]);
        std::cout<<result.dump()<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
