// Exercise the *generated* DPI bridge directly with the actual simulator
// svdpi.h. This is required for raw X/Z proof because Verilator is two-state.
// It is an adapter-host check, not an actual four-state SV simulator claim.
#include <svdpi.h>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
extern "C" void* svut_dpi_create(int*);
extern "C" int svut_dpi_reset(void*);
extern "C" int svut_dpi_step(void*,const svLogicVecVal*,svLogicVecVal*);
extern "C" int svut_dpi_destroy(void*);
extern "C" const char* svut_dpi_error();
#define REQUIRE(x) do{if(!(x)){std::cerr<<"F09 failed "<<#x<<" line="<<__LINE__<<" error="<<(svut_dpi_error()?svut_dpi_error():"")<<'\n'; return 1;}}while(false)
int main(int argc,char**argv){
    constexpr unsigned words=5; // 129 actual declared bits, 31 padding bits
    using W=std::array<svLogicVecVal,words>;
    const std::string mode=argc>1?argv[1]:"normal";
    int status=-999;void* a=svut_dpi_create(&status);
    if(mode=="open-error"){
        REQUIRE(!a&&status!=0&&svut_dpi_error()&&*svut_dpi_error());
        std::cout<<"F09 refused invalid/missing model before use: "<<svut_dpi_error()<<"\n";return 0;
    }
    REQUIRE(a&&status==0);
    W input{},output{};input[0].aval=3;input[4].aval=1;
    if(mode=="step-error"){
        REQUIRE(svut_dpi_reset(a)==0);
        REQUIRE(svut_dpi_step(a,input.data(),output.data())!=0);
        REQUIRE(svut_dpi_error()&&*svut_dpi_error());
        REQUIRE(svut_dpi_destroy(a)==0);return 0;
    }
    if(mode=="midlife-change"){
        REQUIRE(argc==3&&svut_dpi_reset(a)==0);
        REQUIRE(svut_dpi_step(a,input.data(),output.data())==0);
        {std::ofstream f(argv[2],std::ios::binary|std::ios::app);f<<"mutated after actual create";REQUIRE(f.good());}
        REQUIRE(svut_dpi_step(a,input.data(),output.data())!=0&&std::string(svut_dpi_error())=="MODEL_CHANGED");
        std::cout<<"F09 actual already loaded file mutation rejected before next callback\n";return 0;
    }
    REQUIRE(mode=="normal");
    void* b=svut_dpi_create(&status);REQUIRE(b&&b!=a&&status==0);
    REQUIRE(svut_dpi_reset(a)==0&&svut_dpi_reset(b)==0);
    REQUIRE(svut_dpi_step(a,input.data(),output.data())==0);
    REQUIRE(output[0].aval==3&&output[4].aval==1&&output[4].bval==0);
    input={};input[0].aval=7;REQUIRE(svut_dpi_step(b,input.data(),output.data())==0);
    REQUIRE(output[0].aval==7&&output[4].aval==0);
    input={};input[0].aval=4;REQUIRE(svut_dpi_step(a,input.data(),output.data())==0);
    REQUIRE(output[0].aval==7&&output[4].aval==1);
    // Different X and Z bits including sign/MSB, cross-word boundary and
    // mixed known 0/1. aval=1,bval=1 -> X; aval=0,bval=1 -> Z.
    input={};input[0]={0x80000005u,0x00000007u};input[1]={0x1u,0x1u};
    input[2]={0x0u,0x80000000u};input[3]={0xabcdef01u,0x01010101u};input[4]={0u,1u};
    REQUIRE(svut_dpi_step(a,input.data(),output.data())==0);
    for(unsigned i=0;i<words;++i){REQUIRE(output[i].aval==input[i].aval);REQUIRE(output[i].bval==input[i].bval);}
    // Unknown sample did not contaminate model state; reset only A.
    input={};input[0].aval=1;REQUIRE(svut_dpi_step(a,input.data(),output.data())==0);
    REQUIRE(output[0].aval==8&&output[4].aval==1);
    REQUIRE(svut_dpi_reset(a)==0);REQUIRE(svut_dpi_step(b,input.data(),output.data())==0);
    REQUIRE(output[0].aval==8&&output[4].aval==0);
    REQUIRE(svut_dpi_step(a,input.data(),output.data())==0);REQUIRE(output[0].aval==1&&output[4].aval==0);
    // Overflow and whole-word carry through 129 bits.
    REQUIRE(svut_dpi_reset(a)==0);for(auto&w:input)w={~0u,0};input[4].aval=1;
    REQUIRE(svut_dpi_step(a,input.data(),output.data())==0);
    input={};input[0].aval=1;REQUIRE(svut_dpi_step(a,input.data(),output.data())==0);
    for(auto&w:output){REQUIRE(w.aval==0&&w.bval==0);}
    // Invalid unused padding must not silently become a model value.
    input[4].bval=2;REQUIRE(svut_dpi_step(a,input.data(),output.data())!=0);
    REQUIRE(svut_dpi_destroy(a)==0);REQUIRE(svut_dpi_destroy(a)!=0);
    REQUIRE(svut_dpi_reset(a)!=0&&svut_dpi_step(a,input.data(),output.data())!=0);
    // New instance must not resurrect old opaque token even if allocator
    // happens to reuse a plugin memory address.
    void* c=svut_dpi_create(&status);REQUIRE(c&&status==0&&c!=a&&c!=b);
    REQUIRE(svut_dpi_reset(a)!=0);REQUIRE(svut_dpi_destroy(c)==0);REQUIRE(svut_dpi_destroy(b)==0);
    std::cout<<"F09 actual DPI bridge 129-bit X/Z, carry, reset, interleaved isolation, stale-token rejection\n";return 0;
}
