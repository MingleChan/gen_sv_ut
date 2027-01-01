#include "sim/wave_jump.hpp"
#include "sim/event_timeline.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "third_party/picosha2.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
namespace svut::wave_jump {
namespace {
namespace fs=std::filesystem;
using std::string;
using std::uint64_t;
[[noreturn]] void bad(const string& why){throw std::runtime_error(why);}
void stop(const events::Cancel& c){if(c&&c())bad("波形定位校验已取消");}
bool digest(const string& v){return v.size()==64&&v.find_first_not_of("0123456789abcdef")==string::npos;}
bool plain(const string& v,std::size_t max=4096){return !v.empty()&&v.size()<=max&&v.find('\0')==v.npos&&v.find('\n')==v.npos&&v.find('\r')==v.npos;}
bool simple(const string& s){return plain(s,512)&&s.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-")==s.npos;}
bool scoped_directory(const string& s){
    const auto prefix=s.starts_with("run-")?4u:s.starts_with("replay-")?7u:0u;
    if(!prefix||s.size()!=prefix+36)return false;
    for(unsigned i=0;i<36;++i){
        auto ch=s[prefix+i];
        if(i==8||i==13||i==18||i==23){if(ch!='-')return false;}
        else if(string("0123456789abcdef").find(ch)==string::npos)return false;
    }return true;
}
fs::path canonical_path(const string& p){
    if(!plain(p,32768))bad("波形路径为空或不合法");
    auto path=sv::path_from_utf8(p);
    if(!path.is_absolute()||path.lexically_normal()!=path||fs::is_symlink(fs::symlink_status(path))||fs::canonical(path)!=path)
        bad("波形/数据库路径非原始规范路径，或存在符号链接");
    return path;
}
string generic(const fs::path& p){auto u=p.generic_u8string();return string(u.begin(),u.end());}
string extension(const fs::path& p){auto e=sv::utf8(p.extension());for(auto& c:e)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return e;}
bool supported(const string& e){return e==".vcd"||e==".fst"||e==".usdb"||e==".fsdb";}
bool unit(uint64_t n){
    if(!n||n>1000000000000000ull)return false;
    while(n>1&&n%10==0)n/=10;return n==1;
}
uint64_t number(const string& s){
    uint64_t v=0;auto r=std::from_chars(s.data(),s.data()+s.size(),v);
    if(s.empty()||r.ec!=std::errc{}||r.ptr!=s.data()+s.size())bad("时间/长度不是精确无符号整数");
    return v;
}
uint64_t json_number(const Json& j){
    if(j.is_string())return number(j.get<string>());
    if(j.is_number_unsigned())return j.get<uint64_t>();
    if(j.is_number_integer()){auto n=j.get<std::int64_t>();if(n>=0)return static_cast<uint64_t>(n);}
    bad("时间/长度不得为浮点数、负数或非整数");
}
string text(const Json& j,const char* k){
    auto s=j.at(k).get<string>();if(!plain(s,32768))bad(string("无效字段: ")+k);return s;
}
void take_budget(uint64_t& remaining,uint64_t n){if(n>remaining)bad("原始证据超过完整指纹预算");remaining-=n;}
struct Row {
    fs::path path;string rel,identity;bool directory=false;uint64_t size=0;
    bool operator==(const Row&)const=default;
};
std::vector<Row> entries(const fs::path& root,Budget budget,const events::Cancel& cancel){
    std::vector<Row> rows;uint64_t remaining=budget.bytes;
    for(const auto& entry:fs::recursive_directory_iterator(root)){
        stop(cancel);if(rows.size()>=budget.entries)bad("原始证据目录超出条目预算");
        const auto p=entry.path();const auto status=entry.symlink_status();
        if(fs::is_symlink(status)||fs::canonical(p)!=p)bad("原始证据目录含符号链接或越界路径");
        auto rel=generic(p.lexically_relative(root));if(!plain(rel,32768)||rel.starts_with("../"))bad("证据目录路径越界");
        if(fs::is_directory(status)){
            rows.push_back({p,rel,std::to_string(fs::last_write_time(p).time_since_epoch().count()),true,0});
        }else if(fs::is_regular_file(status)){
            const auto size=fs::file_size(p);take_budget(remaining,size);
            rows.push_back({p,rel,events::file_identity(sv::utf8(p)),false,size});
        }else bad("证据目录含非普通文件");
    }
    std::sort(rows.begin(),rows.end(),[](const Row& a,const Row& b){return a.rel<b.rel;});
    return rows;
}
string hash_file(const fs::path& p,uint64_t size,const string& expected,const events::Cancel& cancel){
    stop(cancel);
    if(events::file_identity(sv::utf8(p))!=expected)bad("证据在读取前已变化");
    std::ifstream input(p,std::ios::binary);if(!input)bad("无法打开原始证据");
    std::array<char,65536> block{};picosha2::hash256_one_by_one sha;
    uint64_t got=0;
    while(got<size){
        stop(cancel);const auto wanted=std::min<uint64_t>(block.size(),size-got);
        input.read(block.data(),static_cast<std::streamsize>(wanted));
        const auto n=input.gcount();if(n<=0||input.bad())bad("证据文件读取不完整");
        got+=static_cast<uint64_t>(n);sha.process(block.data(),block.data()+n);
    }
    if(input.peek()!=std::char_traits<char>::eof()||input.bad()||events::file_identity(sv::utf8(p))!=expected||fs::canonical(p)!=p)
        bad("证据文件在完整指纹采集期间变化");
    stop(cancel);sha.finish();return picosha2::get_hash_hex_string(sha);
}
void check_source(const fs::path& root,const Source& source){
    if(!simple(source.run)||!simple(source.task)||!scoped_directory(source.directory)||!digest(source.event_sha256))
        bad("缺少原始运行/任务/日志 SHA 身份");
    const auto w=sv::path_from_utf8(source.wave.path);const auto ext=extension(w);
    const auto expect=root/"sim"/"wave"/source.directory/("wave_"+source.task+ext);
    if(!supported(ext)||w!=expect||!digest(source.wave.sha256)||
       ((ext!=".usdb")&&source.wave.kind!=ArtifactKind::file))bad("波形不是此 run/task 的确切隔离产物");
    if(source.database){
        const auto db=sv::path_from_utf8(source.database->path);const auto de=extension(db);
        if(db.parent_path()!=root/"sim"||(de!=".db"&&de!=".ddb")||!digest(source.database->sha256))
            bad("配套编译数据库不是原始项目明确的数据库");
    }
    if(source.precision_fs&&!unit(*source.precision_fs))bad("原始波形精度不合法");
}
Json artifact_json(const fs::path& root,const Artifact& a){
    const auto rel=generic(sv::path_from_utf8(a.path).lexically_relative(root));
    return {{"path",rel},{"sha256",a.sha256},{"kind",a.kind==ArtifactKind::file?"file":"tree"},
            {"bytes",std::to_string(a.bytes)},{"entries",a.entries}};
}
Artifact artifact_from(const fs::path& root,const Json& doc){
    auto rel=sv::path_from_utf8(text(doc,"path"));
    if(rel.is_absolute()||rel.has_root_path()||rel.lexically_normal()!=rel||rel.empty())bad("证据路径必须为项目内相对路径");
    for(const auto& part:rel)if(part==".."||part==".")bad("证据路径越界");
    auto d=text(doc,"sha256"),k=text(doc,"kind");if(!digest(d)||(k!="file"&&k!="tree"))bad("无完整证据指纹");
    auto count=json_number(doc.at("entries"));if(count>10000)bad("证据条目数超限");
    return {sv::utf8(root/rel),d,k=="file"?ArtifactKind::file:ArtifactKind::tree,json_number(doc.at("bytes")),static_cast<unsigned>(count)};
}
struct VcdVariable{string leaf,base,full;};
struct VcdHeader{uint64_t precision=0;std::vector<VcdVariable> vars;};
class HeaderTokens{
    std::ifstream in;std::size_t read=0;
    int next(){if(++read>4*1024*1024)bad("VCD 声明超过定位索引预算");return in.get();}
public:
    explicit HeaderTokens(const fs::path& p):in(p,std::ios::binary){if(!in)bad("无法读取 VCD 声明");}
    string token(){
        int c;do{c=next();if(c<0)bad("VCD 声明不完整");}while(std::isspace(c));
        string s;do{if(c==0||s.size()>=4096)bad("异常 VCD token");s+=static_cast<char>(c);c=next();}while(c>=0&&!std::isspace(c));
        return s;
    }
};
VcdHeader vcd_header(const fs::path& path,const events::Cancel& cancel){
    HeaderTokens t(path);VcdHeader result;std::vector<string> scopes;std::set<string> paths;
    for(unsigned n=0;n<30000;++n){
        stop(cancel);auto directive=t.token();
        if(directive=="$date"||directive=="$comment"||directive=="$version"){
            while(t.token()!="$end")stop(cancel);continue;
        }
        std::vector<string> args;
        for(;;){auto token=t.token();if(token=="$end")break;if(args.size()>=64)bad("VCD 声明超限");args.push_back(std::move(token));}
        if(directive=="$timescale"){
            if(result.precision||args.empty()||args.size()>2)bad("VCD 未知或重复时间精度");
            string s;for(const auto& x:args)s+=x;auto p=s.find_first_not_of("0123456789");
            if(p==s.npos||p==0)bad("VCD 时间精度不合法");
            auto mult=number(s.substr(0,p));
            const std::map<string,uint64_t> units={{"fs",1},{"ps",1000},{"ns",1000000},{"us",1000000000ull},{"ms",1000000000000ull},{"s",1000000000000000ull}};
            auto u=units.find(s.substr(p));if(u==units.end()||(mult!=1&&mult!=10&&mult!=100)||u->second>std::numeric_limits<uint64_t>::max()/mult)bad("VCD 时间精度不支持");
            result.precision=mult*u->second;
        }else if(directive=="$scope"){
            if(args.size()!=2||scopes.size()>=64)bad("VCD 层级不合法");scopes.push_back(args[1]);
        }else if(directive=="$upscope"){
            if(!args.empty()||scopes.empty())bad("VCD 层级不平衡");scopes.pop_back();
        }else if(directive=="$var"){
            if(args.size()<4||args.size()>5||result.vars.size()>=8192||scopes.empty())bad("VCD 信号声明不支持");
            auto width=number(args[1]);if(!width||!plain(args[3],1024))bad("VCD 信号声明不合法");
            string base;for(const auto& scope:scopes)base+=scope+".";base+=args[3];
            string full=base;
            if(args.size()==5){if(args[4].size()<3||args[4].front()!='['||args[4].back()!=']')bad("VCD 位范围不合法");full+=args[4];}
            if(!plain(full,4096)||!paths.insert(full).second)bad("VCD 同名层级信号冲突");
            result.vars.push_back({args[3],std::move(base),std::move(full)});
        }else if(directive=="$timezero"){
            if(args.size()!=1||args[0]!="0")bad("VCD 时间零点偏移未校准");
        }else if(directive=="$enddefinitions"){
            if(!args.empty()||!scopes.empty()||!result.precision||result.vars.empty())bad("VCD 声明不完整");return result;
        }else bad("不支持的 VCD 声明，无法可靠匹配层级");
    }bad("VCD 声明超出定位索引预算");
}
void append_unique(std::vector<string>& list,const string& s){if(std::find(list.begin(),list.end(),s)==list.end())list.push_back(s);}
bool hierarchy_name(const string& s){return plain(s,4096)&&s.find('.')!=s.npos;}
void resolve_hints(Location& loc,const Context& c,const std::optional<VcdHeader>& header){
    auto hints=c.hints;
    if(loc.event&&!loc.event->field.empty()&&std::none_of(hints.begin(),hints.end(),[&](const auto& h){return h.name==loc.event->field;}))
        hints.push_back({loc.event->field,{},"选中事件字段",false});
    if(hints.size()>128)hints.resize(128);
    for(const auto& h:hints){
        if(!plain(h.name,4096)&&!plain(h.path,4096))continue;
        string key=h.path.empty()?h.name:h.path;
        if(header){
            std::vector<string> found;
            for(const auto& v:header->vars){
                if(!h.path.empty()?(v.full==h.path||v.base==h.path):(v.leaf==h.name||v.base==h.name||v.full==h.name))append_unique(found,v.full);
            }
            if(found.size()==1)append_unique(loc.hierarchy,found.front());
            else append_unique(loc.unresolved,key+(found.empty()?"（原波形未采集）":"（层级歧义）"));
        }else if(!h.path.empty()&&hierarchy_name(h.path))append_unique(loc.hierarchy,h.path);
        else append_unique(loc.unresolved,key+"（原始层级路径未采集）");
    }
}
string known(const std::optional<uint64_t>& n){return n?std::to_string(*n):"未采集";}
string manual_text(const Location& loc){
    string out="波形手工定位（不推断缺失时间或信号）\n";
    if(!loc.original_verified||!loc.event)return out+"原始事件未核对："+loc.reason+"\n";
    const auto& e=*loc.event;
    out+="run: "+e.run+" / task: "+e.task+" / event_seq: "+std::to_string(e.seq)+"\n";
    out+="domain: "+(e.domain.empty()?string("未采集"):e.domain)+" / epoch: "+known(e.epoch)+" / tick: "+known(e.tick)+" / region: "+(e.region.empty()?string("未采集"):e.region)+"\n";
    if(e.time_fs){
        out+=(loc.actual_time_fs?"实际采样时间: ":"原始记录时间（不能当作实际失败/完成时刻）: ")+std::to_string(*e.time_fs)+" fs = "+decimal_time(*e.time_fs,1000)+" ps = "+decimal_time(*e.time_fs,1000000)+" ns\n";
    }else out+="实际时间: 未采集\n";
    if(loc.window_from_fs&&loc.window_to_fs&&*loc.window_from_fs<=*loc.window_to_fs){
        out+="活动时间窗: ["+std::to_string(*loc.window_from_fs)+" .. "+std::to_string(*loc.window_to_fs)+"] fs\n";
    }
    out+="原波形精度: "+known(loc.precision_fs)+(loc.precision_fs?" fs":"")+"\n";
    if(loc.source)out+="原波形: "+loc.source->wave.path+(loc.wave_verified?"（完整指纹已核对）":"（未核对，请勿误关联）")+"\n";
    if(loc.source&&loc.source->database)out+="原编译数据库: "+loc.source->database->path+"\n";
    out+="原始层级信号组:\n";for(const auto& s:loc.hierarchy)out+="  "+s+"\n";
    if(loc.hierarchy.empty())out+="  未采集可核对的层级路径\n";
    for(const auto& s:loc.unresolved)out+="  未定位: "+s+"\n";
    if(!loc.reason.empty())out+="状态: "+loc.reason+"\n";
    return out;
}
string hex(const string& s){static const char* d="0123456789abcdef";string out;out.reserve(s.size()*2);for(unsigned char c:s){out+=d[c>>4];out+=d[c&15];}return out;}
string tcl_utf8(const string& s){return "[encoding convertfrom utf-8 [binary format H* "+hex(s)+"]]";}
string gtkwave_script(const Location& loc,const string& receipt){
    // Only generated literal text/hex, never project Tcl or shell material.
    const uint64_t fromFs=(loc.window_from_fs&&loc.window_to_fs&&*loc.window_from_fs<=*loc.window_to_fs)?*loc.window_from_fs:*loc.actual_time_fs;
    const uint64_t toFs=(loc.window_from_fs&&loc.window_to_fs&&*loc.window_from_fs<=*loc.window_to_fs)?*loc.window_to_fs:*loc.actual_time_fs;
    string s="set svut_receipt "+tcl_utf8(receipt)+"\nset svut_fs "+std::to_string(*loc.actual_time_fs)+
        "\nset svut_from_fs "+std::to_string(fromFs)+"\nset svut_to_fs "+std::to_string(toFs)+"\nset svut_group [list";
    for(const auto& signal:loc.hierarchy)s+=" "+tcl_utf8(signal);s+="]\n";
    s+=R"TCL(proc svut_write {message} {
  global svut_receipt
  set f [open $svut_receipt w]
  puts $f $message
  close $f
}
if {[catch {
  foreach cmd {getTimeDimension getTimeZero getMinTime getMaxTime addSignalsFromList setFromEntry setMarker getMarker} {
    if {[llength [info commands gtkwave::$cmd]] != 1} { error "missing qualified GTKWave Tcl capability: $cmd" }
  }
  set units [dict create f 1 p 1000 n 1000000 u 1000000000 m 1000000000000 s 1000000000000000]
  set dim [gtkwave::getTimeDimension]
  if {![dict exists $units $dim] || [gtkwave::getTimeZero] != 0} { error "unknown GTKWave time dimension/origin" }
  set factor [dict get $units $dim]
  if {$svut_fs % $factor != 0} { error "time not exactly representable in GTKWave units" }
  set at [expr {$svut_fs / $factor}]
  if {$at > 9223372036854775807 || $at < [gtkwave::getMinTime] || $at > [gtkwave::getMaxTime]} { error "time outside actual wave range" }
  set loaded [gtkwave::addSignalsFromList $svut_group]
  if {$loaded != [llength $svut_group]} { error "some exact hierarchical signals unavailable" }
  set from_t [expr {$svut_from_fs / $factor}]
  set to_t [expr {$svut_to_fs / $factor}]
  if {$from_t < [gtkwave::getMinTime]} { set from_t [gtkwave::getMinTime] }
  if {$to_t > [gtkwave::getMaxTime]} { set to_t [gtkwave::getMaxTime] }
  gtkwave::setFromEntry $from_t
  if {[llength [info commands gtkwave::setToEntry]] == 1 && $to_t > $from_t} {
    gtkwave::setToEntry $to_t
  }
  gtkwave::setMarker $at
  if {[gtkwave::getMarker] != $at} { error "marker readback differs from requested actual time" }
  svut_write "EXACT $svut_fs $at $dim $loaded"
} why]} { svut_write "MANUAL $why" }
)TCL";
    return s;
}
bool valid_profile(const Profile& p){
    if(!plain(p.program,32768)||!digest(p.program_sha256)||!plain(p.version,1024)||!plain(p.qualification,4096)||p.argv.size()>128)return false;
    if(p.protocol!="gtkwave_tcl"&&p.protocol!="qualified_argv"&&p.protocol!="open_only")return false;
    for(const auto& a:p.argv)if(!plain(a,32768))return false;
    return true;
}
}
Artifact capture_artifact(const string& name,Budget budget,const events::Cancel& cancel){
    stop(cancel);auto p=canonical_path(name);if(!budget.entries||!budget.bytes)bad("完整证据采集预算为空");
    if(fs::is_regular_file(p)){
        auto size=fs::file_size(p);if(!size||size>budget.bytes)bad("原始证据为空或超出完整指纹预算");
        auto id=events::file_identity(name);
        return {name,hash_file(p,size,id,cancel),ArtifactKind::file,size,1};
    }
    if(!fs::is_directory(p))bad("原始证据不是文件或目录");
    const auto rootTime=fs::last_write_time(p);auto rows=entries(p,budget,cancel);
    Json material=Json::array();uint64_t bytes=0;
    for(const auto& r:rows){
        stop(cancel);
        if(r.directory)material.push_back(Json{{"path",r.rel},{"kind","tree"}});
        else{
            bytes+=r.size;
            material.push_back(Json{{"path",r.rel},{"kind","file"},{"bytes",std::to_string(r.size)},{"sha256",hash_file(r.path,r.size,r.identity,cancel)}});
        }
    }
    if(!bytes||rootTime!=fs::last_write_time(p)||entries(p,budget,cancel)!=rows||fs::canonical(p)!=p)
        bad("原始证据目录为空、变化或不完整");
    return {name,sha256("svut.wave-jump.tree.v1\n"+material.dump()),ArtifactKind::tree,bytes,static_cast<unsigned>(rows.size())};
}
bool verify_artifact(const Artifact& expected,Budget budget,const events::Cancel& cancel)try{
    if(!digest(expected.sha256))return false;
    auto current=capture_artifact(expected.path,budget,cancel);
    return current.kind==expected.kind&&current.sha256==expected.sha256&&(!expected.bytes||expected.bytes==current.bytes)&&(!expected.entries||expected.entries==current.entries);
}catch(const std::exception&){return false;}
Json encode_source(const string& project,const Source& source){
    const auto root=canonical_path(project);check_source(root,source);
    Json doc={{"schema","svut.wave-jump.v1"},{"run",source.run},{"task",source.task},{"directory",source.directory},
        {"event_sha256",source.event_sha256},{"wave",artifact_json(root,source.wave)}};
    if(source.database)doc["database"]=artifact_json(root,*source.database);
    if(source.precision_fs)doc["precision_fs"]=std::to_string(*source.precision_fs);
    return doc;
}
Source decode_source(const string& project,const Json& doc,const string& run,const string& task,const string& directory,const string& eventSha){
    auto root=canonical_path(project);
    if(doc.at("schema")!="svut.wave-jump.v1"||doc.at("run")!=run||doc.at("task")!=task||doc.at("directory")!=directory||doc.at("event_sha256")!=eventSha)
        bad("波形证据不属于所选 run/task/日志指纹");
    Source source{run,task,directory,eventSha,artifact_from(root,doc.at("wave")),{},{}};
    if(doc.contains("database"))source.database=artifact_from(root,doc.at("database"));
    if(doc.contains("precision_fs"))source.precision_fs=json_number(doc.at("precision_fs"));
    check_source(root,source);return source;
}
string decimal_time(uint64_t fs,uint64_t factor){
    if(!unit(factor))bad("精确时间单位必须为十进制飞秒倍数");
    string out=std::to_string(fs/factor);auto remainder=fs%factor;
    if(remainder){auto decimal=std::to_string(remainder);auto digits=std::to_string(factor).size()-1;
        out+="."+string(digits-decimal.size(),'0')+decimal;while(out.back()=='0')out.pop_back();}
    return out;
}
std::optional<uint64_t> exact_ticks(uint64_t fs,uint64_t factor,uint64_t max){
    if(!factor||fs%factor||fs/factor>max)return {};return fs/factor;
}
Location inspect(const std::shared_ptr<const events::Index>& idx,uint64_t seq,const string& log,const Context& c,const events::Cancel& cancel){
    Location loc;loc.source=c.source;loc.log_path=log;
    try{
        stop(cancel);timeline::Model model(idx,timeline::Scope::deep);auto found=model.find(seq);if(!found)bad("未找到真实原始事件");
        auto selected=model.at(*found);if(!selected||!digest(idx->source.digest))bad("原始事件未核对");
        auto artifact=capture_artifact(log,log_budget,cancel);
        if(artifact.sha256!=idx->source.digest)bad("原日志完整 SHA 已变化");
        loc.log_sha256=artifact.sha256;loc.event=*selected;
        const auto original=!c.original_event_sha256.empty()?c.original_event_sha256:
            c.source?c.source->event_sha256:string{};
        if(!digest(original)||original!=artifact.sha256)bad("未绑定或不匹配原始日志全 SHA；当前快照不等于原始证据");
        loc.original_verified=true;
        if(timeline::sample_time(*selected))loc.actual_time_fs=selected->time_fs;
        if(c.window_from_fs&&c.window_to_fs&&*c.window_from_fs<=*c.window_to_fs){
            loc.window_from_fs=c.window_from_fs;
            loc.window_to_fs=c.window_to_fs;
        }
        if(!c.source){loc.reason=c.reason.empty()?"缺少原始全 SHA 波形证据":c.reason;resolve_hints(loc,c,{});}
        else{
            const auto& source=*c.source;
            auto wave=sv::path_from_utf8(source.wave.path);
            auto root=wave.parent_path().parent_path().parent_path().parent_path();
            check_source(root,source);
            const auto expected=root/"sim"/"log"/source.directory/("sim_"+source.task+".log");
            if(expected!=sv::path_from_utf8(log)||source.run!=selected->run||source.task!=selected->task||source.event_sha256!=artifact.sha256)
                bad("波形与所选 run/task/原始日志不相符");
            if(!verify_artifact(source.wave,wave_budget,cancel))bad("原波形完整指纹过期、缺失或超过预算");
            if(source.database&&!verify_artifact(*source.database,database_budget,cancel))bad("原配套设计数据库完整指纹已变化");
            stop(cancel);loc.wave_verified=true;
            std::optional<VcdHeader> header;
            if(extension(wave)==".vcd"){
                header=vcd_header(wave,cancel);
                loc.precision_fs=header->precision;
                if(source.precision_fs&&source.precision_fs!=loc.precision_fs)bad("原波形声明时间精度与历史记录冲突");
                // The header must have been read from the same full source.
                if(!verify_artifact(source.wave,wave_budget,cancel))bad("原波形在解析声明期间变化");
            }else loc.precision_fs=source.precision_fs;
            resolve_hints(loc,c,header);
            loc.reason="原始波形与事件完整指纹已核对";
            if(!loc.precision_fs)loc.reason+="；波形时间精度未采集，仅手工定位";
            if(!loc.actual_time_fs)loc.reason+="；实际采样时刻未采集";
        }
    }catch(const std::exception& e){
        loc.reason=e.what();loc.wave_verified=false;loc.precision_fs.reset();loc.hierarchy.clear();loc.unresolved.clear();
        if(loc.original_verified)resolve_hints(loc,c,{});
    }
    stop(cancel);loc.manual=manual_text(loc);return loc;
}
Profile parse_profile(const Json& doc){
    if(doc.at("schema")!="svut.wave-capability.v1")bad("未知查看器能力配置版本");
    Profile p;auto tool=text(doc,"viewer");
    if(tool=="uvd")p.viewer=Viewer::uvd;else if(tool=="verdi")p.viewer=Viewer::verdi;else if(tool=="gtkwave")p.viewer=Viewer::gtkwave;else bad("未知波形查看器");
    p.program=text(doc,"program");p.program_sha256=text(doc,"program_sha256");p.version=text(doc,"version");
    p.qualification=text(doc,"qualification");p.protocol=text(doc,"protocol");
    if(doc.contains("unit_fs"))p.unit_fs=json_number(doc.at("unit_fs"));
    if(doc.contains("argv"))p.argv=doc.at("argv").get<std::vector<string>>();
    if(!valid_profile(p))bad("查看器能力缺少版本、可执行全 SHA、实测资格或参数契约");
    return p;
}
LaunchPlan plan(const Location& loc,const Profile& p,const string& scriptPath,const string& signalPath,const string& receiptPath,const events::Cancel& cancel){
    LaunchPlan out;out.manual=loc.manual;
    try{
        stop(cancel);
        if(!loc.original_verified||!loc.wave_verified||!loc.source||!loc.event||!digest(loc.log_sha256))bad("没有已核对原始波形与事件，拒绝启动");
        const auto& source=*loc.source;auto ext=extension(sv::path_from_utf8(source.wave.path));
        if(!verify_artifact(source.wave,wave_budget,cancel)||(source.database&&!verify_artifact(*source.database,database_budget,cancel))||
           capture_artifact(loc.log_path,log_budget,cancel).sha256!=loc.log_sha256)
            bad("启动前原始波形/数据库/日志完整指纹已变化");
        if(!valid_profile(p))bad("未知查看器能力；请使用可复制手工定位信息");
        if(!verify_artifact({p.program,p.program_sha256,ArtifactKind::file,0,1},{256ull*1024*1024,1},cancel))
            bad("查看器可执行身份与已验证版本不匹配");
        if((p.viewer==Viewer::uvd&&(ext!=".usdb"||!source.database))||
           (p.viewer==Viewer::verdi&&ext!=".fsdb")||
           (p.viewer==Viewer::gtkwave&&(ext!=".vcd"&&ext!=".fst")))bad("查看器与原始波形格式/原数据库不匹配");
        if(p.protocol!="open_only"){
            if(!loc.actual_time_fs||!loc.precision_fs||!exact_ticks(*loc.actual_time_fs,*loc.precision_fs,std::numeric_limits<uint64_t>::max()))
                bad("原始波形与实际事件精度无法无损换算；手工定位");
            if(loc.hierarchy.empty()||!loc.unresolved.empty())bad("层级信号组不完整；手工定位");
            if(!plain(signalPath,32768)||!plain(receiptPath,32768))bad("缺少本次生成的安全临时路径");
            for(const auto& name:loc.hierarchy){if(!hierarchy_name(name))bad("无可靠层级信号路径");out.signal_file+=name+"\n";}
        }
        if(p.protocol=="gtkwave_tcl"){
            if(p.viewer!=Viewer::gtkwave||!plain(scriptPath,32768))bad("未知 GTKWave Tcl 资格");
            out.argv={"--dump",source.wave.path,"--script",scriptPath};
            out.script=gtkwave_script(loc,receiptPath);out.mode=Mode::jump;
        }else{
            std::optional<uint64_t> time,fromTime,toTime;
            if(p.protocol=="qualified_argv"){
                if(!p.unit_fs||!unit(*p.unit_fs)||(time=exact_ticks(*loc.actual_time_fs,*p.unit_fs))==std::nullopt)
                    bad("查看器已验证单位无法精确表示原始时间；手工定位");
                if(loc.window_from_fs&&loc.window_to_fs&&*loc.window_from_fs<=*loc.window_to_fs){
                    fromTime=exact_ticks(*loc.window_from_fs,*p.unit_fs);
                    toTime=exact_ticks(*loc.window_to_fs,*p.unit_fs);
                }else{
                    fromTime=time;toTime=time;
                }
            }
            std::set<string> seen;
            for(const auto& token:p.argv){
                if(token=="@wave@"){out.argv.push_back(source.wave.path);seen.insert(token);}
                else if(token=="@database@"&&source.database){out.argv.push_back(source.database->path);seen.insert(token);}
                else if(token=="@time@"&&time){out.argv.push_back(std::to_string(*time));seen.insert(token);}
                else if(token=="@from_time@"&&fromTime){out.argv.push_back(std::to_string(*fromTime));seen.insert(token);}
                else if(token=="@to_time@"&&toTime){out.argv.push_back(std::to_string(*toTime));seen.insert(token);}
                else if(token=="@signals@"&&time){out.argv.push_back(signalPath);seen.insert(token);}
                else if(token=="@receipt@"&&time){out.argv.push_back(receiptPath);seen.insert(token);}
                else if(token.find('@')!=token.npos)bad("未知能力参数占位符或缺少原始证据");
                else out.argv.push_back(token);
            }
            if(!seen.contains("@wave@")||(p.viewer==Viewer::uvd&&!seen.contains("@database@"))||
                (time&&(!seen.contains("@time@")||!seen.contains("@signals@"))))
                bad("已验证能力缺少波形/数据库/时间/信号组参数");
            out.mode=time?Mode::jump:Mode::open_only;
        }
        out.program=p.program;out.reason=out.mode==Mode::jump?"已构造精确版本的跳时/信号组请求，等待查看器实际回读":"仅打开已核对原始波形；请手工定位";
    }catch(const std::exception& e){out.mode=Mode::manual;out.program.clear();out.argv.clear();out.script.clear();out.signal_file.clear();out.reason=e.what();}
    stop(cancel);return out;
}
}
