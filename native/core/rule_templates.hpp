#pragma once

#include "third_party/json.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace svut::rules {

struct PortSpec {
    std::string name;
    int width = 1;
    bool is_signed = false;
};

struct ExprDiagnostic {
    bool ok = false;
    std::string code;    // OK, SYNTAX_ERROR, UNKNOWN_FIELD, NON_WHITELIST_FUNCTION, IMPLICIT_TRUNCATION, UNCONFIRMED_BINDING
    std::string message;
    std::string token;
    int column = 0;
};

struct ExprEvalResult {
    ExprDiagnostic diag;
    int intermediate_width = 0;
    bool intermediate_signed = false;
    int64_t intermediate_min = 0;
    int64_t intermediate_max = 0;
    int output_width = 0;
    bool output_signed = false;
    int64_t output_min = 0;
    int64_t output_max = 0;
    std::string mode; // sat_signed, sat_unsigned, wrap_signed, wrap_unsigned, exact
    nlohmann::json rows = nlohmann::json::array();
};

// Compile & evaluate a restricted arithmetic expectation expression strictly from
// user-declared input rows (never from DUT actual outputs).
ExprEvalResult evaluate_expression(const std::string& expr,
                                   const std::vector<PortSpec>& inputs,
                                   const PortSpec& target_output,
                                   const std::vector<std::map<std::string, int64_t>>& input_rows,
                                   bool binding_confirmed = true);

// Rename port identifiers in a restricted expression cleanly (token-aware).
std::string migrate_expression_ports(const std::string& expr,
                                     const std::map<std::string, std::string>& renames);

struct FifoStep {
    bool push = false;
    bool pop = false;
    uint64_t din = 0;
};

struct FifoPolicy {
    int depth = 3;
    int data_width = 8;
    std::string full_write = "ignore_drop"; // ignore_drop, simultaneous_push_pop, reject_error
    std::string empty_read = "ignore_noop"; // ignore_noop, hold_zero, reject_error
    std::string wrap = "circular_modulo";
    bool binding_confirmed = true;
};

struct FifoEvalResult {
    ExprDiagnostic diag;
    nlohmann::json cycles = nlohmann::json::array();
    int total_pushes = 0;
    int total_pops = 0;
    int full_write_events = 0;
    int empty_read_events = 0;
    int wrap_events = 0;
};

FifoEvalResult evaluate_fifo(const FifoPolicy& policy,
                             const std::vector<FifoStep>& steps);

} // namespace svut::rules
