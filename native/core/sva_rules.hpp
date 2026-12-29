#pragma once
#include "core/project_ir.hpp"
#include "core/generator.hpp"

namespace svut::sva {
bool managed(const ir::Json& row);
ir::Json identity(const ir::Json& doc);
void validate(const ir::Json& doc,std::string_view source);
void configure(ir::Json& doc,const ir::Json& config);
void bind(DutInfo& dut,const ir::Json& doc);
void describe(ir::Json& doc);
void context(Context& c,const DutInfo& dut);
}
