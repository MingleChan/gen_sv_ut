#include "core/scenario_shrink.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace svut::shrink {
using V=std::string_view;using std::string;
namespace {
[[noreturn]] void bad(V why){throw std::invalid_argument(string(why));}
constexpr V hex="0123456789abcdef";
unsigned nibble(char c){auto n=hex.find(c);if(n==V::npos)bad("noncanonical original MEMH digit");return static_cast<unsigned>(n);}
bool bit(V row,unsigned offset){return (nibble(row[row.size()-1-offset/4])>>(offset%4))&1u;}
string field_hex(V row,unsigned offset,unsigned width){
    string out("0x");for(unsigned n=(width+3)/4;n;--n){unsigned x=0;for(unsigned b=0;b<4;++b)
        if(4*(n-1)+b<width&&bit(row,offset+4*(n-1)+b))x|=1u<<b;out+=hex[x];}return out;
}
struct Field {string name;unsigned off=0,width=0;};
struct Decoded {
    std::vector<V> rows;
    std::vector<Field> data;
    unsigned width=0,active=0,reset=0,wait=0,marker=0,valid=0,ready=0;
    std::set<string> request;
    string response;
    explicit Decoded(const scenarios::Bundle& b){
        const auto& l=b.layout;
        if(l.at("schema_minor")!=0||l.at("handshake").at("mode")!="ordered_untagged")
            bad("R04 requires reconstructable static S13 ordered_untagged single-channel scene; dynamic, tagged and opaque timing are not supported");
        width=l.at("word_bits").get<unsigned>();const auto digits=(width+3)/4;
        if(width<19||width>scenarios::max_word_bits)bad("invalid concrete row width");
        bool a=false,r=false,w=false,m=false,v=false,rr=false;
        auto req=l.at("handshake").at("request_valid").get<string>();
        response=l.at("handshake").at("response_ready").get<string>();
        request.insert(req);
        for(const auto& p:l.at("handshake").at("request_payload"))request.insert(p.get<string>());
        for(const auto& f:l.at("fields")){
            auto off=f.at("offset").get<unsigned>(),n=f.at("width").get<unsigned>();auto role=f.at("role").get<string>();
            if(!n||off>=width||n>width-off)bad("invalid concrete pin range");
            if(role=="data"){
                auto name=f.at("name").get<string>();data.push_back({name,off,n});
                if(req==name&&n==1){valid=off;v=true;}
                if(response==name&&n==1){ready=off;rr=true;}
            }else if(role=="reset_active"&&n==1){reset=off;r=true;}
            else if(role=="drive_slot"&&n==1){active=off;a=true;}
            else if(role=="wait_limit"&&n==16){wait=off;w=true;}
            else if(role=="row_present"&&n==1){marker=off;m=true;}
            else bad("unsupported concrete vector field");
        }
        if(!(a&&r&&w&&m&&v&&rr))bad("missing physical row ownership fields");
        V raw=b.memh;
        while(!raw.empty()){
            auto n=raw.find('\n');if(n!=digits)bad("original concrete row width mismatch");
            auto row=raw.substr(0,n);raw.remove_prefix(n+1);
            for(char c:row)nibble(c);
            if(!bit(row,marker))bad("original concrete row marker missing");
            rows.push_back(row);
            if(rows.size()>scenarios::max_cycles)bad("concrete reduction row budget exceeded");
        }
        if(rows.empty()||rows.size()!=l.at("total_cycles").get<unsigned>())bad("original concrete row count mismatch");
    }
    unsigned wait_limit(V row)const{
        unsigned n=0;for(unsigned i=0;i<16;++i)if(bit(row,wait+i))n|=1u<<i;return n;
    }
    bool offer(V row)const{return !bit(row,reset)&&bit(row,active)&&bit(row,valid);}
    bool safe_nonrequest(V row)const{
        // Explicit fragment declaration is not permission to drop active
        // controls. Conservative subset: only a normal ready response,
        // request payload/valid and zero non-request sideband values.
        for(const auto& f:data)if(!request.contains(f.name)&&f.name!=response)
            for(unsigned i=0;i<f.width;++i)if(bit(row,f.off+i))return false;
        return bit(row,ready);
    }
    string line(V row)const{
        string out="reset="+std::to_string(bit(row,reset))+" active="+std::to_string(bit(row,active))+
            " wait="+std::to_string(wait_limit(row));
        for(const auto& f:data)out+=" pin."+f.name+"="+field_hex(row,f.off,f.width);
        return out+'\n';
    }
};
void shape(const J& j,std::initializer_list<V> names){
    if(!j.is_object()||j.size()!=names.size())bad("invalid shrink declaration object");
    for(auto name:names)if(!j.contains(string(name)))bad("missing shrink declaration field "+string(name));
}
unsigned number(const J& j,V key,unsigned max){
    const auto& n=j.at(string(key));
    if(!n.is_number_unsigned()||n.get<uint64_t>()>max)bad("invalid shrink range "+string(key));return n.get<unsigned>();
}
string text(const J& j,V key,unsigned max,bool allow_empty=false){
    const auto& n=j.at(string(key));if(!n.is_string())bad("invalid shrink declaration text");
    auto s=n.get<string>();if((!allow_empty&&s.empty())||s.size()>max||s.find('\0')!=s.npos)bad("invalid shrink declaration text");return s;
}
}
Plan parse(const scenarios::Bundle& b,const J& spec){
    Decoded d(b);
    shape(spec,{"schema","layout_sha256","fragments"});
    if(spec.at("schema")!="svut.scenario.shrink.plan.v1"||spec.at("layout_sha256")!=b.layout.at("layout_sha256"))
        bad("shrink plan must bind exact original layout");
    const auto& fragments=spec.at("fragments");
    if(!fragments.is_array()||fragments.empty()||fragments.size()>d.rows.size())bad("invalid fragment count");
    Plan plan;plan.rows=static_cast<unsigned>(d.rows.size());
    plan.reconstructable_requests.resize(plan.rows);
    std::vector<bool> protected_rows(plan.rows);bool prefix=true;
    for(unsigned i=0;i<plan.rows;++i){
        if(bit(d.rows[i],d.reset))prefix=true;
        if(d.offer(d.rows[i])){prefix=false;plan.reconstructable_requests[i]=d.wait_limit(d.rows[i])!=0;}
        if(prefix||bit(d.rows[i],d.reset))protected_rows[i]=true;
    }
    if(std::none_of(plan.reconstructable_requests.begin(),plan.reconstructable_requests.end(),[](bool x){return x;}))
        bad("R04 original requires at least one reconstructable physical request");
    std::map<string,unsigned> ids;
    std::vector<std::vector<string>> dependencies;
    unsigned end=0;
    for(const auto& row:fragments){
        shape(row,{"id","first","last","protected","requires","reason"});
        Fragment f;f.id=text(row,"id",128);
        if(!std::all_of(f.id.begin(),f.id.end(),[](char c){return sv::word(c)||c=='-'||c=='.';})||
           !ids.emplace(f.id,static_cast<unsigned>(plan.fragments.size())).second)bad("invalid/duplicate fragment id");
        f.first=number(row,"first",plan.rows-1);f.last=number(row,"last",plan.rows-1);
        if(f.first<end||f.last<f.first)bad("fragment ranges must be sorted, nonoverlapping and complete");
        end=f.last+1;
        if(!row.at("protected").is_boolean())bad("protected must be explicit boolean");
        f.protected_unit=row.at("protected").get<bool>();f.reason=text(row,"reason",1024,!f.protected_unit);
        const auto& req=row.at("requires");if(!req.is_array()||req.size()>fragments.size())bad("invalid dependency list");
        std::set<string> unique;std::vector<string> deps;
        for(const auto& ref:req){
            if(!ref.is_string()||!unique.insert(ref.get<string>()).second)bad("invalid/duplicate fragment dependency");
            deps.push_back(ref.get<string>());
        }
        if(!f.protected_unit){
            unsigned offers=0;
            for(unsigned i=f.first;i<=f.last;++i){
                auto word=d.rows[i];
                if(protected_rows[i]||!d.safe_nonrequest(word))bad("fragment crosses initialization/reset/recovery or non-request control: "+f.id);
                if(d.offer(word)){
                    if(!d.wait_limit(word))bad("removable request must have bounded ready wait: "+f.id);
                    ++offers;
                }else if(bit(word,d.active)||bit(word,d.valid)||d.wait_limit(word))
                    bad("fragment has partial or non-reconstructable request: "+f.id);
            }
            if(offers!=1)bad("fragment must contain exactly one complete bounded request: "+f.id);
        }
        plan.fragments.push_back(std::move(f));dependencies.push_back(std::move(deps));
    }
    for(unsigned i=0;i<plan.fragments.size();++i)for(const auto& name:dependencies[i]){
        auto it=ids.find(name);
        if(it==ids.end()||it->second>=i)bad("dependency must be an explicitly earlier fragment: "+name);
        plan.fragments[i].requires_ids.push_back(it->second);
    }
    return plan;
}
Selection original(const Plan& p){return Selection(p.fragments.size());}
std::vector<unsigned> removable(const Plan& p,const Selection& s){
    if(s.size()!=p.fragments.size())bad("invalid shrink selection");
    std::vector<unsigned> r;for(unsigned i=0;i<s.size();++i)if(!s[i]&&!p.fragments[i].protected_unit)r.push_back(i);return r;
}
std::optional<Selection> erase(const Plan& p,const Selection& current,const std::vector<unsigned>& request,string* blocked){
    auto deny=[&](const char* reason)->std::optional<Selection>{if(blocked)*blocked=reason;return {};};
    if(current.size()!=p.fragments.size())bad("invalid shrink selection");
    Selection result=current;
    for(auto i:request){if(i>=result.size()||p.fragments[i].protected_unit)return deny("PROTECTED_UNIT");result[i]=true;}
    // Topological (explicit earlier source order) dependencies ensure one pass
    // computes full deletion closure without a cycle or hidden retry.
    for(unsigned i=0;i<result.size();++i){
        if(std::any_of(p.fragments[i].requires_ids.begin(),p.fragments[i].requires_ids.end(),[&](unsigned dep){return result[dep];}))result[i]=true;
        if(result[i]&&p.fragments[i].protected_unit)return deny("PROTECTED_DEPENDENCY");
    }
    if(result==current)return deny("NO_CHANGE");
    // A sequence with no complete reconstructable request cannot exercise
    // any independent P08/F06 obligation. It is not a legal reduction and
    // must not masquerade as PASS or an indeterminate single-deletion trial.
    const auto kept=kept_rows(p,result);
    if(std::none_of(kept.begin(),kept.end(),[&](unsigned r){return p.reconstructable_requests.at(r);}))
        return deny("NO_RECONSTRUCTABLE_REQUEST");
    if(blocked)blocked->clear();
    return result;
}
std::vector<unsigned> kept_rows(const Plan& p,const Selection& s){
    if(s.size()!=p.fragments.size())bad("invalid shrink selection");
    std::vector<bool> removed(p.rows);
    for(unsigned i=0;i<s.size();++i)if(s[i]){
        if(p.fragments[i].protected_unit)bad("attempt to delete protected fragment");
        for(unsigned r=p.fragments[i].first;r<=p.fragments[i].last;++r)removed[r]=true;
    }
    std::vector<unsigned> kept;for(unsigned r=0;r<p.rows;++r)if(!removed[r])kept.push_back(r);return kept;
}
scenarios::Bundle materialize(const std::filesystem::path& project,const scenarios::Bundle& origin,const std::vector<unsigned>& kept){
    Decoded d(origin);if(kept.empty())bad("empty candidate");
    string source,expected;unsigned previous=0;bool first=true;
    for(auto r:kept){
        if(r>=d.rows.size()||(!first&&r<=previous))bad("candidate rows must be a stable ordered subset");
        first=false;previous=r;auto line=d.line(d.rows[r]);
        if(source.size()+line.size()>1024*1024)bad("concrete candidate source exceeds bounded size");
        source+=line;expected+=d.rows[r];expected+='\n';
    }
    auto candidate=scenarios::compile(project,source,origin.layout.at("seed").get<string>());
    if(candidate.layout.at("schema_minor")!=0||candidate.layout.at("project_id")!=origin.layout.at("project_id")||
       candidate.layout.at("compile_identity")!=origin.layout.at("compile_identity")||candidate.layout.at("ir_sha256")!=origin.layout.at("ir_sha256")||
       candidate.layout.at("parameter_identity")!=origin.layout.at("parameter_identity")||candidate.memh!=expected)
        bad("candidate concrete bytes or project/parameter identity changed");
    return candidate;
}
}
