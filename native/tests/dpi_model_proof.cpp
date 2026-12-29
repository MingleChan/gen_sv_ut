// Negative proof based on an actual generated-model positive raw transcript.
// Only the deliberate negative manipulations synthesize altered log bytes.
#include "sim/judge.hpp"
#include "core/project_ir.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
using J=nlohmann::json;
#define REQUIRE(x) do{if(!(x)){std::cerr<<"F09 bound proof line "<<__LINE__<<": "<<#x<<'\n';return 1;}}while(false)
int main(int argc,char**argv){
    REQUIRE(argc==2);std::ifstream f(argv[1]);J fixture;f>>fixture;auto project=std::filesystem::path(fixture.at("project").get<std::string>());
    auto read=[](const std::string& p){std::ifstream in(p,std::ios::binary);return std::string((std::istreambuf_iterator<char>(in)),{});};
    const auto raw=read(fixture.at("raw").get<std::string>());REQUIRE(!raw.empty());auto make=[&](const std::string& task){svut::judge::Context c;c.qualification="LIMITED";c.expected_event_run="f09run";c.expected_event_task=task;svut::judge::bind_project(c,project);return c;};
    auto actual=[&](const std::string& bytes,const std::string& task="f09_normal"){std::istringstream in(bytes);return svut::judge::evaluate(svut::audit::read(in),make(task));};
    auto ok=actual(raw);REQUIRE(ok.audit=="COMPLETE"&&!ok.formal_pass());
    const std::string tag="[SVUT_DPI_V1] ";
    auto mutate=[&](int mode){std::istringstream input(raw);std::string line,out;bool done=false;while(std::getline(input,line)){
        if(line.starts_with(tag)){
            auto row=J::parse(line.substr(tag.size()));
            if(mode==0)continue;
            if(mode==1&&row.at("op")=="STEP"&&!done){done=true;continue;}
            if(mode==2)row["binding_sha256"]=std::string(64,'0');
            if(mode==3)row["run_id"]="wrong_run";
            if(mode==4&&row.at("op")=="END")continue;
            if(mode==5&&row.at("op")=="STEP"&&!done){row["input_seq"]="18446744073709551615";done=true;}
            line=tag+row.dump();
        }out+=line+'\n';}return out;};
    for(int mode=0;mode<=5;++mode){auto negative=actual(mutate(mode));REQUIRE(negative.audit!="COMPLETE"&&!negative.formal_pass());}
    auto missing=actual(read(fixture.at("tool_error_raw").get<std::string>()),"f09_missing");
    REQUIRE(missing.context.execution==svut::judge::Execution::ToolError&&missing.status()=="ERROR"&&!missing.formal_pass());
    std::cout<<"F09 bound actual positive, missing/altered/lost identity receipts and real module loader tool ERROR verified\n";return 0;
}
