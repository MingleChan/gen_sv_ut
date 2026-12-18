#pragma once
#include <string>
namespace svut {
// Use the same model selection and editable defaults as the generator.
std::string rm_template(const std::string& instructions, const std::string& testcase);
}
