#pragma once
#include "core/generator.hpp"
#include "core/project_ir.hpp"
#include <map>
#include <vector>

namespace svut::responders {
struct Port {
    std::string name;
    unsigned width=0;
};
struct Peripheral {
    std::string id,name,kind;
    bool trace=false;
    std::vector<std::map<std::string,Port>> sram_ports;
    std::map<std::string,Port> pins;
    std::vector<Port> payload;
    unsigned depth=0,latency=0,timeout=0,max_stall=0,stall_ppm=0;
    std::string address_unit,collision,dual_write,mask_mode,init_mode,init_bits,reset_memory,reset_bits,mode,seed,reset_rng;
    std::vector<std::string> init_words;
};
struct PeripheralResponders { std::vector<Peripheral> values; };
void configure(ir::Json& doc,const ir::Json& config);
void validate(const ir::Json& doc,std::string_view source);
void bind(DutInfo& dut,const ir::Json& doc);
ir::Json identity(const ir::Json& doc);
void describe(ir::Json& doc);
void context(Context& c,const DutInfo& dut);
}
