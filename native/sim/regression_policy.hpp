#pragma once
#include <optional>
#include <string_view>

namespace svut::sim {
// Aggregation only. Individual execution/audit/qualification must already
// have been independently evaluated before a task enters either success bin.
enum class RegressionPolicy { Strict, AllowSmoke };
inline constexpr std::string_view regression_policy_key(RegressionPolicy policy) {
    return policy==RegressionPolicy::AllowSmoke?"allow-smoke":"strict";
}
inline constexpr std::optional<RegressionPolicy> parse_regression_policy(std::string_view value) {
    if(value=="strict")return RegressionPolicy::Strict;
    if(value=="allow-smoke")return RegressionPolicy::AllowSmoke;
    return {};
}
inline constexpr bool regression_policy_accepts(RegressionPolicy policy,
        std::size_t total,std::size_t formalPassed,std::size_t smokePassed) {
    if(!total||formalPassed>total||smokePassed>total-formalPassed)return false;
    if(policy==RegressionPolicy::Strict)return formalPassed==total;
    return formalPassed+smokePassed==total;
}
} // namespace svut::sim
