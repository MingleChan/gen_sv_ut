#pragma once
#include "core/project_ir.hpp"
#include "core/model.hpp"
#include <cstdint>
#include <map>
#include <vector>
namespace svut::csr {
struct Register {
    std::string name;
    std::uint64_t address=0,reset=0,rw_mask=0,w1c_mask=0,rc_mask=0;
};
struct Command {
    bool write=false,illegal=false;
    unsigned reg=0,aw_delay=0,w_delay=0,response_stall=0,expected_response=0;
    std::uint64_t address=0,data=0,strobe=0;
};
struct Phase {
    bool reset_before=false;
    std::vector<Command> commands;
    std::vector<std::map<std::string,std::uint64_t>> data;
};
struct Model {
    std::string output,input,op;
    unsigned reg=0,width=0;
};
struct CsrControl {
    std::string id,protocol;
    std::map<std::string,std::string> pins;
    std::map<std::string,unsigned> widths;
    unsigned address_width=0,data_width=0,timeout=0,effect_delay=0;
    bool behavior_template=false;
    std::vector<Register> registers;
    std::vector<Phase> phases;
    std::vector<Model> models;
    bool apb()const{return protocol=="apb4";}
};
bool enabled(const nlohmann::json&);
void configure(nlohmann::json&,const nlohmann::json&);
void validate(const nlohmann::json&,std::string_view source);
void bind(DutInfo&,const nlohmann::json&);
nlohmann::json identity(const nlohmann::json&);
// Frozen independently recomputed physical operation expectations for S11.
// Empty object for ordinary P09; never a second source of project authority.
nlohmann::json behavior_manifest(const nlohmann::json&);
void describe(nlohmann::json&);
}
