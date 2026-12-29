#include "sim/ai_draft.hpp"
#include "sim/golden_process.hpp"
#include "core/generic_scenario.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "core/sva_rules.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#endif
namespace svut::ai_draft {
namespace {
namespace fs=std::filesystem;
using J=ir::Json;
using S=std::string;
using V=std::string_view;
using W=scenario::Word;
using Key=std::pair<S,S>;
constexpr std::size_t spec_limit=1024*1024,artifact_limit=32*1024*1024,log_limit=4*1024*1024;
[[noreturn]] void bad(V s){throw std::invalid_argument(S(s));}
S str(const J& j,const char* key){const auto& v=j.at(key);if(!v.is_string()||v.get_ref<const S&>().empty())bad(S("missing string ")+key);return v.get<S>();}
void fields(const J& j,std::initializer_list<const char*> keys,V where){
    if(!j.is_object()||j.size()!=keys.size())bad(S(where)+": unexpected or missing fields");
    for(auto k:keys)if(!j.contains(k))bad(S(where)+": missing "+k);
}
bool ident(V x){return !x.empty()&&x.size()<=128&&sv::alpha(x.front())&&std::all_of(x.begin()+1,x.end(),sv::id_char);}
bool hash_text(V x){return x.size()==64&&std::all_of(x.begin(),x.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});}
S read(const fs::path& p,std::size_t cap=artifact_limit){
    if(!fs::is_regular_file(fs::symlink_status(p))||fs::canonical(p)!=fs::absolute(p).lexically_normal()||fs::file_size(p)>cap)
        bad("missing, linked or oversized local draft input");
    std::ifstream f(p,std::ios::binary);if(!f)bad("unreadable local draft input");
    S out;char b[16384];while(f.read(b,sizeof(b))||f.gcount()){
        auto n=static_cast<std::size_t>(f.gcount());if(n>cap||out.size()>cap-n)bad("draft input exceeds bound");out.append(b,n);
    }
    if(f.bad()||!f.eof())bad("draft input read failed");return out;
}
fs::path existing(const S& s,bool dir=false){
    auto p=fs::absolute(sv::path_from_utf8(s)).lexically_normal();
    if(p!=fs::canonical(p)||(dir?!fs::is_directory(fs::symlink_status(p)):!fs::is_regular_file(fs::symlink_status(p))))
        bad("expected canonical regular local path");
    return p;
}
bool within(const fs::path& p,const fs::path& root){
    auto i=p.begin();for(auto j=root.begin();j!=root.end();++j,++i)if(i==p.end()||*i!=*j)return false;return true;
}
fs::path new_dir(const S& s,const fs::path& project){
    const auto p=fs::absolute(sv::path_from_utf8(s)).lexically_normal();
    if(p.filename().empty()||!fs::is_directory(p.parent_path())||fs::canonical(p.parent_path())!=p.parent_path()||
        within(p,project)||fs::exists(fs::symlink_status(p)))bad("new local directory outside project required; no overwrite");
    return p;
}
void mkdir_private(const fs::path& p){
#ifdef _WIN32
    if(!fs::create_directory(p))bad("draft directory already exists");
#else
    if(::mkdir(p.c_str(),0700)!=0)bad("cannot create exclusive private draft directory");
#endif
}
void write(const fs::path& p,V data){
#ifdef _WIN32
    const auto file=CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)bad("cannot create exclusive draft artifact");
    bool ok=true;std::size_t position=0;
    while(position<data.size()){
        const auto chunk=static_cast<DWORD>(std::min<std::size_t>(data.size()-position,1u<<20));DWORD written=0;
        if(!WriteFile(file,data.data()+position,chunk,&written,nullptr)||!written){ok=false;break;}
        position+=written;
    }
    const bool close_ok=CloseHandle(file)!=0;if(!ok||!close_ok)bad("draft artifact write failed");
#else
    const int file=::open(p.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    if(file<0)bad("cannot create exclusive draft artifact");
    std::size_t position=0;bool ok=true;
    while(position<data.size()){
        const auto written=::write(file,data.data()+position,data.size()-position);
        if(written<0&&errno==EINTR)continue;
        if(written<=0){ok=false;break;}position+=static_cast<std::size_t>(written);
    }
    const bool close_ok=::close(file)==0;if(!ok||!close_ok)bad("draft artifact write failed");
#endif
}
J get_json(const fs::path& p,std::size_t cap=artifact_limit){return ir::parse(read(p,cap),sv::utf8(p.filename()));}
S digest(const J& j){return sha256(j.dump());}
void stamp(J& j,const char* key){j[key]=digest(j);}
void check_digest(J j,const char* key,const S& approved={}){
    const auto d=str(j,key);j.erase(key);if(!hash_text(d)||d!=digest(j)||(!approved.empty()&&approved!=d))bad("draft fingerprint changed; review again");
}
bool token(V decl,V t){
    auto i=decl.find(t);while(i!=V::npos){auto e=i+t.size();
        if((i==0||!sv::word(decl[i-1]))&&(e==decl.size()||!sv::word(decl[e])))return true;i=decl.find(t,i+1);
    }return false;
}
bool sign_decl(V decl){
    if(token(decl,"unsigned"))return false;
    return token(decl,"signed")||token(decl,"byte")||token(decl,"shortint")||token(decl,"int")||token(decl,"integer")||token(decl,"longint");
}
struct Pin{S id,name,direction;unsigned width;bool is_signed;};
struct Context{
    fs::path project;J doc;scenarios::Binding binding;std::map<S,Pin> pins;S clk,edge,rst;J protocol;
};
Context context(const fs::path& p){
    Context c{p,ir::load(p),scenarios::binding(p),{}, {},{}, {},{}};
    if(c.doc.at("clock_domains").size()!=1||c.doc.at("resets").size()!=1||
        c.doc.at("clock_domains")[0].value("virtual",true)||c.doc.at("resets")[0].value("virtual",true))
        bad("draft requires one physical domain/reset");
    if(!c.doc.at("parameters").empty())bad("parameterized/package-dependent checker drafts not supported by isolated physical probe");
    auto& clock=c.doc.at("clock_domains")[0];c.clk=str(clock,"port_id");c.edge=str(clock,"edge");c.rst=str(c.doc.at("resets")[0],"port_id");
    if(c.edge!="posedge"&&c.edge!="negedge")bad("unresolved sample edge");
    if(c.doc.at("channels").size()!=1||!c.doc.at("channels")[0].contains("protocol"))bad("draft requires one reviewed physical ready/valid channel");
    c.protocol=c.doc.at("channels")[0].at("protocol");
    if(c.protocol.value("mode","")!="ordered_untagged")bad("draft probe presently supports untagged ready/valid channels only");
    for(const auto& p0:c.doc.at("ports")){
        const auto& w=p0.at("width").at("bits");S id=str(p0,"id"),name=str(p0,"name"),dir=str(p0,"direction");
        if(!w.is_number_unsigned()||w==0||w>scenario::max_width||!ident(name)||(dir!="input"&&dir!="output"))
            bad("draft requires resolved simple packed physical ports within S13 bounds");
        c.pins.emplace(id,Pin{id,name,dir,w.get<unsigned>(),sign_decl(str(p0,"declaration"))});
    }
    if(c.pins.size()>128||!c.pins.contains(c.clk)||!c.pins.contains(c.rst))bad("unsupported physical probe port count or controls");
    return c;
}
const Pin& pin(const Context& c,const J& id){
    if(!id.is_string())bad("stable port ID required");auto i=c.pins.find(id.get<S>());if(i==c.pins.end())bad("unknown stable port ID");return i->second;
}
const Pin& bind_operand(const Context& c,const J& b,V direction){
    fields(b,{"port_id","width","signed"},"operand/result binding");
    auto& p=pin(c,b.at("port_id"));
    if(p.direction!=direction||!b.at("width").is_number_unsigned()||b.at("width")!=p.width||!b.at("signed").is_boolean()||b.at("signed")!=p.is_signed||p.id==c.clk||p.id==c.rst)
        bad("arithmetic binding differs from physical IR direction/width/signedness");
    return p;
}
S bits(const J& j,unsigned width,bool four=false){
    if(!j.is_string())bad("exact bit string required");auto s=j.get<S>();
    if(s.size()!=width||!std::all_of(s.begin(),s.end(),[&](char x){return x=='0'||x=='1'||(four&&(x=='x'||x=='z'));}))
        bad("invalid exact bit width/value");
    return s;
}
W word(V binary){W n;for(std::size_t i=0;i<binary.size();++i)n[binary.size()-1-i]=binary[i]=='1';return n;}
S binary(const W& n,unsigned w){return n.to_string().substr(scenario::max_width-w);}
W add(W a,W b,unsigned w){W n;bool carry=false;for(unsigned i=0;i<w;++i){const unsigned x=unsigned(a[i])+unsigned(b[i])+unsigned(carry);n[i]=(x&1)!=0;carry=x>1;}return n;}
W mask(unsigned w){W n;for(unsigned i=0;i<w;++i)n[i]=true;return n;}
W minimum(unsigned w){W n;n[w-1]=true;return n;}
struct Draft{J cases,config;scenarios::Bundle bundle;};
Draft make_draft(const Context& c,const J& spec){
    fields(spec,{"schema","seed","arithmetic","rules","trajectories"},"spec");
    if(spec.at("schema")!="svut.ai.spec.v1")bad("unsupported independent spec schema");
    const auto& arithmetic=spec.at("arithmetic");
    fields(arithmetic,{"operator","operand_a","operand_b","result","fixed_inputs","divide_by_zero","overflow"},"arithmetic");
    const auto op=str(arithmetic,"operator"),seed=str(spec,"seed");
    const auto& a=bind_operand(c,arithmetic.at("operand_a"),"input");const auto& b=bind_operand(c,arithmetic.at("operand_b"),"input");const auto& y=bind_operand(c,arithmetic.at("result"),"output");
    if(a.id==b.id||y.width!=a.width)bad("distinct input fields and equal operand/result width required");
    const auto& payload=c.protocol.at("request_payload");const auto& response=c.protocol.at("response_payload");
    if(std::find(payload.begin(),payload.end(),a.id)==payload.end()||std::find(payload.begin(),payload.end(),b.id)==payload.end()||
       std::find(response.begin(),response.end(),y.id)==response.end())bad("operands/result not part of declared physical protocol payload");
    auto fixed=arithmetic.at("fixed_inputs");if(!fixed.is_object())bad("fixed_inputs must be explicit stable IDs");
    std::set<S> data,automatic{c.clk,c.rst,str(c.protocol,"request_valid")};
    for(const auto& f:c.binding.inputs){
        data.insert(f.port_id);
        if(f.port_id!=a.id&&f.port_id!=b.id&&!automatic.contains(f.port_id)&&!fixed.contains(f.port_id))
            bad("missing explicit fixed input "+f.name);
    }
    for(const auto& [id,value]:fixed.items()){
        auto& p=pin(c,id);
        if(!data.contains(id)||automatic.contains(id)||id==a.id||id==b.id||p.direction!="input")bad("fixed input ownership conflict");
        bits(value,p.width);
    }
    J cases=J::array();
    auto ready=[&](V label,W va,W vb,W vy){
        J input=fixed;input[a.id]=binary(va,a.width);input[b.id]=binary(vb,b.width);
        cases.push_back({{"label",label},{"status","READY"},{"inputs",input},{"expected",{{y.id,binary(vy,y.width)}}},
            {"expected_source","confirmed_independent_spec"}});
    };
    auto skipped=[&](V label,V why){cases.push_back({{"label",label},{"status","SKIPPED"},{"reason",why}});};
    const W zero{},one{1};const auto max=mask(a.width),mn=minimum(a.width),mx=mn^max;
    const bool div=op=="divide_signed"||op=="divide_unsigned";
    if(!div&&(!arithmetic.at("divide_by_zero").is_null()||!arithmetic.at("overflow").is_null()))bad("division policy supplied for unrelated operator");
    if(op=="add_unsigned_wrap"||op=="add_signed_wrap"){
        const bool is_signed=op=="add_signed_wrap";
        if(a.width<2||a.width!=b.width||a.is_signed!=is_signed||b.is_signed!=is_signed||y.is_signed!=is_signed)bad("addition signedness/width mismatch");
        ready("zero",zero,zero,zero);ready("carry",max,one,zero);
        ready("overflow_positive",mx,one,add(mx,one,a.width));
        ready("overflow_negative",mn,max,add(mn,max,a.width));
    }else if(op=="shift_left_zero"||op=="shift_right_logical_zero"||op=="shift_right_arithmetic"){
        if(b.is_signed||a.is_signed!=y.is_signed||(op=="shift_right_arithmetic"&&!a.is_signed))bad("shift semantics do not match physical signedness");
        auto v=mn|one;for(auto [label,n]:std::vector<std::pair<S,unsigned>>{{"shift_0",0},{"shift_W-1",a.width-1},{"shift_W",a.width},{"shift_W+1",a.width+1}}){
            W amount(n);if((amount&~mask(b.width)).any()){skipped(label,"shift amount is not representable by the reviewed input width");continue;}
            W result;
            if(op=="shift_left_zero")result=(v<<n)&max;
            else if(op=="shift_right_logical_zero")result=v>>n;
            else {result=v>>n;for(unsigned k=(n>=a.width?0:a.width-n);k<a.width;++k)result[k]=v[a.width-1];}
            ready(label,v,amount,result);
        }
    }else if(div){
        const bool is_signed=op=="divide_signed";
        if(a.width!=b.width||a.width<2||a.is_signed!=is_signed||b.is_signed!=is_signed||y.is_signed!=is_signed)bad("division signedness/width mismatch");
        const auto d0=word(bits(arithmetic.at("divide_by_zero"),y.width));
        ready("divide_by_zero",one,zero,d0);
        if(is_signed){ready("min_div_minus_one",mn,max,word(bits(arithmetic.at("overflow"),y.width)));}
        else if(!arithmetic.at("overflow").is_null())bad("unsigned division overflow policy not applicable");
        ready("zero_div_one",zero,one,zero);ready("one_div_one",one,one,one);
    }else bad("unsupported independently specified arithmetic operator");

    // No source code or model output is interpreted as a desired result.
    // Encode the exact reviewed boundary values via real S13/S05 compiler.
    const auto wait=c.protocol.at("wait_ready").get<unsigned>(),complete=c.protocol.at("wait_available").get<unsigned>();
    const auto budget=64ull+cases.size()*(4ull+wait+complete);
    if(budget>scenarios::max_cycles||wait>65535||complete>65535)bad("reviewed protocol budget exceeds scenario v1 bound");
    S scene="events=1 budget="+std::to_string(budget)+"\n";
    std::set<S> req;for(const auto& id:payload)req.insert(id.get<S>());
    for(const auto& [id,v]:fixed.items())if(!req.contains(id))scene+="set pin."+pin(c,id).name+"=0b"+v.get<S>()+"\n";
    unsigned ordinal=0;
    for(const auto& item:cases)if(item.at("status")=="READY"){
        scene+="send timeout="+std::to_string(wait);
        for(const auto& id:req)scene+=" pin."+pin(c,id).name+"=0b"+item.at("inputs").at(id).get<S>();
        scene+="\nawait complete="+std::to_string(++ordinal)+" timeout="+std::to_string(complete)+"\n";
    }

    // Preserve every existing F10 declaration exactly, even disabled; never
    // remove a user region or replace an extant stronger declaration.
    J rows=J::array();for(const auto& r:c.doc.at("assertions"))if(sva::managed(r)){
        J x={{"kind",r.at("kind")},{"enabled",r.at("enabled")}};
        if(r.contains("port_id"))x["port"]=pin(c,r.at("port_id")).name;
        for(auto k:{"value","min","max","max_cycles"})if(r.contains(k))x[k]=r.at(k);
        rows.push_back(x);
    }
    auto rules=spec.at("rules");if(!rules.is_array()||rules.empty()||rules.size()>2)bad("one or two audited draft rules required");
    std::set<S> kinds;
    for(const auto& r:rules){
        fields(r,{"kind","enabled"},"draft rule");const auto k=str(r,"kind");
        if((k!="RV_VALID_HOLD"&&k!="DATA_STABLE")||r.at("enabled")!=true||!kinds.insert(k).second)bad("unsupported, weakened or duplicate draft rule");
        auto it=std::find_if(rows.begin(),rows.end(),[&](const J& x){return x.at("kind")==k;});
        if(it!=rows.end())bad("rule already declared: explicit new non-conflicting draft required");
        rows.push_back(r);
    }
    const auto& trajectories=spec.at("trajectories");
    if(!trajectories.is_array()||trajectories.empty()||trajectories.size()>16)bad("bounded positive and negative trajectories required");
    std::set<S> ids;std::set<Key> positive,negative;
    for(const auto& t:trajectories){
        fields(t,{"id","expected","samples"},"trajectory");auto id=str(t,"id");
        if(!ident(id)||!ids.insert(id).second)bad("invalid or duplicate trajectory ID");
        auto expect=t.at("expected");if(!expect.is_array()||expect.size()!=kinds.size()*2)bad("every proposed physical rule/check needs independent expectation");
        std::set<Key> seen;for(const auto& e:expect){
            fields(e,{"kind","check","result"},"trajectory expectation");Key key{str(e,"kind"),str(e,"check")};
            auto result=str(e,"result");if(!kinds.contains(key.first)||(key.second!="request"&&key.second!="response")||
                !seen.insert(key).second||(result!="PASS"&&result!="FAIL"))bad("invalid or duplicate trajectory expectation");
            (result=="PASS"?positive:negative).insert(key);
        }
        const auto& samples=t.at("samples");
        if(!samples.is_array()||samples.empty()||samples.size()>256)bad("bounded explicit physical samples required");
        for(const auto& s:samples){fields(s,{"pins"},"trajectory sample");const auto& p=s.at("pins");
            if(!p.is_object()||p.size()!=c.pins.size()-1||p.contains(c.clk))bad("every nonclock pin must be specified exactly once per sample");
            for(const auto& [id,v]:p.items())bits(v,pin(c,id).width,true);
        }
    }
    if(positive.size()!=kinds.size()*2||negative.size()!=kinds.size()*2)bad("pure-positive or incomplete negative trajectory proposal refused");
    J config={{"schema","svut.sva.v1"},{"rules",rows}};J copy=c.doc;sva::configure(copy,config);
    return {cases,config,scenarios::compile(c.project,scene,seed)};
}

// Candidate text comes only from the production I05 staging transaction.
// Retain its exact F10 sampled state machine and app/ok wires; replace only
// concurrent property actions with observational four-state print probes.
// Do not run user HDL, DUT, arbitrary script, or model-generated code.
struct Probe{S declaration;std::vector<Key> checks;};
Probe probe(const Context& c,const S& candidate){
    // Preserve line/indentation structure; only canonicalize CRLF for
    // structural extraction. The L0 candidate retains exact original bytes.
    S normalized;normalized.reserve(candidate.size());
    for(std::size_t i=0;i<candidate.size();++i){
        if(candidate[i]=='\r'&&i+1<candidate.size()&&candidate[i+1]=='\n')continue;
        normalized+=candidate[i];
    }
    const V source=normalized;
    constexpr V mark="    // F10: IR-owned, executable SVA and independent sampled checks\n";
    const auto begin=source.find(mark);
    if(begin==V::npos)bad("candidate missing production F10 region");
    const auto end=source.find("    // USER_CODE_BEGIN: assertions",begin+mark.size());
    const auto first=source.find("    // F10_RULE ",begin+mark.size());
    if(end==V::npos||first==V::npos||first>end)bad("candidate missing production F10 checks");
    Probe p;S block(source.substr(first,end-first));p.declaration=source.substr(begin+mark.size(),first-begin-mark.size());
    std::istringstream rows(block);S label,app,ok,action;
    auto next=[&](){S t;if(!std::getline(rows,t))bad("incomplete emitted F10 property/action");return t;};
    const S edge=" @("+c.edge+" "+c.pins.at(c.clk).name+")";
    const std::regex header(R"(    // F10_RULE ([A-Za-z0-9_]+) ([A-Za-z0-9_$]+))");
    std::set<Key> seen;
    while(std::getline(rows,label)){
        if(sv::trim(label).empty())continue;
        std::smatch m;if(!std::regex_match(label,m,header))bad("unrecognized protected F10 property");
        const Key key{m[1].str(),m[2].str()};if(!seen.insert(key).second||seen.size()>256)bad("ambiguous candidate property identity");
        const auto n=std::to_string(p.checks.size()),name="f10_p"+n;
        app=next();ok=next();action=next();
        if(!app.starts_with("    wire "+name+"_app = (")||!app.ends_with(");")||
           !ok.starts_with("    wire "+name+"_ok = (")||!ok.ends_with(");")||
           action!="    a_"+name+": assert property ("+edge.substr(1)+" "+name+"_ok)"||
           next()!="        svut_f10_mark("+n+", $sampled("+name+"_app) === 1'b1);"||
           next()!="    else begin"||next()!="        svut_f10_mark("+n+", 1'b1);"||
           next()!="        svut_f10_report_once(\""+key.first+"\", \""+key.second+"\");"||next()!="    end")
            bad("protected F10 checker structure differs from audited generator");
        p.declaration+=app+"\n"+ok+"\n    always"+edge+
            " $display(\"[M03_CHECK] "+key.first+" "+key.second+" %b %b\", "+name+"_app, "+name+"_ok);\n";
        p.checks.push_back(key);
    }
    if(p.checks.empty())bad("no executed F10 component candidates");
    return p;
}
S bench(const Context& c,const Probe& p,const J& trajectory){
    S out="\x60timescale 1ns/1ps\nmodule m03_probe;\n";
    for(const auto& [id,pin]:c.pins){
        out+="logic "+S(pin.is_signed?"signed ":"")+(pin.width==1?S():("["+std::to_string(pin.width-1)+":0] "))+pin.name+";\n";
    }
    out+=p.declaration;const auto clock=c.pins.at(c.clk).name;const auto inactive=c.edge=="posedge"?"0":"1",active=c.edge=="posedge"?"1":"0";
    out+="initial begin\n "+clock+"=1'b"+inactive+";\n";
    for(const auto& row:trajectory.at("samples")){
        for(const auto& [id,v]:row.at("pins").items()){
            const auto& pin=c.pins.at(id);out+=" "+pin.name+"="+std::to_string(pin.width)+"'b"+v.get<S>()+";\n";
        }
        out+=" #5 "+clock+"=1'b"+active+"; #5 "+clock+"=1'b"+inactive+";\n";
    }
    out+=" $display(\"M03_TRACE_COMPLETE\"); $finish;\nend\nendmodule\n";return out;
}
S package_stub(const S& candidate){
    // Actual generated package's complete SVA counter/action segment,
    // isolated from virtual-interface classes unsupported by the L1 probe.
    const auto lo=candidate.find("    // Shared SVA Error Counter"),hi=candidate.find("    // 4. DPI-C",lo);
    if(lo==S::npos||hi==S::npos)bad("candidate lacks exact generated SVA package segment");
    return "package dut_pkg;\n"+candidate.substr(lo,hi-lo)+
       "class dut_scb; static function bit masked_sample(string name); return 0; endfunction endclass\nendpackage\n";
}
S staged(ProjectTree& tree,const S& path){
    auto i=tree.changes().find(path);const auto& v=i==tree.changes().end()?tree.bytes(path):i->second;
    if(!v||v->size()>artifact_limit)bad("missing or oversized reviewed generated candidate");return *v;
}
struct Cwd{
    fs::path saved=fs::current_path();
    explicit Cwd(const fs::path& p){fs::current_path(p);}
    ~Cwd(){std::error_code ec;fs::current_path(saved,ec);}
};
J tool(const S& input){
    const auto p=existing(input);
    if(fs::file_size(p)>256ull*1024*1024)bad("local selected executable too large");
    return {{"path",sv::utf8(p)},{"sha256",sha256_file(p)}};
}
J package_tree(const S& input){
    auto path=existing(input,true);
    // The explicitly selected isolated module directory is a local trusted
    // tool input, not arbitrary Python code from the spec. Hash its entire
    // bounded directory tree, including bytecode and native dependencies.
    if(!fs::is_regular_file(fs::symlink_status(path/"pyslang"/"__init__.py")))bad("selected directory lacks pyslang package");
    J files=J::array();std::uintmax_t total=0;unsigned entries=0;
    for(auto i=fs::recursive_directory_iterator(path);i!=fs::recursive_directory_iterator();++i){
        if(++entries>2048)bad("selected isolated package tree exceeds entry cap");
        const auto f=i->path();const auto status=fs::symlink_status(f);
        if(fs::canonical(f)!=f)bad("linked module/tool path is not accepted");
        if(fs::is_directory(status))continue;
        if(!fs::is_regular_file(status))bad("nonregular module/tool package entry");
        const auto size=fs::file_size(f);if(size>64ull*1024*1024||total>64ull*1024*1024-size)bad("selected isolated package exceeds byte cap");
        total+=size;
        auto relative=f.lexically_relative(path).generic_u8string();S name(relative.begin(),relative.end());
        files.push_back({{"name",name},{"size",size},{"sha256",sha256_file(f)}});
    }
    std::sort(files.begin(),files.end(),[](const J& a,const J& b){return a.at("name")<b.at("name");});
    return {{"path",sv::utf8(path)},{"files",files},{"tree_sha256",digest(files)}};
}
J tool_environment(){
    for(auto name:{"LD_PRELOAD","LD_AUDIT","DYLD_INSERT_LIBRARIES","DYLD_FORCE_FLAT_NAMESPACE"})
        if(const char* value=std::getenv(name);value&&*value)bad("ambient loader injection is not accepted by local validation");
    // Bind relevant tool-resolution/loader configuration without exposing
    // private machine paths in the review. PYTHONPATH is intentionally
    // ignored by isolated -I -S; do not bind the ignored ambient search.
    J values=J::object();
    for(auto name:{"PATH","LD_LIBRARY_PATH","DYLD_LIBRARY_PATH","DYLD_FALLBACK_LIBRARY_PATH",
                   "LIBRARY_PATH","PATHEXT","SystemRoot","WINDIR","IVERILOG_ROOT","IVERILOG_ICONFIG","IVERILOG_DUMPER"})
        if(const char* value=std::getenv(name))values[name]=sha256(value);else values[name]=nullptr;
    return {{"variables_sha256",values},{"environment_sha256",digest(values)},
            {"python_ambient_search_ignored",true},{"local_user_permissions",true},{"os_sandbox",false}};
}
J tools_from(const std::map<S,S>& v){
    return {{"iverilog",tool(v.at("--iverilog"))},{"vvp",tool(v.at("--vvp"))},
            {"python",tool(v.at("--python"))},{"pyslang",package_tree(v.at("--pyslang-dir"))},{"environment",tool_environment()}};
}
void verify_tools(const J& tools){
    if(tools.at("environment")!=tool_environment())bad("local tool PATH/loader context changed");
    for(auto n:{"python","iverilog","vvp"})if(tool(str(tools.at(n),"path"))!=tools.at(n))bad("local tool fingerprint changed");
    if(package_tree(str(tools.at("pyslang"),"path"))!=tools.at("pyslang"))bad("selected pyslang package tree fingerprint changed");
}
S execute(const J& executable,const std::vector<S>& options,const fs::path& stage,const S& log){
    auto exe=str(executable,"path");if(tool(exe)!=executable)bad("local validation tool changed");
    std::vector<S> argv{exe};argv.insert(argv.end(),options.begin(),options.end());
    auto cmd=stage/(log+".argv.json");write(cmd,J(argv).dump(2)+"\n");
    auto capture=golden::capture_process(argv,stage/log,std::chrono::seconds(45),log_limit);
    if(tool(exe)!=executable)bad("local validation tool changed during execution");
    if(capture.exit_code||capture.timeout||capture.overflow)bad("actual local syntax/trajectory validation failed; see "+log);
    return read(stage/log,log_limit);
}
J validate_candidate(const Context& c,const J& spec,const J& tools,const fs::path& stage,const S& sva,const S& pkg){
    verify_tools(tools);
    const auto p=probe(c,sva);
    const auto package=package_stub(pkg);
    write(stage/"candidate.sv",sva);write(stage/"candidate-package.sv",pkg);write(stage/"package.sv",package);
    // L0 syntax includes the exact candidate's user region without execution.
    // Only actual package action segment is extracted; no custom imports or
    // files may be reconstructed as a successful syntax result.
    constexpr V syntax=R"PY(import sys, pathlib, json, importlib
root=pathlib.Path(sys.argv[1]).resolve(strict=True)
sys.path.append(str(root))
import pyslang
from pyslang.driver import Driver
native=importlib.import_module("pyslang.pyslang")
origin=pathlib.Path(pyslang.__file__).resolve(strict=True)
extension=pathlib.Path(native.__file__).resolve(strict=True)
if origin!=root/"pyslang"/"__init__.py" or extension.parent!=root/"pyslang": raise SystemExit(6)
d=Driver();d.addStandardArgs()
if not d.parseCommandLine("slang --top dut_sva --timescale 1ns/1ps package.sv candidate.sv"): raise SystemExit(2)
if not d.processOptions() or not d.parseAllSources(): raise SystemExit(3)
c=d.createCompilation();d.reportCompilation(c,False)
if not d.reportDiagnostics(False): raise SystemExit(4)
if [x.name for x in c.getRoot().topInstances]!=["dut_sva"]: raise SystemExit(5)
print("M03_SYNTAX_COMPLETE "+json.dumps({"version":getattr(pyslang,"__version__","unknown"),"package":origin.relative_to(root).as_posix(),"extension":extension.relative_to(root).as_posix()}))
)PY";
    Cwd cwd(stage);
    const auto l0=execute(tools.at("python"),{"-I","-S","-B","-c",S(syntax),str(tools.at("pyslang"),"path")},stage,"syntax.log");
    constexpr V syntax_prefix="M03_SYNTAX_COMPLETE ";
    std::istringstream lines0(l0);S record;J importProof=nullptr;
    while(std::getline(lines0,record)){
        V line=sv::trim(record);if(!line.starts_with(syntax_prefix))continue;
        if(!importProof.is_null())bad("duplicate actual L0 receipt");
        importProof=ir::parse(line.substr(syntax_prefix.size()),"pyslang import proof");
    }
    fields(importProof,{"version","package","extension"},"actual L0 tool import");
    auto known_path=[&](const S& name){const auto& files=tools.at("pyslang").at("files");
        return std::any_of(files.begin(),files.end(),[&](const J& f){return f.at("name")==name;});};
    const auto ext=str(importProof,"extension");
    if(importProof.at("package")!="pyslang/__init__.py"||!ext.starts_with("pyslang/")||
        !(ext.ends_with(".so")||ext.ends_with(".pyd"))||!known_path(str(importProof,"package"))||!known_path(ext))
        bad("L0 package import not bound to reviewed module bytes");
    J validation={{"syntax",{{"state","PASS"},{"scope","exact_candidate_SVA_plus_generated_package_segment_L0"},
                            {"candidate_sha256",sha256(sva)},{"package_sha256",sha256(pkg)},{"actual_import",importProof},
                            {"pyslang_tree_sha256",tools.at("pyslang").at("tree_sha256")}}},
                  {"trajectories",J::array()},{"formal_signoff",false}};
    const auto checks=std::set<Key>(p.checks.begin(),p.checks.end());
    for(const auto& t:spec.at("trajectories")){
        const auto id=str(t,"id");const auto stem="trajectory-"+id;
        write(stage/(stem+".sv"),bench(c,p,t));
        execute(tools.at("iverilog"),{"-g2012","-s","m03_probe","-o",stem+".sim",stem+".sv"},stage,stem+".compile.log");
        auto raw=execute(tools.at("vvp"),{stem+".sim"},stage,stem+".log");
        struct Count{unsigned rows=0,app=0,viol=0;};std::map<Key,Count> observed;
        std::map<Key,S> expected;for(const auto& e:t.at("expected"))expected[{str(e,"kind"),str(e,"check")}]=str(e,"result");
        std::istringstream lines(raw);S line;unsigned done=0;std::regex sample(R"(\[M03_CHECK\] ([A-Za-z0-9_]+) ([A-Za-z0-9_$]+) ([01xz]) ([01xz]))");
        while(std::getline(lines,line)){
            auto v=sv::trim(line);if(v=="M03_TRACE_COMPLETE"){++done;continue;}
            if(!v.starts_with("[M03_CHECK]"))continue;
            std::smatch m;S record(v);if(!std::regex_match(record,m,sample)||done)bad("invalid actual checker sample receipt");
            Key key{m[1].str(),m[2].str()};if(!checks.contains(key))bad("unexpected actual sampled checker identity");
            auto& count=observed[key];++count.rows;
            if(m[3]=="1")++count.app;
            // Unknown applicability/predicate is not evidence of a pass.
            if(m[3]!="0"&&m[3]!="1")bad("unknown actual checker applicability");
            if(m[4]!="1")++count.viol;
        }
        J rows=J::array();
        for(const auto& key:checks){
            auto it=observed.find(key);if(it==observed.end()||it->second.rows!=t.at("samples").size()||done!=1)
                bad("missing or duplicate completed checker samples");
            const auto& count=it->second;
            auto wish=expected.find(key);
            if(wish==expected.end()){if(count.viol)bad("candidate trace violates existing unselected checker");}
            else if(!count.app||((count.viol>0)!=(wish->second=="FAIL")))bad("typed trajectory did not demonstrate requested nonvacuous positive/negative rule");
            rows.push_back({{"kind",key.first},{"check",key.second},{"samples",count.rows},{"applicable",count.app},{"violations",count.viol},
                            {"expected",wish==expected.end()?J("preserve_existing"):J(wish->second)}});
        }
        for(const auto& [key,want]:expected){(void)want;if(!checks.contains(key))bad("selected rule did not produce an actual checker");}
        validation["trajectories"].push_back({{"id",id},{"verified",true},{"checks",rows}});
    }
    verify_tools(tools);return validation;
}
fs::path stage_directory(const fs::path& session){
    for(unsigned n=0;n<128;++n){auto result=session/("local-check-"+std::to_string(n));
        if(!fs::exists(fs::symlink_status(result))){mkdir_private(result);return result;}}
    bad("bounded draft session validation attempts exhausted");
}
J receipts(const fs::path& directory){
    J files=J::array();
    for(const auto& entry:fs::directory_iterator(directory)){
        auto p=entry.path();if(!fs::is_regular_file(fs::symlink_status(p))||fs::file_size(p)>artifact_limit)
            bad("invalid local checker artifact");
        files.push_back({{"name",sv::utf8(p.filename())},{"sha256",sha256_file(p)}});
    }
    std::sort(files.begin(),files.end(),[](const J& a,const J& b){return a.at("name")<b.at("name");});
    return files;
}
J plan_value(const Context& c,const fs::path& session,const fs::path& spec_path,const S& raw,const J& spec,const Draft& d,const J& tools){
    J j={{"schema","svut.ai.draft.plan.v1"},{"state","WAIT_SPEC_CONFIRMATION"},
         {"project",sv::utf8(c.project)},{"session",sv::utf8(session)},{"spec_path",sv::utf8(spec_path)},{"spec_sha256",sha256(raw)},
         {"specification",spec},{"binding",c.binding.layout},{"boundary_cases",d.cases},{"assertions_config",d.config},
         {"scenario_layout",d.bundle.layout},{"tools",tools},{"formal_signoff",false},{"applied",false}};
    stamp(j,"plan_sha256");return j;
}
struct Current{
    Context c;J plan,spec;fs::path spec_path;Draft draft;
};
Current current(const fs::path& session){
    auto plan=get_json(session/"draft.plan.json");check_digest(plan,"plan_sha256");
    if(plan.at("session")!=sv::utf8(session))bad("draft review belongs to different canonical session; copied sessions are not authorization");
    auto project=existing(str(plan,"project"),true);auto spec_path=existing(str(plan,"spec_path"));
    if(within(session,project))bad("draft session inside project not allowed");
    auto raw=read(spec_path,spec_limit);auto spec=ir::parse(raw,"confirmed independent specification");auto c=context(project);auto d=make_draft(c,spec);
    auto tools=plan.at("tools");verify_tools(tools);
    if(plan_value(c,session,spec_path,raw,spec,d,tools)!=plan)bad("confirmed spec, project identity, or candidate bytes changed; replan");
    return {std::move(c),std::move(plan),std::move(spec),std::move(spec_path),std::move(d)};
}
J reviewed_value(Current& x,ProjectTree& tree,const ir::ManagedChecksPlan& p,const J& tools,const J& validation,
                 const fs::path& stage,const J& logs){
    J changed=J::array();for(const auto& [path,bytes]:tree.changes())changed.push_back({{"path",path},{"sha256",bytes?J(sha256(*bytes)):J(nullptr)}});
    if(changed.empty()||p.diff.empty())bad("no independently validated new I05 changes to apply");
    J j={{"schema","svut.ai.draft.review.v1"},{"state","READY_FOR_REVIEW"},{"plan_sha256",x.plan.at("plan_sha256")},
         {"boundary_cases",x.draft.cases},{"assertions_config",x.draft.config},{"scenario_layout",x.draft.bundle.layout},
         {"validation",validation},{"tools",tools},{"evidence_directory",sv::utf8(stage.filename())},{"evidence",logs},
         {"i05_review_digest",p.review_digest},{"files",p.files},{"staged_files",changed},{"diff",p.diff},
         {"formal_signoff",false},{"applied",false}};
    stamp(j,"review_sha256");return j;
}
J run_plan(const S& root,const S& spec_arg,const S& session_arg,const J& tools){
    const auto project=existing(root,true);const auto path=existing(spec_arg);const auto session=new_dir(session_arg,project);
    auto raw=read(path,spec_limit);auto spec=ir::parse(raw,"independent specification");auto c=context(project);auto d=make_draft(c,spec);
    verify_tools(tools);auto plan=plan_value(c,session,path,raw,spec,d,tools);
    // Prepare requires a second explicit action; this writes only the new
    // local review directory, without simulation or managed source changes.
    mkdir_private(session);write(session/"draft.plan.json",plan.dump(2)+"\n");return plan;
}
J prepare(const fs::path& session,const S& confirmed,const J& tools){
    auto x=current(session);
    if(!hash_text(confirmed)||x.plan.at("plan_sha256")!=confirmed)bad("exact independent specification confirmation required");
    if(fs::exists(fs::symlink_status(session/"draft.review.json")))bad("review exists; create a new session to change approved inputs");
    if(tools!=x.plan.at("tools"))bad("local validation tools differ from confirmed plan");verify_tools(tools);
    ProjectTree tree(x.c.project);
    const auto p=ir::plan_managed_checks(tree,x.draft.config.dump(2)+"\n","confirmed spec",false);
    auto stage=stage_directory(session);
    const auto v=validate_candidate(x.c,x.spec,tools,stage,staged(tree,"tb/sva/dut_sva.sv"),staged(tree,"tb/env/dut_pkg.sv"));
    const auto logs=receipts(stage);
    const auto review=reviewed_value(x,tree,p,tools,v,stage,logs);
    tree.verify();if(current(session).plan!=x.plan)bad("project or original spec changed during validation");
    write(session/"draft.review.json",review.dump(2)+"\n");return review;
}
J checked_review(const fs::path& session,const S& approved){
    if(!hash_text(approved))bad("exact reviewed candidate approval required");
    auto review=get_json(session/"draft.review.json");check_digest(review,"review_sha256",approved);
    if(review.at("state")!="READY_FOR_REVIEW"||review.at("schema")!="svut.ai.draft.review.v1"||review.at("formal_signoff")!=false)bad("invalid draft review state");
    const auto evidence=str(review,"evidence_directory");
    if(!evidence.starts_with("local-check-")||evidence.size()<=12||evidence.size()>32||!std::all_of(evidence.begin()+12,evidence.end(),[](char c){return c>='0'&&c<='9';}))
        bad("invalid original validation directory");
    auto directory=existing(sv::utf8(session/evidence),true);
    if(receipts(directory)!=review.at("evidence"))bad("original actual validation receipt changed");
    verify_tools(review.at("tools"));return review;
}
J approved_action(const fs::path& session,const S& approval,const S& destination,bool apply){
    const auto decision_path=session/(apply?"decision-apply.json":"decision-export.json");
    if(fs::exists(fs::symlink_status(decision_path)))bad("this explicitly approved operation was consumed; create a new review session");
    auto review=checked_review(session,approval);auto x=current(session);auto tools=review.at("tools");
    if(tools!=x.plan.at("tools"))bad("review tools differ from confirmed plan");
    if(x.plan.at("plan_sha256")!=review.at("plan_sha256"))bad("review is not of current independently confirmed spec");
    fs::path dest;if(!apply)dest=new_dir(destination,x.c.project);
    // Fresh transaction at action time. Re-execute the actual candidate on
    // the exact known tools, so a fabricated JSON/log digest cannot promote
    // an unvalidated proposal. Recompute candidate proof and compare all
    // deterministic fields, preserving original receipt/digest for review.
    ProjectTree tree(x.c.project);
    auto p=ir::plan_managed_checks(tree,x.draft.config.dump(2)+"\n","confirmed spec",false);
    const auto stage=stage_directory(session);
    const auto v=validate_candidate(x.c,x.spec,tools,stage,staged(tree,"tb/sva/dut_sva.sv"),staged(tree,"tb/env/dut_pkg.sv"));
    auto expected=reviewed_value(x,tree,p,tools,v,sv::path_from_utf8(str(review,"evidence_directory")),review.at("evidence"));
    if(expected!=review||checked_review(session,approval)!=review||current(session).plan!=x.plan)
        bad("review/validation/candidate changed; reprepare");
    tree.verify();
    // Separate create-only action decisions: the actual explicit invocation
    // binds the original approved review, exact operation and canonical
    // destination. A consumed action cannot be replayed, even if project
    // files are later restored. A failed commit requires a new review.
    J decision={{"schema","svut.ai.draft.decision.v1"},{"review_sha256",approval},
        {"operation",apply?"apply-assertions":"export-vectors"},{"destination",sv::utf8(apply?x.c.project:dest)},{"consumed",true}};
    stamp(decision,"action_sha256");write(decision_path,decision.dump(2)+"\n");
    if(apply){tree.commit();return {{"state","APPLIED_ASSERTIONS"},{"applied",true},{"review_sha256",approval},{"action_sha256",decision.at("action_sha256")},{"formal_signoff",false}};}
    // Publish exactly approved S13 output and independent expectations in
    // one create-only transaction, never modify original project or golden.
    ProjectTree output(dest);if(output.exists())bad("export directory already exists");
    output.set(scenarios::source_name,x.draft.bundle.source);output.set(scenarios::memh_name,x.draft.bundle.memh);
    output.set(scenarios::program_name,x.draft.bundle.program);output.set(scenarios::layout_name,x.draft.bundle.layout.dump(2)+"\n");
    output.set("draft.expected.json",J({{"schema","svut.ai.draft.expected.v1"},{"review_sha256",approval},
        {"boundary_cases",x.draft.cases},{"scenario_layout_sha256",x.draft.bundle.layout.at("layout_sha256")},{"formal_signoff",false}}).dump(2)+"\n");
    output.commit(false);
    return {{"state","EXPORTED_VECTORS"},{"exported",true},{"destination",sv::utf8(dest)},{"review_sha256",approval},{"action_sha256",decision.at("action_sha256")},{"formal_signoff",false}};
}
std::map<S,S> options(const std::vector<S>& a,std::size_t start,std::initializer_list<const char*> names){
    std::set<S> allowed;for(auto n:names)allowed.insert(n);
    std::map<S,S> values;
    for(auto i=start;i<a.size();i+=2)if(i+1>=a.size()||!allowed.contains(a[i])||a[i+1].empty()||!values.emplace(a[i],a[i+1]).second)
        bad("unexpected, duplicate or missing option for ai draft");
    if(values.size()!=allowed.size())bad("explicit required local inputs missing");
    return values;
}
}
int cli(const std::vector<S>& args){
    try{
        // Root CLI dispatch forwards "ai draft ..." unchanged.
        if(args.size()<4||args[0]!="ai"||args[1]!="draft")bad("Usage: svut ai draft plan|prepare|apply-assertions|export-vectors|verify ...");
        const auto op=args[2];J result;
        if(op=="plan"){auto v=options(args,4,{"--spec","--session","--iverilog","--vvp","--python","--pyslang-dir"});result=run_plan(args[3],v.at("--spec"),v.at("--session"),tools_from(v));}
        else{
            const auto session=existing(args[3],true);
            if(op=="prepare"){
                auto v=options(args,4,{"--confirm-spec","--iverilog","--vvp","--python","--pyslang-dir"});
                result=prepare(session,v.at("--confirm-spec"),tools_from(v));
            }else if(op=="apply-assertions"){auto v=options(args,4,{"--approve"});result=approved_action(session,v.at("--approve"),{},true);}
            else if(op=="export-vectors"){auto v=options(args,4,{"--approve","--destination"});result=approved_action(session,v.at("--approve"),v.at("--destination"),false);}
            else if(op=="verify"&&args.size()==4){
                const auto x=current(session);if(fs::exists(fs::symlink_status(session/"draft.review.json"))){
                    auto review=get_json(session/"draft.review.json");result=checked_review(session,str(review,"review_sha256"));
                    if(result.at("plan_sha256")!=x.plan.at("plan_sha256"))bad("review belongs to different confirmed spec");
                }else result=x.plan;
            }else bad("unknown ai draft operation");
        }
        std::cout<<result.dump(2)<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<"[ERROR] ai draft: "<<e.what()<<'\n';return 2;}
}
} // namespace svut::ai_draft
