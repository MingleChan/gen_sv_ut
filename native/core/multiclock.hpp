#pragma once
#include "core/generator.hpp"
#include "core/project_ir.hpp"
#include <memory>
#include <vector>
namespace svut::multiclock {
inline constexpr auto key="p07_multiclock";
inline constexpr auto library="tb/observation/svut_multiclock.sv";
struct Pin { std::string id,name; unsigned width=0; };
struct Window { std::uint64_t start=0,end=0; };
struct Domain {
    std::string clock_id,reset_id,edge,polarity;
    Pin clock,reset,token;
    std::vector<Pin> gates;
    std::vector<Window> windows;
    std::uint64_t period=0,phase=0;
};
struct Link { std::string source_id,target_id; };
struct MultiClock {
    std::uint64_t precision=0;
    std::string precision_sv,plan_sha;
    std::vector<Domain> domains;
    std::vector<Link> links;
};
bool enabled(const ir::Json& doc);
void configure(ir::Json& doc,const ir::Json& config);
void validate(const ir::Json& doc,std::string_view source);
std::shared_ptr<const MultiClock> decode(const ir::Json& doc);
void bind(DutInfo& dut,const ir::Json& doc);
ir::Json identity(const ir::Json& doc);
void describe(ir::Json& doc);
void context(Context& c,const DutInfo& dut);
}
