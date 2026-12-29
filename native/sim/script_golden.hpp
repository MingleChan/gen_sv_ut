#pragma once
#include <string>
#include <vector>
namespace svut::script_golden {
// All external execution is an explicit, one-use approved plan. This CLI
// never executes an arbitrary stored command or a script on import/verify.
int cli(const std::vector<std::string>& args);
}
