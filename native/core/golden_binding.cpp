#include "core/golden_binding.hpp"
#include "core/generic_scenario.hpp"
#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <stdexcept>
namespace svut::golden {
namespace {
using J=nlohmann::json;using V=std::string_view;using std::string;
bool token(V text,V tag){
    auto p=text.find(tag);
    while(p!=V::npos){
        auto end=p+tag.size();
        if((!p||!sv::id_char(text[p-1]))&&(end==text.size()||!sv::id_char(text[end])))return true;
        p=text.find(tag,p+1);
    }return false;
}
bool signed_decl(V d){
    if(token(d,"unsigned"))return false;if(token(d,"signed"))return true;
    return token(d,"byte")||token(d,"shortint")||token(d,"int")||token(d,"integer")||token(d,"longint");
}
bool packed_output(V decl,V name){
    // The supported F08 transport is one lossless packed bit vector per
    // declared field. Unpacked/custom data cannot be silently flattened.
    auto end=decl.rfind(name);
    if(end==V::npos||!token(decl,name))return false;
    auto tail=sv::trim(decl.substr(end+name.size()));
    if(!tail.empty())return false;
    return token(decl,"logic")||token(decl,"wire")||token(decl,"reg")||token(decl,"bit")||
        token(decl,"byte")||token(decl,"shortint")||token(decl,"int")||token(decl,"integer")||token(decl,"longint");
}
}
nlohmann::json binding(const std::filesystem::path& project,const std::filesystem::path& sceneBundle){
    const auto scene=scenarios::verify(project,sceneBundle);
    if(scene.layout.value("schema_minor",99u)!=0)
        throw std::invalid_argument("Dynamic event plans require their own verified execution binding; static F07/F08/F11 golden mapping refused");
    const auto doc=ir::load(project);const auto& layout=scene.layout;
    auto active=doc.at("dut").at("parameter_set_id");J parameter;
    for(const auto& set:doc.at("parameter_sets"))if(set.at("id")==active){
        if(!parameter.is_null())throw std::invalid_argument("duplicate active parameter group");parameter=set;
    }
    if(parameter.is_null())throw std::invalid_argument("missing active parameter group");
    J ports=J::array();
    for(const auto& p:doc.at("ports")){
        if(p.at("direction")!="output")continue;
        const auto w=p.at("width").at("bits");const auto name=p.at("name").get<string>(),decl=p.at("declaration").get<string>();
        if(!w.is_number_unsigned()||w.get<unsigned>()==0||w.get<unsigned>()>1024||!packed_output(decl,name))continue;
        ports.push_back({{"field",name},{"port_id",p.at("id")},{"width",w},{"signed",signed_decl(decl)}});
    }
    if(ports.empty())throw std::invalid_argument("F08 requires at least one supported packed canonical output");
    return J{{"schema","svut.golden.v1"},{"project_id",layout.at("project_id")},{"parameter_set_id",active},
        {"parameter_version",sha256(parameter.dump())},{"compile_identity",layout.at("compile_identity")},
        {"ir_sha256",layout.at("ir_sha256")},{"scene_layout_sha256",layout.at("layout_sha256")},
        {"scene_memh_sha256",layout.at("memh_sha256")},{"scenario_seed",layout.at("seed")},{"ports",ports}};
}
}
