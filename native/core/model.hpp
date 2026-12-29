#pragma once
#include <filesystem>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace svut {
namespace csr { struct CsrControl; }
namespace responders { struct PeripheralResponders; }
namespace coverage { struct Plan; }
namespace multiclock { struct MultiClock; }
namespace dpi_model { struct Model; }
namespace burst { struct BurstPlan; }

struct ParamInfo {
    std::string name, param_kind, data_type, default_val;
    bool is_local() const { return param_kind == "localparam"; }
    std::string decl_str(bool with_semicolon = true) const;
};

struct PortInfo {
    std::string name, direction, data_type;
    bool is_signed = false;
    std::string packed_dim, unpacked_dim;

    bool is_custom_type() const;
    bool is_scalar() const;
    bool has_unpacked() const;
    std::vector<std::string> unpacked_dim_list() const;
    std::string sv_var_type() const;
    std::string sv_net_type() const;
    std::string zero_literal() const;
    std::string ones_literal() const;
    std::string declaration() const;
};

struct InterfaceInfo {
    std::string name, type;
    struct Field { std::string flat_name, member_name; };
    std::vector<Field> fields;
};

// Keep the state-file projection distinct from parser-only data.
struct DutSummary {
    struct Param { std::string kind, name, text; };
    struct Port { std::string name, direction, text; };
    std::string module;
    std::filesystem::path dut_file;
    std::string clk_name;
    bool has_clk_port;
    std::string rst_name;
    bool has_rst_port;
    std::vector<Param> params;
    std::vector<Port> ports;
};

// A generated P08 channel is optional; the default preserves the entire
// fixed-latency generator and old template byte contract.
struct ElasticProtocol {
    std::string mode;
    std::map<std::string,std::string> ports;
    std::map<std::string,unsigned> widths;
    std::vector<std::string> request_payload,response_payload;
    unsigned capacity=0,wait_ready=0,wait_available=0,wait_consume=0;
    unsigned same_id_depth=0;
    std::string id_reuse;
    bool enabled() const { return !mode.empty(); }
    bool tagged() const { return mode=="ordered_tagged"; }
    bool id_ordered() const { return mode=="id_ordered"; }
    bool id_witness() const { return id_ordered()&&ports.contains("request_seq"); }
    bool wire_tagged() const { return tagged()||id_witness(); }
};

// Typed F10 declarations are optional; legacy generation remains byte-identical.
struct SvaRule {
    std::string kind, port;
    bool enabled=false;
    unsigned width=0;
    std::uint64_t value=0, lo=0, hi=0;
};

struct DutInfo {
    std::string module_name;
    std::filesystem::path dut_file;
    std::vector<std::string> pkg_imports;
    std::vector<ParamInfo> params;
    std::vector<PortInfo> ports;
    std::string clk_name = "tb_clk";
    bool has_clk_port = false;
    std::string rst_name = "tb_rst_n";
    bool has_rst_port = false;
    std::string rst_pol = "low";
    std::string clk_edge = "posedge";
    std::vector<std::filesystem::path> source_files;
    std::vector<std::filesystem::path> include_dirs;
    std::vector<std::string> defines;
    std::vector<InterfaceInfo> interfaces;
    ElasticProtocol elastic;
    std::vector<SvaRule> sva_rules;
    // Opt-in auxiliary physical ports: one independent owner, disjoint from
    // the primary data driver/checker and from shared clock/reset.
    std::map<std::string,std::string> auxiliary_owner;
    std::shared_ptr<const csr::CsrControl> csr_control;
    std::shared_ptr<const responders::PeripheralResponders> peripheral_responders;
    std::shared_ptr<const coverage::Plan> scenario_coverage;
    std::shared_ptr<const multiclock::MultiClock> multiclock;
    std::shared_ptr<const dpi_model::Model> dpi_model;
    std::shared_ptr<const burst::BurstPlan> burst_plan;

    DutSummary summary() const;
};

} // namespace svut
