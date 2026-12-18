#pragma once
#include "core/sv_text.hpp"

namespace svut::sv {

// All views point into the preprocessed source and are consumed before returning.
void parse_declarations(DutInfo& dut, View source, bool hash_params, View params,
                        View ports, View body);
} // namespace svut::sv
