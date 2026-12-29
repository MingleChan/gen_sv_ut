#include "sim/event_timeline.hpp"
#include "event_timeline_fixture.hpp"
#include "core/sv_text.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <algorithm>
namespace fs=std::filesystem;
using namespace svut;
using namespace svut::timeline;
#define CHECK(x) do{if(!(x))throw std::runtime_error(std::string("D04 line ")+std::to_string(__LINE__)+": " #x);}while(false)
namespace {
void write(const fs::path& p,const std::string& s){std::ofstream f(p,std::ios::binary);f<<s;CHECK(bool(f));}
std::shared_ptr<const events::Index> load(const fs::path& p,std::size_t deep=0){return std::make_shared<events::Index>(events::index_file(sv::utf8(p),deep));}
const events::Event& event(const Model& m,std::uint64_t seq){auto i=m.find(seq);CHECK(i);const auto* e=m.at(*i);CHECK(e&&e->seq==seq);return *e;}
std::set<std::uint64_t> group(const Model& m,std::uint64_t seq){auto i=m.find(seq);CHECK(i);std::set<std::uint64_t> result;for(auto n:m.group(*i)){auto e=m.at(n);CHECK(e);result.insert(e->seq);}return result;}
}
int main(int argc,char** argv)try{
    if(argc==3&&std::string(argv[1])=="--inspect"){
        auto index=load(sv::path_from_utf8(argv[2]),events::deep_limit);Model m(index,Scope::deep);
        std::cout<<"D04 parsed actual V2 file retained="<<m.size()<<" total="<<m.total()<<" omitted="<<m.omitted()<<" complete="<<index->summary.complete()<<'\n';
        if(auto first=m.first_row()){auto e=m.at(*first);CHECK(e&&index->summary.first&&*e==*index->summary.first);std::cout<<"FIRST="<<e->wire<<'\n';}
        for(std::size_t i=0;i<m.size();++i){auto e=m.at(i);CHECK(e&&m.find(e->seq)==i);}
        CHECK(index->summary.began&&index->summary.complete()&&m.size()>0);return 0;
    }
    CHECK(argc==2);auto folder=sv::path_from_utf8(argv[1]);fs::create_directories(folder);auto p=folder/"identity-events.log";
    using namespace timeline_fixture;auto fixture=rows();write(p,stream(fixture));
    auto indexed=load(p);Model w(indexed,Scope::window);
    CHECK(w.total()==14&&w.size()==8&&w.omitted()==6&&w.scope()==Scope::window&&w.limited());
    CHECK(w.first_row()&&w.at(*w.first_row())->seq==4&&w.at(*w.first_row())->wire==fixture[3].dump());
    CHECK(!w.find(2)&&!w.find(10)&&!w.find(12)&&!w.find(14));
    CHECK(w.find(4)<w.find(5)&&w.find(5)<w.find(6));
    CHECK(&event(w,4)==&indexed->window.at(3)[0]);
    auto full=load(p,events::deep_limit);Model d(full,Scope::deep);
    CHECK(d.size()==d.total()&&d.omitted()==0&&!d.limited());
    CHECK(group(d,4)==(std::set<std::uint64_t>{2,4,7,13,14}));
    CHECK(group(d,1)==(std::set<std::uint64_t>{1})&&group(d,3)==(std::set<std::uint64_t>{3}));
    for(auto seq:{5u,6u,8u,9u,10u,11u,12u})CHECK(group(d,seq)==(std::set<std::uint64_t>{seq}));
    CHECK(identity(event(d,4))!=identity(event(d,5))&&identity(event(d,4))!=identity(event(d,6)));
    CHECK(identity(event(d,4))!=identity(event(d,11))&&identity(event(d,4))!=identity(event(d,12)));
    CHECK(!identity(event(d,8)).linked()&&!identity(event(d,9)).linked()&&identity(event(d,8))!=identity(event(d,9)));
    CHECK(identity(event(d,1)).linked()&&!identity(event(d,1)).beat&&identity(event(d,4)).beat==0);
    CHECK(marks(event(d,2)).plan&&!marks(event(d,2)).observation&&!sample_time(event(d,2)));
    CHECK(marks(event(d,4)).check&&marks(event(d,4)).expected&&marks(event(d,4)).actual&&!marks(event(d,4)).plan);
    CHECK(marks(event(d,7)).cancellation&&!marks(event(d,7)).actual);
    CHECK(event(d,4).time_fs==9007199254740993ull&&!sample_time(event(d,13)));
    CHECK(d.find(4)<d.find(5)&&d.find(5)<d.find(6));
    auto next=fixture;for(auto& row:next){row["run_id"]="run-b";row["task_id"]="other_00042";}
    write(p,stream(next));Model other(load(p,events::deep_limit),Scope::deep);CHECK(identity(event(d,4))!=identity(event(other,4)));
    auto mixed=fixture;mixed[1]["run_id"]="other";write(p,stream(mixed));bool invalid=false;
    try{load(p);}catch(const std::runtime_error&){invalid=true;}CHECK(invalid);
    auto noTime=rows();noTime.resize(2);noTime[0]=row(1,"ISSUE","MISSING",nullptr,"",nullptr,nullptr,nullptr,nullptr,"gap");
    write(p,stream(noTime));auto absent=load(p);Model missing(absent,Scope::window);
    CHECK(missing.total()==2&&missing.size()==1&&missing.first_row()&&missing.at(*missing.first_row())->wire==noTime[0].dump());
    CHECK(!sample_time(event(missing,1))&&!identity(event(missing,1)).linked()&&missing.limited());
    auto planned=row(1,"EXPECT","OK",1u,"clk",10u,"ADD",0u,0u,"out","1",nullptr,nullptr);
    write(p,stream({planned}));Model recordedPlan(load(p,events::deep_limit),Scope::deep);
    CHECK(event(recordedPlan,1).tick==10&&marks(event(recordedPlan,1)).plan&&!sample_time(event(recordedPlan,1)));
    write(p,stream(noTime,false));Model prefix(load(p,events::deep_limit),Scope::deep);CHECK(prefix.size()==2&&prefix.limited());
    write(p,"[DIFF] legacy value\n");Model legacy(load(p),Scope::window);CHECK(legacy.size()==0&&legacy.total()==0&&legacy.limited());
    write(p,stream(fixture));auto limited=load(p,1600);Model partial(limited,Scope::deep);
    CHECK(partial.size()>=w.size()&&partial.size()<partial.total()&&partial.limited()&&limited->deep_truncated);
    CHECK(partial.first_row()&&partial.at(*partial.first_row())->seq==4);
    auto big=folder/"dense.log";{std::ofstream f(big,std::ios::binary);f<<"[SVUT_EVENTS_BEGIN_V2]\n";for(unsigned i=1;i<=20000;i++)f<<line(row(i,"COMPARE",i==20000?"DIFF":"MATCH",1u,"clk",1u,"ADD",i,0u,"out","1",i==20000?"0":"1","1"));f<<"[SVUT_EVENTS_END_V2] COUNT=20000\n";}
    auto dense=load(big);Model bounded(dense,Scope::window);CHECK(dense->window_truncated&&bounded.total()==20000&&bounded.omitted()>0&&bounded.limited()&&bounded.first_row());
    CHECK(bounded.at(*bounded.first_row())->seq==20000&&bounded.at(*bounded.first_row())==&*dense->summary.first);
    std::cout<<"D04 parsed V2 timeline identities, plan/sample, missing, stable order, source reference and bounded window/deep PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
