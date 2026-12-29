#pragma once
#include "event_timeline_fixture.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
namespace mini_wave_fixture {
namespace fs=std::filesystem;
using J=timeline_fixture::J;
inline void put(const fs::path& p,const std::string& bytes){std::ofstream f(p,std::ios::binary);f<<bytes;if(!f)throw std::runtime_error("fixture write");}
inline J observed(std::uint64_t seq,std::uint64_t tick,std::string kind="SAMPLE",std::string value="1"){
    auto row=timeline_fixture::row(seq,kind,"OK",1u,"clk",tick,"PIN",nullptr,nullptr,"sig000",nullptr,value,nullptr);
    row["width"]=value.size();row["sim_time_fs"]=std::to_string(tick*10000000ull+5000000ull);return row;
}
inline std::pair<std::string,std::uint64_t> events(bool continuous=true){
    std::vector<J> rows;std::uint64_t seq=0,first=0;
    for(std::uint64_t t=0;t<=75;++t){
        if(continuous)rows.push_back(observed(++seq,t,"SAMPLE",t%2?"0":"1"));
        if(t==40){
            first=++seq;auto row=timeline_fixture::row(seq,"COMPARE","DIFF",1u,"clk",t,"ADD",7u,0u,"bus","x101","z100","0111");
            row["sim_time_fs"]=std::to_string(t*10000000ull+5000000ull);rows.push_back(row);
        }
    }
    auto reset=observed(++seq,40);reset["epoch"]=2u;rows.push_back(reset);
    auto domain=observed(++seq,40);domain["domain"]="clk_b";rows.push_back(domain);
    return {timeline_fixture::stream(rows),first};
}
inline std::string signal(int i){
    auto n=std::to_string(i);return "sig"+std::string(3-n.size(),'0')+n;
}
inline std::string vcd(int extra=0){
    std::string out="$date fixture $end\n$timescale 1 ns $end\n$scope module top $end\n"
        "$var wire 1 clk clk $end\n$var wire 1 rst rst_n $end\n$var wire 1 vld req_valid $end\n$var wire 1 rdy req_ready $end\n$var wire 4 bus bus [3:0] $end\n";
    for(int i=0;i<128;++i)out+="$var wire 1 s"+std::to_string(i)+" "+signal(i)+" $end\n";
    out+="$upscope $end\n$enddefinitions $end\n#0\n$dumpvars\n0clk\n0rst\n0vld\n0rdy\nbx101 bus\n";
    for(int i=0;i<128;++i)out+="0s"+std::to_string(i)+"\n";
    out+="$end\n#2\n1rst\n";
    for(int t=5;t<=905;t+=5){
        out+="#"+std::to_string(t)+"\n"+(t%10?"1":"0")+"clk\n";
        if(t==400){out+="$dumpoff\n$end\n";continue;}
        if(t==420){out+="$dumpon\n1clk\n1rst\n1rdy\nbz100 bus\n$end\n";}
        for(int i=0;i<128;++i)out+=(i%3==0&&t==440?"x":(i+t/5)%2?"1":"0")+std::string("s")+std::to_string(i)+"\n";
    }
    for(int i=0;i<extra;++i)out+="$comment padding for cold streaming benchmark $end\n";
    return out;
}
}
