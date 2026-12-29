#include "core/scenario_wave.hpp"
#include "core/sv_text.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#define CHECK(x) do{if(!(x))throw std::runtime_error("S14 core line "+std::to_string(__LINE__)+": "+#x);}while(false)
namespace fs=std::filesystem;
namespace sc=svut::scenarios;
namespace w=sc::wave;
namespace {
std::string read(const fs::path& p){std::ifstream f(p,std::ios::binary);CHECK(f);return {std::istreambuf_iterator<char>(f),{}};}
auto view(const fs::path& p,std::string_view s){return w::project(std::make_shared<sc::Bundle>(sc::compile(p,s,"00042")));}
unsigned track(const w::View& v,std::string_view name){for(unsigned i=0;i<v.tracks.size();++i)if(v.tracks[i].name==name)return i;throw std::runtime_error("missing track");}
template<class F>void rejects(F&& f,std::string_view reason){bool bad=false;try{f();}catch(const std::exception& e){bad=std::string_view(e.what()).find(reason)!=std::string_view::npos;if(!bad)throw;}CHECK(bad);}
void contracts(const fs::path& root){
    // Physical reset polarity rather than exposing the stored reset_active bit.
    auto a=view(root,"reset=1\r\nidle=2\r\nactive=1 pin.req_data=0x100000000000000000000000000000001 pin.rsp_ready=1\r\n");
    CHECK(a.slot_count==4);
    auto rst=track(a,"rst_n"),rq=track(a,"req_data"),rd=track(a,"rsp_ready"),out=track(a,"rsp_data");
    CHECK(a.level(rst,0)=="0"&&a.level(rst,1)=="1"&&a.level(rq,3)=="0x100000000000000000000000000000001");
    CHECK(!a.level(out,0)&&!a.level(track(a,"clk"),0));
    auto b=w::draw(root,a,rst,0,1,1,"0");
    CHECK(b.source.find("reset=1")!=std::string::npos&&b.confirmation.size()>0);
    auto bv=w::project(b.product);CHECK(bv.level(rst,1)=="0"&&bv.level(rq,3)==a.level(rq,3));
    // Turning an active payload row into reset is not a silently rewritten
    // second field or auto-zero data. Reject the invalid combined state.
    rejects([&]{w::draw(root,a,rst,0,3,3,"0");},"reset");
    rejects([&]{w::draw(root,a,out,0,0,0,"1");},"read-only");
    rejects([&]{w::draw(root,a,rq,0,3,3,"0x200000000000000000000000000000000");},"width");
    rejects([&]{w::draw(root,a,rq,0,3,3,"0xXZ");},"digit");
    auto hold=view(root,"wait=3 pin.req_valid=1 pin.req_data=0x12 pin.rsp_ready=1\n");
    rejects([&]{w::draw(root,hold,rq,0,0,0,"0x13");},"protected request");
    rejects([&]{w::draw(root,hold,track(hold,"req_valid"),0,0,0,"0");},"protected request");
    // Unknown wait duration is still an authored slot; only TB ready draws.
    CHECK(hold.extent()==1&&hold.wait(0)==3);
    CHECK(w::draw(root,hold,rd,0,0,0,"0").product->layout.at("maximum_runtime_ticks")==4);
    const std::string original="# comment\r\nrepeat=3 pin.req_data=rand pin.rsp_ready=1 idle=1 # repeated\r\nrepeat=4 pin.req_data=walk1 pin.rsp_ready=1\r\npin.req_data=rand pin.rsp_ready=0\r\n";
    auto rand=view(root,original);
    auto material=w::draw(root,rand,rd,0,0,2,"0");
    CHECK(!material.confirmation.empty()&&material.source.find("=rand")==std::string::npos&&material.source.find("=walk1")==std::string::npos);
    CHECK(material.source.find("# comment\r\n")!=std::string::npos&&material.source.find("# repeated\r\n")!=std::string::npos);
    for(std::size_t i=0;i<material.source.size();++i)if(material.source[i]=='\n')CHECK(i&&material.source[i-1]=='\r');
    auto m=w::project(material.product);
    CHECK(m.extent()==rand.extent());
    for(unsigned i=0;i<rand.extent();++i){
        CHECK(m.level(rq,i)==rand.level(rq,i));CHECK(m.level(rd,i)==(i<=2?std::optional<std::string>("0"):rand.level(rd,i)));
    }
    // Complete 65,536 authored slots are queryable, including final row.
    auto big=view(root,"repeat=65536 pin.req_data=0x100000000000000000000000000000001 pin.rsp_ready=1\n");
    CHECK(big.extent()==65536&&big.level(rq,65535)==a.level(rq,3));
    auto end=w::draw(root,big,rd,0,65535,65535,"0");CHECK(!end.confirmation.empty());
    auto e=w::project(end.product);CHECK(e.level(rd,65534)=="1"&&e.level(rd,65535)=="0"&&e.level(rq,65535)==big.level(rq,65535));
    const std::string dynamic="events=1 budget=80\nset pin.rsp_ready=1\nrepeat count=2\ndelay ticks=5\nend\nsend timeout=8 pin.req_data=rand\nawait complete=1 timeout=8\ndelay ticks=2\n";
    auto d=view(root,dynamic);CHECK(d.dynamic&&d.segments.size()==6&&d.extent(2)==5&&d.segments[2].repeated);
    CHECK(!d.level(rq,0,2)&&d.level(rd,0,2)=="1"&&d.extent(3)==0);
    auto de=w::draw(root,d,rd,2,1,3,"0");CHECK(!de.confirmation.empty()&&de.source.find("repeat count=")==std::string::npos);
    CHECK(de.product->layout.at("program").at("planned_sends")==1&&de.product->layout.at("maximum_runtime_ticks")==80);
    rejects([&]{w::draw(root,d,rq,2,0,1,"1");},"dynamic drawing");
    auto final=w::draw(root,d,rd,5,0,1,"0");
    CHECK(final.source.ends_with("set pin.rsp_ready=0\ndelay ticks=2\n"));
    auto lanes=view(root,"events=1 budget=80\nset pin.rsp_ready=1\nparallel\nlane name=req\ndelay ticks=2\nsend timeout=8 pin.req_data=7\nawait complete=1 timeout=8\nlane name=ready\nset pin.rsp_ready=0\ndelay ticks=3\nset pin.rsp_ready=1\ndelay ticks=1\njoin\n");
    CHECK(!lanes.segments[3].editable&&lanes.segments[8].editable);
    rejects([&]{w::draw(root,lanes,rd,3,0,1,"0");},"dynamic drawing");
    std::cout<<"S14 core physical polarity, width/unknown, held request, CRLF random/repeat/idle, 65536 slices, dynamic repeat and lane guard PASS\n";
}
}
int main(int argc,char** argv){
    try{
        if(argc==3&&std::string_view(argv[1])=="--contracts"){contracts(svut::sv::path_from_utf8(argv[2]));return 0;}
        CHECK(argc==9);
        const auto root=svut::sv::path_from_utf8(argv[1]);auto v=view(root,read(svut::sv::path_from_utf8(argv[2])));
        auto edit=w::draw(root,v,track(v,argv[4]),std::stoul(argv[5]),std::stoul(argv[6]),std::stoul(argv[7]),argv[8]);
        CHECK(edit.confirmation.empty());sc::publish(svut::sv::path_from_utf8(argv[3]),*edit.product);
        std::cout<<"S14 authoritative waveform edit bundle published\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 2;}
}
