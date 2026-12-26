#pragma once

#include <bitset>
#include <cstdint>
#include <string>
#include <string_view>

namespace svut {
namespace scenario {
inline constexpr unsigned max_width = 256;
inline constexpr unsigned max_cycles = 65536;
using Word = std::bitset<max_width>;

// Bits above width are zero. Walking positions start at the LSB.
Word pattern(unsigned width, std::string_view name, unsigned position = 0);

struct Vectors {
    std::string memh; // One {reset,valid,opcode,a,b} per line, MSB first.
    unsigned cycles = 0;
};

// Invalid input throws std::invalid_argument. No filesystem or shared RNG state.
Vectors compile(std::string_view source, unsigned width = 16, std::uint64_t seed = 1);
} // namespace scenario

int scenario_cli(int argc, char** argv);
} // namespace svut
