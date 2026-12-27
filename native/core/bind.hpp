#pragma once

#include <string>
#include <vector>

namespace svut {
// args starts with "bind". Writes a JSON report to stdout, never to PROJECT.
int bind_cli(const std::vector<std::string>& args);
} // namespace svut
