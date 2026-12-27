#pragma once

#include <string>
#include <vector>

namespace svut {
// args[0] == "vectors". Returns 0 on success, 2 for bad input, 1 for I/O errors.
int vectors_cli(const std::vector<std::string>& args);
} // namespace svut
