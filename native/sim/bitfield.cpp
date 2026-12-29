#include "sim/bitfield.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include <algorithm>
#include <charconv>
#include <set>
#include <stdexcept>
namespace svut::bitfield {
namespace {
using J=nlohmann::json;
using std::string;
using std::string_view;
using I=std::int64_t;
constexpr I integral_limit=1'000'000'000;
constexpr unsigned depth_limit=32;
struct Problem:std::runtime_error{
    State state;
    Problem(State s,const string& msg):std::runtime_error(msg),state(s){}
};
[[noreturn]] void invalid(const string& s){throw Problem(State::invalid,s);}
[[noreturn]] void unsupported(const string& s){throw Problem(State::unsupported,s);}
[[noreturn]] void unresolved(const string& s){throw Problem(State::unresolved,s);}
I bounded(I n){if(n < -integral_limit || n > integral_limit)unsupported("constant exceeds bounded integer range");return n;}
bool letter(char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='_';}
bool digit(char c){return c>='0'&&c<='9';}
bool wordchar(char c){return letter(c)||digit(c)||c=='$';}
bool ident(string_view w){return !w.empty()&&letter(w.front())&&std::all_of(w.begin()+1,w.end(),wordchar);}
bool qualified(string_view w,const string_view separator){
    if(w.empty()||w.size()>512)return false;
    for(;;){auto p=w.find(separator);if(!ident(w.substr(0,p)))return false;
        if(p==w.npos)return true;
        w.remove_prefix(p+separator.size());}
}
string context_digest(const Context& c){
    if(c.owner.empty()||c.parameter_identity.empty()||c.owner.size()>4096||c.parameter_identity.size()>4096||
       c.parameters.size()>4096)invalid("missing/oversized parameter provenance");
    for(const auto& [k,v]:c.parameters){if(!qualified(k,"::"))invalid("invalid parameter name");bounded(v);}
    return sha256(J{{"owner",c.owner},{"parameter_identity",c.parameter_identity},{"values",c.parameters}}.dump());
}
J field_json(const Field& f){
    return {{"name",f.name},{"type",f.type},{"msb",f.msb},{"lsb",f.lsb},
            {"decl_left",f.decl_left},{"decl_right",f.decl_right},{"signed",f.is_signed}};
}
J fields_json(const std::vector<Field>& fields) {
    J j=J::array();for(const auto& f:fields)j.push_back(field_json(f));return j;
}
J payload(const Descriptor& d){
    return {{"schema","svut.bitfield.v1"},{"mode",d.mode},{"target",d.target},
        {"raw",d.raw},{"width",d.width},{"fields",fields_json(d.fields)},
        {"type_sha256",d.type_digest},{"parameter_sha256",d.parameter_digest}};
}
void validate_fields(unsigned width,const std::vector<Field>& fields){
    if(width==0||width>event_values::max_width)invalid("bus width must be 1..1024");
    if(fields.empty()||fields.size()>width)invalid("field list empty or too large");
    std::vector<bool> used(width,false);std::set<string> names;
    for(const auto& f:fields){
        if(!qualified(f.name,".")||!names.insert(f.name).second)invalid("invalid or duplicate field: "+f.name);
        if(f.lsb>f.msb||f.msb>=width)invalid("out-of-range field: "+f.name);
        if(f.decl_left < -integral_limit || f.decl_left > integral_limit ||
           f.decl_right < -integral_limit || f.decl_right > integral_limit ||
           (f.decl_left>f.decl_right?f.decl_left-f.decl_right:f.decl_right-f.decl_left)!=I(f.msb-f.lsb))
            invalid("declaration width mismatch: "+f.name);
        for(unsigned bit=f.lsb;bit<=f.msb;++bit){if(used[bit])invalid("overlapping field: "+f.name);used[bit]=true;}
    }
    for(auto it=names.begin();it!=names.end();++it){
        const auto child=names.lower_bound(*it+".");
        if(child!=names.end()&&child->starts_with(*it+"."))invalid("leaf/parent name collision: "+*it);
    }
    if(std::find(used.begin(),used.end(),false)!=used.end())invalid("unmapped hole in bus");
}
void finish(Descriptor& d,const Context& c){
    validate_fields(d.width,d.fields);
    d.parameter_digest=context_digest(c);
    d.type_digest=sha256(J{{"mode",d.mode},{"target",d.target},{"source_sha256",sha256(d.raw)},
        {"width",d.width},{"fields",fields_json(d.fields)}}.dump());
    d.state=State::ready;
}
void fail(Descriptor& d,State state,const string& why){
    d.state=state;d.reason=why;d.width=0;d.fields.clear();d.type_digest.clear();d.parameter_digest.clear();
}
struct Token {string text;std::size_t offset;};
std::vector<Token> tokenize(string_view source){
    if(source.size()>source_limit)unsupported("descriptor exceeds 1 MiB source limit");
    std::vector<Token> out;
    for(std::size_t p=0;p<source.size();){
        const auto first=p;const char c=source[p];
        if(c==' '||c=='\t'||c=='\r'||c=='\n'||c=='\f'){++p;continue;}
        if(source.substr(p,2)=="//"){p=source.find('\n',p+2);if(p==source.npos)break;continue;}
        if(source.substr(p,2)=="/*"){auto end=source.find("*/",p+2);if(end==source.npos)invalid("unterminated comment");p=end+2;continue;}
        if(letter(c)){while(++p<source.size()&&wordchar(source[p])){}}
        else if(digit(c)||c=='\''){while(++p<source.size()&&(wordchar(source[p])||source[p]=='\'')){}}
        else if(source.substr(p,2)=="::"||source.substr(p,2)=="<<"||source.substr(p,2)==">>"){p+=2;}
        else {++p;}
        out.push_back({string(source.substr(first,p-first)),first});
        if(out.size()>65536)unsupported("too many declaration tokens");
    }
    out.push_back({"",source.size()});return out;
}
struct Type {unsigned width=0;bool signed_type=false;std::vector<Field> leaves;};
Type scalar(unsigned width,bool sign,I left,I right,const string& type){
    return {width,sign,{{"",type,width-1,0,left,right,sign}}};
}
class Parser {
    std::vector<Token> tokens;
    std::size_t p=0;
    const Context& context;
    std::map<string,Type> named;
    std::map<string,I> constants;
    string scope;
    unsigned nesting=0;
    struct Guard {
        Parser& parser;
        explicit Guard(Parser& x):parser(x){if(++parser.nesting>depth_limit)unsupported("descriptor nesting exceeds 32");}
        ~Guard(){--parser.nesting;}
    };
    const string& peek()const{return tokens[p].text;}
    bool accept(string_view s){if(!s.empty()&&peek()==s){++p;return true;}return false;}
    string take(){if(peek().empty())invalid("unexpected end of declaration");return tokens[p++].text;}
    void expect(string_view s){if(!accept(s))invalid("expected '"+string(s)+"' at byte "+std::to_string(tokens[p].offset));}
    string name(){auto n=take();if(!ident(n))unsupported("unsupported identifier '"+n+"'");return n;}
    string key(const string& n)const{return scope.empty()?n:scope+"::"+n;}
    string ref(){string id=name();while(accept("::"))id+="::"+name();return id;}
    const Type& lookup(const string& n)const {
        if(auto it=named.find(key(n));it!=named.end())return it->second;
        if(auto it=named.find(n);it!=named.end())return it->second;
        unsupported("unsupported or unknown packed type '"+n+"'");
    }
    I constant(const string& n)const {
        // Explicit overrides are values supplied in the pinned context.
        if(auto it=context.parameters.find(key(n));it!=context.parameters.end())return bounded(it->second);
        if(auto it=context.parameters.find(n);it!=context.parameters.end())return bounded(it->second);
        if(auto it=constants.find(key(n));it!=constants.end())return it->second;
        if(auto it=constants.find(n);it!=constants.end())return it->second;
        unresolved("unresolved range parameter '"+n+"'");
    }
    struct Num {I value;bool sized=false;};
    Num literal(string w){
        w.erase(std::remove(w.begin(),w.end(),'_'),w.end());
        int base=10;unsigned width=0;bool signed_value=false;
        auto apos=w.find('\'');string vals=w;
        if(apos!=string::npos){
            if(!apos)unsupported("unsized fill or type cast in range");
            auto r=std::from_chars(w.data(),w.data()+apos,width);
            if(r.ec!=std::errc()||r.ptr!=w.data()+apos||width==0||width>63)unsupported("unsupported sized integral constant");
            auto i=apos+1;if(i<w.size()&&(w[i]=='s'||w[i]=='S')){signed_value=true;++i;}
            if(i==w.size())invalid("missing integral base");
            switch(w[i++]){case 'b':case 'B':base=2;break;case 'o':case 'O':base=8;break;
              case 'd':case 'D':base=10;break;case 'h':case 'H':base=16;break;default:unsupported("unsupported integral base");}
            vals=w.substr(i);
        }
        std::uint64_t n=0;auto r=std::from_chars(vals.data(),vals.data()+vals.size(),n,base);
        if(r.ec!=std::errc()||r.ptr!=vals.data()+vals.size())unsupported("unknown/non-integral range constant '"+w+"'");
        if(width){
            const auto limit=std::uint64_t{1}<<width;
            if(n>=limit)unsupported("sized constant would truncate");
            if(signed_value&&(n&(limit>>1))){
                const auto mag=limit-n;
                if(mag>std::uint64_t(integral_limit))unsupported("signed range constant too large");
                return {-I(mag),true};
            }
        }
        if(n>std::uint64_t(integral_limit))unsupported("range constant too large");
        return {I(n),width!=0};
    }
    Num primary(){
        Guard g(*this);
        if(accept("+")||peek()=="-"){
            const bool negative=peek()=="-";
            if(negative)take();
            auto value=primary();if(value.sized)unsupported("sized literal arithmetic requires SV elaboration");
            if(negative)value.value=bounded(-value.value);return value;
        }
        if(accept("(")){auto v=expression();expect(")");return v;}
        if(ident(peek()))return {constant(ref()),false};
        if(!peek().empty()&&(digit(peek()[0])||peek()[0]=='\''))return literal(take());
        unsupported("unsupported constant expression at byte "+std::to_string(tokens[p].offset));
    }
    static int precedence(const string& op){
        if(op=="<<"||op==">>")return 1;
        if(op=="+"||op=="-")return 2;
        if(op=="*"||op=="/"||op=="%")return 3;
        return 0;
    }
    Num expression(int min=1){
        Guard g(*this);auto left=primary();
        while(precedence(peek())>=min){
            auto op=take();auto right=expression(precedence(op)+1);
            if(left.sized||right.sized)unsupported("sized literal arithmetic requires SV elaboration");
            auto& l=left.value;const auto r=right.value;
            if(op=="+")l=bounded(l+r);
            else if(op=="-")l=bounded(l-r);
            else if(op=="*")l=bounded(l*r);
            else if(op=="/"||op=="%"){if(!r)invalid("division by zero in range");l=op=="/"?l/r:l%r;}
            else {
                if(l<0||r<0||r>29)unsupported("unsupported signed or oversized shift");
                if(op=="<<")l=bounded(l*(I{1}<<r));else l>>=r;
            }
        }
        return left;
    }
    std::pair<I,I> range(){
        expect("[");auto left=expression();expect(":");auto right=expression();expect("]");
        if(peek()=="[")unsupported("multiple packed dimensions");
        return {left.value,right.value};
    }
    Type type(){
        Guard g(*this);
        if(accept("struct")){
            if(!accept("packed"))unsupported("unpacked struct");
            bool sign=accept("signed");if(!sign)accept("unsigned");
            expect("{");
            struct Member{string name;Type type;};std::vector<Member> members;
            std::set<string> names;unsigned total=0;
            while(!accept("}")){
                if(peek().empty())invalid("unterminated packed struct");
                const auto member=type();
                do{
                    auto field=name();if(!names.insert(field).second)invalid("duplicate member '"+field+"'");
                    if(peek()=="[")unsupported("unpacked member array");
                    if(total+member.width>event_values::max_width)unsupported("packed width exceeds 1024");
                    total+=member.width;members.push_back({field,member});
                }while(accept(","));
                expect(";");
            }
            if(!total)invalid("empty packed struct");
            Type result{total,sign,{}};unsigned end=total;
            for(const auto& m:members){
                end-=m.type.width;
                for(auto f:m.type.leaves){
                    f.name=m.name+(f.name.empty()?"":"."+f.name);
                    f.lsb+=end;f.msb+=end;result.leaves.push_back(std::move(f));
                }
            }
            return result;
        }
        if(accept("enum")){
            auto base=peek()=="{"?scalar(32,true,31,0,"int"):type();
            if(base.leaves.size()!=1||!base.leaves.front().name.empty())unsupported("non-scalar enum base");
            expect("{");std::set<string> labels;
            do{
                auto label=name();if(!labels.insert(label).second)invalid("duplicate enum label");
                if(peek()=="[")unsupported("enum name range");
                if(accept("="))(void)expression();
            }while(accept(","));
            expect("}");base.leaves.front().type="enum "+base.leaves.front().type;
            return base;
        }
        auto n=ref();
        const bool vector=n=="logic"||n=="bit"||n=="reg";
        unsigned width=vector?1u:n=="byte"?8u:n=="shortint"?16u:(n=="int"||n=="integer")?32u:n=="longint"?64u:n=="time"?64u:0u;
        if(!width){
            auto result=lookup(n);
            if(peek()=="["||peek()=="signed"||peek()=="unsigned")unsupported("additional modifiers on typedef");
            if(result.leaves.size()==1&&result.leaves.front().name.empty())result.leaves.front().type=n;
            return result;
        }
        bool sign=!vector&&n!="time";
        if(accept("signed"))sign=true;else if(accept("unsigned"))sign=false;
        I left=width-1,right=0;
        if(peek()=="["){
            if(!vector)unsupported("packed dimension on atom type");
            auto r=range();left=r.first;right=r.second;
            const auto size=(left>right?left-right:right-left)+1;
            if(size>I(event_values::max_width))unsupported("packed width exceeds 1024");
            width=unsigned(size);
        }
        return scalar(width,sign,left,right,n);
    }
    void parameter(){
        const bool local=take()=="localparam";
        // Restrict declaration arithmetic to the signed int subset; reject
        // widths/unsigned rules that would require full SV elaboration.
        if(peek()=="int"||peek()=="integer"){take();if(accept("unsigned"))unsupported("unsigned parameter needs elaboration");accept("signed");}
        auto n=name();expect("=");
        auto num=expression();auto value=num.value;
        if(num.sized)unsupported("sized parameter expression needs elaboration");
        auto full=key(n);
        if(!local){
            auto it=context.parameters.find(full);
            if(it==context.parameters.end())it=context.parameters.find(n);
            if(it!=context.parameters.end())value=bounded(it->second);
        }else if(context.parameters.contains(full)||context.parameters.contains(n))invalid("localparam cannot be overridden: "+n);
        if(!constants.emplace(full,value).second)invalid("duplicate parameter '"+n+"'");
        expect(";");
    }
public:
    Parser(string_view raw,const Context& c):tokens(tokenize(raw)),context(c){}
    void declarations(){
        while(!peek().empty()){
            if(accept("package")){
                if(!scope.empty())unsupported("nested package");
                scope=name();expect(";");
            }else if(accept("endpackage")){
                if(scope.empty())invalid("endpackage without package");
                if(accept(":")&&name()!=scope)invalid("endpackage name mismatch");
                scope.clear();accept(";");
            }else if(peek()=="parameter"||peek()=="localparam")parameter();
            else if(accept("typedef")){
                auto t=type();auto n=name();if(peek()=="[")unsupported("unpacked typedef");
                expect(";");
                if(!named.emplace(key(n),std::move(t)).second)invalid("duplicate typedef '"+n+"'");
            }else unsupported("unsupported declaration token '"+peek()+"' at byte "+std::to_string(tokens[p].offset));
        }
        if(!scope.empty())invalid("unterminated package");
    }
    std::vector<string> types(){
        declarations();std::vector<string> out;
        for(const auto& [name,definition]:named)out.push_back(name);
        return out;
    }
    Type parse(const string& target){
        if(!qualified(target,"::"))invalid("invalid type name");
        declarations();
        auto it=named.find(target);
        if(it==named.end()&&target.find("::")==string::npos){
            for(auto i=named.begin();i!=named.end();++i)if(i->first.ends_with("::"+target)){
                if(it!=named.end())invalid("ambiguous type name '"+target+"'");
                it=i;
            }
        }
        if(it==named.end())unresolved("type '"+target+"' not found");
        auto result=it->second;
        for(auto& f:result.leaves)if(f.name.empty())f.name=target.substr(target.find_last_of(':')==string::npos?0:target.find_last_of(':')+1);
        return result;
    }
};
}
Descriptor parse_sv(string_view raw,string_view target,const Context& c){
    Descriptor d;d.mode="sv";d.target=string(target);d.raw=string(raw);
    try{
        context_digest(c);
        auto t=Parser(raw,c).parse(d.target);d.width=t.width;d.fields=std::move(t.leaves);
        finish(d,c);
    }catch(const Problem& e){fail(d,e.state,e.what());}
    catch(const std::exception& e){fail(d,State::invalid,e.what());}
    return d;
}
TypeInventory sv_types(string_view raw,const Context& c){
    TypeInventory out;
    try{
        context_digest(c);out.names=Parser(raw,c).types();
        if(out.names.empty())unresolved("no typedef declarations in selected source");
        out.state=State::ready;
    }catch(const Problem& e){out.state=e.state;out.reason=e.what();out.names.clear();}
    catch(const std::exception& e){out.state=State::invalid;out.reason=e.what();out.names.clear();}
    return out;
}
Descriptor manual_descriptor(unsigned width,const std::vector<ManualField>& fields,const Context& c){
    Descriptor d;d.mode="manual";d.target="manual";d.width=width;
    try{
        if(fields.size()>event_values::max_width)invalid("too many manual fields");
        for(const auto& f:fields)d.fields.push_back({f.name,"manual",f.msb,f.lsb,I(f.msb),I(f.lsb),f.is_signed});
        finish(d,c);
    }catch(const Problem& e){fail(d,e.state,e.what());}
    catch(const std::exception& e){fail(d,State::invalid,e.what());}
    return d;
}
std::string export_descriptor(const Descriptor& d){
    if(d.state!=State::ready)throw std::invalid_argument("cannot export invalid descriptor");
    auto j=payload(d);j["descriptor_sha256"]=sha256(j.dump());
    auto bytes=j.dump(2);if(bytes.size()>descriptor_limit)throw std::invalid_argument("descriptor too large");
    return bytes;
}
Descriptor import_descriptor(string_view bytes,const Context& c,string_view current_source){
    Descriptor d;
    try{
        if(bytes.size()>descriptor_limit)invalid("descriptor too large");
        auto j=ir::parse(bytes,"bitfield descriptor");
        if(j.at("schema")!="svut.bitfield.v1")invalid("unsupported descriptor schema");
        const auto pin=j.at("descriptor_sha256");j.erase("descriptor_sha256");
        if(pin!=sha256(j.dump()))invalid("descriptor digest mismatch");
        if(j.at("parameter_sha256")!=context_digest(c))invalid("parameter identity changed; old mapping invalid");
        const auto mode=j.at("mode").get<string>();
        if(mode=="sv"){
            d.raw=j.at("raw").get<string>();
            if(current_source.empty()||sha256(current_source)!=sha256(d.raw))invalid("current type source differs or is not supplied");
            d=parse_sv(current_source,j.at("target").get<string>(),c);
        }else if(mode=="manual"){
            const auto& rows=j.at("fields");if(!rows.is_array()||rows.size()>event_values::max_width)invalid("invalid manual field array");
            if(!j.at("width").is_number_unsigned()||j.at("width").get<std::uint64_t>()>event_values::max_width)invalid("invalid manual width");
            std::vector<ManualField> rules;
            for(const auto& f:rows){
                if(!f.at("lsb").is_number_unsigned()||!f.at("msb").is_number_unsigned()||
                   f.at("lsb").get<std::uint64_t>()>=event_values::max_width||f.at("msb").get<std::uint64_t>()>=event_values::max_width)
                    invalid("manual bit out of range");
                rules.push_back({f.at("name").get<string>(),f.at("msb").get<unsigned>(),f.at("lsb").get<unsigned>(),f.at("signed").get<bool>()});
            }
            d=manual_descriptor(j.at("width").get<unsigned>(),rules,c);
        }else invalid("unsupported descriptor kind");
        if(d.state!=State::ready)return d;
        if(payload(d)!=j)invalid("descriptor fields/type digest differ from current declarations");
    }catch(const Problem& e){fail(d,e.state,e.what());}
    catch(const std::exception& e){fail(d,State::invalid,e.what());}
    return d;
}
std::int64_t decl_index(const Field& f,unsigned position){
    if(position<f.lsb||position>f.msb)throw std::out_of_range("bit outside field");
    const I delta=position-f.lsb;
    return f.decl_right+(f.decl_left>=f.decl_right?delta:-delta);
}
Decoded decode(const Descriptor& d,const event_values::Analysis& original){
    Decoded result;result.source=original.source;
    if(d.state!=State::ready){result.state=d.state;result.reason=d.reason;return result;}
    if(original.state!=event_values::State::ready||original.width!=d.width){result.reason="selected event width or evidence does not match descriptor";return result;}
    try{
        validate_fields(d.width,d.fields);
        if(original.bits.size()!=d.width)invalid("original bit analysis incomplete");
        for(const auto& f:d.fields){
            auto slice=[&](const std::optional<string>& v)->std::optional<string>{
                if(!v)return {};if(v->size()!=d.width)invalid("original evidence width mismatch");
                return v->substr(d.width-1-f.msb,f.msb-f.lsb+1);
            };
            events::Event local;
            // A read-only slice, not a new COMPARE event or verdict.
            local.width=f.msb-f.lsb+1;local.expected=slice(original.expected);local.actual=slice(original.actual);local.mask=slice(original.mask);
            auto detail=event_values::analyze(local);detail.source=original.source;
            if(detail.state!=event_values::State::ready)invalid("malformed sliced evidence");
            result.fields.push_back({f,std::move(detail)});
        }
        result.state=State::ready;
    }catch(const Problem& e){result.fields.clear();result.state=e.state;result.reason=e.what();}
    return result;
}
const DecodedField* field_at(const Decoded& d,unsigned position){
    if(d.state!=State::ready)return nullptr;
    for(const auto& f:d.fields)if(position>=f.field.lsb&&position<=f.field.msb)return &f;
    return nullptr;
}
}
