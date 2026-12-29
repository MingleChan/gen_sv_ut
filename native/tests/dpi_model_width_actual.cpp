// Generic host probe for each independently generated adapter width. Uses
// true SV DPI words and checks exact planes across partial/exact word widths.
#include <svdpi.h>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>
extern "C" void* svut_dpi_create(int*);
extern "C" int svut_dpi_reset(void*);
extern "C" int svut_dpi_step(void*,const svLogicVecVal*,svLogicVecVal*);
extern "C" int svut_dpi_destroy(void*);
#define REQUIRE(x) do { if(!(x)){std::cerr<<"F09 width probe failure line="<<__LINE__<<'\n';return 1;} }while(false)
int main(int argc,char**argv){
    REQUIRE(argc==2);auto bits=unsigned(std::strtoul(argv[1],nullptr,10));REQUIRE(bits>=1&&bits<=1024);
    const unsigned words=(bits+31)/32;
    const auto keep=bits%32?((uint32_t{1}<<(bits%32))-1):~uint32_t{0};
    std::vector<svLogicVecVal> in(words),out(words);int status=-1;
    auto h=svut_dpi_create(&status);REQUIRE(h&&status==0&&svut_dpi_reset(h)==0);
    for(unsigned pass=0;pass<2;++pass){
        for(unsigned i=0;i<words;++i){
            in[i]={pass?0xaaaaaaaaU:0x55555555U,0xffffffffU};
            if(i==words-1){in[i].aval&=keep;in[i].bval&=keep;}
        }
        REQUIRE(svut_dpi_step(h,in.data(),out.data())==0);
        for(unsigned i=0;i<words;++i)REQUIRE(in[i].aval==out[i].aval&&in[i].bval==out[i].bval);
    }
    // Whole declared known value on fresh state, incl. exact highest bit.
    for(unsigned i=0;i<words;++i){in[i]={~uint32_t{0},0};if(i+1==words)in[i].aval=keep;}
    REQUIRE(svut_dpi_step(h,in.data(),out.data())==0);
    for(unsigned i=0;i<words;++i)REQUIRE(in[i].aval==out[i].aval&&out[i].bval==0);
    if(bits%32){in.back().aval|=~keep;REQUIRE(svut_dpi_step(h,in.data(),out.data())!=0);}
    REQUIRE(svut_dpi_destroy(h)==0);std::cout<<"F09 width "<<bits<<" actual X/Z/known/padding PASS\n";return 0;
}
