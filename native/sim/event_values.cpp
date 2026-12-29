#include "sim/event_values.hpp"
#include <algorithm>
#include <stdexcept>

namespace svut::event_values {
namespace {
using std::string;
using std::string_view;
bool unknown(char c) {return c=='x'||c=='z';}
bool unknown(std::optional<char> c) {return c&&unknown(*c);}
std::optional<char> at(const std::optional<string>& value,std::size_t offset) {
    return value?std::optional<char>((*value)[offset]):std::nullopt;
}
bool valid(const std::optional<string>& value,std::size_t width,string_view alphabet) {
    return !value||(value->size()==width&&value->find_first_not_of(alphabet)==string::npos);
}

// Exact decimal arithmetic bounded by the original 1024 bits. Operands
// are canonical unsigned digit strings, not floating-point approximations.
void decimal_multiply_add(string& digits,unsigned factor,unsigned carry) {
    for(auto i=digits.rbegin();i!=digits.rend();++i){
        const unsigned n=unsigned(*i-'0')*factor+carry;
        *i=char('0'+n%10);carry=n/10;
    }
    while(carry){digits.insert(digits.begin(),char('0'+carry%10));carry/=10;}
}
string magnitude(string_view bits) {
    string value="0";
    for(char bit:bits)decimal_multiply_add(value,2,unsigned(bit-'0'));
    return value;
}
string twos_magnitude(string_view bits) {
    // Negative N-bit two's complement -> invert the N actual bits and add
    // one. No sign extension from zero-padded display nibbles.
    string value(bits);
    for(char& bit:value)bit=bit=='1'?'0':'1';
    for(auto i=value.rbegin();i!=value.rend();++i){
        if(*i=='0'){*i='1';break;}
        *i='0';
    }
    return magnitude(value);
}
string decimal_value(string_view bits,bool signed_value,unsigned fraction) {
    const bool negative=signed_value&&bits.front()=='1';
    auto digits=negative?twos_magnitude(bits):magnitude(bits);
    // N / 2^F == (N * 5^F) / 10^F. This exact terminating expansion
    // handles even 1024 fractional bits and the most-negative operand.
    if(fraction&&digits!="0"){
        for(unsigned f=0;f<fraction;f++)decimal_multiply_add(digits,5,0);
        if(digits.size()<=fraction)digits.insert(0,fraction+1-digits.size(),'0');
        digits.insert(digits.size()-fraction,1,'.');
        while(digits.back()=='0')digits.pop_back();
        if(digits.back()=='.')digits.pop_back();
    }
    if(negative&&digits!="0")digits.insert(digits.begin(),'-');
    return digits;
}
string hex_value(string_view bits,unsigned pad) {
    string padded(pad,'0');padded+=bits;
    string result="0x";
    for(std::size_t off=0;off<padded.size();off+=4) {
        const string_view group(padded.data()+off,4);
        if(group.find_first_not_of("01")==group.npos) {
            unsigned nibble=0;
            for(char c:group)nibble=nibble*2+unsigned(c-'0');
            result+="0123456789ABCDEF"[nibble];
        }else if(group=="xxxx")result+='X';
        else if(group=="zzzz")result+='Z';
        else {
            // Hex cannot express heterogeneous four-state nibbles. Keep
            // all four bits exactly, including separately declared pad.
            result+='[';result+=group;result+=']';
        }
    }
    return result;
}
}

Analysis analyze(const events::Event& event) {
    Analysis out;
    out.source={event.run,event.task,event.domain,event.channel,event.field,event.kind,event.result,event.region,
        event.seq,event.epoch,event.tick,event.time_fs,event.input_seq,event.beat};
    out.width=event.width;
    if(!event.width){
        if(event.expected||event.actual||event.mask){
            out.state=State::invalid;out.reason="value without a recorded width";
        }else{out.reason="original width was not recorded";}
        return out;
    }
    if(*event.width==0){out.state=State::invalid;out.reason="zero-width event value";return out;}
    if(*event.width>max_width){
        out.state=State::unsupported_width;out.reason="original width exceeds D03 1024-bit display limit";
        return out;
    }
    const auto width=static_cast<std::size_t>(*event.width);
    if(!valid(event.expected,width,"01xz")||!valid(event.actual,width,"01xz")||!valid(event.mask,width,"01")){
        out.state=State::invalid;out.reason="malformed original bits or compare mask";
        return out;
    }
    // The Event parser already enforces this, but the public analysis API
    // also refuses a fabricated mask/partial value in a comparison event.
    if((event.kind=="COMPARE"||event.kind=="OBSERVE")&&
       (!event.expected||!event.actual||!event.mask||event.mask->find('1')==string::npos)){
        out.state=State::invalid;out.reason="invalid comparison evidence";
        return out;
    }
    out.state=State::ready;
    out.expected=event.expected;out.actual=event.actual;out.mask=event.mask;
    out.bits.reserve(width);
    auto& counts=out.counts;
    for(std::size_t pos=0;pos<width;++pos) {
        const auto offset=width-1-pos;
        BitDetail bit;
        bit.position=static_cast<std::uint32_t>(pos);
        bit.expected=at(out.expected,offset);bit.actual=at(out.actual,offset);bit.mask=at(out.mask,offset);
        bit.raw_unknown=unknown(bit.expected)||unknown(bit.actual);
        bit.raw_missing=!bit.expected||!bit.actual;
        bit.raw_known_difference=!bit.raw_unknown&&!bit.raw_missing&&bit.expected!=bit.actual;
        counts.raw_unknown+=bit.raw_unknown;
        counts.raw_missing+=bit.raw_missing;
        counts.raw_known_difference+=bit.raw_known_difference;
        if(!bit.mask) {
            bit.state=BitState::mask_missing;
            counts.mask_missing++;
        } else if(*bit.mask=='0') {
            bit.state=BitState::masked;
            counts.masked++;
            counts.masked_unknown+=bit.raw_unknown;
            counts.masked_known_difference+=bit.raw_known_difference;
        }else{
            counts.selected++;
            if(bit.raw_missing) {bit.state=BitState::operand_missing;counts.missing++;}
            else if(bit.raw_unknown) {bit.state=BitState::unknown;counts.unknown++;}
            else if(bit.raw_known_difference){bit.state=BitState::known_difference;counts.known_difference++;}
            else {bit.state=BitState::known_equal;counts.known_equal++;}
        }
        out.bits.push_back(bit);
    }
    return out;
}

Formatted format(const Analysis& value,Operand operand,Format mode,unsigned fraction) {
    Formatted out;out.width=value.width;
    if(value.state!=State::ready){
        out.state=value.state==State::unsupported_width?FormatState::unsupported:
                  value.state==State::missing_width?FormatState::missing:FormatState::invalid;
        out.reason=value.reason;
        return out;
    }
    if(!value.width||!*value.width||*value.width>max_width){
        out.state=FormatState::invalid;out.reason="invalid analysis width";return out;
    }
    const auto& bits=operand==Operand::expected?value.expected:operand==Operand::actual?value.actual:value.mask;
    const bool numeric=mode==Format::unsigned_decimal||mode==Format::signed_decimal||mode==Format::signed_q;
    if(operand==Operand::mask&&numeric){
        out.state=FormatState::invalid;out.reason="a comparison mask is displayed only in HEX/BIN";return out;
    }
    if(mode==Format::signed_q&&fraction>*value.width){
        out.state=FormatState::invalid;out.reason="fractional bits must be within the original width";return out;
    }
    if(mode==Format::signed_q)out.fractional_bits=fraction;
    if(!bits){out.reason="original operand was not recorded";return out;}
    if(!valid(bits,static_cast<std::size_t>(*value.width),operand==Operand::mask?"01":"01xz")){
        out.state=FormatState::invalid;out.reason="malformed analyzed value";return out;
    }
    out.has_unknown=bits->find_first_of("xz")!=string::npos;
    if(numeric&&out.has_unknown){
        out.state=FormatState::unknown_value;
        out.reason="raw value contains X/Z; numerical display unavailable";
        return out;
    }
    out.state=FormatState::available;
    switch(mode){
    case Format::hex:
        out.left_padding=static_cast<std::uint32_t>((4-*value.width%4)%4);
        out.text=hex_value(*bits,out.left_padding);break;
    case Format::binary:out.text="0b"+*bits;break;
    case Format::unsigned_decimal:out.text=decimal_value(*bits,false,0);break;
    case Format::signed_decimal:out.text=decimal_value(*bits,true,0);break;
    case Format::signed_q:out.text=decimal_value(*bits,true,fraction);break;
    default:out.state=FormatState::invalid;out.reason="unsupported format";break;
    }
    return out;
}
}
