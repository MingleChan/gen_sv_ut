#include "core/project_ir_sources.hpp"
#include "core/filelist.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <fstream>
#include <set>
#include <sstream>
#include <algorithm>
#include <charconv>
namespace svut::ir {
namespace fs=std::filesystem;
using std::string;
using V=std::string_view;
namespace {
[[noreturn]] void bad(const fs::path& path,V why){throw std::runtime_error(sv::utf8(path)+": "+string(why));}
void fingerprint(Inputs& x,const fs::path& p){
    if(!fs::is_regular_file(p))bad(p,"expected regular file");
    auto digest=sha256_file(p);auto [it,inserted]=x.fingerprints.emplace(p,digest);
    if(!inserted&&it->second!=digest)bad(p,"source changed while expanding");
    if(x.fingerprints.size()>10000)bad(p,"source count limit exceeded");
}
struct Importer {
    Inputs x;fs::path base;std::set<fs::path> active;std::size_t lines=0;
    fs::path target(const fs::path& file){
        const auto original=fs::absolute(file);
        const auto actual=fs::weakly_canonical(original);
        if(original!=actual)x.links.emplace(original,actual);
        return actual;
    }
    fs::path resolve(const fs::path& dir,V value){
        if(value.empty()||value.find('$')!=V::npos||value.find('\0')!=V::npos)
            bad(dir,"unsupported empty or environment-dependent filelist path");
        return target(dir/sv::path_from_utf8(string(value)));
    }
    void source(const fs::path& p,const InputOrigin& origin={}){
        if(origin.line)x.origins.emplace(p,origin);
        fingerprint(x,p);
        if(std::find(x.sources.begin(),x.sources.end(),p)!=x.sources.end())bad(p,"duplicate RTL source in filelist");
        x.sources.push_back(p);
    }
    void inc(const fs::path& p){
        if(!fs::is_directory(p))bad(p,"include directory missing");
        x.options.include_dirs.push_back(p);
    }
    void list(const fs::path& p,bool local,const InputOrigin& origin={}){
        if(origin.line)x.origins.emplace(p,origin);
        fingerprint(x,p);
        if(active.size()>=32||!active.insert(p).second)bad(p,"filelist recursion cycle");
        x.lists.push_back(p);auto dir=local?p.parent_path():base;
        std::ifstream file(p);string line;std::size_t n=0;
        while(std::getline(file,line)){
            ++n;try{
                if(++lines>50000||line.size()>8192)bad(p,"filelist size limit");
                if(line.find("\"\"")!=string::npos)bad(p,"empty quoted argument");
                const auto words=svut::filelist_line(line);
                for(size_t i=0;i<words.size();++i){
                    auto tok=words[i];
                    auto value=[&](){if(++i==words.size()||words[i].starts_with('-')||words[i].starts_with('+'))bad(p,"missing operand "+tok);return words[i];};
                    auto plus=[&](auto f){size_t start=8;do{auto end=tok.find('+',start);f(tok.substr(start,end-start));if(end==string::npos)break;start=end+1;}while(true);};
                    if(tok=="-f"||tok=="-F"||tok=="-filelist")list(resolve(dir,value()),tok=="-F",{p,n});
                    else if(tok.starts_with("+incdir+"))plus([&](const string& path){inc(resolve(dir,path));});
                    else if(tok.starts_with("+define+"))plus([&](const string& def){x.options.defines.push_back(def);});
                    else if(tok=="-I"||tok=="-incdir")inc(resolve(dir,value()));
                    else if(tok.starts_with("-I"))inc(resolve(dir,tok.substr(2)));
                    else if(tok=="-D"||tok=="-define")x.options.defines.push_back(value());
                    else if(tok.starts_with("-D"))x.options.defines.push_back(tok.substr(2));
                    else if(tok.starts_with('-')||tok.starts_with('+'))bad(p,"unsupported option "+tok);
                    else source(resolve(dir,tok),{p,n});
                }
            }catch(const std::exception& e){
                // Preserve each filelist reference as an actual file:line
                // location (including nested references), not file: line.
                throw std::runtime_error(sv::utf8(p)+":"+std::to_string(n)+": "+e.what());
            }
        }
        if(file.bad()||!file.eof())bad(p,"filelist read failed");
        active.erase(p);
    }
};
}
Inputs discover(const fs::path& root,const ParseOptions& options,const fs::path& invocation_base,bool require_explicit_top){
    Importer imp;
    auto input=imp.target(root);
    imp.base=invocation_base.empty()?input.parent_path():fs::weakly_canonical(fs::absolute(invocation_base));
    imp.x.options=options;
    imp.x.options.include_dirs.clear();
    for(auto& path:options.include_dirs)imp.inc(imp.target(path));
    if(input.extension()==".f")imp.list(input,invocation_base.empty());else imp.source(input);
    if(imp.x.sources.empty())bad(input,"no HDL source");
    if(require_explicit_top&&imp.x.sources.size()>1&&options.top_module.empty())bad(input,"multi-source generation requires an explicit -m TOP");
    // Actual preprocessor dependency observation, including implicit nested
    // headers beside the RTL source. No directory-wide guessing.
    imp.x.options.strict_includes=true;
    imp.x.options.dependency=[&](const fs::path& file){
        auto path=imp.target(file);
        fingerprint(imp.x,path);
        if(std::find(imp.x.sources.begin(),imp.x.sources.end(),path)==imp.x.sources.end())
            imp.x.headers.push_back(path);
    };
    for(const auto& source:imp.x.sources)(void)preprocess(source,imp.x.options);
    imp.x.options.dependency={};
    std::sort(imp.x.headers.begin(),imp.x.headers.end());imp.x.headers.erase(std::unique(imp.x.headers.begin(),imp.x.headers.end()),imp.x.headers.end());
    imp.x.verify();return std::move(imp.x);
}
void Inputs::verify()const{
    for(const auto& [entry,target]:links)
        if(fs::weakly_canonical(entry)!=target)bad(entry,"input target changed after preview");
    for(const auto& [path,digest]:fingerprints)if(!fs::is_regular_file(path)||sha256_file(path)!=digest)bad(path,"input changed after preview");
}
DutInfo elaborate(const Inputs& inputs,const string& edge,const std::map<string,string>& overrides){
    std::optional<DutInfo> top;
    auto options=inputs.options;
    options.strict_includes=true;
    options.dependency=[&](const fs::path& file){
        auto path=fs::weakly_canonical(fs::absolute(file));
        const auto it=inputs.fingerprints.find(path);
        if(it==inputs.fingerprints.end()||sha256_file(path)!=it->second)
            bad(path,"unreviewed dependency or fingerprint drift; regenerate source declaration");
    };
    for(const auto& file:inputs.sources){
        std::optional<DutInfo> parsed;
        try{parsed=parse_file(file,options);}
        catch(const ParseError& e){if(inputs.options.top_module.empty()||!V(e.what()).starts_with("Module '"+inputs.options.top_module+"' not found"))throw;continue;}
        if(top)bad(file,"top module defined in multiple files");
        top=std::move(parsed);
    }
    if(!top)throw std::runtime_error("Top module not found in ordered RTL list");
    if(edge!="posedge"&&edge!="negedge")throw std::runtime_error("Sampling edge must be posedge or negedge");
    top->clk_edge=edge;top->source_files=inputs.sources;
    if(!inputs.options.clk_override.empty()&&!top->has_clk_port)bad(top->dut_file,"explicit clock is not an input");
    if(!inputs.options.rst_override.empty()&&!top->has_rst_port)bad(top->dut_file,"explicit reset is not an input");
    for(const auto& [name,value]:overrides){
        const auto p=std::find_if(top->params.begin(),top->params.end(),[&](const auto& it){return it.name==name;});
        if(p==top->params.end()||p->is_local())bad(top->dut_file,"invalid elaboration parameter "+name);
        long long number=0;const auto n=std::from_chars(value.data(),value.data()+value.size(),number);
        if(n.ec!=std::errc()||n.ptr!=value.data()+value.size())bad(top->dut_file,"only decimal integer parameter overrides supported");
        p->default_val=value;
    }
    inputs.verify();return std::move(*top);
}
}
