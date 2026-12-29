#include "core/dpi_model.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <set>
#include <stdexcept>
namespace svut::dpi_model {
namespace fs=std::filesystem;using S=std::string;using V=std::string_view;
namespace {
constexpr V extension="dpi_model",schema="svut.dpi-model.v1";
constexpr std::uintmax_t library_limit=128ull*1024*1024;
[[noreturn]] void bad(V path,V reason){throw std::invalid_argument("F09 /extensions/dpi_model"+S(path)+": "+S(reason));}
void exact(const J& j,std::initializer_list<V> keys,V path){
    if(!j.is_object()||j.size()!=keys.size())bad(path,"unexpected or missing declaration keys");
    for(auto k:keys)if(!j.contains(S(k)))bad(path,"missing declaration key "+S(k));
}
S str(const J& j,V path){if(!j.is_string())bad(path,"expected string");auto s=j.get<S>();if(s.empty()||s.find('\0')!=S::npos)bad(path,"empty/invalid string");return s;}
bool hash(V s){return s.size()==64&&s.find_first_not_of("0123456789abcdef")==V::npos;}
bool identifier(V s){return !s.empty()&&s.size()<=128&&std::all_of(s.begin(),s.end(),[](unsigned char c){return c>='a'&&c<='z'||c>='A'&&c<='Z'||c>='0'&&c<='9'||c=='_'||c=='.'||c=='-';});}
S platform(){
#ifdef _WIN32
    return "windows-x64";
#else
    return "linux-x86_64";
#endif
}
File file(const J& j,V path,bool lib,bool check_bytes){
    if(lib)exact(j,{"path","sha256","platform"},path);else exact(j,{"path","sha256"},path);
    File f{str(j.at("path"),path),str(j.at("sha256"),path)};
    if(!hash(f.sha256)||f.path.size()>4096)bad(path,"invalid file digest or path length");
    sv::check_utf8(f.path,"F09 model path");auto p=sv::path_from_utf8(f.path);
    if(!p.is_absolute()||p.lexically_normal()!=p)bad(path,"explicit canonical absolute path required");
    if(lib&&str(j.at("platform"),path)!="linux-x86_64"&&str(j.at("platform"),path)!="windows-x64")bad(path,"unsupported platform descriptor");
    if(check_bytes){
        if(lib&&j.at("platform")!=platform())bad(path,"selected model platform differs from this host");
        std::error_code ec;
        if(!fs::is_regular_file(fs::symlink_status(p,ec))||ec||fs::canonical(p,ec)!=p||ec||
            fs::file_size(p,ec)>library_limit||ec)bad(path,"missing, unsafe, linked or oversized model file");
        if(svut::sha256_file(p)!=f.sha256)bad(path,"reviewed library/dependency digest differs from file bytes");
    }
    return f;
}
const J& port(const J& doc,V name,bool use_id,V path){
    const auto& rows=doc.at("ports");auto p=std::find_if(rows.begin(),rows.end(),[&](const J& x){return x.at(use_id?"id":"name")==J(S(name));});
    if(p==rows.end())bad(path,"unknown port "+S(name));return *p;
}
const J& primary(const J& doc){
    const auto& cs=doc.at("channels");
    if(cs.size()!=1||!(cs[0].value("mode",S{})=="ordered_untagged"||cs[0].value("mode",S{})=="ordered_tagged"))
        bad("/channels","F09 requires one canonical ordered elastic channel with one accepted input / one response beat");
    const auto& p=cs[0].at("protocol");
    if(p.contains("flush")||p.contains("kill")||p.contains("kill_epoch")||p.contains("kill_seq"))
        bad("/channels","stateful F09 does not claim rollback of flush/kill; reset-only cancellation supported");
    if(doc.at("clock_domains").size()!=1||doc.at("resets").size()!=1)bad("/channels","multi-domain model state unsupported");
    const auto& e=doc.at("extensions");
    for(auto k:{"control_plane","p10_responders","multiclock","p07_multiclock","p06_id_ordered"})
        if(e.contains(k))bad("/channels","unverified concurrent protocol/model ownership: "+S(k));
    return p;
}
unsigned width(const J& p,V path){const auto& w=p.at("width");
    if((w.at("state")!="RESOLVED"&&w.at("state")!="SYMBOLIC")||!w.at("bits").is_number_unsigned())bad(path,"unresolved width");
    auto n=w.at("bits").get<std::uint64_t>();if(n<1||n>1024)bad(path,"port width must be in 1..1024 bits");return unsigned(n);
}
J fields(const J& doc,const J& input,V direction,V expected_name,bool ids,V path){
    if(!input.is_array()||input.empty()||input.size()>128)bad(path,"expected nonempty bounded list of data ports");
    const auto& expected=primary(doc).at(S(expected_name));std::set<S> allowed,seen;
    for(const auto& p:expected)allowed.insert(str(p,path));
    J out=J::array();unsigned offset=0;
    for(const auto& x:input){
        S named=ids?str(x.at("port_id"),path):str(x,path);const auto& p=port(doc,named,ids,path);
        const S pid=p.at("id").get<S>(),name=p.at("name").get<S>();unsigned w=width(p,path);
        if(p.at("direction")!=J(S(direction))||!allowed.contains(pid)||!seen.insert(pid).second)
            bad(path,"duplicate, non-data, direction-incompatible or unbound port "+name);
        if(offset>1024-w)bad(path,"aggregate packed width exceeds 1024 bits");
        if(!sv::word(name.front())||!std::all_of(name.begin(),name.end(),sv::word))bad(path,"unsupported physical port spelling");
        J row={{"port_id",pid},{"name",name},{"width",w},{"offset",offset}};
        if(ids&&row!=x)bad(path,"canonical port identity, width or offset differs");
        out.push_back(row);offset+=w;
    }
    if(seen!=allowed)bad(path,"every and only declared channel payload port must be mapped");return out;
}
unsigned total(const J& a){const auto& f=a.back();return f.at("offset").get<unsigned>()+f.at("width").get<unsigned>();}
J files(const J& c,bool verify){
    auto library=file(c.at("library"),"/library",true,verify);const auto& deps=c.at("dependencies");
    if(!deps.is_array()||deps.size()>32)bad("/dependencies","bounded dependency inventory required");
    std::set<S> paths{library.path},names{sv::utf8(sv::path_from_utf8(library.path).filename())};
    std::uintmax_t inventory=verify?fs::file_size(sv::path_from_utf8(library.path)):0;
    for(const auto& d:deps){auto f=file(d,"/dependencies",false,verify);if(verify){auto n=fs::file_size(sv::path_from_utf8(f.path));if(n>256ull*1024*1024-inventory)bad("/dependencies","model inventory exceeds 256 MiB");inventory+=n;}auto n=sv::utf8(sv::path_from_utf8(f.path).filename());
        if(!paths.insert(f.path).second||!names.insert(n).second)bad("/dependencies","duplicate path or library basename");}
    return deps;
}
void schema_check(const J& c){if(c.at("schema")!=J(S(schema))||!c.at("abi_version").is_number_unsigned()||c.at("abi_version")!=1||!identifier(str(c.at("signature"),"/signature")))bad("/schema","unsupported schema/ABI/signature");}
J normalized(const J& doc,const J& c,bool canonical,bool verify){
    if(canonical)exact(c,{"schema","abi_version","signature","library","dependencies","inputs","outputs","input_bits","output_bits","binding_sha256"},"");
    else exact(c,{"schema","abi_version","signature","library","dependencies","inputs","outputs"},"");
    schema_check(c);auto dep=files(c,verify);
    auto in=fields(doc,c.at("inputs"),"input","request_payload",canonical,"/inputs");
    auto out=fields(doc,c.at("outputs"),"output","response_payload",canonical,"/outputs");
    J next={{"schema",schema},{"abi_version",1u},{"signature",c.at("signature")},{"library",c.at("library")},
        {"dependencies",dep},{"inputs",in},{"outputs",out},{"input_bits",total(in)},{"output_bits",total(out)}};
    // Full normalized path and exact ordering are part of model identity.
    next["binding_sha256"]=svut::sha256(next.dump());
    if(canonical&&next!=c)bad("/binding_sha256","canonical model binding differs from declaration");return next;
}
std::vector<Field> unpack(const J& a){std::vector<Field> out;for(const auto& f:a)out.push_back({f.at("port_id").get<S>(),f.at("name").get<S>(),f.at("width").get<unsigned>(),f.at("offset").get<unsigned>()});return out;}
S cpp(V s){S out="\"";for(unsigned char c:s){if(c=='\\'||c=='\"'){out+='\\';out+=char(c);}else if(c<32||c>=127){char buf[5];std::snprintf(buf,sizeof(buf),"\\%03o",c);out+=buf;}else out+=char(c);}return out+'\"';}
}
bool enabled(const J& d){return d.at("extensions").contains(S(extension));}
J declaration(const J& d,const J& c){return normalized(d,c,false,true);}
J identity(const J& d){return enabled(d)?d.at("extensions").at(S(extension)):J();}
void validate(const J& d,V source){(void)source;if(enabled(d))(void)normalized(d,identity(d),true,false);}
void verify_files(const J& d){if(enabled(d))(void)files(identity(d),true);}
std::vector<fs::path> dependency_paths(const J& d){std::vector<fs::path> out;if(enabled(d)){auto c=identity(d);out.push_back(sv::path_from_utf8(c.at("library").at("path").get<S>()));for(const auto& x:c.at("dependencies"))out.push_back(sv::path_from_utf8(x.at("path").get<S>()));}return out;}
void bind(DutInfo& dut,const J& d){if(!enabled(d))return;auto c=normalized(d,identity(d),true,true);auto m=std::make_shared<Model>();
    m->signature=c.at("signature").get<S>();m->platform=c.at("library").at("platform").get<S>();m->binding_sha256=c.at("binding_sha256").get<S>();
    m->library=file(c.at("library"),"/library",true,false);for(const auto& x:c.at("dependencies"))m->dependencies.push_back(file(x,"/dependencies",false,false));
    m->inputs=unpack(c.at("inputs"));m->outputs=unpack(c.at("outputs"));m->input_bits=c.at("input_bits").get<unsigned>();m->output_bits=c.at("output_bits").get<unsigned>();
    for(const auto* group:{&m->inputs,&m->outputs})for(const auto& field:*group){auto p=std::find_if(dut.ports.begin(),dut.ports.end(),[&](const auto& x){return x.name==field.name;});
        if(p==dut.ports.end()||p->has_unpacked()||p->is_custom_type()||auxiliary(dut,*p)||control(dut,*p))bad("/ports","unsupported nonpacked/auxiliary physical model port "+field.name);}
    dut.dpi_model=std::move(m);
}
bool protected_path(const J& d,V p){return enabled(d)&&(p=="sim/svut_dpi_bridge.cpp"||p=="sim/svut_dpi_model_abi.h"||p=="sim/svut_dpi_sha256.h"||p=="sim/Makefile"||p=="tb/env/dut_rm.sv"||p=="tb/env/dut_env.sv"||p=="tb/tests/tc_sanity.sv");}
void context(Context& c,const DutInfo& d){if(!d.dpi_model)return;const auto& m=*d.dpi_model;c["F09_ENABLED"]="1";
    c["F09_C_SIGNATURE"]=cpp(m.signature);c["F09_C_PLATFORM"]=cpp(m.platform);c["F09_C_BINDING"]=cpp(m.binding_sha256);
    c["F09_C_LIBRARY"]=cpp(m.library.path);c["F09_C_LIBRARY_SHA"]=cpp(m.library.sha256);
    S deps;for(const auto& f:m.dependencies)deps+="    {"+cpp(f.path)+", "+cpp(f.sha256)+"},\n";
    c["F09_C_DEPENDENCIES"]=deps;c["F09_INPUT_BITS"]=std::to_string(m.input_bits);c["F09_OUTPUT_BITS"]=std::to_string(m.output_bits);
    S pack,unpack;for(const auto& p:m.inputs)pack+="        packed_in["+std::to_string(p.offset)+" +: "+std::to_string(p.width)+"] = in_txn."+p.name+";\n";
    for(const auto& p:m.outputs)unpack+="        exp_txn."+p.name+" = packed_out["+std::to_string(p.offset)+" +: "+std::to_string(p.width)+"];\n        exp_txn.check_"+p.name+" = 1'b1;\n";
    c["F09_PACK_INPUT"]=pack;c["F09_UNPACK_OUTPUT"]=unpack;
}
}
