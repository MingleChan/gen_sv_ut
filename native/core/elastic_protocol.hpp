#pragma once

#include "core/project_ir.hpp"
#include "core/model.hpp"

namespace svut::elastic {
// Convert an explicitly named CLI/Studio protocol declaration to stable IR
// port references. No DUT signal is inferred from a similar-looking name.
ir::Json declaration(const ir::Json& doc, const ir::Json& config);
void validate(const ir::Json& doc, std::string_view source);
void bind(DutInfo& dut, const ir::Json& doc);
bool enabled(const ir::Json& doc);
ir::Json identity(const ir::Json& doc);
void describe(ir::Json& doc);
ir::Json presentation(const ir::Json& doc);
}
