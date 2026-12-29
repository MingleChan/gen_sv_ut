// Independent plugin fixture for the public F09 C ABI. No SVUT implementation
// headers except the ABI contract; arithmetic uses 32-bit words and carry.
#include "core/dpi_model_abi.h"
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <new>
#include <stdexcept>
#include <vector>

#ifndef F09_MODEL_BITS
#define F09_MODEL_BITS 129
#endif
#ifdef F09_DEPENDENCY
extern "C" unsigned f09_fixture_dep(unsigned);
#endif
namespace {
constexpr std::uint32_t bits=F09_MODEL_BITS, words=(bits+31)/32;
constexpr std::uint32_t top_mask=(bits%32)?((std::uint32_t{1}<<(bits%32))-1u):~std::uint32_t{0};
struct State { std::vector<std::uint32_t> acc=std::vector<std::uint32_t>(words,0); };
// Preview and generation must not execute a chosen dynamic library's
// constructor. The test checks the marker before first real create().
struct Loaded { Loaded(){
#if defined(F09_NO_QUERY) && defined(F09_DEPENDENCY)
    // This collision fixture deliberately has no model query export, but
    // the constructor genuinely calls its dependency. Otherwise -O2 drops
    // the unreachable static API table and the linker --as-needed removes
    // DT_NEEDED, testing DEPENDENCY_UNUSED instead of symbol origin.
    if(f09_fixture_dep(31)!=31)std::abort();
#endif
    if(const char* path=std::getenv("F09_FIXTURE_LOADED"))std::ofstream(path)<<"loaded\n";
} } loaded;
int32_t create(void** out) noexcept {
    if(!out)return 23;
#ifdef F09_DEPENDENCY
    if(f09_fixture_dep(31)!=31)return 30;
#endif
    try { *out=new State; return 0; } catch(...) { *out=nullptr;return 24; }
}
int32_t reset(void* p) noexcept {
    if(!p)return 25;
    auto& a=static_cast<State*>(p)->acc;for(auto& w:a)w=0;return 0;
}
int32_t step(void* p,std::uint32_t in_bits,const svut_dpi_word_v1* in,
             std::uint32_t out_bits,svut_dpi_word_v1* out) {
    if(!p||!in||!out||in_bits!=bits||out_bits!=bits)return 26;
#ifdef F09_THROW_STEP
    throw std::runtime_error("fixture model exception");
#endif
#ifdef F09_STATUS_STEP
    return 27;
#endif
    if((in[words-1].aval|in[words-1].bval)&~top_mask)return 28;
    // An explicitly defined fixture behavior on unknown input: echo raw
    // 4-state bits unchanged and do NOT update arithmetic state.
    bool unknown=false;for(unsigned i=0;i<words;++i)unknown|=in[i].bval!=0;
    if(unknown)for(unsigned i=0;i<words;++i)out[i]=in[i];
    else {
        auto& a=static_cast<State*>(p)->acc;
        std::uint64_t carry=0;
        for(unsigned i=0;i<words;++i){
            std::uint64_t sum=std::uint64_t(a[i])+in[i].aval+carry;
            a[i]=std::uint32_t(sum);carry=sum>>32;
            if(i+1==words)a[i]&=top_mask;
            out[i]={a[i],0};
        }
    }
#ifdef F09_BAD_PADDING
    if(bits%32)out[words-1].bval|=~top_mask;
#endif
    return 0;
}
int32_t destroy(void* p) noexcept {if(!p)return 29;delete static_cast<State*>(p);return 0;}
const svut_dpi_model_v1 model={sizeof(svut_dpi_model_v1),
#ifdef F09_BAD_ABI
    2,
#else
    1,
#endif
    32,0,bits,bits,
#ifdef F09_BAD_SIGNATURE
    "different-fixture-v1",
#else
    "independent-accumulator-v1",
#endif
    create,reset,step,destroy};
}
#ifndef F09_NO_QUERY
extern "C" SVUT_DPI_EXPORT const svut_dpi_model_v1* svut_dpi_query_v1(void) {return &model;}
#endif
