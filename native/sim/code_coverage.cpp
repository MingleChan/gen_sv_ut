#include "sim/code_coverage.hpp"
#include "sim/coverage_gap.hpp"
#include "sim/golden_process.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <limits>

namespace svut::code_coverage {
namespace {
using J=Json;using sv::View;using std::string;using sim::Args;namespace fs=std::filesystem;
constexpr uintmax_t mib=1024*1024, maxSource=64*mib,maxReport=64*mib,maxSnapshot=128*mib,maxLog=8*mib;
constexpr size_t maxPoints=250000,maxSources=10000,maxLine=10000000,maxCol=1000000;
const std::array<string,4> metrics={"line","branch","toggle","fsm"};
[[noreturn]] void bad(const string& why){throw std::invalid_argument("C05: "+why);}
string digest(const J& j){return sha256(j.dump());}
bool hex(const string& s,size_t n=64){return s.size()==n&&s.find_first_not_of("0123456789abcdef")==string::npos;}
bool physical(const fs::path& p){std::error_code e;return fs::is_regular_file(fs::symlink_status(p,e))&&!e;}
string read(const fs::path& p,uintmax_t max=maxReport){
    if(!physical(p)||fs::file_size(p)>max)bad("missing or oversized physical file "+sv::utf8(p));
    std::ifstream f(p,std::ios::binary);if(!f)bad("cannot open "+sv::utf8(p));string s((std::istreambuf_iterator<char>(f)),{});
    if(f.bad()||s.size()>max)bad("incomplete or oversized file");return s;
}
J json(const fs::path& p,uintmax_t max=maxSnapshot){return ir::parse(read(p,max),sv::utf8(p));}
void write_new(const fs::path& p,const string& bytes){
#ifdef _WIN32
    auto* f=_wfopen(p.c_str(),L"wbx");
#else
    auto* f=std::fopen(p.c_str(),"wbx");
#endif
    if(!f)bad("cannot exclusively create "+sv::utf8(p));
    auto n=std::fwrite(bytes.data(),1,bytes.size(),f);auto rc=std::fclose(f);
    if(n!=bytes.size()||rc){std::error_code ec;fs::remove(p,ec);bad("incomplete new artifact");}
}
void write_json(const fs::path& p,const J& j){auto bytes=j.dump(2)+"\n";if(bytes.size()>maxSnapshot)bad("snapshot exceeds storage bound");write_new(p,bytes);}
void keys(const J& j,std::initializer_list<const char*> allowed){
    if(!j.is_object())bad("object required");std::set<string> names;for(auto k:allowed)names.insert(k);
    for(auto& [k,v]:j.items()){(void)v;if(!names.contains(k))bad("unexpected field "+k);}
}
string str(const J& j,const char* k,size_t max=8192,bool empty=false){
    auto s=j.at(k).get<string>();if((!empty&&s.empty())||s.size()>max||s.find('\0')!=string::npos||s.find('\r')!=string::npos||s.find('\n')!=string::npos)bad(string("invalid string field ")+k);
    sv::check_utf8(s,k);return s;
}
string token(View s,size_t cap=128){
    if(s.empty()||s.size()>cap||s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-")!=View::npos)bad("invalid run/point token");
    return string(s);
}
uint64_t decimal(View s,uint64_t max=UINT64_MAX){
    uint64_t n=0;auto c=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||s.size()>20||c.ec!=std::errc{}||c.ptr!=s.data()+s.size()||n>max)bad("invalid bounded exact decimal");
    return n;
}
unsigned unsigned_json(const J& j,const char* k,unsigned max,bool zero=false){
    auto& v=j.at(k);if(!v.is_number_unsigned())bad(string("unsigned integer required: ")+k);
    auto n=v.get<uint64_t>();if((!zero&&!n)||n>max)bad("coordinate outside bounds");return static_cast<unsigned>(n);
}
std::vector<View> split(View s,char separator){
    std::vector<View> out;for(;;){auto at=s.find(separator);out.push_back(s.substr(0,at));if(at==View::npos)return out;s.remove_prefix(at+1);}
}
bool metric(const string& s){return std::find(metrics.begin(),metrics.end(),s)!=metrics.end();}
string path_key(const fs::path& p){
    auto k=sv::utf8(p.lexically_normal());
#ifdef _WIN32
    std::replace(k.begin(),k.end(),'\\','/');for(char& c:k)if(c>='A'&&c<='Z')c+=32;
#endif
    return k;
}
string nonce(){std::random_device r;return sha256(std::to_string(r())+":"+std::to_string(r())+":"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())).substr(0,32);}
unsigned lines_of(const string& s){
    if(s.empty())return 0;
    const auto n=std::count(s.begin(),s.end(),'\n')+(s.back()!='\n');if(n>maxLine)bad("source line count bound");return static_cast<unsigned>(n);
}
bool annotatable(const string& kind){return kind=="rtl"||kind=="header";}
struct Current {J doc,sources;string context;bool valid=false;};
Current current(const fs::path& project,bool strict){
    Current c;c.doc=ir::load(project);c.sources=J::array();std::set<string> seen;bool valid=true;
    for(const auto& row:c.doc.at("sources")){
        auto id=row.at("id").get<string>(),kind=row.at("kind").get<string>();
        if(c.doc.at("ownership").at(id).at("kind")!="external"||
           !(annotatable(kind)||kind=="filelist"))continue;
        auto path=fs::weakly_canonical(fs::absolute(project/sv::path_from_utf8(row.at("path").get<string>())));
        if(!seen.insert(path_key(path)).second||c.sources.size()>=maxSources)bad("ambiguous or oversized canonical source inventory");
        J sha=nullptr;unsigned lineCount=0;
        try{
            if(physical(path)&&fs::file_size(path)<=maxSource){
                auto b=read(path,maxSource);sha=sha256(b);if(annotatable(kind)){sv::check_utf8(b,"RTL source");lineCount=lines_of(b);}
            }
        }catch(const std::exception&){
            if(strict)throw;sha=nullptr;lineCount=0; // historical evidence stays visible, no current annotation
        }
        if(sha!=row.at("sha256"))valid=false;
        c.sources.push_back({{"source_id",id},{"path",sv::utf8(path)},{"sha256",sha},{"kind",kind},{"line_count",lineCount}});
    }
    if(c.sources.empty())valid=false;
    c.valid=valid;
    J material={{"project_id",c.doc.at("project_id")},{"parameter_id",c.doc.at("dut").at("parameter_set_id")},
        {"parameter_sets",c.doc.at("parameter_sets")},{"compile_identity",c.doc.at("dut").at("compile_identity")},
        {"defines",c.doc.at("dut").value("defines",J::array())},{"source_order",c.doc.at("dut").value("source_order",J::array())},
        {"include_dirs",c.doc.at("dut").value("include_dirs",J::array())},{"sources",c.sources}};
    // Canonical source scope includes content plus declarations; do not
    // silently merge snapshots after header/include/parameter/define drift.
    c.context=digest(material);
    if(strict){
        if(!valid||c.doc.at("schema_minor")!=0||J(ir::compile_fingerprint(c.doc))!=c.doc.at("dut").at("compile_identity"))
            bad("source graph or canonical compile identity is stale; review project first");
        ProjectTree t(project);ir::check_editor_sources(t,c.doc,false);t.verify();
    }
    return c;
}
J manifest_body(const fs::path& project,const string& run,const string& backend,const string& version,const fs::path& cwd){
    token(run);if(backend!="lcov"&&backend!="verilator"&&backend!="text"&&backend!="uvs-export")bad("unknown capture backend");
    if(version.empty()||version.size()>256||version.find_first_of("\r\n")!=string::npos||version.find('\0')!=string::npos)bad("invalid declared tool version");
    auto c=current(project,true);
    return {{"schema","svut.code.coverage.capture.v1"},{"run_id",run},{"backend",backend},{"tool_version",version},
        {"project_id",c.doc.at("project_id")},{"parameter_id",c.doc.at("dut").at("parameter_set_id")},
        {"compile_identity",c.doc.at("dut").at("compile_identity")},{"context_sha256",c.context},
        {"cwd",sv::utf8(fs::canonical(cwd))},{"sources",c.sources},{"per_instance",false},
        {"parameter_scope","DECLARED_PROJECT_CONTEXT"},{"provenance","declared_source_snapshot"}};
}
void seal(J& j,const char* field){j.erase(field);j[field]=digest(j);}
J verify_seal(J j,const char* field){
    auto sha=str(j,field,64);j.erase(field);if(!hex(sha)||digest(j)!=sha)bad("captured artifact digest mismatch");
    j[field]=sha;return j;
}
J verify_manifest(J j){
    j=verify_seal(std::move(j),"capture_sha256");
    if(j.at("schema")!="svut.code.coverage.capture.v1"||!hex(str(j,"project_id"),32)||
       !hex(str(j,"compile_identity"))||!hex(str(j,"context_sha256")))bad("malformed capture identity");
    token(str(j,"run_id"));auto base=sv::path_from_utf8(str(j,"cwd"));if(!base.is_absolute())bad("capture cwd must be absolute");
    if(!j.at("sources").is_array()||j.at("sources").size()>maxSources||j.at("sources").empty())bad("invalid captured source list");
    std::set<string> ids,paths;
    for(const auto& r:j.at("sources")){
        auto id=str(r,"source_id",160),sha=str(r,"sha256",64);auto path=sv::path_from_utf8(str(r,"path"));
        if(!hex(sha)||!path.is_absolute()||!ids.insert(id).second||!paths.insert(path_key(path)).second)
            bad("invalid or duplicate captured source binding");
        (void)unsigned_json(r,"line_count",maxLine,true);
    }
    return j;
}
const J* by_id(const J& manifest,const string& id){
    if(manifest.is_null())return nullptr;
    for(const auto& r:manifest.at("sources"))if(r.at("source_id")==J(id))return &r;return nullptr;
}
const J* by_path(const J& manifest,const string& raw){
    if(manifest.is_null())return nullptr;
    auto p=sv::path_from_utf8(raw);
    // A report path is only a lexical key into the captured source graph.
    // Never open this untrusted path or search by basename.
    auto key=path_key(sv::path_from_utf8(manifest.at("cwd").get<string>())/p);
    for(const auto& r:manifest.at("sources"))if(path_key(sv::path_from_utf8(r.at("path").get<string>()))==key)return &r;
    return nullptr;
}
// The reported path is audit metadata, not identity for a bound point.
// Unbound reports retain their exact path spelling and cannot be merged by
// guessed (or filesystem-resolved) aliases.
string point_identity(const J& p){
    return digest(J::array({p.at("source_id"),p.at("source_id").is_null()?p.at("reported_path"):J(nullptr),
        p.at("instance"),p.at("metric"),p.at("line"),p.at("column"),p.at("point_id")}));
}
string native_point_id(J meta,const J* bound){
    meta.erase("h");meta.erase("P"); // same point id across real instances
    if(bound)meta["f"]=bound->at("path"); // same source despite raw path aliases
    return digest(meta);
}
struct Parsed {
    J points=J::array(),diagnostics=J::array();
    J user_covers=J::array();
    std::set<string> identities;
    void diag(const string& s){if(diagnostics.size()<128)diagnostics.push_back(s);}
    void add(J p){
        if(points.size()+user_covers.size()>=maxPoints)bad("coverage point count exceeds bound");
        auto key=point_identity(p);
        if(!identities.insert(key).second)bad("duplicate coverage point identity");
        points.push_back(std::move(p));
    }
};
J point(const J* bound,const string& raw,const string& inst,const string& met,unsigned line,unsigned col,
        const string& id,const J& count,const string& threshold,const string& availability,const J& reason){
    if(!metric(met)||!line||line>maxLine||col>maxCol||id.empty()||id.size()>8192)bad("invalid metric/point coordinate");
    J p={{"source_id",bound?bound->at("source_id"):J(nullptr)},{"source_sha256",bound?bound->at("sha256"):J(nullptr)},
        {"reported_path",raw},{"instance",inst},{"metric",met},{"line",line},{"column",col},{"annotation_lines",J::array({line})},{"point_id",id},{"count",count},
        {"threshold",threshold},{"availability",availability},{"reason",reason}};
    if(!bound||!annotatable(bound->at("kind").get<string>())||line>bound->at("line_count").get<unsigned>()){
        p["availability"]="NO_DATA";
        p["reason"]=!bound?"source not bound to capture inventory":!annotatable(bound->at("kind").get<string>())?"not an annotatable RTL source":"reported line outside captured source bounds";
    }
    return p;
}
void check_measured(const J& p){
    const auto avail=str(p,"availability");
    if(avail!="MEASURED"&&avail!="EXCLUDED"&&avail!="NO_DATA")bad("invalid point availability");
    auto threshold=decimal(str(p,"threshold"));if(!threshold)bad("coverage threshold must be positive");
    if(avail=="MEASURED"){
        (void)decimal(str(p,"count"));
        if(!p.at("reason").is_null())bad("measured point cannot carry exclusion");
    }else{
        if(!p.at("reason").is_string()||str(p,"reason").empty())bad("unavailable point requires a reason");
        if(!p.at("count").is_null())(void)decimal(str(p,"count"));
    }
}
Parsed parse_lcov(const string& data,const J& manifest){
    Parsed out;std::istringstream input(data);string l,raw,run;
    bool inside=false;uint64_t lines=0,hits=0,branches=0,branchHits=0;std::map<string,uint64_t> totals;
    const J* bound=nullptr;
    std::set<string> files;
    auto finish=[&]{
        if(!inside)bad("LCOV end without SF");
        for(const auto& [k,n]:totals){
            auto actual=k=="LF"?lines:k=="LH"?hits:k=="BRF"?branches:branchHits;
            if(n!=actual)bad("LCOV reported subtotal disagrees with individual points");
        }
        inside=false;raw.clear();bound=nullptr;totals.clear();lines=hits=branches=branchHits=0;
    };
    size_t lineNum=0;
    while(std::getline(input,l)){
        if(++lineNum>maxPoints*4||l.size()>65536)bad("LCOV record bound");
        if(l.ends_with('\r'))l.pop_back();if(l.empty())continue;
        if(l.starts_with("TN:")){if(inside)bad("LCOV TN inside source record");run=l.substr(3);continue;}
        if(l.starts_with("SF:")){
            if(inside||l.size()==3)bad("missing LCOV end_of_record or source");
            raw=l.substr(3);sv::check_utf8(raw,"LCOV source");
            if(raw.find('\0')!=string::npos)bad("invalid LCOV source section");
            bound=by_path(manifest,raw);
            // One combined LCOV section per captured source per import,
            // including disjoint points/alternate lexical path spellings.
            const auto section=bound?"bound:"+bound->at("source_id").get<string>():"raw:"+raw;
            if(!files.insert(section).second)bad("duplicate LCOV source section; import runs separately");
            inside=true;continue;
        }
        if(l=="end_of_record"){finish();continue;}
        if(!inside)bad("LCOV data outside SF");
        const auto b=bound;
        if(l.starts_with("DA:")){
            auto fields=split(View(l).substr(3),',');if(fields.size()<2||fields.size()>3)bad("invalid LCOV DA");
            auto line=decimal(fields[0],maxLine),count=decimal(fields[1]);if(!line)bad("LCOV line 0");
            ++lines;hits+=count!=0;
            auto p=point(b,raw,"<combined>","line",static_cast<unsigned>(line),0,"line:"+std::to_string(line),std::to_string(count),"1","MEASURED",nullptr);
            if(fields.size()==3)p["reported_checksum"]=string(fields[2]);p["reported_test_name"]=run;out.add(std::move(p));
        }else if(l.starts_with("BRDA:")){
            auto f=split(View(l).substr(5),',');if(f.size()!=4)bad("invalid LCOV BRDA");
            auto line=decimal(f[0],maxLine);if(!line)bad("LCOV line 0");
            auto block=decimal(f[1]),arc=decimal(f[2]);auto n=f[3]=="-"?0:decimal(f[3]);++branches;branchHits+=n!=0;
            auto p=point(b,raw,"<combined>","branch",static_cast<unsigned>(line),0,
               "branch:"+std::to_string(block)+":"+std::to_string(arc),std::to_string(n),"1","MEASURED",nullptr);
            p["branch_block"]=std::to_string(block);p["branch_arc"]=std::to_string(arc);
            p["reported_taken"]=string(f[3]);p["reported_test_name"]=run;out.add(std::move(p));
        }else if(l.starts_with("LF:")||l.starts_with("LH:")||l.starts_with("BRF:")||l.starts_with("BRH:")){
            auto sep=l.find(':');if(!totals.emplace(l.substr(0,sep),decimal(View(l).substr(sep+1))).second)bad("duplicate LCOV subtotal");
        }else if(l.starts_with("FN:")||l.starts_with("FNDA:")||l.starts_with("FNF:")||l.starts_with("FNH:")||l.starts_with("VER:")){
            // Explicitly outside C05 line/branch scope, never synthesize a
            // function/toggle/FSM denominator from these records.
            out.diag("LCOV function/version record outside C05 metric scope");
        }else bad("unsupported LCOV record at line "+std::to_string(lineNum));
    }
    if(inside)bad("incomplete LCOV source record");
    if(out.points.empty())out.diag("no measured LCOV point records");
    return out;
}
Parsed parse_text(const string& bytes,const J& manifest){
    auto in=ir::parse(bytes,"C05 typed text");keys(in,{"schema","run_id","points"});
    if(in.at("schema")!="svut.code.coverage.text.v1"||manifest.is_null()||in.at("run_id")!=manifest.at("run_id")||
       !in.at("points").is_array()||in.at("points").size()>maxPoints)bad("invalid or unbound typed text coverage");
    Parsed out;
    for(const auto& r:in.at("points")){
        keys(r,{"source_id","source_sha256","instance","metric","line","column","point_id","count","threshold","availability","reason","transition"});
        auto b=by_id(manifest,str(r,"source_id",160));if(!b||r.at("source_sha256")!=b->at("sha256"))bad("typed text source identity mismatch");
        check_measured(r);auto met=str(r,"metric");auto i=str(r,"instance");
        auto p=point(b,str(*b,"path"),i,met,unsigned_json(r,"line",maxLine),unsigned_json(r,"column",maxCol,true),
            str(r,"point_id"),r.at("count"),str(r,"threshold"),str(r,"availability"),r.at("reason"));
        if(met=="toggle"||met=="fsm"){
            auto t=r.at("transition");keys(t,{"signal","from","to","kind"});
            (void)str(t,"signal");auto to=str(t,"to");
            if(met=="toggle"){
                auto from=str(t,"from");
                if(!((from=="0"&&to=="1")||(from=="1"&&to=="0")))bad("typed toggle transition invalid");
                if(t.contains("kind")&&t.at("kind")!="transition")bad("typed toggle kind invalid");
                t["kind"]="transition";
            }else{
                auto kind=t.value("kind",string("arc"));
                if(kind=="arc")(void)str(t,"from"); // a real self-loop is a valid arc
                else if(kind=="state"){
                    if(t.contains("from")&&t.at("from")!=J(""))bad("FSM state point must not masquerade as an arc");
                    t["from"]="";
                }else bad("unknown FSM state/arc unit");
                t["kind"]=kind;
            }
            p["transition"]=std::move(t);
        }else if(r.contains("transition"))bad("unexpected transition for line/branch");
        out.add(std::move(p));
    }return out;
}
int digit(char c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;}
string unescape(View v){
    string s;
    for(size_t i=0;i<v.size();++i){
        auto c=v[i];if(c=='%'){
            if(i+2>=v.size()||digit(v[i+1])<0||digit(v[i+2])<0)bad("invalid native coverage escape");
            c=static_cast<char>(digit(v[i+1])*16+digit(v[i+2]));i+=2;
        }
        if(static_cast<unsigned char>(c)<32||c==127)bad("invalid control byte in native coverage field");s+=c;
    }
    if(s.size()>8192)bad("native coverage field limit");sv::check_utf8(s,"Verilator coverage field");return s;
}
Parsed parse_native(const string& data,const J& manifest){
    Parsed out;std::istringstream input(data);string l;
    if(!std::getline(input,l)||sv::trim(l)!="# SystemC::Coverage-3")bad("unsupported native Verilator coverage header");
    while(std::getline(input,l)){
        if(l.ends_with('\r'))l.pop_back();if(l.empty())continue;
        if(!l.starts_with("C '")||l.size()>65536)bad("malformed native coverage record");
        auto end=l.rfind("' ");if(end==string::npos||end<=3)bad("malformed native coverage count");
        auto count=decimal(View(l).substr(end+2));auto body=View(l).substr(3,end-3);
        if(body.empty()||body.front()!=1)bad("malformed native coverage fields");body.remove_prefix(1);
        J fields=J::object();
        for(auto f:split(body,1)){
            auto sep=f.find(char(2));if(sep==View::npos||!sep||f.find(char(2),sep+1)!=View::npos)bad("malformed native coverage key");
            auto key=unescape(f.substr(0,sep)),value=unescape(f.substr(sep+1));
            if(fields.contains(key))bad("duplicate native coverage key");fields[key]=value;
        }
        auto type=str(fields,"t"),file=str(fields,"f"),hier=fields.value("h",string{});
        auto line=decimal(str(fields,"l"),maxLine),col=decimal(fields.value("n",string("0")),maxCol);
        if(!line){out.diag("native coverage point without source line");continue;}
        // Keep explicitly requested cover properties separate from DUT code
        // metrics. A hit is evidence of activation, not an assertion verdict.
        if(type=="user"&&!manifest.is_null()&&manifest.value("checks","")=="sva"){
            const auto* source=by_path(manifest,file);
            if(!source||line>source->at("line_count").get<unsigned>()||out.points.size()+out.user_covers.size()>=maxPoints)
                bad("unbound or oversized user coverage");
            const auto id=native_point_id(fields,source);
            if(!out.identities.insert(digest(J::array({"user",id,hier}))).second)
                bad("duplicate user coverage point");
            out.user_covers.push_back({{"source_id",source->at("source_id")},{"line",line},{"column",col},
                {"name",str(fields,"o")},{"instance",hier},{"count",count}});
            continue;
        }
        string met=type;
        if(type=="fsm_state"||type=="fsm_arc")met="fsm";
        if(!metric(met)){out.diag("native metric outside C05 scope: "+type);continue;}
        const auto b=by_path(manifest,file);
        // Official runtime can collapse multiple hierarchy paths even when
        // h exists. Only the verified explicit per-instance capture profile
        // plus exact non-wildcard hierarchy permits separate instance units.
        bool separated=!manifest.is_null()&&manifest.value("per_instance",false)&&!hier.empty()&&hier.find('*')==string::npos;
        string inst=separated?hier:"<combined>";
        auto threshold=fields.value("s",string("1"));if(!decimal(threshold))bad("native threshold is zero");
        auto p=point(b,file,inst,met,static_cast<unsigned>(line),static_cast<unsigned>(col),native_point_id(fields,b),
            std::to_string(count),threshold,"MEASURED",nullptr);
        p["reported_hierarchy"]=hier;p["native_fields"]=fields;
        if((met=="line"||met=="branch")&&fields.contains("S")&&!fields.at("S").get<string>().empty()){
            auto spans=fields.at("S").get<string>();std::set<unsigned> anchors{static_cast<unsigned>(line)};
            for(auto part:split(spans,',')){
                auto dash=part.find('-');auto first=decimal(part.substr(0,dash),maxLine),last=dash==View::npos?first:decimal(part.substr(dash+1),maxLine);
                if(!first||first>last||last-first>1024)bad("native explicit source span invalid or oversized");
                for(auto i=first;i<=last;++i){anchors.insert(static_cast<unsigned>(i));if(anchors.size()>1024)bad("native source span exceeds bound");}
            }
            p["annotation_lines"]=anchors;
            if(b&&*anchors.rbegin()>b->at("line_count").get<unsigned>()){
                p["availability"]="NO_DATA";p["reason"]="native explicit source span outside captured file";
            }
        }
        if(met=="toggle"){
            auto desc=fields.value("o",string{});auto sep=desc.rfind(':');
            if(sep==string::npos||(desc.substr(sep+1)!="0->1"&&desc.substr(sep+1)!="1->0")){
                p["availability"]="NO_DATA";p["reason"]="native toggle transition metadata unavailable";
            }else p["transition"]={{"signal",desc.substr(0,sep)},{"from",desc.substr(sep+1,1)},{"to",desc.substr(sep+4,1)},{"kind","transition"}};
        }else if(met=="fsm"){
            if(!fields.contains("Fv")||!fields.contains("Ft")){
                p["availability"]="NO_DATA";p["reason"]="native FSM state/arc metadata unavailable";
            }else p["transition"]={{"signal",fields.at("Fv")},{"from",fields.value("Ff",string{})},{"to",fields.at("Ft")},
                {"kind",fields.contains("Ff")?"arc":"state"},{"tag",fields.value("Fg",string{})}};
        }
        out.add(std::move(p));
    }
    if(out.points.empty())out.diag("no native code coverage point records");return out;
}
J assemble(const string& data,const string& format,const J& manifest,const string& provenance){
    Parsed parsed;
    if(format=="lcov")parsed=parse_lcov(data,manifest);
    else if(format=="text")parsed=parse_text(data,manifest);
    else if(format=="verilator")parsed=parse_native(data,manifest);
    else bad("format must be lcov, text or verilator; proprietary UVS .cdb unavailable");
    J availability=J::object();for(const auto& met:metrics)availability[met]="UNAVAILABLE";
    bool unmapped=false;for(const auto& p:parsed.points){
        if(p.at("availability")=="MEASURED")availability[p.at("metric").get<string>()]="AVAILABLE";
        if(p.at("source_id").is_null()||p.at("availability")=="NO_DATA"){
            unmapped=true;parsed.diag("unavailable source/point: "+p.at("reported_path").get<string>());
        }
    }
    J result={{"schema","svut.code.coverage.v1"},{"format",format},{"provenance",provenance},{"formal_signoff",false},
        {"source_binding",manifest.is_null()?"UNBOUND":unmapped?"PARTIAL":"BOUND"},{"manifest",manifest},{"report_sha256",sha256(data)},
        {"run_id",manifest.is_null()?J(nullptr):manifest.at("run_id")},{"availability",availability},{"points",parsed.points},{"diagnostics",parsed.diagnostics}};
    if(!parsed.user_covers.empty())result["user_covers"]=std::move(parsed.user_covers);
    seal(result,"snapshot_sha256");return result;
}
void verify_native_companions(const fs::path& snapshotFile,const J& snapshot){
    const auto dir=snapshotFile.parent_path();
    // Fixed names only: never follow report-supplied paths outside capture.
    // A detached normalized native snapshot can retain historical point
    // counts, but cannot be represented as independently verified native
    // evidence without its original actual producer artifacts.
    const auto result=verify_seal(json(dir/"result.json"),"result_sha256");
    const auto plan=verify_seal(json(dir/"plan.json"),"plan_sha256");
    const auto manifest=verify_manifest(json(dir/"manifest.json"));
    if(result.at("schema")!="svut.code.coverage.native-run.v1"||result.at("formal_signoff")!=false||
       result.at("snapshot")!="snapshot.json"||result.at("manifest")!="manifest.json"||
       result.at("raw_report")!="coverage.dat"||result.at("runtime_log")!="runtime.log"||
       result.at("snapshot_sha256")!=snapshot.at("snapshot_sha256")||
       result.at("raw_sha256")!=snapshot.at("report_sha256")||
       result.at("plan_sha256")!=plan.at("plan_sha256")||manifest!=snapshot.at("manifest")||
       manifest.at("context_sha256")!=plan.at("manifest").at("context_sha256")||
       result.at("compiler_argv")!=manifest.at("compiler_argv")||
       result.at("compiler_argv")!=json(dir/"compile-argv.json")||
       result.at("run_argv")!=json(dir/"run-argv.json")||
       !hex(str(result,"binary_sha256")))bad("native producer receipt identity mismatch");
    // The executed binary is in an ephemeral private compiler directory.
    // Preserve/verify the full identity and genuine content SHA as distinct
    // values even after that directory is removed.
    const auto binaryIdentity=result.at("binary_identity").get<string>();
    if(!binaryIdentity.starts_with(result.at("run_argv").at(0).get<string>()+"\n")||
       !binaryIdentity.ends_with("\n"+str(result,"binary_sha256")))
        bad("native executable identity and digest disagree");
    for(auto key:{"compile","run"}){
        const auto& state=result.at(key);
        if(state.at("exit_code")!=0||state.at("timeout")!=false||state.at("overflow")!=false)
            bad("native producer did not complete normally");
    }
    for(auto file:{std::pair{"compile.log","compile_sha256"},std::pair{"runtime.log","runtime_sha256"},
                   std::pair{"version.log","version_sha256"},std::pair{"manifest.json","manifest_sha256"}}){
        auto raw=read(dir/file.first,file.first==string("manifest.json")?maxSnapshot:maxLog);
        if(J(sha256(raw))!=result.at(file.second))bad("native producer original evidence changed: "+string(file.first));
    }
    const auto raw=read(dir/"coverage.dat",maxReport);
    if(J(sha256(raw))!=snapshot.at("report_sha256")||assemble(raw,"verilator",manifest,"captured_native")!=snapshot)
        bad("native raw coverage and normalized point set no longer match");
}
J load_snapshot(const fs::path& path){
    auto j=verify_seal(json(path),"snapshot_sha256");
    if(j.at("schema")!="svut.code.coverage.v1"||j.at("formal_signoff")!=false||
       !hex(str(j,"report_sha256"))||!j.at("points").is_array()||j.at("points").size()>maxPoints)
        bad("invalid snapshot");
    auto manifest=j.at("manifest");if(!manifest.is_null())manifest=verify_manifest(manifest);
    std::set<string> ids;
    for(const auto& p:j.at("points")){
        const auto met=str(p,"metric"),pid=str(p,"point_id"),path=str(p,"reported_path");
        (void)str(p,"instance");auto line=unsigned_json(p,"line",maxLine);(void)unsigned_json(p,"column",maxCol,true);
        if(!metric(met))bad("invalid snapshot metric");
        if(!p.at("annotation_lines").is_array()||p.at("annotation_lines").empty()||p.at("annotation_lines").size()>1024)bad("invalid annotation line span");
        bool anchor=false;std::set<unsigned> explicitLines;
        for(const auto& v:p.at("annotation_lines")){
            if(!v.is_number_unsigned()||!v.get<uint64_t>()||v.get<uint64_t>()>maxLine||
                !explicitLines.insert(v.get<unsigned>()).second)bad("invalid/duplicate annotation line");
            anchor=anchor||v.get<unsigned>()==line;
        }
        if(!anchor)bad("annotation span lacks source anchor");
        check_measured(p);
        const J* b=nullptr;
        if(!p.at("source_id").is_null()){
            b=by_id(manifest,str(p,"source_id"));if(!b||p.at("source_sha256")!=b->at("sha256"))bad("snapshot source not in capture");
            if(by_path(manifest,path)!=b)bad("snapshot reported path disagrees with captured source");
            if(p.at("availability")=="MEASURED"&&(!annotatable(b->at("kind").get<string>())||*explicitLines.rbegin()>b->at("line_count").get<unsigned>()))bad("snapshot measured point outside source boundary");
        }else if(p.at("availability")=="MEASURED")bad("unbound measured point");
        if(j.at("format")=="verilator"){
            const auto& fields=p.at("native_fields");
            if(str(fields,"f")!=path||native_point_id(fields,b)!=pid)bad("snapshot native point identity differs from captured source and metadata");
        }
        if(!ids.insert(point_identity(p)).second)bad("duplicate sealed coverage point");
    }
    if(j.at("provenance")=="captured_native"){
        try{verify_native_companions(path,j);j["native_evidence_state"]="VERIFIED";}
        catch(const std::exception& e){j["native_evidence_state"]="UNVERIFIED";j["native_evidence_error"]=e.what();}
    }else if(j.at("provenance")=="imported")j["native_evidence_state"]="IMPORTED";
    else bad("unknown snapshot provenance");
    return j;
}
J metric_summary(){
    return {{"covered",0},{"total",0},{"excluded",0},{"unavailable",0},{"stale",0},{"historical_covered",0},{"historical_total",0}};
}
void inc(J& c,const char* field){c[field]=c.at(field).get<uint64_t>()+1;}
bool matched_source(const Current& c,const J& point,const J& manifest){
    if(manifest.is_null()||point.at("source_id").is_null()||!c.valid||
       c.doc.at("project_id")!=manifest.at("project_id")||c.doc.at("dut").at("parameter_set_id")!=manifest.at("parameter_id")||
       J(c.context)!=manifest.at("context_sha256"))return false;
    for(const auto& src:c.sources)if(src.at("source_id")==point.at("source_id")&&src.at("sha256")==point.at("source_sha256")&&
        point.at("line").get<unsigned>()<=src.at("line_count").get<unsigned>())return true;
    return false;
}
J view(const Current& c,const J& s){
    const auto& manifest=s.at("manifest");
    const bool nativeVerified=s.at("native_evidence_state")!="UNVERIFIED";
    J summary=J::object();for(auto met:metrics)summary[met]=metric_summary();
    using Key=std::tuple<string,string,string,unsigned>;
    std::map<Key,J> rows;J diag=s.at("diagnostics");
    summary["line"]["unit"]=s.at("format")=="lcov"?"DA source lines (combined)":"native/typed line counters per instance";
    summary["branch"]["unit"]="declared branch points per instance";
    summary["toggle"]["unit"]="declared bit transitions per instance";
    summary["fsm"]["unit"]="state and arc units are reported separately";
    summary["fsm"]["submetrics"]={{"state",metric_summary()},{"arc",metric_summary()}};
    uint64_t annotations=0;
    for(const auto& p:s.at("points")){
        const auto met=p.at("metric").get<string>(),inst=p.at("instance").get<string>(),file=p.at("reported_path").get<string>();
        auto sid=p.at("source_id").is_null()?file:p.at("source_id").get<string>();
        const auto avail=p.at("availability").get<string>();
        const auto* bound=p.at("source_id").is_null()?nullptr:by_id(manifest,p.at("source_id").get<string>());
        const bool stale=bound&&annotatable(bound->at("kind").get<string>())&&!matched_source(c,p,manifest);
        std::vector<const char*> contribution;
        if(avail=="EXCLUDED"){contribution.push_back("excluded");if(stale)contribution.push_back("stale");}
        else if(avail=="NO_DATA"){contribution.push_back("unavailable");if(stale)contribution.push_back("stale");}
        else{
            bool hit=decimal(str(p,"count"))>=decimal(str(p,"threshold"));
            contribution.push_back("historical_total");if(hit)contribution.push_back("historical_covered");
            if(!nativeVerified)contribution.push_back("unavailable");
            else if(stale||!matched_source(c,p,manifest))contribution.push_back("stale");
            else {contribution.push_back("total");if(hit)contribution.push_back("covered");}
        }
        // The raw physical point contributes exactly once to denominators;
        // all explicitly reported S source lines are annotation anchors only.
        auto& m=summary[met];for(auto f:contribution)inc(m,f);
        if(met=="fsm"&&p.contains("transition")){
            auto kind=p.at("transition").value("kind",string("arc"));
            if(kind=="arc"||kind=="state")for(auto f:contribution)inc(m["submetrics"][kind],f);
        }
        for(auto lineValue:p.at("annotation_lines")){
            if(++annotations>1000000)bad("total expanded source annotations exceed bounded view");
            unsigned line=lineValue.get<unsigned>();auto k=Key{sid,inst,met,line};
            auto it=rows.find(k);if(it==rows.end()){
                J r={{"source_id",p.at("source_id")},{"source_sha256",p.at("source_sha256")},{"path",file},{"instance",inst},{"metric",met},{"line",line},
                    {"covered",0},{"total",0},{"excluded",0},{"unavailable",0},{"stale",0},{"historical_covered",0},{"historical_total",0},
                    {"points",J::array()}};
                it=rows.emplace(k,std::move(r)).first;
            }
            auto& r=it->second;for(auto f:contribution)inc(r,f);
            J brief={{"point_id",p.at("point_id")},{"count",p.at("count")},{"threshold",p.at("threshold")},
                {"availability",avail},{"reason",p.at("reason")},{"column",p.at("column")},{"anchor_line",p.at("line")}};
            if(p.contains("transition"))brief["transition"]=p.at("transition");r["points"].push_back(std::move(brief));
        }
    }
    J lines=J::array();
    for(auto& [key,r]:rows){
        (void)key;
        auto n=r.at("total").get<uint64_t>(),hit=r.at("covered").get<uint64_t>();
        // Partial means measured points on this source line are both hit
        // and not hit. Missing or excluded records never inflate denominator.
        string state=n?(hit==n?"COVERED":hit?"PARTIAL":"UNCOVERED"):
            r.at("stale").get<uint64_t>()?"STALE":r.at("unavailable").get<uint64_t>()?"NO_DATA":"EXCLUDED";
        r["state"]=state;lines.push_back(std::move(r));
    }
    if(!nativeVerified)diag.push_back(s.at("native_evidence_error"));
    J available=s.at("availability");if(!nativeVerified)for(auto met:metrics)available[met]="UNAVAILABLE";
    if(!manifest.is_null()&&J(c.context)!=manifest.at("context_sha256"))diag.push_back("source or project context changed: historical counts preserved, current annotation stale");
    J result={{"snapshot_sha256",s.at("snapshot_sha256")},{"run_id",s.at("run_id")},{"format",s.at("format")},{"provenance",s.at("provenance")},
        {"source_binding",s.at("source_binding")},{"manifest",manifest},{"formal_signoff",false},{"availability",available},
        {"native_evidence_state",s.at("native_evidence_state")},
        {"summary",summary},{"lines",lines},{"diagnostics",diag}};
    // Only expose activation counts after replaying the original raw report
    // and checking the native receipts and the project context.
    if(s.at("native_evidence_state")=="VERIFIED"&&s.contains("user_covers")&&
       J(c.context)==manifest.at("context_sha256"))result["user_covers"]=s.at("user_covers");
    return result;
}
struct Temp {
    fs::path path;
    Temp(){for(int i=0;i<16;++i){path=fs::temp_directory_path()/("svut-c05-"+nonce());if(fs::create_directory(path))return;}bad("cannot create private compiler directory");}
    ~Temp(){std::error_code e;fs::remove_all(path,e);}
};
struct Cwd{fs::path old;explicit Cwd(const fs::path& path):old(fs::current_path()){fs::current_path(path);}
    ~Cwd(){std::error_code ec;fs::current_path(old,ec);}};
fs::path tool(const string& input){
    auto p=sv::path_from_utf8(input);if(!p.is_absolute())bad("absolute selected tool path required");
    p=fs::canonical(p);if(sim::executable_id(p).empty())bad("cannot identify selected tool");return p;
}
J tool_info(const fs::path& p,const string& companion){
    auto info=[](const fs::path& path){
        // executable_id is a composite path/size/mtime/content identity, not
        // a raw SHA-256. Keep both with distinct names; approval binds both.
        auto identity=sim::executable_id(path);
        if(identity.empty())bad("cannot identify selected tool or companion");
        auto hash=sha256_file(path);
        if(!identity.ends_with("\n"+hash))bad("tool changed during identity capture");
        return J{{"path",sv::utf8(path)},{"sha256",hash},{"executable_identity",identity}};
    };
    J j=info(p);j["companion"]=nullptr;
    auto bin=p.parent_path()/sv::path_from_utf8(companion);
    if(physical(bin))j["companion"]=info(bin);
    return j;
}
string environment_value(const char* key){auto* val=std::getenv(key);return val?val:"";}
J tool_environment(){
    // Bind effective compiler search settings without writing the whole
    // environment (which may contain credentials). Store only digests.
    J env=J::object();for(auto key:{"PATH","VERILATOR_ROOT","VERILATOR_BIN","VERILATOR_COVERAGE_BIN","VERILATOR_FLAGS",
        "CC","CXX","MAKE","MAKEFLAGS","CFLAGS","CXXFLAGS","LDFLAGS","LD_LIBRARY_PATH","LIBRARY_PATH","PYTHONPATH"})
        env[key]=sha256(environment_value(key));return env;
}
J native_closure(const Current& c,const fs::path& project,const fs::path& bench){
    Args args={"verilator"};J include=J::array();std::set<string> dirs;
    auto inc=[&](const fs::path& path){
        auto p=fs::canonical(path);if(!fs::is_directory(p))bad("native include directory unavailable");
        if(dirs.insert(path_key(p)).second){args.push_back("+incdir+"+sv::utf8(p));include.push_back(sv::utf8(p));}
    };
    for(const auto& dir:c.doc.at("dut").at("include_dirs"))inc(sv::path_from_utf8(dir.get<string>()));
    for(const auto& row:c.sources)if(row.at("kind")=="rtl")inc(sv::path_from_utf8(row.at("path").get<string>()).parent_path());
    inc(bench.parent_path());
    for(const auto& def:c.doc.at("dut").at("defines"))args.push_back("+define+"+def.get<string>());
    std::set<string> inputs;J order=J::array();
    for(const auto& id:c.doc.at("dut").at("source_order"))for(const auto& row:c.sources)
        if(id==row.at("source_id")){auto file=row.at("path").get<string>();args.push_back(file);inputs.insert(path_key(sv::path_from_utf8(file)));order.push_back(file);}
    if(!inputs.contains(path_key(bench))){args.push_back(sv::utf8(bench));order.push_back(sv::utf8(bench));}
    auto material=sim::source_material(project,args);
    if(!material.complete||material.files.empty()||material.files.size()>maxSources)
        bad("native coverage source closure incomplete or ambiguous; no captured result can be issued");
    J files=J::object();
    for(const auto& [path,hash]:material.files){
        auto source=read(path,maxSource);
        // The reviewed native profile accepts ordinary SV design/bench
        // sources. Compile/runtime external memory/DPI data is deliberately
        // unsupported rather than allowing unbound test material.
        if(source.find("$readmemh")!=string::npos||source.find("$readmemb")!=string::npos)
            bad("native coverage external memory data requires independently reviewed runtime binding");
        if(sha256(source)!=hash)bad("native source changed during closure inspection");
        files[sv::utf8(path)]=hash;
    }
    return {{"includes",include},{"source_order",order},{"files",files}};
}
J plan_native(const fs::path& requested,const fs::path& bench,const string& top,const string& verilator,const string& exporter,const fs::path& requestedSession,bool sva){
    auto project=fs::canonical(requested),testbench=fs::canonical(bench),session=fs::weakly_canonical(fs::absolute(requestedSession));
    if(fs::exists(fs::symlink_status(session))||!fs::is_directory(session.parent_path()))bad("new native capture session required");
    auto relative=session.lexically_relative(project);if(relative.empty()||*relative.begin()!="..")bad("capture outside project required");
    if(!sv::alpha(top.empty()?' ':top.front())||top.size()>128||!std::all_of(top.begin(),top.end(),sv::word))bad("invalid explicit top module");
    auto c=current(project,true);auto raw=read(testbench,maxSource);sv::check_utf8(raw,"testbench");
    const auto gapApplication=coverage_gap::probe_application(project,testbench);
    auto run="c05-"+nonce();auto m=manifest_body(project,run,"verilator","pending exact observed version",session.parent_path());
    m["parameter_scope"]="EXPLICIT_HARNESS_CONTEXT";m["harness_sha256"]=sha256(raw);
    if(sva)m["checks"]="sva";
    m["per_instance"]=true;m["provenance"]="native_capture_plan";seal(m,"capture_sha256");
    J p={{"schema","svut.code.coverage.native-plan.v1"},{"status","WAIT_APPROVAL"},{"session",sv::utf8(session)},
        {"project",sv::utf8(project)},{"manifest",m},{"testbench",sv::utf8(testbench)},{"testbench_sha256",sha256(raw)},
        {"top",top},{"native_source_closure",native_closure(c,project,testbench)},{"verilator",tool_info(tool(verilator),"verilator_bin")},
        {"coverage_tool",tool_info(tool(exporter),"verilator_coverage_bin")},{"environment",tool_environment()},
        {"flags",{"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20","-j",sva?"4":"1",
            "--coverage-line","--coverage-branch","--coverage-toggle","--coverage-fsm","--coverage-per-instance"}},
        {"formal_signoff",false}};
    if(sva){
        p["flags"].push_back("--assert");
        p["flags"].push_back("--coverage-user");
    }
    if(!gapApplication.is_null())p["coverage_gap_application"]=gapApplication;
    seal(p,"plan_sha256");if(!fs::create_directory(session))bad("cannot create native capture session");
    try{write_json(session/"plan.json",p);}catch(...){std::error_code e;fs::remove_all(session,e);throw;}return p;
}
void verify_plan_sources(const J& p){
    auto project=fs::canonical(sv::path_from_utf8(p.at("project").get<string>()));auto c=current(project,true);
    if(coverage_gap::probe_application(project,sv::path_from_utf8(p.at("testbench").get<string>()))!=p.value("coverage_gap_application",J(nullptr)))
        bad("approved coverage gap application changed after native harness review");
    if(J(c.context)!=p.at("manifest").at("context_sha256")||J(sha256_file(sv::path_from_utf8(p.at("testbench").get<string>())))!=p.at("testbench_sha256")||
       native_closure(c,project,sv::path_from_utf8(p.at("testbench").get<string>()))!=p.at("native_source_closure"))
        bad("source or explicit harness changed after review");
    if(tool_info(tool(p.at("verilator").at("path").get<string>()),"verilator_bin")!=p.at("verilator")||
       tool_info(tool(p.at("coverage_tool").at("path").get<string>()),"verilator_coverage_bin")!=p.at("coverage_tool")||
       tool_environment()!=p.at("environment"))bad("native tool or environment changed after review");
}
bool ok(const golden::ProcessCapture& p){return !p.exit_code&&!p.timeout&&!p.overflow;}
J result_process(const golden::ProcessCapture& p){return {{"exit_code",p.exit_code},{"timeout",p.timeout},{"overflow",p.overflow}};}
J run_native(const fs::path& requested,const string& approve){
    auto session=fs::canonical(requested);auto p=verify_seal(json(session/"plan.json"),"plan_sha256");
    if(p.at("schema")!="svut.code.coverage.native-plan.v1"||p.at("session")!=J(sv::utf8(session))||
       p.at("plan_sha256")!=J(approve))bad("explicit exact native coverage plan approval required");
    verify_plan_sources(p);
    // Exclusive, fail-closed one-shot capture. A failed attempt retains raw
    // logs and cannot be silently overwritten by a second launch.
    write_json(session/"started.json",{{"plan_sha256",approve}});
    Temp temp;Cwd cwd(temp.path);
    auto v=p.at("verilator").at("path").get<string>(),vc=p.at("coverage_tool").at("path").get<string>();
    auto version=golden::capture_process({v,"--version"},session/"version.log",std::chrono::seconds(15),maxLog);
    auto versionText=read(session/"version.log",maxLog);
    if(!ok(version)||!versionText.starts_with("Verilator 5.054 "))bad("exact tested native Verilator 5.054 coverage profile unavailable");
    auto toolVersion=string(sv::trim(versionText));if(toolVersion.size()>512)bad("version response too large");
    auto project=sv::path_from_utf8(p.at("project").get<string>());auto c=current(project,true);
    auto m=p.at("manifest");m["cwd"]=sv::utf8(temp.path);m["tool_version"]=toolVersion;m["provenance"]="captured_native";
    auto testbench=sv::path_from_utf8(p.at("testbench").get<string>());auto benchId="harness-"+p.at("testbench_sha256").get<string>().substr(0,24);
    bool sameSource=false;for(const auto& s:m.at("sources"))if(path_key(sv::path_from_utf8(s.at("path").get<string>()))==path_key(testbench))sameSource=true;
    if(!sameSource)m["sources"].push_back({{"source_id",benchId},{"path",sv::utf8(testbench)},{"sha256",p.at("testbench_sha256")},{"kind","harness"},{"line_count",lines_of(read(testbench,maxSource))}});
    // Actual invocation preserves E06 source ordering and definitions. The
    // explicit testbench may instantiate parameter variants; capture scope
    // says harness+argv, not proven canonical parameter execution or L3.
    Args command={v};auto flags=p.at("flags").get<Args>();command.insert(command.end(),flags.begin(),flags.end());
    command.insert(command.end(),{"--top-module",p.at("top").get<string>(),"--Mdir","obj"});
    for(const auto& dir:p.at("native_source_closure").at("includes"))command.push_back("-I"+dir.get<string>());
    for(const auto& def:c.doc.at("dut").at("defines"))command.push_back("-D"+def.get<string>());
    for(const auto& f:p.at("native_source_closure").at("source_order"))command.push_back(f.get<string>());
    for(const auto& [path,hash]:p.at("native_source_closure").at("files").items()){
        bool known=false;for(const auto& row:m.at("sources"))if(path_key(sv::path_from_utf8(row.at("path").get<string>()))==path_key(sv::path_from_utf8(path)))known=true;
        if(!known)m["sources"].push_back({{"source_id","harness-"+hash.get<string>().substr(0,24)+"-"+sha256(path).substr(0,8)},
            {"path",path},{"sha256",hash},{"kind","harness_header"},{"line_count",lines_of(read(sv::path_from_utf8(path),maxSource))}});
    }
    m["native_source_closure"]=p.at("native_source_closure");
    m["compiler_argv"]=command;m["compiler_tool"]=p.at("verilator");m["harness_path"]=sv::utf8(testbench);seal(m,"capture_sha256");
    write_json(session/"manifest.json",m);
    write_json(session/"compile-argv.json",command);
    auto comp=golden::capture_process(command,session/"compile.log",std::chrono::seconds(300),maxLog);
    if(!ok(comp))bad("actual native coverage compilation failed; see compile.log");
    auto binary=temp.path/"obj"/("V"+p.at("top").get<string>()
#ifdef _WIN32
      +".exe"
#endif
    );
    // Identity and launch argv use the same actual canonical executable even if TMPDIR is a symlink.
    binary=fs::canonical(binary);
    auto binId=sim::executable_id(binary);if(binId.empty())bad("actual Verilator executable not produced");
    const auto binHash=sha256_file(binary);
    if(!binId.ends_with("\n"+binHash))bad("actual Verilator executable changed during identity capture");
    verify_plan_sources(p);
    Args launch={sv::utf8(binary),"+verilator+coverage+file+coverage.dat"};write_json(session/"run-argv.json",launch);
    auto run=golden::capture_process(launch,session/"runtime.log",std::chrono::seconds(120),maxLog);
    if(!ok(run)||sim::executable_id(binary)!=binId)bad("actual native simulation failed or executable changed");
    verify_plan_sources(p);
    auto raw=read(temp.path/"coverage.dat",maxReport);write_new(session/"coverage.dat",raw);
    auto s=assemble(raw,"verilator",m,"captured_native");
    if(s.at("points").empty())bad("native run did not emit code coverage");
    Args conversion={vc,"--write-info","coverage.info","coverage.dat"};write_json(session/"lcov-argv.json",conversion);
    auto exported=golden::capture_process(conversion,session/"lcov.log",std::chrono::seconds(30),maxLog);
    bool infoOK=false;J report=nullptr;
    if(ok(exported)&&physical(temp.path/"coverage.info")){
        try{auto info=read(temp.path/"coverage.info",maxReport);(void)parse_lcov(info,m);write_new(session/"coverage.info",info);infoOK=true;report="coverage.info";}
        catch(const std::exception& e){write_new(session/"lcov-rejection.txt",e.what());}
    }
    verify_plan_sources(p);
    write_json(session/"snapshot.json",s);
    J result={{"schema","svut.code.coverage.native-run.v1"},{"formal_signoff",false},{"plan_sha256",approve},
        {"manifest","manifest.json"},{"raw_report","coverage.dat"},{"raw_sha256",sha256(raw)},{"runtime_log","runtime.log"},
        {"runtime_sha256",sha256_file(session/"runtime.log")},{"snapshot","snapshot.json"},{"snapshot_sha256",s.at("snapshot_sha256")},
        {"compiler_argv",command},{"run_argv",launch},{"compile",result_process(comp)},{"run",result_process(run)},
        {"binary_sha256",binHash},{"binary_identity",binId},
        {"compile_sha256",sha256_file(session/"compile.log")},{"version_sha256",sha256_file(session/"version.log")},{"manifest_sha256",sha256_file(session/"manifest.json")},
        {"lcov_status",infoOK?"AVAILABLE":"UNAVAILABLE"},{"lcov_report",report},{"lcov_log","lcov.log"},{"lcov_execution",result_process(exported)},
        {"qualification","actual native Verilator code coverage, explicit harness scope; no L3 signoff"}};
    if(infoOK)result["lcov_sha256"]=sha256_file(session/"coverage.info");
    seal(result,"result_sha256");write_json(session/"result.json",result);return result;
}
} // namespace

Json plan_sva(const fs::path& project,const fs::path& harness,const string& verilator,
              const string& exporter,const fs::path& session) {
    return plan_native(project,harness,"tb",verilator,exporter,session,true);
}
Json execute_plan(const fs::path& session,const string& approval) {
    return run_native(session,approval);
}
Json snapshot(const fs::path& project,const string& run,const string& backend,const string& version,const fs::path& cwd,const fs::path& out){
    auto m=manifest_body(fs::canonical(project),run,backend,version,cwd);seal(m,"capture_sha256");write_json(out,m);return m;
}
Json import_report(const fs::path& project,const fs::path& report,const string& format,const fs::path& manifest,const fs::path& out){
    // Loading a historical report is read-only and must work even after the
    // project changed. Applicability is decided by inspect, not repaired by
    // substituting current source hashes for the captured manifest.
    (void)ir::load(project);J m=nullptr;if(!manifest.empty())m=verify_manifest(json(manifest));
    auto s=assemble(read(report,maxReport),format,m,"imported");write_json(out,s);return s;
}
Json inspect(const fs::path& project,const std::vector<fs::path>& snapshots){
    if(snapshots.empty()||snapshots.size()>32)bad("one to 32 explicit snapshots required");
    auto c=current(fs::canonical(project),false);J views=J::array();std::set<string> identities,contexts;
    for(const auto& path:snapshots){auto s=load_snapshot(path);
        auto id=s.at("snapshot_sha256").get<string>();if(!identities.insert(id).second)bad("duplicate snapshot input; no silent merge");
        contexts.insert(s.at("manifest").is_null()?"UNBOUND":s.at("manifest").at("context_sha256").get<string>());
        views.push_back(view(c,s));
    }
    return {{"schema","svut.code.coverage.view.v1"},{"project_id",c.doc.at("project_id")},{"mixed_versions",contexts.size()>1},
        {"snapshots",views},{"formal_signoff",false},{"note","snapshots remain separate; no automatic merge"}};
}
Json source(const fs::path& project,const fs::path& snapshotFile,const string& source_id,unsigned line){
    auto c=current(fs::canonical(project),false);auto s=load_snapshot(snapshotFile);
    if(s.at("native_evidence_state")=="UNVERIFIED")bad("native producer evidence unavailable or changed; no current source jump");
    const auto& m=s.at("manifest");const auto* b=by_id(m,source_id);
    if(!b||!annotatable(b->at("kind").get<string>())||!line||line>b->at("line_count").get<unsigned>())bad("unbound/out-of-range source line");
    J reference={{"source_id",source_id},{"source_sha256",b->at("sha256")},{"line",line}};
    if(!matched_source(c,reference,m))bad("source revision or project context is stale; refuse wrong source jump");
    bool annotated=false;for(const auto& p:s.at("points"))if(p.at("source_id")==J(source_id)&&p.at("availability")=="MEASURED")
        for(auto anchor:p.at("annotation_lines"))if(anchor==line)annotated=true;
    if(!annotated)bad("no measured point at requested source line");
    for(const auto& r:c.sources)if(r.at("source_id")==J(source_id)){
        auto path=sv::path_from_utf8(r.at("path").get<string>());auto text=read(path,maxSource);
        if(J(sha256(text))!=b->at("sha256"))bad("source changed while opening annotation");
        return {{"schema","svut.code.coverage.source.v1"},{"source_id",source_id},{"source_sha256",b->at("sha256")},{"path",r.at("path")},
            {"line",line},{"text",text},{"snapshot_sha256",s.at("snapshot_sha256")}};
    }bad("source currently unavailable");
}
Json capabilities(){
    return {{"schema","svut.code.coverage.capabilities.v1"},{"lcov",{{"line","textual record"},{"branch","textual record"},{"instance","COMBINED_ONLY"},{"toggle","UNAVAILABLE"},{"fsm","UNAVAILABLE"}}},
        {"verilator",{{"version","5.054"},{"native_database","SUPPORTED_CAPTURE_PROFILE"},{"instance","explicit per-instance capture only"},
            {"line","native measured points"},{"branch","native measured points"},{"toggle","explicit transition metadata"},{"fsm","only genuine state/arc metadata when emitted"},{"formal_signoff",false}}},
        {"uvs",{{"native_database","UNAVAILABLE"},{"authorized_export","user supplied explicit typed text or LCOV plus captured source manifest; onsite not tested"},{"formal_signoff",false}}},
        {"text",{{"line","explicit point"},{"branch","explicit point"},{"toggle","explicit transition"},{"fsm","explicit state/arc"},{"formal_signoff",false}}}};
}
namespace {
std::map<string,string> options(const Args& a,size_t start,std::initializer_list<const char*> required,std::initializer_list<const char*> optional={}){
    std::map<string,string> opts;std::set<string> allowed;for(auto k:required)allowed.insert(k);for(auto k:optional)allowed.insert(k);
    for(size_t i=start;i<a.size();i+=2){if(i+1>=a.size()||!allowed.contains(a[i])||!opts.emplace(a[i],a[i+1]).second)bad("unexpected, duplicate or incomplete option");}
    for(auto k:required)if(!opts.contains(k))bad(string("missing option ")+k);return opts;
}
}
int cli(const sim::Args& a){
    if(a.size()<2)bad("Usage: svut code-coverage snapshot/import/inspect/source/capabilities/verilator-plan/verilator-run");
    J result;
    if(a[1]=="capabilities"&&a.size()==2)result=capabilities();
    else if(a[1]=="snapshot"&&a.size()>=3){
        auto o=options(a,3,{"--run","--backend","--tool-version","--cwd","--out"});
        result=snapshot(sv::path_from_utf8(a[2]),o.at("--run"),o.at("--backend"),o.at("--tool-version"),sv::path_from_utf8(o.at("--cwd")),sv::path_from_utf8(o.at("--out")));
    }else if(a[1]=="import"&&a.size()>=4){
        auto o=options(a,4,{"--format","--out"},{"--manifest"});
        result=import_report(sv::path_from_utf8(a[2]),sv::path_from_utf8(a[3]),o.at("--format"),sv::path_from_utf8(o.contains("--manifest")?o.at("--manifest"):string{}),sv::path_from_utf8(o.at("--out")));
    }else if(a[1]=="inspect"&&a.size()>=4){
        std::vector<fs::path> snapshots;for(size_t i=3;i<a.size();++i)snapshots.push_back(sv::path_from_utf8(a[i]));result=inspect(sv::path_from_utf8(a[2]),snapshots);
    }else if(a[1]=="source"&&a.size()>=4){
        auto o=options(a,4,{"--source","--line"});result=svut::code_coverage::source(sv::path_from_utf8(a[2]),sv::path_from_utf8(a[3]),o.at("--source"),static_cast<unsigned>(decimal(o.at("--line"),maxLine)));
    }else if(a[1]=="verilator-plan"&&a.size()>=4){
        auto o=options(a,4,{"--top","--verilator","--coverage-tool","--session"},{"--checks"});
        if(o.contains("--checks")&&o.at("--checks")!="sva")bad("expected --checks sva");
        result=plan_native(sv::path_from_utf8(a[2]),sv::path_from_utf8(a[3]),o.at("--top"),o.at("--verilator"),o.at("--coverage-tool"),sv::path_from_utf8(o.at("--session")),o.contains("--checks"));
    }else if(a[1]=="verilator-run"&&a.size()>=3){
        auto o=options(a,3,{"--approve"});result=run_native(sv::path_from_utf8(a[2]),o.at("--approve"));
    }else bad("unknown code-coverage command");
    std::cout<<result.dump(2)<<'\n';return 0;
}
} // namespace svut::code_coverage
