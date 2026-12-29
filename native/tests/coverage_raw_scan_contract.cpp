#include "sim/coverage_capture.hpp"
#include "core/project.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>
#include <string>
using namespace svut;
void check(bool value,const char* msg){if(!value)throw std::runtime_error(msg);}
template<class F>void reject(F fn,const char* msg){
    bool failed=false;try{fn();}catch(const std::exception&){failed=true;}check(failed,msg);
}
int main()try{
    using coverage::detail::scan_raw;
    // CRLF split across exactly one chunk boundary, followed by END and an
    // unterminated trailer. Digest includes every raw CR and trailer byte,
    // while the view delivered to parser contains normalized line text.
    std::string longline(65535,'a');
    std::string original=longline+"\r\n[SVUT_COVERAGE_END_V1] COUNT=0\r\npost-END-tail";
    std::vector<std::string> lines;
    std::istringstream truth(original);
    auto hashed=scan_raw(truth,sha256(original),[&](std::string_view x){lines.emplace_back(x);});
    check(hashed==sha256(original),"exact raw CRLF/trailer digest");
    check(lines.size()==3&&lines[0]==longline&&lines[1]=="[SVUT_COVERAGE_END_V1] COUNT=0"&&lines[2]=="post-END-tail","normalized bounded parser lines");
    // Deterministic transient mutation model: even if both disk pre/post
    // hashes refer to original, the actual analyzed stream contains a
    // different byte of identical length during its scan.
    auto changed=original;changed[12]='b';
    bool sawChanged=false;
    std::istringstream altered(changed);
    reject([&]{scan_raw(altered,sha256(original),[&](std::string_view x){if(x.size()>12&&x[12]=='b')sawChanged=true;});},"same-size consumed data mutation must reject");
    check(sawChanged,"analysis really consumed different bytes before rejection");
    auto alteredTail=original;alteredTail.back()='Z';std::istringstream tail(alteredTail);
    reject([&]{scan_raw(tail,sha256(original),[](auto){});},"post-END byte mutation must reject");
    std::istringstream bounded("12345");
    reject([&]{scan_raw(bounded,sha256("12345"),[](auto){},4);},"actual stream growth beyond byte budget");
    std::string huge(65537,'x');std::istringstream oversized(huge);
    reject([&]{scan_raw(oversized,sha256(huge),[](auto){});},"oversized actual line rejected");
    std::cout<<"C01/C02 consumed-byte SHA: CRLF boundary, mutated same-size data and trailer, streamed byte/line cap PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
