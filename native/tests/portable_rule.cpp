#include "core/rule_templates.hpp"
#include <cstdint>
#include <iostream>
#include <stdexcept>

// Compile the MSVC arithmetic path on every host, including GCC builds.
int main() {
    using namespace svut::rules;
    const std::vector<PortSpec> ports{{"a",64,true},{"b",64,true}};
    const auto check = [&](const std::string& expr, int width, int64_t a, int64_t b,
                           int64_t expected, const std::string& event) {
        const auto result = evaluate_expression(expr, ports, {"out",width,true}, {{{"a",a},{"b",b}}}, true);
        if (!result.diag.ok || result.rows.size()!=1 ||
            result.rows[0]["expected"]!=expected || result.rows[0]["boundary"]!=event)
            throw std::runtime_error(expr + ": " + result.diag.message + result.rows.dump());
    };
    check("sat_signed(a*b,64)",64,INT64_MIN,-1,INT64_MAX,"POS_SAT");
    check("sat_signed(a*b,64)",64,INT64_MIN,INT64_MAX,INT64_MIN,"NEG_SAT");
    check("sat_signed(a*b,64)",64,INT64_MAX,INT64_MAX,INT64_MAX,"POS_SAT");
    check("wrap_signed(a*b,64)",64,INT64_MAX,INT64_MAX,1,"WRAP");
    check("wrap_signed(a*b,64)",64,INT64_MIN,1,INT64_MIN,"IN_RANGE");
    check("wrap_signed(a+b,64)",64,INT64_MAX,1,INT64_MIN,"WRAP");
    check("wrap_signed(a-b,64)",64,INT64_MIN,1,INT64_MAX,"WRAP");
    check("wrap_signed(a*b,13)",13,-4095,3,-4093,"WRAP");
    check("sat_signed(-a,64)",64,INT64_MIN,0,INT64_MAX,"POS_SAT");
    check("sat_signed(a+b,63)",63,INT64_MAX,0,INT64_MAX/2,"POS_SAT");
    check("sat_signed(a*b,64)",64,INT64_C(4294967297),-3,INT64_C(-12884901891),"IN_RANGE");
    std::cout << "Portable rule arithmetic passed\n";
}
