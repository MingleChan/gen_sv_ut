#include "sim/cache_explain.hpp"
#include "sim/trust_identity.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/generator.hpp"
#include "core/generic_scenario.hpp"
#include "core/dpi_model.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <set>
#include <iterator>

namespace svut::trust {
namespace fs=std::filesystem;
using J=nlohmann::json;
using std::string;
namespace {
constexpr const char* categories[]={"rtl","header","defines","ir","template","rm","scenario","tool","parameters"};
constexpr const char* labels[]={"RTL","头文件","编译宏/选项","IR","模板","RM","场景","后端工具","参数组"};
bool hex(std::string_view s){return s.size()==64 && s.find_first_not_of("0123456789abcdef")==s.npos;}
string pathstr(const fs::path& p){const auto v=p.generic_u8string();return {v.begin(),v.end()};}
bool under(const fs::path& path,const fs::path& folder){
    const auto rel=path.lexically_relative(folder);
    return !rel.empty()&&rel!=fs::path(".")&&*rel.begin()!=fs::path("..")&&!rel.is_absolute();
}
string env(const Request& r,const char* key){
    const auto it=r.environment.find(key);
    return it==r.environment.end()?string{}:it->second;
}
string limited(const fs::path& p,size_t size){
    if(!fs::is_regular_file(p)||fs::file_size(p)>size)throw std::runtime_error("missing or oversized material");
    std::ifstream in(p,std::ios::binary);
    if(!in)throw std::runtime_error("cannot read material");
    string bytes{std::istreambuf_iterator<char>(in),{}};
    if(in.bad()||bytes.size()>size)throw std::runtime_error("material changed while reading");
    return bytes;
}
string version(J snapshot){
    snapshot.erase("version");
    return sha256(snapshot.dump());
}
}
bool bind_compile_receipt(Request& request,const J& receipt)try{
    request.originalCompileKey.clear();request.originalBinaryDigest.clear();
    if(request.explicitHarness||receipt.at("schema")!="svut.cache.decision.v1"||
       receipt.at("inspection_only")!=false)return false;
    const auto id=receipt.at("decision_id").get<string>();
    auto payload=receipt;payload.erase("decision_id");
    if(!hex(id)||sha256(payload.dump())!=id)return false;
    const auto decision=receipt.at("decision").get<string>();
    if(decision!="HIT"&&decision!="REBUILT")return false;
    const auto& current=receipt.at("current");
    const auto key=current.at("key").get<string>();
    const auto binary=receipt.at(decision=="HIT"?"current_binary_id":"published_binary_id").get<string>();
    if(current.at("schema")!="svut.cache.inputs.v1"||!current.at("complete").get<bool>()||!hex(key)||binary.empty())return false;
    request.originalCompileKey=key;request.originalBinaryDigest=sha256(binary);
    return true;
}catch(const std::exception&){
    request.originalCompileKey.clear();request.originalBinaryDigest.clear();return false;
}

Capture capture(const Request& request){
    Capture result;
    result.build={{"verified",false},{"reason","实际编译产物或缓存戳未核验"}};
    J material=J::object();
    for(auto c:categories)material[c]=J::object();
    J problems=J::array();
    const auto add_problem=[&](const string& problem){if(std::find(problems.begin(),problems.end(),J(problem))==problems.end())problems.push_back(problem);};
    J snapshot={{"schema","svut.trust.v1"},{"profile",request.profile},{"source",request.bundle.empty()?"disk":"scenario"},
                {"backend",request.explicitHarness?"external harness":"UVS"},{"project_id",""},{"parameter_id",""},
                {"parameter_name","未知"},{"project_key",""},{"backend_identity",""},{"cases",request.cases}};
    try {
        const auto root=fs::canonical(request.project), sim=root/"sim";
        snapshot["project_key"]=sha256(pathstr(root));
        auto file_digest=[&](const fs::path& p)->string{
            result.watch.insert(p);
            if(!fs::is_regular_file(p))return {};
            const auto actual=fs::canonical(p);
            result.watch.insert(actual);
            return sha256_file(actual);
        };
        J irDoc;
        std::set<fs::path> rmFiles,scenarioFiles;
        const auto findPath=[&](const string& p)->fs::path{
            if(p.empty())return {};
            std::error_code ec;
            auto out=fs::weakly_canonical(root/sv::path_from_utf8(p),ec);
            return ec?fs::path{}:out;
        };
        const auto statePath=root/".ut-state.json";
        result.watch.insert(statePath);
        string module;
        try {
            const auto bytes=limited(statePath,16*1024*1024);
            const auto state=ir::parse(bytes,"generation state");
            module=state.at("dut").at("module").get<string>();
            material["template"]["generation_state"]=sha256(bytes);
            material["parameters"]["generated"]=state.at("dut").value("params",J::array());
        }catch(...){add_problem("生成状态未采集或无效");}
        const auto irPath=root/ir::filename;
        result.watch.insert(irPath);
        // Old projects remain runnable with original E01/R03 evidence. They
        // cannot obtain U04 CURRENT without canonical IR; avoid an expensive
        // full scan for every child of legacy large replay batches.
        if(!fs::is_regular_file(irPath)){
            add_problem("IR 未采集（旧工程）");
            throw std::runtime_error("legacy project without canonical identity");
        }
        try {
            const auto bytes=limited(irPath,16*1024*1024);
            material["ir"]["document"]=sha256(bytes); // actual bytes, not declared checksum
            irDoc=ir::parse(bytes,"svut.project.json");
            ir::validate(irDoc,"svut.project.json");
            snapshot["project_id"]=irDoc.at("project_id");
            const auto setId=irDoc.at("dut").value("parameter_set_id",string{});
            snapshot["parameter_id"]=setId;
            material["parameters"]["definitions"]=irDoc.at("parameters");
            bool found=false;
            for(const auto& set:irDoc.at("parameter_sets"))if(set.at("id")==setId){
                material["parameters"]["active"]=set;
                snapshot["parameter_name"]=set.value("name",string("未命名"));
                found=true;break;
            }
            if(!found)add_problem("IR 未记录当前参数组");
            for(const auto& model:irDoc.at("models")){
                const auto p=findPath(model.value("path",string{}));if(!p.empty())rmFiles.insert(p);
            }
            if(dpi_model::enabled(irDoc)){
                const auto binding=dpi_model::identity(irDoc);
                material["rm"]["F09-reviewed-binding"]=binding;
                auto dependency=[&](const J& file){
                    const auto path=sv::path_from_utf8(file.at("path").get<string>());result.watch.insert(path);
                    const auto actual=file_digest(path);material["rm"]["F09:"+pathstr(path)]=actual;
                    if(actual.empty()||file.at("sha256")!=actual)add_problem("F09 模型库或依赖的实际字节与审阅身份不一致");
                };
                dependency(binding.at("library"));
                for(const auto& file:binding.at("dependencies"))dependency(file);
                try{dpi_model::verify_files(irDoc);}catch(...){add_problem("F09 模型库或依赖身份未核验");}
            }
            for(const auto& scenario:irDoc.at("scenarios")){
                const auto tc=scenario.value("registration",string{});
                if(std::find(request.cases.begin(),request.cases.end(),tc)==request.cases.end())continue;
                const auto p=findPath(scenario.value("path",string{}));if(!p.empty())scenarioFiles.insert(p);
                material["scenario"]["ir:"+scenario.at("id").get<string>()]=scenario;
            }
        }catch(...){add_problem("IR 未采集或无效");}
        // Match currently compiled stock rules rather than assume the file
        // the user sees is the one an arbitrary invocation executes.
        const auto makePath=sim/"Makefile";
        result.watch.insert(makePath);
        result.watch.insert(sim/"GNUmakefile");
#ifndef _WIN32
        result.watch.insert(sim/"makefile");
#endif
        material["template"]["embedded"]=builtin_template_identity();
        try{
            const auto recipe=limited(makePath,4*1024*1024);
            material["template"]["Makefile"]=sha256(recipe);
            std::istringstream lines(recipe);
            for(string line;std::getline(lines,line);){
                const auto t=sv::trim(line);
                if(t.starts_with("DEFINES")||t.starts_with("INC_DIRS")||t.starts_with("EXTRA_ARGS"))
                    material["defines"]["Makefile:"+std::to_string(material["defines"].size())]=string(t);
            }
            if(module.empty()||recipe!=builtin_makefile(module,irDoc.is_object()&&irDoc.contains("extensions")&&dpi_model::enabled(irDoc))||
               fs::symlink_status(sim/"GNUmakefile").type()!=fs::file_type::not_found
#ifndef _WIN32
               ||fs::symlink_status(sim/"makefile").type()!=fs::file_type::not_found
#endif
              )add_problem("非标准模板或构建规则未核验");
        }catch(...){add_problem("构建规则未采集");}
        for(const auto* key:{"MAKEFLAGS","GNUMAKEFLAGS","MFLAGS","MAKEFILES","SKIP_COMP","MAKEOVERRIDES","F09_DPI_LINK_FLAGS"})
            if(!env(request,key).empty())add_problem("外部构建覆盖未核验");
        for(const auto* key:{"DEFINES","INC_DIRS","EXTRA_ARGS","VERBOSITY","VERDI_HOME","LD_LIBRARY_PATH","WAVE","COV",
                            "SVUT_QUALIFICATION","SVUT_SMOKE","SVUT_STALE_REASON"})
            material["defines"]["env:"+string(key)]=env(request,key);
        // Runtime free-form arguments are not a proof of bound scenario or
        // transaction selection; the formal S13 entry supplies a reviewed
        // bundle and actual compiler argv instead.
        if(!env(request,"EXTRA_ARGS").empty())add_problem("附加运行参数未核验");
        svut::sim::Args args=request.compileArgs;
        // Exact stock template compile argv (normalized only for the
        // output logfile, which native fingerprint explicitly ignores).
        // For S13 the canonical build proof supplies actual compiler argv.
        const auto split=request.profile.find('/');
        const bool wave=split!=string::npos && request.profile.substr(split+1,1)=="1";
        const bool cov=split!=string::npos && request.profile.size()==split+4 && request.profile.back()=='1';
        if(args.empty()){
            args={"uvs","-sv","-top","tb_top","-timescale","1ns/1ps","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f"};
            std::istringstream words(env(request,"DEFINES"));
            for(string word;words>>word;){
                if(word.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_+=.,:-")!=word.npos)
                    add_problem("复杂宏展开未核验");
                args.push_back("-define");args.push_back(word);
            }
            args.insert(args.end(),{"-logfile","log/comp.log"});
            if(wave)args.insert(args.end(),{"-ddb","-usdbon"});
            if(irDoc.is_object()&&irDoc.contains("extensions")&&dpi_model::enabled(irDoc))args.push_back("svut_dpi_bridge.cpp");
            if(cov)args.insert(args.end(),{"-cov","stmt,cond,tgl,fsm,assert,group","-covdir","cov/uvs.cdb"});
        }
        material["defines"]["compile_argv"]=args;
        const auto graph=svut::sim::source_material(sim,args,request.environment);
        if(!graph.complete)add_problem("RTL/头文件编译依赖闭包未核验");
        for(const auto& [p,digest]:graph.lists) {
            material["rtl"]["filelist:"+pathstr(p)]=digest;result.watch.insert(p);
        }
        material["defines"]["filelist_defines"]=graph.defines;
        for(const auto& [p,digest]:graph.files){
            result.watch.insert(p);
            const auto ext=p.extension();
            const auto str=pathstr(p),name=pathstr(p.filename());
            if((graph.headers.contains(p)&&!under(p,root/"tb")) || ext==".vh" || (ext==".svh"&&!under(p,root/"tb")))
                material["header"][str]=digest;
            else if(rmFiles.contains(p)||name=="dut_rm.sv")material["rm"][str]=digest;
            else if(scenarioFiles.contains(p)||name=="dut_scenario.svh"||
                     (under(p,root/"tb/tests")&&std::find(request.cases.begin(),request.cases.end(),pathstr(p.stem()))!=request.cases.end()))
                material["scenario"][str]=digest;
            else if(under(p,root/"tb"))material["template"][str]=digest;
            else material["rtl"][str]=digest;
        }
        // A reviewed external IR inventory that disagrees with the actual
        // dependency closure cannot certify a new run. Track independently
        // so an unseen or changed header is still attributed correctly.
        if(irDoc.is_object()&&irDoc.contains("sources")&&irDoc.contains("ownership"))
            for(const auto& source:irDoc.at("sources")){
                const auto id=source.at("id").get<string>();
                if(irDoc.at("ownership").at(id).at("kind")!="external")continue;
                const auto p=findPath(source.at("path").get<string>());
                if(p.empty()){add_problem("IR 外部源清单未核验");continue;}
                const auto actual=file_digest(p);
                const auto kind=source.value("kind",string{});
                if(kind=="header")material["header"][pathstr(p)]=actual;
                else material["rtl"][pathstr(p)]=actual;
                if(actual.empty()||source.at("sha256")!=actual)add_problem("IR 外部源清单与实际输入不一致");
            }
        if(!request.bundle.empty()){
            const auto bundle=fs::canonical(request.bundle);
            for(const auto* name:{scenarios::source_name,scenarios::layout_name,scenarios::memh_name})
                material["scenario"][name]=file_digest(bundle/name);
            // An ordinary S13 bundle retains the frozen identity. A C03
            // application binds exact reviewed target/approval bytes to the
            // actual original runtime scenario category as well as its receipt.
            auto hasEntry=[&](const char* name){
                std::error_code e;auto st=fs::symlink_status(bundle/name,e);
                return fs::exists(st)||fs::is_symlink(st);
            };
            if(hasEntry("gap.draft.json")||hasEntry("gap.applied.json")||hasEntry("gap.code_probe.sv")){
                for(const auto* name:{"gap.draft.json","gap.applied.json"}){
                    material["scenario"][name]=file_digest(bundle/name);
                    if(material["scenario"][name]=="")add_problem("覆盖缺口审批原件未核验");
                    result.watch.insert(bundle/name);
                }
                if(hasEntry("gap.code_probe.sv")){
                    material["scenario"]["gap.code_probe.sv"]=file_digest(bundle/"gap.code_probe.sv");
                    result.watch.insert(bundle/"gap.code_probe.sv");
                }
            }
            try{
                const auto binding=scenarios::verify(root,bundle);
                material["scenario"]["bound_layout"]=binding.layout;
                if(binding.layout.value("schema_minor",0u)==1){
                    const auto program=file_digest(bundle/"scenario.program.memh");
                    material["scenario"]["scenario.program.memh"]=program;
                    if(program.empty()||binding.layout.at("program").at("program_sha256")!=program)
                        add_problem("动态场景程序与已审证据不一致");
                }
            }catch(...){add_problem("绑定场景、布局或 MEMH 未核验");}
        }
        const auto compiler=svut::sim::resolve_tool(sim,args.at(0),request.environment);
        const auto make=svut::sim::resolve_tool(sim,request.make.empty()?"make":request.make,request.environment);
        const auto cli=svut::sim::resolve_tool(sim,request.cli.empty()?"svut":request.cli,request.environment);
        auto tool=[&](const char* name,const fs::path& path) {
            if(path.empty()) {add_problem(string(name)+" 工具未找到");return string{};}
            result.watch.insert(path);result.watch.insert(fs::canonical(path));
            const auto id=svut::sim::executable_id(path);
            if(id.empty()){add_problem(string(name)+" 工具未核验");return string{};}
            // Content and resolved identity, not a guessed installed version.
            const auto digest=sha256(id);
            material["tool"][name]=digest;
            return digest;
        };
        snapshot["backend_identity"]=tool("uvs",compiler);
        tool("make",make);tool("svut",cli);
        if(!request.simulator.empty())tool("uvsim",request.simulator);
        if(request.explicitHarness)add_problem("外部场景驱动仅激励回放，非正式签核");
        if(request.observeBuild && !request.explicitHarness) {
            // Observe the actual produced executable after launch completion,
            // not an old binary before a cold compile. The caller freezes
            // this separately from the source version. Never synthesize a
            // stamp or treat a compile exit code as provenance.
            const auto binaryPath=sim/"uvsim";
            result.watch.insert(binaryPath);result.watch.insert(sim/".uvs-key");result.watch.insert(sim/".svut-cache-manifest.json");
            const auto& key=request.originalCompileKey;
            const auto binary=svut::sim::executable_id(binaryPath);
            bool artifacts=true;
            if(cov)artifacts=fs::exists(sim/"cov"/"uvs.cdb")&&fs::exists(sim/"cov"/".comp_base.cdb");
            if(wave) {
                bool db=false;
                for(const auto& e:fs::directory_iterator(sim))
                    if(e.path().extension()==".db"||e.path().extension()==".ddb"){db=true;break;}
                artifacts&=db;
            }
            if(artifacts&&hex(key)&&hex(request.originalBinaryDigest)&&!binary.empty()&&
               sha256(binary)==request.originalBinaryDigest&&fs::is_regular_file(fs::symlink_status(binaryPath))&&
               svut::sim::native_cache_material_matches(sim,key,binary,args,request.environment)) {
                result.build={{"verified",true},{"input_key",key},{"binary_identity",sha256(binary)},
                              {"binary_sha256",sha256_file(binaryPath)},{"reason",""}};
            }
        }
    }catch(...){add_problem("输入身份读取失败");}
    J digests=J::object();
    for(auto c:categories)digests[c]=sha256(material[c].dump());
    snapshot["categories"]=digests;snapshot["problems"]=problems;
    snapshot["version"]=version(snapshot);
    result.identity=std::move(snapshot);
    return result;
}

bool valid(const J& v) try{
    if(v.at("schema")!="svut.trust.v1"||!hex(v.at("version").get<string>())||
       v.at("version")!=version(v)||!hex(v.at("project_key").get<string>())||
       !v.at("problems").is_array()||!v.at("cases").is_array())return false;
    for(auto c:categories)if(!hex(v.at("categories").at(c).get<string>()))return false;
    return true;
}catch(...){return false;}
bool verified(const J& v) try{
    return valid(v)&&v.at("problems").empty()&&!v.at("project_id").get<string>().empty()&&
           !v.at("parameter_id").get<string>().empty()&&hex(v.at("backend_identity").get<string>());
}catch(...){return false;}

std::vector<string> difference(const J& original,const J& current){
    std::vector<string> result;
    if(!valid(original)){result.push_back("缺少 U04 原始版本证据");return result;}
    if(!valid(current)){result.push_back("当前输入身份未核验");return result;}
    if(original.at("project_key")!=current.at("project_key"))result.push_back("项目已切换");
    for(size_t i=0;i<std::size(categories);++i){
        const auto* c=categories[i];if(original.at("categories").at(c)!=current.at("categories").at(c))
            result.push_back(string(labels[i])+" 已变化");
    }
    if(original.at("profile")!=current.at("profile")||original.at("cases")!=current.at("cases"))
        result.push_back("运行范围或模式已变化");
    if(original.at("project_id")!=current.at("project_id"))result.push_back("IR 项目标识已变化");
    if(!verified(current))for(const auto& problem:current.at("problems"))
        if(problem.is_string() && std::find(original.at("problems").begin(),original.at("problems").end(),problem)==original.at("problems").end())
            result.push_back(problem.get<string>());
    return result;
}
J run_proof(const string& run,const J& before,const J& after,const J& build){
    const auto reasons=difference(before,after);
    J proof={{"schema","svut.trust.run.v1"},{"run_id",run},{"origin",before},{"finish_version",after.value("version",string{})},
        {"finish_reasons",reasons},{"build",build},
        {"verified",verified(before)&&verified(after)&&reasons.empty()&&build.is_object()&&build.value("verified",false)}};
    proof["proof_sha256"]=sha256(proof.dump());
    return proof;
}
bool valid_run(const J& proof,const string& run)try{
    auto material=proof;material.erase("proof_sha256");
    return proof.at("proof_sha256")==sha256(material.dump())&&proof.at("schema")=="svut.trust.run.v1"&&proof.at("run_id")==run&&valid(proof.at("origin"))&&
        hex(proof.at("finish_version").get<string>())&&proof.at("finish_reasons").is_array()&&
        proof.at("verified").is_boolean()&&(!proof.at("verified").get<bool>()||
        (verified(proof.at("origin"))&&proof.at("finish_version")==proof.at("origin").at("version")&&proof.at("finish_reasons").empty()&&
        proof.at("build").at("verified")==true&&hex(proof.at("build").at("input_key").get<string>())&&
        hex(proof.at("build").at("binary_identity").get<string>())&&hex(proof.at("build").at("binary_sha256").get<string>())));
}catch(...){return false;}
}

