#include "core/parser.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include "core/workbench.hpp"
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
namespace fs=std::filesystem;
using J=svut::ir::Json;
using std::string;
void require(bool value,const string& why){if(!value)throw std::runtime_error(why);}
struct Temp {
    fs::path root=fs::temp_directory_path()/svut::sv::path_from_utf8("svut E06 中文-"+std::to_string(std::random_device{}()));
    Temp(){require(fs::create_directory(root),"temporary project exists");}
    ~Temp(){std::error_code ec;fs::remove_all(root,ec);}
};
using Snapshot=std::map<fs::path,std::pair<string,fs::file_time_type>>;
string read(const fs::path& p){std::ifstream i(p,std::ios::binary);require(bool(i),"read source");return {std::istreambuf_iterator<char>(i),{}};}
Snapshot snapshot(const fs::path& root){
    Snapshot x;
    for(const auto& entry:fs::recursive_directory_iterator(root))if(entry.is_regular_file())
        x[entry.path().lexically_relative(root)]={read(entry.path()),entry.last_write_time()};
    return x;
}
}
int main(int argc,char** argv){
    try{
        if(argc!=2)throw std::runtime_error("expected example DUT path");
        Temp temp;
        auto project=temp.root/"project";
        auto dut=svut::parse_file(svut::sv::path_from_utf8(argv[1]));
        svut::ProjectTree fresh(project);
        svut::plan_generation(fresh,dut,"E06 rollback test",{},false);fresh.commit();
        const auto proto=project/"tb/env/dut_protocol.sv";
        const auto original=read(proto);
        string crlf;
        for(auto ch:original){if(ch=='\n')crlf+='\r';crlf+=ch;}
        std::ofstream(proto,std::ios::binary|std::ios::trunc)<<crlf;
        svut::ProjectTree legacy(project);
        const auto preview=svut::ir::plan_migration(legacy);legacy.commit();
        const auto before=snapshot(project);
        auto editor=J::parse(svut::edit_project(project,{}).document);
        editor["gui"]["instrs"]=J::array({{{"name","ADD"},{"beats","1"},{"lat","2 4"},{"cond",""}}});
        svut::EditRequest req;req.action=svut::EditAction::patch;req.document=editor.dump();
        svut::ProjectTree tree(project);
        svut::plan_edit(tree,req);
        require(tree.changes().contains(svut::ir::filename),"IR not in reviewed transaction");
        require(tree.changes().contains("tb/env/dut_protocol.sv"),"SV not in reviewed transaction");
        require(snapshot(project)==before,"review wrote original files");
        bool fault=false;
        try{
            tree.commit(true,[&](auto step,const auto& key){
                if(step=="done"&&key==svut::ir::filename)throw std::runtime_error("E06 injected after replacing IR");
            });
        }catch(const std::exception& e){fault=std::string_view(e.what())=="E06 injected after replacing IR";}
        require(fault,"rollback injector not reached");
        require(snapshot(project)==before,"fault left partial migration/writeback");
        std::cout<<"Injected after actual IR replacement: whole project bytes and mtimes restored\n";
        const auto backup=tree.commit();
        require(!backup.empty(),"missing retained backup");
        require(read(backup/svut::ir::filename)==before.at(svut::ir::filename).first,"IR backup mismatch");
        require(read(backup/"tb/env/dut_protocol.sv")==crlf,"CRLF original backup mismatch");
        const auto changed=read(proto);
        for(size_t p=0;p<changed.size();++p)
            if(changed[p]=='\n')require(p&&changed[p-1]=='\r',"lost CRLF line endings");
        const auto after=svut::ir::load(project);
        require(after.at("project_id")==preview.document.at("project_id"),"identity changed");
        require(after.at("instructions").at(0).at("configuration").at("lat")=="2 4","IR timing not committed");
        std::cout<<"Committed actual IR+SV, full original backup, CRLF preserved\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
