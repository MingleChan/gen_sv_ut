#pragma once
#include "sim/events.hpp"

namespace svut::event_values {
inline constexpr std::uint64_t max_width=1024;

// Analyzed evidence, not a reclassification of the run's E01 verdict.
enum class State { ready, missing_width, unsupported_width, invalid };
enum class BitState {
    known_equal, known_difference, unknown, masked, mask_missing, operand_missing
};
enum class Operand { expected, actual, mask };
enum class Format { hex, binary, unsigned_decimal, signed_decimal, signed_q };
enum class FormatState { available, missing, unknown_value, unsupported, invalid };

struct Source {
    std::string run,task,domain,channel,field,kind,result,region;
    std::uint64_t seq=0;
    std::optional<std::uint64_t> epoch,tick,time_fs,input_seq,beat;
};

struct BitDetail {
    std::uint32_t position=0;                 // Original LSB=0, never HEX padding
    std::optional<char> expected,actual,mask;  // Null means not recorded
    BitState state=BitState::mask_missing;
    bool raw_known_difference=false;
    bool raw_unknown=false;                   // either raw operand X or Z
    bool raw_missing=false;
};

struct Counts {
    std::uint32_t selected=0,masked=0,mask_missing=0;
    // Partition of selected bits. Missing has precedence when one operand
    // is absent; raw_unknown below is independent and still reflects any
    // X/Z in an actually captured operand.
    std::uint32_t known_equal=0,known_difference=0,unknown=0,missing=0;
    std::uint32_t raw_known_difference=0,raw_unknown=0,raw_missing=0;
    std::uint32_t masked_known_difference=0,masked_unknown=0;
};

struct Analysis {
    State state=State::missing_width;
    Source source;
    std::optional<std::uint64_t> width;
    std::optional<std::string> expected,actual,mask;
    std::string reason;
    std::vector<BitDetail> bits;              // Original positions ascending LSB=0
    Counts counts;
};

// Reject malformed manually supplied Events too. Unsupported widths retain
// metadata, never a truncated numerical interpretation.
Analysis analyze(const events::Event&);

struct Formatted {
    FormatState state=FormatState::missing;
    std::string text;                         // Empty if non-numerical/unavailable
    std::string reason;
    std::optional<std::uint64_t> width;
    std::uint32_t left_padding=0;             // Display-only HEX high zeros
    std::uint32_t fractional_bits=0;          // Explicit signed scale 2^-F
    bool has_unknown=false;                   // Even if excluded by mask
};

// Formatting does not apply the comparison mask to a raw value. Q = signed
// two's-complement integer / 2^F, 0 <= F <= original width. Exact decimal,
// not double/long-long conversion. Masks are displayed only HEX/BIN.
Formatted format(const Analysis&, Operand, Format, unsigned fractional_bits=0);
}
