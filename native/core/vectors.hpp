#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace svut {
// Validated fixed-width bit pattern, suitable for a sized SV literal.
std::string vector_hex(std::string_view text, unsigned width, bool is_signed);

// args[0] == "vectors". Returns 0 on success, 2 for bad input, 1 for I/O errors.
int vectors_cli(const std::vector<std::string>& args);
} // namespace svut
