#include "core/fixed_point.hpp"
#include "core/project.hpp"
#include <algorithm>
#include <bit>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace svut::fixed_point {
namespace {
using std::string;using V=std::string_view;
constexpr unsigned max_width=1024,max_intermediate=2048,max_work=8192;
[[noreturn]] void invalid(const string& what){throw std::invalid_argument(what);}
struct Fault {string status;};

// Portable exact bounded unsigned integer. No compiler-specific builtin 128-bit
// type, host double, long-double, locale-dependent parse, or external library.
struct U {
    std::vector<std::uint32_t> limb;
    U()=default;
    explicit U(std::uint32_t n){if(n)limb.push_back(n);}
    void trim(){while(!limb.empty()&&!limb.back())limb.pop_back();}
    unsigned size()const{return limb.empty()?0:unsigned(32*(limb.size()-1)+32-std::countl_zero(limb.back()));}
    bool zero()const{return limb.empty();}
    bool bit(unsigned p)const{return p/32<limb.size()&&((limb[p/32]>>(p%32))&1u);}
    void set(unsigned p){
        if(p>=max_work)invalid("exact intermediate exceeds bounded arithmetic budget");
        if(limb.size()<=p/32)limb.resize(p/32+1);
        limb[p/32]|=std::uint32_t(1)<<(p%32);
    }
    static U pow2(unsigned p){U r;r.set(p);return r;}
    int cmp(const U& b)const{
        if(limb.size()!=b.limb.size())return limb.size()<b.limb.size()?-1:1;
        for(size_t i=limb.size();i>0;--i)if(limb[i-1]!=b.limb[i-1])return limb[i-1]<b.limb[i-1]?-1:1;
        return 0;
    }
    U add(const U& b)const{
        U r;r.limb.resize(std::max(limb.size(),b.limb.size()));std::uint64_t carry=0;
        for(size_t i=0;i<r.limb.size();++i){
            const auto a=i<limb.size()?limb[i]:0u,other=i<b.limb.size()?b.limb[i]:0u;
            const auto sum=std::uint64_t(a)+other+carry;r.limb[i]=std::uint32_t(sum);carry=sum>>32;
        }
        if(carry)r.limb.push_back(std::uint32_t(carry));
        if(r.size()>max_work)invalid("integer addition exceeds arithmetic budget");
        return r;
    }
    U sub(const U& b)const{
        if(cmp(b)<0)throw std::logic_error("unsigned negative subtraction");
        U r=*this;std::uint64_t borrow=0;
        for(size_t i=0;i<limb.size();++i){
            const auto rhs=std::uint64_t(i<b.limb.size()?b.limb[i]:0u)+borrow;
            const auto a=std::uint64_t(limb[i]);
            r.limb[i]=std::uint32_t(a-rhs);borrow=a<rhs;
        }
        r.trim();return r;
    }
    U shl(unsigned n)const{
        if(zero())return {};
        if(size()+n>max_work)invalid("left shift exceeds arithmetic budget");
        U r;r.limb.resize(limb.size()+n/32);std::uint64_t carry=0;
        for(size_t i=0;i<limb.size();++i){
            const auto x=(std::uint64_t(limb[i])<<(n%32))|carry;
            r.limb[i+n/32]=std::uint32_t(x);carry=x>>32;
        }
        if(carry)r.limb.push_back(std::uint32_t(carry));
        return r;
    }
    U low(unsigned w)const{
        U r=*this;
        if(r.limb.size()>(w+31)/32)r.limb.resize((w+31)/32);
        if(w%32 && r.limb.size()==(w+31)/32)r.limb.back()&=(std::uint32_t(1)<<(w%32))-1;
        r.trim();return r;
    }
    U mul(const U& b)const{
        if(zero()||b.zero())return {};
        if(size()+b.size()>max_work+1)invalid("multiplication exceeds arithmetic budget");
        U r;r.limb.resize(limb.size()+b.limb.size());
        for(size_t i=0;i<limb.size();++i){
            std::uint64_t carry=0;
            for(size_t j=0;j<b.limb.size();++j){
                // The largest possible product+word+carry is 2^64-1.
                const auto x=std::uint64_t(limb[i])*b.limb[j]+r.limb[i+j]+carry;
                r.limb[i+j]=std::uint32_t(x);carry=x>>32;
            }
            r.limb[i+b.limb.size()]=std::uint32_t(carry);
        }
        r.trim();if(r.size()>max_work)invalid("multiplication exceeds arithmetic budget");return r;
    }
    std::pair<U,U> divmod(const U& den)const{
        if(den.zero())throw std::logic_error("integer division by zero");
        U q,r;
        for(unsigned i=size();i>0;--i){
            r=r.shl(1);if(bit(i-1))r=r.add(U(1));
            if(r.cmp(den)>=0){r=r.sub(den);q.set(i-1);}
        }
        return {std::move(q),std::move(r)};
    }
    std::pair<U,std::uint32_t> div_small(std::uint32_t d)const{
        U q=*this;std::uint64_t rem=0;
        for(size_t i=limb.size();i>0;--i){
            const auto v=(rem<<32)|limb[i-1];q.limb[i-1]=std::uint32_t(v/d);rem=v%d;
        }
        q.trim();return {std::move(q),std::uint32_t(rem)};
    }
    string decimal()const{
        if(zero())return "0";
        U q=*this;string digits;
        while(!q.zero()){
            auto [next,r]=q.div_small(10);digits.push_back(char('0'+r));q=std::move(next);
        }
        std::reverse(digits.begin(),digits.end());return digits;
    }
    string binary(unsigned w)const{
        string bits(w,'0');for(unsigned i=0;i<w;++i)if(bit(i))bits[w-1-i]='1';return bits;
    }
};
struct S {
    U mag;
    bool neg=false;
    S()=default;
    S(U m,bool n=false):mag(std::move(m)),neg(n&&!mag.zero()){}
    S opposite()const{return S(mag,!neg);}
    S add(const S& b)const{
        if(neg==b.neg)return S(mag.add(b.mag),neg);
        if(mag.cmp(b.mag)>=0)return S(mag.sub(b.mag),neg);
        return S(b.mag.sub(mag),b.neg);
    }
    S mul(const S& b)const{return S(mag.mul(b.mag),neg!=b.neg);}
    S shl(unsigned pos)const{return S(mag.shl(pos),neg);}
    static S from_bits(V raw){
        U n;bool unknown=false;
        for(unsigned i=0;i<raw.size();++i){
            char c=raw[raw.size()-1-i];
            if(c=='1')n.set(i);
            else if(c=='x'||c=='X'||c=='z'||c=='Z')unknown=true;
            else if(c!='0')invalid("operand is not an exact-width four-state bit string");
        }
        if(unknown)throw Fault{"UNKNOWN"};
        return raw.front()=='1'?S(U::pow2(unsigned(raw.size())).sub(n),true):S(std::move(n));
    }
    U raw(unsigned w)const{
        auto n=mag.low(w);
        return neg&&!n.zero()?U::pow2(w).sub(n):n;
    }
};

bool ident(const string& s){
    auto letter=[](char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||c=='_';};
    if(s.empty()||s.size()>64||!letter(s.front()))return false;
    return std::all_of(s.begin()+1,s.end(),[&](char c){return letter(c)||(c>='0'&&c<='9');});
}
void keys(const J& obj,std::initializer_list<const char*> want,const string& at){
    if(!obj.is_object()||obj.size()!=want.size())invalid(at+" has missing or unknown keys");
    for(auto k:want)if(!obj.contains(k))invalid(at+" missing "+k);
}
unsigned number(const J& obj,const char* field,unsigned ceiling){
    const auto& v=obj.at(field);
    if(!v.is_number_unsigned()&&(!v.is_number_integer()||v.get<std::int64_t>()<0))
        invalid(string(field)+" requires unsigned integer");
    const auto n=v.get<std::uint64_t>();if(n>ceiling)invalid(string(field)+" exceeds limit");
    return unsigned(n);
}
string str(const J& obj,const char* field){
    if(!obj.at(field).is_string())invalid(string(field)+" must be a string");
    return obj.at(field).get<string>();
}
Format format(const J& obj,unsigned max){
    auto w=number(obj,"width",max),f=number(obj,"fraction",max);
    if(!w||f>=w||str(obj,"encoding")!="twos-complement")invalid("explicit two's-complement W>=1 and 0<=F<W required");
    return {w,f};
}
struct Quant {Format fmt;string round,overflow;};
Quant quant_decl(const J& j,unsigned max,const string& truncate){
    keys(j,{"width","fraction","encoding","round","overflow","truncate"},"quantizer");
    Quant q{format(j,max),str(j,"round"),str(j,"overflow")};
    if((q.round!="RNE"&&q.round!="RTZ"&&q.round!="Floor")||
       (q.overflow!="reject"&&q.overflow!="saturate"&&q.overflow!="wrap")||
       str(j,"truncate")!=truncate)invalid("round/overflow/truncate must be explicitly supported at this stage");
    return q;
}
U decimal_digits(V digits){
    if(digits.empty()||digits.size()>1024)invalid("nonempty bounded decimal digits required");
    U n;for(char c:digits){if(c<'0'||c>'9')invalid("invalid exact decimal");n=n.mul(U(10)).add(U(std::uint32_t(c-'0')));}
    return n;
}
U absolute_ticks(V text,unsigned f){
    const auto dot=text.find('.');
    if(dot==V::npos)return decimal_digits(text).shl(f);
    if(dot==0||dot+1==text.size()||text.find('.',dot+1)!=V::npos)invalid("absolute tolerance is a nonnegative plain decimal string");
    const auto before=text.substr(0,dot),after=text.substr(dot+1);
    if(before.size()+after.size()>1024)invalid("absolute tolerance exceeds decimal budget");
    U den(1);for(size_t i=0;i<after.size();++i)den=den.mul(U(10));
    auto n=decimal_digits(before).mul(den).add(decimal_digits(after));
    return n.shl(f).divmod(den).first; // integer distance <= real threshold, exact floor
}
U tolerance(Format f,const J& j){
    if(!f.width||f.width>max_width||f.fraction>=f.width)invalid("invalid fixed-point format");
    const auto m=str(j,"mode");U result;
    if(m=="ulp"){keys(j,{"mode","ulp"},"tolerance");result=decimal_digits(str(j,"ulp"));}
    else if(m=="absolute"){keys(j,{"mode","absolute"},"tolerance");result=absolute_ticks(str(j,"absolute"),f.fraction);}
    else if(m=="both"||m=="either"){
        keys(j,{"mode","absolute","ulp"},"tolerance");
        auto a=absolute_ticks(str(j,"absolute"),f.fraction),b=decimal_digits(str(j,"ulp"));
        result=(m=="both"?(a.cmp(b)<=0):(a.cmp(b)>=0))?std::move(a):std::move(b);
    }else invalid("unsupported tolerance mode");
    return result;
}
struct Operand {string id;Format fmt;};
struct Stage {string id,op,lhs,rhs;Quant intermediate,result;};
struct Spec {
    std::vector<Operand> operands;std::vector<Stage> stages;
    std::map<string,Format> formats;string output;J tol;U threshold;
};
Spec parse(const J& j){
    keys(j,{"schema","operands","stages","output","on_unknown","on_divide_zero","tolerance"},"fixed-point declaration");
    if(str(j,"schema")!="svut.fixed-point.v1"||str(j,"on_unknown")!="fail"||str(j,"on_divide_zero")!="fail")
        invalid("only F07 v1 and fail-closed X/Z or divide-by-zero are supported");
    const auto& operands=j.at("operands");const auto& stages=j.at("stages");
    if(!operands.is_array()||operands.empty()||operands.size()>16||!stages.is_array()||stages.empty()||stages.size()>32)
        invalid("1..16 operands and 1..32 ordered arithmetic stages required");
    Spec out;
    auto insert=[&](const string& id,Format f){if(!ident(id)||!out.formats.emplace(id,f).second)invalid("invalid/duplicate value id "+id);};
    for(const auto& row:operands){
        keys(row,{"id","width","fraction","encoding"},"operand");
        auto id=str(row,"id");auto f=format(row,max_width);insert(id,f);out.operands.push_back({id,f});
    }
    for(const auto& row:stages){
        keys(row,{"id","op","lhs","rhs","sign_extension","intermediate","result"},"stage");
        Stage s{str(row,"id"),str(row,"op"),str(row,"lhs"),str(row,"rhs"),
            quant_decl(row.at("intermediate"),max_intermediate,"after_operation"),
            quant_decl(row.at("result"),max_width,"after_intermediate")};
        if((s.op!="add"&&s.op!="sub"&&s.op!="mul"&&s.op!="div")||str(row,"sign_extension")!="sign"||
           !out.formats.contains(s.lhs)||!out.formats.contains(s.rhs))invalid("operation, topological operands, or sign extension invalid");
        insert(s.id,s.result.fmt);out.stages.push_back(std::move(s));
    }
    out.output=str(j,"output");
    if(!std::any_of(out.stages.begin(),out.stages.end(),[&](const auto& s){return s.id==out.output;}))
        invalid("output must name a declared stage");
    out.tol=j.at("tolerance");out.threshold=tolerance(out.formats.at(out.output),out.tol);
    return out;
}

S quantize(S numerator,U denominator,int frac,const Quant& q){
    const int shift=int(q.fmt.fraction)-frac;
    if(shift>=0)numerator=numerator.shl(unsigned(shift));else denominator=denominator.shl(unsigned(-shift));
    auto [value,rem]=numerator.mag.divmod(denominator);
    if(!rem.zero()){
        const auto twice=rem.shl(1);
        const auto cmp=twice.cmp(denominator);
        if((q.round=="Floor"&&numerator.neg)||(q.round=="RNE"&&(cmp>0||(cmp==0&&value.bit(0)))))
            value=value.add(U(1));
    }
    const auto boundary=U::pow2(q.fmt.width-1);
    const auto limit=numerator.neg?boundary:boundary.sub(U(1));
    if(value.cmp(limit)>0){
        if(q.overflow=="reject")throw Fault{"OVERFLOW"};
        if(q.overflow=="saturate")value=limit;
        // Wrap consumes exact signed magnitude bits at the declared width;
        // subsequent operations observe the resulting sign, not the old sign.
        else return S::from_bits(S(value,numerator.neg).raw(q.fmt.width).binary(q.fmt.width));
    }
    return S(std::move(value),numerator.neg);
}
struct Value {S raw;Format fmt;};
Value stage_eval(const Stage& step,const Value& a,const Value& b,J& report){
    S numerator;U denominator(1);int fraction=0;
    if(step.op=="add"||step.op=="sub"){
        fraction=int(std::max(a.fmt.fraction,b.fmt.fraction));
        const auto left=a.raw.shl(unsigned(fraction)-a.fmt.fraction);
        const auto right=b.raw.shl(unsigned(fraction)-b.fmt.fraction);
        numerator=left.add(step.op=="sub"?right.opposite():right);
    }else if(step.op=="mul"){
        numerator=a.raw.mul(b.raw);fraction=int(a.fmt.fraction+b.fmt.fraction);
    }else{
        if(b.raw.mag.zero())throw Fault{"DIVIDE_ZERO"};
        numerator=S(a.raw.mag,a.raw.neg!=b.raw.neg);denominator=b.raw.mag;
        fraction=int(a.fmt.fraction)-int(b.fmt.fraction);
    }
    auto intermediate=quantize(numerator,denominator,fraction,step.intermediate);
    auto output=quantize(intermediate,U(1),int(step.intermediate.fmt.fraction),step.result);
    report.push_back({{"id",step.id},{"intermediate",intermediate.raw(step.intermediate.fmt.width).binary(step.intermediate.fmt.width)},
        {"expected",output.raw(step.result.fmt.width).binary(step.result.fmt.width)}});
    return {std::move(output),step.result.fmt};
}
void validate_bits(V bits,Format f){
    if(bits.size()!=f.width||bits.find_first_not_of("01xXzZ")!=V::npos)invalid("bit value must contain exactly W symbols 0/1/X/Z");
}
// Derive a proof-sized work vector for this declaration, including every
// aligned operand, full product, scaled numerator/denominator, tie remainder,
// signed distance and each declared boundary. Add guard bits for sign, carry
// and twice the remainder; no implicit narrowing before named quantizers.
unsigned work_width(const Spec& p){
    unsigned work=p.formats.at(p.output).width+3;
    for(const auto& o:p.operands)work=std::max(work,o.fmt.width+3);
    for(const auto& s:p.stages){
        const auto a=p.formats.at(s.lhs),b=p.formats.at(s.rhs);
        unsigned n=0,d=1;int frac=0;
        if(s.op=="add"||s.op=="sub"){
            frac=int(std::max(a.fraction,b.fraction));
            n=std::max(a.width+unsigned(frac)-a.fraction,b.width+unsigned(frac)-b.fraction)+1;
        }else if(s.op=="mul"){n=a.width+b.width;frac=int(a.fraction+b.fraction);}
        else {n=a.width;d=b.width;frac=int(a.fraction)-int(b.fraction);}
        const int shift=int(s.intermediate.fmt.fraction)-frac;
        if(shift>=0)n+=unsigned(shift);else d+=unsigned(-shift);
        const int finalShift=int(s.result.fmt.fraction)-int(s.intermediate.fmt.fraction);
        const unsigned nextNumerator=s.intermediate.fmt.width+unsigned(std::max(0,finalShift));
        const unsigned nextDenominator=1+unsigned(std::max(0,-finalShift));
        work=std::max({work,n+4,d+4,nextNumerator+4,nextDenominator+4,
                       s.intermediate.fmt.width+3,s.result.fmt.width+3});
    }
    if(work>max_work)invalid("generated SystemVerilog work width exceeds budget");
    return work;
}
string sv_round(const string& s){return s=="RNE"?"0":s=="RTZ"?"1":"2";}
string sv_overflow(const string& s){return s=="reject"?"0":s=="saturate"?"1":"2";}
string emit_quant(const string& target,const string& input,const string& den,int frac,const Quant& q,unsigned work){
    std::ostringstream o;
    o<<"    q=fp_quant("<<input<<","<<den<<","<<int(q.fmt.fraction)-frac<<","<<q.fmt.width<<","<<sv_round(q.round)<<","<<sv_overflow(q.overflow)<<");\n"
      <<"    if (q["<<work<<"] !== 1'b0) return {3'd3, {"<<"OUT_W{1'bx}}};\n"
      <<"    "<<target<<"=$signed(q["<<work-1<<":0]);\n";
    return o.str();
}
} // namespace

Comparison compare(Format f,V expected,V actual,const J& declaration){
    const auto threshold=tolerance(f,declaration);
    validate_bits(expected,f);validate_bits(actual,f);
    Comparison result;result.threshold_ulp=threshold.decimal();
    try{
        const auto a=S::from_bits(expected),b=S::from_bits(actual);
        const auto diff=a.add(b.opposite()).mag;
        result.known=true;result.match=diff.cmp(threshold)<=0;result.status=result.match?"MATCH":"DIFF";
        result.difference_ulp=diff.decimal();
    }catch(const Fault&){result.status="UNKNOWN";}
    return result;
}
Format output_format(const J& declaration){const auto p=parse(declaration);return p.formats.at(p.output);}
J operand_formats(const J& declaration){
    const auto p=parse(declaration);J rows=J::array();
    for(const auto& v:p.operands)rows.push_back({{"id",v.id},{"width",v.fmt.width},{"fraction",v.fmt.fraction},{"encoding","twos-complement"}});
    return rows;
}
J evaluate(const J& declaration,const J& inputs){
    const auto p=parse(declaration);const auto f=p.formats.at(p.output);
    if(!inputs.is_object()||inputs.size()!=p.operands.size())invalid("exact operand identity set required");
    for(const auto& o:p.operands){
        if(!inputs.contains(o.id)||!inputs.at(o.id).is_string())invalid("missing operand "+o.id);
        validate_bits(inputs.at(o.id).get_ref<const string&>(),o.fmt);
    }
    J out={{"schema","svut.fixed-point.result.v1"},{"declaration_sha256",sha256(declaration.dump())},
           {"width",f.width},{"fraction",f.fraction},{"expected",nullptr},{"stages",J::array()}};
    try{
        std::map<string,Value> values;
        for(const auto& operand:p.operands)
            values.emplace(operand.id,Value{S::from_bits(inputs.at(operand.id).get_ref<const string&>()),operand.fmt});
        for(const auto& step:p.stages)values.emplace(step.id,stage_eval(step,values.at(step.lhs),values.at(step.rhs),out["stages"]));
        out["expected"]=values.at(p.output).raw.raw(f.width).binary(f.width);out["status"]="OK";
    }catch(const Fault& fail){out["status"]=fail.status;}
    return out;
}
std::string generate_sv(const J& declaration){
    const auto p=parse(declaration);
    const auto out=p.formats.at(p.output);const auto work=work_width(p);
    std::ostringstream o;
    o<<"// Generated from svut.fixed-point.v1 declaration SHA256 "<<sha256(declaration.dump())<<"\n"
      <<"// status 0=known, 1=X/Z, 2=divide-by-zero, 3=declared overflow\n"
      <<"package svut_fixed_point_pkg;\n  localparam int OUT_W="<<out.width<<";\n"
      <<"  localparam int WORK_W="<<work<<";\n"
      <<R"sv(
  typedef logic signed [WORK_W-1:0] wide_t;
  // Quantization scale is explicit. The denominator supplied here is positive.
  function automatic logic [WORK_W:0] fp_quant(input wide_t numerator, denominator,
      input integer scale, width, round_mode, overflow_mode);
    wide_t mag, den, value, remn, lim, signed_value, boundary, mask;
    bit neg;
    neg=numerator<0;
    mag=neg ? -numerator : numerator;
    den=denominator;
    if(scale>=0) mag=mag<<<scale;
    else den=den<<<(-scale);
    value=mag/den;
    remn=mag%den;
    if(remn!=0) begin
      if((round_mode==2 && neg) ||
         (round_mode==0 && ((remn<<<1)>den || ((remn<<<1)==den && value[0]))))
        value=value+1;
    end
    boundary=wide_t'(1)<<<(width-1);
    lim=neg?boundary:boundary-1;
    if(value>lim) begin
      if(overflow_mode==0) return {1'b1,{WORK_W{1'bx}}};
      if(overflow_mode==1) value=lim;
    end
    signed_value=neg ? -value : value;
    // Exactly the declared width is retained. Extend the selected sign bit.
    mask=(wide_t'(1)<<<width)-1;
    signed_value=signed_value & mask;
    if(signed_value[width-1]) signed_value=signed_value | ~mask;
    return {1'b0,signed_value};
  endfunction
)sv";
    o<<"  function automatic logic [OUT_W+2:0] fp_eval(";
    for(size_t i=0;i<p.operands.size();++i){
        if(i)o<<", ";
        o<<"input logic ["<<p.operands[i].fmt.width-1<<":0] arg_"<<i;
    }
    o<<");\n    wide_t numerator, denominator, intermediate;\n    logic [WORK_W:0] q;\n";
    std::map<string,string> names;
    unsigned index=0;
    for(const auto& [id,f]:p.formats){names[id]="v_"+std::to_string(index++);o<<"    wide_t "<<names[id]<<";\n";}
    for(size_t i=0;i<p.operands.size();++i){
        o<<"    if ((^arg_"<<i<<") === 1'bx) return {3'd1, {OUT_W{1'bx}}};\n";
        o<<"    "<<names.at(p.operands[i].id)<<"=$signed(arg_"<<i<<");\n";
    }
    for(const auto& s:p.stages){
        const auto a=p.formats.at(s.lhs),b=p.formats.at(s.rhs);
        const auto& lhs=names.at(s.lhs);const auto& rhs=names.at(s.rhs);
        int fraction=0;
        if(s.op=="add"||s.op=="sub"){
            fraction=int(std::max(a.fraction,b.fraction));
            o<<"    numerator=("<<lhs<<"<<<"<<fraction-int(a.fraction)<<") "<<(s.op=="add"?"+":"-")<<" ("<<rhs<<"<<<"<<fraction-int(b.fraction)<<"); denominator=1;\n";
        }else if(s.op=="mul"){
            fraction=int(a.fraction+b.fraction);o<<"    numerator="<<lhs<<"*"<<rhs<<"; denominator=1;\n";
        }else{
            fraction=int(a.fraction)-int(b.fraction);
            o<<"    if ("<<rhs<<"==0) return {3'd2,{OUT_W{1'bx}}};\n"
              <<"    numerator=("<<rhs<<"<0)?-"<<lhs<<":"<<lhs<<"; denominator=("<<rhs<<"<0)?-"<<rhs<<":"<<rhs<<";\n";
        }
        o<<emit_quant("intermediate","numerator","denominator",fraction,s.intermediate,work)
         <<emit_quant(names.at(s.id),"intermediate","wide_t'(1)",int(s.intermediate.fmt.fraction),s.result,work);
    }
    // Sufficiently huge declared tolerance is mathematically equivalent to
    // max representable distance for a fixed output width; preserve exact
    // threshold in C++ result, clamp only generated comparator literal.
    const auto maxDiff=U::pow2(out.width).sub(U(1));
    const auto limited=p.threshold.cmp(maxDiff)>0?maxDiff:p.threshold;
    o<<"    return {3'd0,"<<names.at(p.output)<<"[OUT_W-1:0]};\n  endfunction\n"
      <<"  function automatic logic [1:0] fp_compare(input logic [OUT_W-1:0] expected, actual);\n"
      <<"    wide_t a,b,d;\n"
      <<"    if ((^expected)===1'bx || (^actual)===1'bx) return 2'd2;\n"
      <<"    a=$signed(expected); b=$signed(actual); d=(a<b)?(b-a):(a-b);\n"
      <<"    return d<=wide_t'({1'b0,"<<out.width<<"'b"<<limited.binary(out.width)<<"}) ? 2'd0 : 2'd1;\n"
      <<"  endfunction\nendpackage\n";
    return o.str();
}
} // namespace svut::fixed_point
