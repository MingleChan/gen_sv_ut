#pragma once
#include "third_party/json.hpp"
#include <string>
#include <string_view>
#include <vector>
namespace svut::fixed_point {
using J=nlohmann::json;
struct Format {unsigned width=0,fraction=0;};
struct Comparison {
    bool match=false,known=false;
    std::string status,difference_ulp,threshold_ulp;
};
// Fully known, exact-width, MSB-first two's-complement bits; X/Z always fail.
// Threshold and distance are exact nonnegative decimal strings. Invalid format,
// undeclared/invalid tolerance and malformed operands throw invalid_argument.
Comparison compare(Format,std::string_view expectedBits,std::string_view actualBits,const J& tolerance);
// Strict declaration; every truncation point, intermediate and output policy
// is explicit. Arithmetic faults return status and null expected.
J evaluate(const J& declaration,const J& inputs);
Format output_format(const J& declaration);
J operand_formats(const J& declaration);
std::string generate_sv(const J& declaration);
// Pure declaration/bit computation; project/bundle binding is a separate
// production artifact layer using the F08 canonical binding.
int cli(const std::vector<std::string>& args);
}
