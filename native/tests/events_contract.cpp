#include "sim/events.hpp"
#include "sim/audit.hpp"
#include "sim/judge.hpp"
#include <algorithm>
#include <atomic>
#include <future>
#include <thread>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
#ifndef _WIN32
#include <sys/resource.h>
#endif
namespace fs=std::filesystem;
using namespace svut;
using Clock=std::chrono::steady_clock;
void check(bool ok,const char* message) { if (!ok) throw std::runtime_error(message); }
std::string event(unsigned seq,unsigned tick,unsigned epoch=2,bool failure=false,std::string domain="clk") {
    return "[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"R\",\"task_id\":\"T\","
        "\"event_seq\":"+std::to_string(seq)+",\"domain\":\""+domain+"\",\"epoch\":"+std::to_string(epoch)+
        ",\"tick\":"+std::to_string(tick)+",\"sim_time_fs\":\""+std::to_string(10000000ull*tick)+
        "\",\"sample_region\":\"clocking_1step\",\"channel\":\"ADD\",\"input_seq\":"+std::to_string(tick)+
        ",\"beat\":0,\"event\":\"COMPARE\",\"field\":\"out\",\"width\":9,\"expected\":\"xz0100101\","
        "\"actual\":\"zx010010"+(failure?std::string("0"):std::string("1"))+"\",\"compare_mask\":\"001111111\","
        "\"result\":\""+(failure?std::string("DIFF"):std::string("MATCH"))+"\"}";
}
void write(const fs::path& p,std::string_view content) { std::ofstream(p,std::ios::binary)<<content; }
std::string stream(std::string_view rows,int count) {
    return "[SVUT_EVENTS_BEGIN_V2]\n"+std::string(rows)+"\n[SVUT_EVENTS_END_V2] COUNT="+std::to_string(count)+"\n";
}
constexpr auto pass_fields="[SVUT_FIELD_V1] CH=ADD FIELD=out REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n"
                            "[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION PASS\n";
long rss_kib() {
#ifdef __linux__
    std::ifstream s("/proc/self/status");
    std::string row;
    while(std::getline(s,row)) if(row.starts_with("VmRSS:")) return std::stol(row.substr(6));
    return 0;
#else
    return 0;
#endif
}
long peak_kib() {
#ifdef __linux__
    struct rusage r{};
    getrusage(RUSAGE_SELF,&r);
    return r.ru_maxrss;
#else
    return 0;
#endif
}
int main(int argc,char** argv) try {
    if (argc<2) return 2;
    fs::path dir=argv[1]; fs::create_directories(dir);
    auto path=dir/"e03-events.log";
    auto line=event(1,3,2,true);
    check(events::parse(line).has_value(),"valid masked original bits");
    auto edit=line; edit.replace(edit.find("001111111"),9,"011111111");
    edit.replace(edit.find("\"DIFF\""),6,"\"MATCH\"");
    check(!events::parse(edit),"unknown or differing selected bit cannot MATCH");
    edit=line; edit.replace(edit.find("\"event_seq\":"),12,"\"event_seq\":1,\"event_seq\":");
    check(!events::parse(edit),"duplicate property rejected");
    edit=line; edit.replace(edit.find("\"width\":9"),9,"\"width\":8");
    check(!events::parse(edit),"incorrect width rejected");
    edit=line; edit.replace(edit.find("\"DIFF\""),6,"\"EXTRA\"");
    check(!events::parse(edit),"EXTRA cannot inherit input identity");
    edit=line; edit.replace(edit.find("\"DIFF\""),6,"\"OK\"");
    check(!events::parse(edit),"COMPARE cannot hide a difference behind OK");
    edit=line; edit.replace(edit.find("\"DIFF\""),6,"\"NONE\"");
    check(!events::parse(edit),"COMPARE cannot hide a difference behind NONE");
    write(path,std::string("[INFO] documentation mentions [SVUT_EVENT_V2] tag\n")+pass_fields);
    check(audit::read_file(path.string()).verdict=="COMPLETE","plain text protocol mention is harmless");
    write(path,std::string(" [SVUT_EVENT_V2] malformed\n")+pass_fields);
    check(audit::read_file(path.string()).verdict=="INVALID","indented malformed protocol is not ignored");

    write(path,stream(event(1,1)+"\n"+line,2)+pass_fields);
    check(audit::read_file(path.string()).verdict=="INVALID","nonconsecutive event sequence");
    write(path,stream(line,1)+pass_fields);
    auto a=audit::read_file(path.string());
    check(a.verdict=="FAIL" && a.events.count==1 && a.events.first && a.events.first->tick==3,"V2 negative blocks V1 pass");
    audit::Reader byte;
    { std::ifstream f(path); char c; while(f.get(c)) byte.feed(std::string_view(&c,1)); }
    const auto perByte=byte.finish();
    check(audit::as_json(perByte)==audit::as_json(a) &&
          judge::evaluate(perByte,{}).json()==judge::evaluate(a,{}).json(),"single byte parity");
    write(path,std::string(pass_fields));
    auto legacy=events::index_file(path.string());
    check(!legacy.summary.began && !legacy.window_reason.empty(),"V1 cannot fabricate raw evidence");

    write(path,stream(line,1)+pass_fields);
    bool canceled=false;
    try { events::index_file(path.string(),0,[]{return true;}); }
    catch(const std::runtime_error&) { canceled=true; }
    check(canceled,"cancellation aborts index");
    auto replacement=dir/"e03-replacement.log";
    write(replacement,stream(line,1)+pass_fields);
    fs::last_write_time(replacement,fs::last_write_time(path));
    bool replaced=false, detected=false;
    try { events::index_file(path.string(),0,[&]{
        if (!replaced) { fs::rename(path,dir/"e03-old.log"); fs::rename(replacement,path); replaced=true; }
        return false;
    }); } catch(const std::runtime_error&) { detected=true; }
    check(replaced && detected,"identity detects same size/mtime replacement");
    write(path,stream(line+"\n"+event(2,5),2)+pass_fields);
    events::SourceStamp audited{events::file_identity(path.string()),{}};
    auto original=[&]{std::ifstream f(path,std::ios::binary);return audit::read(f,&audited.digest);}();
    auto changed=event(2,5);changed.replace(changed.find("zx0100101"),9,"xz0100101");
    write(path,stream(line+"\n"+changed,2)+pass_fields);
    check(audit::read_file(path.string()).events==original.events,"test preserves aggregate summary");
    bool digestRejected=false;
    // Current metadata matches but byte digest is from the original log.
    audited.identity=events::file_identity(path.string());
    try {events::index_file(path.string(),0,{},audited);} catch(const std::runtime_error&) {digestRejected=true;}
    check(digestRejected,"different non-first bytes rejected even with same summary");
    std::atomic<bool> stop{false};
    std::promise<void> entered; auto enteredFuture=entered.get_future();
    auto pending=std::async(std::launch::async,[&]{
        try {
            bool first=true;
            events::index_file(path.string(),0,[&]{
                if (first) {first=false;entered.set_value();}
                while(!stop.load()) std::this_thread::yield();
                return true;
            });
            return false;
        } catch(const std::runtime_error&) {return true;}
    });
    enteredFuture.wait();stop.store(true);
    check(pending.get(),"real background index cancelled without publication");

    write(path,stream(line,1)+"\n"+std::string(65537,'x')+"\n"+pass_fields);
    check(audit::read_file(path.string()).verdict=="INVALID","oversized raw line invalid audit");
    bool oversized=false; try {events::index_file(path.string());} catch(const std::runtime_error&) {oversized=true;}
    check(oversized,"oversized raw line invalid index");

    constexpr unsigned n=1000000;
    {
        std::ofstream f(path,std::ios::binary|std::ios::trunc);
        f<<"[SVUT_EVENTS_BEGIN_V2]\n";
        for(unsigned i=1;i<=n;i++) {
            unsigned tick=i-1,epoch=2; std::string domain="clk";
            if (i==100) { tick=6; epoch=3; }
            if (i==101) { tick=6; domain="clk_b"; }
            f<<event(i,tick,epoch,i==6||i==n,domain)<<'\n';
        }
        f<<"[SVUT_EVENTS_END_V2] COUNT="<<n<<'\n'<<pass_fields;
    }
    auto rss0=rss_kib(), peak0=peak_kib();
    auto start=Clock::now();
    const auto index=events::index_file(path.string());
    auto parsed=Clock::now();
    const auto delta=std::max(0l,rss_kib()-rss0);
    const auto peakDelta=std::max(0l,peak_kib()-peak0);
    check(index.summary.count==n && index.summary.failures==2,"million row full counters");
    check(index.summary.first && index.summary.first->seq==6 && index.summary.first->tick==5,"early first error retained");
    check(index.window.size()==38 && index.window.begin()->first==0 && index.window.rbegin()->first==37,"65-tick bounded early window");
    check(index.at(6) && index.at(6)->size()==1,"clock/reset isolation");
    check(!index.at(38) && index.deep.empty(),"unobserved ticks and no default deep");
    std::vector<double> queries; queries.reserve(4000);
    for(int i=0;i<4000;i++) {
        const auto t0=Clock::now();
        auto v=index.at(i%38);
        check(v&&!v->empty(),"hot query");
        volatile auto size=v->front().wire.size(); (void)size;
        queries.push_back(std::chrono::duration<double,std::milli>(Clock::now()-t0).count());
    }
    std::sort(queries.begin(),queries.end());
    const double p95=queries[3799];
    std::cout<<"rows="<<n<<" bytes="<<fs::file_size(path)<<" first_seq=6 failures=2 window_ticks="<<index.window.size()
             <<" load_ms="<<std::chrono::duration<double,std::milli>(parsed-start).count()
             <<" rss_baseline_kib="<<rss0<<" rss_increment_kib="<<delta<<" peak_increment_kib="<<peakDelta
             <<" hot_4000_p95_ms="<<p95<<'\n';
    check(delta<=128*1024 && peakDelta<=128*1024 && p95<=200,"E03 measured budget");
    {
        std::ofstream f(path,std::ios::binary|std::ios::trunc); f<<"[SVUT_EVENTS_BEGIN_V2]\n";
        for(unsigned i=1;i<=20000;i++) f<<event(i,100,2,i==1||i==20000)<<'\n';
        f<<"[SVUT_EVENTS_END_V2] COUNT=20000\n"<<pass_fields;
    }
    auto deep=events::index_file(path.string(),8192);
    check(deep.window_truncated && deep.deep_truncated && deep.window.size()==1 &&
          deep.summary.count==20000 && deep.summary.failures==2,"capacity never changes verdict/counters");
    check(deep.deep_bytes<=8192 && deep.window_bytes<=events::window_limit,"bounded storage");
    std::cout<<"capped rows=20000 count="<<deep.summary.count<<" failures="<<deep.summary.failures
             <<" window_bytes="<<deep.window_bytes<<" deep_bytes="<<deep.deep_bytes<<'\n';
    fs::remove(path); fs::remove(dir/"e03-old.log");
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
