#include "sim/mini_wave.hpp"
#include "mini_wave_fixture.hpp"
#include <chrono>
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <filesystem>
#include <memory>
namespace fs=std::filesystem;
using namespace svut;
using namespace svut::mini_wave;
#define CHECK(x) do{if(!(x))throw std::runtime_error(std::string("D10 line ")+std::to_string(__LINE__)+": " #x);}while(false)
namespace {
std::shared_ptr<const events::Index> index(const fs::path& p){return std::make_shared<events::Index>(events::index_file(sv::utf8(p),events::deep_limit));}
mini_wave::Context context(const fs::path& wave,const events::Index& index){
    mini_wave::Context c;c.wave=WaveSource{sv::utf8(wave),sha256_file(wave),index.source.digest,index.summary.run,index.summary.task};
    c.hints={{"clk","top.clk","时钟",true},{"rst_n","top.rst_n","复位",true},{"req_valid","top.req_valid","握手 valid",true},{"req_ready","top.req_ready","握手 ready",true},{"bus","top.bus","当前字段",false}};
    return c;
}
const Track* wire(const Model& m,const std::string& name){for(const auto& t:m.tracks)if(t.path==name&&t.kind==TrackKind::wave)return &t;return nullptr;}
bool hasSpan(const Track* t,std::string_view value){return t&&std::any_of(t->spans.begin(),t->spans.end(),[&](const auto& s){return s.value==value;});}
void benchmark(const Model& model){
    using clock=std::chrono::steady_clock;
    for(unsigned n:{16,64,128}){
        std::vector<double> ms;unsigned peak=0;std::uint64_t checksum=0,totalSpans=0,totalPoints=0;
        for(int i=0;i<500;i++){
            auto lo=model.first_tick+unsigned(i%9),hi=model.last_tick-unsigned(i%7);
            const auto t=clock::now();auto selected=model.hot(lo,hi,n);
            unsigned actual=0;
            for(const auto& row:selected.visible){
                if(row.track->kind==TrackKind::wave&&!row.track->fixed)++actual;
                // Consume the actual visible raw span and event data, not a
                // trivial row-pointer count. Hot range lookup is measured
                // together with the data a painter would read.
                for(const auto& s:row.spans){++totalSpans;checksum+=s.from_fs^s.to_fs;for(unsigned char c:s.value)checksum+=c;}
                for(auto e:row.points){++totalPoints;checksum+=e->seq;if(e->actual)for(unsigned char c:*e->actual)checksum+=c;}
            }
            peak=std::max(peak,actual);ms.push_back(std::chrono::duration<double,std::milli>(clock::now()-t).count());
            CHECK(selected.first_tick==lo&&selected.last_tick==hi&&selected.tracks.size()<=n+16&&selected.visible.size()==selected.tracks.size());
            // Independent brute-force oracle from retained raw tracks, outside
            // the measured hot query. Prove clipped spans/points precisely.
            if(i%25==0)for(const auto& row:selected.visible){
                std::vector<const Span*> expected;std::vector<const events::Event*> points;
                if(selected.from_fs&&selected.to_fs)for(const auto& s:row.track->spans)
                    if(s.to_fs>=*selected.from_fs&&s.from_fs<=*selected.to_fs)expected.push_back(&s);
                for(auto e:row.track->points)if(e->tick&&*e->tick>=lo&&*e->tick<=hi)points.push_back(e);
                CHECK(expected.size()==row.spans.size()&&points.size()==row.points.size());
                for(std::size_t k=0;k<expected.size();++k)CHECK(expected[k]==&row.spans[k]);
                CHECK(std::equal(points.begin(),points.end(),row.points.begin()));
            }
        }
        std::sort(ms.begin(),ms.end());auto p95=ms[474];
        std::cout<<"D10 hot indexed "<<n<<" signals actual="<<peak<<" spans="<<totalSpans<<" points="<<totalPoints<<" checksum="<<checksum<<" P95_ms="<<p95<<'\n';
        CHECK(peak==n&&totalSpans>0&&totalPoints>0&&checksum!=0&&p95<=200.0);
    }
}
}
int main(int argc,char** argv)try{
    if(argc==4&&std::string(argv[1])=="--actual-vcd"){
        auto log=index(sv::path_from_utf8(argv[2]));CHECK(log->summary.first);
        auto vcd=sv::path_from_utf8(argv[3]);auto model=build(log,log->summary.first->seq,context(vcd,*log));
        CHECK(model->level==Level::waveform&&model->sampleSlots.size()<=65&&wire(*model,"top.clk"));
        CHECK(!wire(*model,"top.sig000")->spans.empty());benchmark(*model);return 0;
    }
    CHECK(argc==2);auto root=sv::path_from_utf8(argv[1]);fs::create_directories(root);
    auto path=root/"events.log",wave=root/"actual.vcd";
    auto [log,first]=mini_wave_fixture::events();mini_wave_fixture::put(path,log);auto source=index(path);
    using clock=std::chrono::steady_clock;
    for(int size:{0,50000}){
        mini_wave_fixture::put(wave,mini_wave_fixture::vcd(size));auto ctx=context(wave,*source);
        auto start=clock::now();auto model=build(source,first,ctx);auto elapsed=std::chrono::duration<double,std::milli>(clock::now()-start).count();
        std::cout<<"D10 cold bytes="<<fs::file_size(wave)<<" elapsed_ms="<<elapsed<<'\n';
        CHECK(model->level==Level::waveform&&model->first_tick==8&&model->last_tick==72&&model->sampleSlots.size()==65);
        CHECK(model->center&&model->center->seq==first&&model->center->epoch==1&&model->center->domain=="clk");
        CHECK(model->sampleSlots[32].time_fs==405000000ull);
        CHECK(wire(*model,"top.clk")&&wire(*model,"top.clk")->fixed&&hasSpan(wire(*model,"top.clk"),"1"));
        CHECK(hasSpan(wire(*model,"top.bus"),"x101")&&hasSpan(wire(*model,"top.bus"),"z100"));
        for(const auto& t:model->tracks)for(const auto& p:t.points)CHECK(p->epoch==1&&p->domain=="clk");
        for(const auto& t:model->tracks)for(const auto& s:t.spans){
            CHECK(s.from_fs<=s.to_fs&&s.to_fs<=725000000ull);
            // No value segment may bridge the dump-off gap [400,420) ns.
            CHECK(!(s.from_fs<420000000ull&&s.to_fs>400000000ull));
        }
        auto delta=model->delta(39,41);CHECK(delta.ticks==2&&delta.time_fs==20000000ull);
        benchmark(*model);
        auto wrong=ctx;wrong.wave->run="different";CHECK(build(source,first,wrong)->level==Level::samples);
        wrong=ctx;wrong.wave->event_sha256=std::string(64,'0');CHECK(build(source,first,wrong)->level==Level::samples);
        auto raw=mini_wave_fixture::vcd(size);mini_wave_fixture::put(wave,raw+"$comment modified $end\n");
        CHECK(build(source,first,ctx)->level==Level::samples);
        auto fst=root/"unsupported.fst";mini_wave_fixture::put(fst,"opaque");CHECK(build(source,first,context(fst,*source))->level==Level::samples);
        auto none=build(source,first,{});CHECK(none->level==Level::samples);
        CHECK(std::none_of(none->tracks.begin(),none->tracks.end(),[](const Track& t){return !t.spans.empty();}));
    }
    // Same scoped tick with inconsistent actual sampling time cannot
    // be a VCD anchor, even with freshly matched wave and event SHA.
    auto alteredRows=timeline_fixture::rows();alteredRows.clear();
    auto stable=mini_wave_fixture::observed(1,39);alteredRows.push_back(stable);
    auto firstDiff=timeline_fixture::row(2,"COMPARE","DIFF",1u,"clk",40u,"ADD",7u,0u,"bus","x101","z100","0111");
    firstDiff["sim_time_fs"]="405000000";alteredRows.push_back(firstDiff);
    auto contradictory=mini_wave_fixture::observed(3,40);contradictory["sim_time_fs"]="405000001";alteredRows.push_back(contradictory);
    alteredRows.push_back(mini_wave_fixture::observed(4,41));alteredRows.push_back(mini_wave_fixture::observed(5,42));
    mini_wave_fixture::put(path,timeline_fixture::stream(alteredRows));auto conflicted=index(path);
    mini_wave_fixture::put(wave,mini_wave_fixture::vcd());auto incoherent=build(conflicted,2,context(wave,*conflicted));
    CHECK(incoherent->level==Level::samples&&incoherent->at(40)->conflict&&!incoherent->delta(39,40).time_fs);
    auto oversized=root/"oversized.vcd";mini_wave_fixture::put(oversized,"$comment not bounded $end\n");
    fs::resize_file(oversized,16*1024*1024+1);CHECK(build(source,first,context(oversized,*source))->level==Level::samples);
    auto [sparse,sparseFirst]=mini_wave_fixture::events(false);mini_wave_fixture::put(path,sparse);
    auto trail=build(index(path),sparseFirst,{});CHECK(trail->level==Level::transactions&&trail->center->beat==0);
    CHECK(!trail->delta(39,41).time_fs);
    CHECK(std::none_of(trail->tracks.begin(),trail->tracks.end(),[](const Track& t){return t.continuous||!t.spans.empty();}));
    auto unknown=timeline_fixture::row(1,"ISSUE","MISSING",nullptr,"",nullptr,nullptr,nullptr,nullptr,"out");
    mini_wave_fixture::put(path,timeline_fixture::stream({unknown}));auto missing=build(index(path),1,{});
    CHECK(missing->level==Level::transactions&&missing->sampleSlots.empty()&&missing->center->seq==1);
    bool canceled=false;try{build(source,first,{},[]{return true;});}catch(const std::runtime_error&){canceled=true;}CHECK(canceled);
    std::cout<<"D10 exact real VCD source/scope, sample fallback, trail/no invented levels, bounds, cursor, 16/64/128 hot P95 PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
