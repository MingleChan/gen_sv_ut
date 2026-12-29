#pragma once
#include "core/generic_scenario.hpp"
#include <cstdint>
#include <string_view>
#include <vector>

namespace svut::scenarios::event_plan {
enum class Op : uint8_t { Set=1, Send=2, Await=3, Delay=4, Override=5, Cover=6, Resource=7, Fork=8, Lane=9, Join=10, Acquire=11, Release=12 };
enum class Stage : uint8_t { None=0, Drive=1, Accept=2, Complete=3 };
struct Assignment { std::string name,value; unsigned column=0; };
struct Instruction {
    Op op=Op::Set;
    Stage stage=Stage::None;
    unsigned bound=0,index=0,target=0,line=0,column=0;
    std::vector<Assignment> writes;
};
struct Plan {
    unsigned budget=0,sends=0;
    bool parallel=false;
    std::vector<std::pair<std::string,unsigned>> resources;
    std::vector<Instruction> instructions;
};
inline constexpr unsigned max_lanes=16,max_resources=32,max_repeat_depth=8;
bool selected(std::string_view source);
Plan parse(std::string_view source,const Binding& binding);
// Same bounded repeat expander, for an explicitly approved editor rewrite.
std::string expanded_source(std::string_view source);
std::string word(const Instruction&);
Instruction decode(std::string_view word);
std::string_view name(Stage stage);
std::string_view name(Op op);
std::string fnv(std::string_view program);
inline constexpr unsigned word_bits=128;
inline constexpr unsigned word_digits=32;
inline constexpr std::size_t program_limit=(word_digits+1)*std::size_t(max_cycles);
inline constexpr char schema[]="svut.scenario.program.v1";
inline constexpr char format[]="op8-stage8-bound16-index16-target32-line32-column16";
}
