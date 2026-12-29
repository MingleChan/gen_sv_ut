#include "core/generator.hpp"
#include "core/sva_rules.hpp"
#include "core/elastic_generator.hpp"
#include "core/scenario_codegen.hpp"
#include "core/golden_codegen.hpp"
#include "core/csr_generator.hpp"
#include "core/peripheral_responder.hpp"
#include "core/coverage_generator.hpp"
#include "core/multiclock.hpp"
#include "core/dpi_model.hpp"
#include "core/burst_generator.hpp"

#include <unordered_map>
#include <algorithm>

namespace svut {
void validate_auxiliary_ownership(const DutInfo& dut) {
    for(const auto& [name,owner]:dut.auxiliary_owner){
        const auto it=std::find_if(dut.ports.begin(),dut.ports.end(),
            [&](const PortInfo& port){return port.name==name;});
        const auto bad=[&](const char* reason){throw std::invalid_argument("auxiliary port "+name+": "+reason);};
        if(owner.empty()||it==dut.ports.end())bad("missing physical port or owner");
        if(control(dut,*it)||it->direction=="inout"||it->has_unpacked()||it->is_custom_type()||
           (it->direction!="input"&&it->direction!="output"))bad("invalid physical auxiliary port");
        for(const auto& [role,p]:dut.elastic.ports){(void)role;if(name==p)bad("overlaps primary elastic control");}
        for(const auto* group:{&dut.elastic.request_payload,&dut.elastic.response_payload})
            if(std::find(group->begin(),group->end(),name)!=group->end())bad("overlaps primary elastic payload");
        for(const auto& rule:dut.sva_rules)if(rule.enabled&&rule.port==name)bad("overlaps primary assertion");
    }
}
void claim_auxiliary(DutInfo& dut,const std::string& name,const std::string& owner){
    if(!dut.auxiliary_owner.emplace(name,owner).second)
        throw std::invalid_argument("auxiliary port "+name+": multiple owners");
    try{validate_auxiliary_ownership(dut);}
    catch(...){dut.auxiliary_owner.erase(name);throw;}
}
namespace {
using std::string;
using std::to_string;
using Ports = std::vector<const PortInfo*>;

struct Signals {
    Ports all, inputs, outputs, ios, auxiliary_pins;
    explicit Signals(const DutInfo& d) {
        for (const auto& p : d.ports) {
            if (control(d, p)) continue;
            all.push_back(&p);
            if (auxiliary(d,p)) { auxiliary_pins.push_back(&p); continue; }
            if (p.direction == "input") inputs.push_back(&p);
            else if (p.direction == "output") outputs.push_back(&p);
            else ios.push_back(&p);
        }
    }
};

void add(string& dest, const string& line, const char* separator = "\n") {
    if (!dest.empty()) dest += separator;
    dest += line;
}

void fallback(string& dest, const char* text) {
    if (dest.empty()) dest = text;
}

string posix_path(const std::filesystem::path& path) {
    const auto s = std::filesystem::weakly_canonical(std::filesystem::absolute(path)).generic_u8string();
    return string(s.begin(), s.end());
}

string unpacked(const PortInfo& p) {
    return p.unpacked_dim.empty() ? "" : " " + p.unpacked_dim;
}

string connection(const string& pin, const string& value) {
    return "        ." + pin + "(" + value + ")";
}

void metadata(Context& c, const DutInfo& d) {
    c["TOP_MODULE"] = d.module_name;
    auto& upper = c["TOP_MODULE_UPPER"] = d.module_name;
    for (char& ch : upper) if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
    const auto path = posix_path(d.dut_file);
    auto quote=[](const string& p) { return p.find_first_of(" #") == string::npos ? p : '"' + p + '"'; };
    if(d.source_files.empty()) c["DUT_FILE_PATH"]=quote(path);
    else for(const auto& file:d.source_files) add(c["DUT_FILE_PATH"],quote(posix_path(file)));
    if(d.clk_edge!="posedge"&&d.clk_edge!="negedge") throw std::invalid_argument("Invalid clock sampling edge");
    c["CLK_EDGE"]=d.clk_edge;
    c["CLK_OPPOSITE_EDGE"]=d.clk_edge=="posedge"?"negedge":"posedge";
    for (const auto& imp : d.pkg_imports) add(c["PKG_IMPORTS"], "    " + imp);
    fallback(c["PKG_IMPORTS"], "    // No external package imports detected in DUT");
    // Keep the frozen legacy/Python filelist byte contract. Only formal IR
    // elaboration supplies ordered source_files and owns the safe quoting
    // of a newly generated multi-source compilation declaration.
    for (const auto& dir : d.include_dirs) {
        const auto include=posix_path(dir);
        add(c["RTL_EXTRA_LINES"], "+incdir+" + (d.source_files.empty()?include:quote(include)));
    }
    for (const auto& def : d.defines) add(c["RTL_EXTRA_LINES"], "+define+" + def);
    fallback(c["RTL_EXTRA_LINES"], "// (No -I / -D options specified)");
    c["CLK_NAME"] = d.clk_name;
    c["RST_NAME"] = d.rst_name;
    c["RST_POL"] = d.rst_pol;
    const bool low = d.rst_pol == "low";
    c["RST_ACTIVE_EDGE"] = low ? "negedge" : "posedge";
    c["RST_ACTIVE_VAL"] = low ? "1'b0" : "1'b1";
    c["RST_INACTIVE_VAL"] = low ? "1'b1" : "1'b0";
    c["SVA_DISABLE_EXPR"] = low ? "!" + d.rst_name : d.rst_name;
    string decls, inst;
    for (const auto& p : d.params) {
        add(c["PKG_PARAM_DECLS"], "    " + p.decl_str());
        add(decls, "    " + p.decl_str(false), ",\n");
        if (!p.is_local()) add(inst, connection(p.name, p.name), ",\n");
    }
    fallback(c["PKG_PARAM_DECLS"], "    // No parameters declared in DUT");
    c["IF_PARAM_DECL"] = decls.empty() ? "" : "#(\n" + decls + "\n) ";
    c["IF_PARAM_INST"] = inst.empty() ? "" : " #(\n" + inst + "\n    )";
}

// Both tri-state assignments and assertions need a generate loop per array dimension.
template<class Body>
string generate_loop(const PortInfo& p, bool io, Body body) {
    string block, indent = "    ", sub;
    const auto rank = p.unpacked_dim_list().size();
    for (std::size_t i = 0; i < rank; ++i) {
        auto g = (io ? "g_" : "g") + to_string(i);
        auto bounds = "(" + p.name + ", " + to_string(i + 1) + ")";
        add(block, indent + "for (genvar " + g + " = $low" + bounds + "; " + g + " <= $high" +
                   bounds + "; " + g + "++) begin : gen_" + (io ? "io_" : "sva_") + p.name + "_" + to_string(i));
        indent += "    ";
        sub += "[" + g + "]";
    }
    add(block, body(indent, sub));
    while (indent.size() > 4) {
        indent.resize(indent.size() - 4);
        add(block, indent + "end");
    }
    return block;
}

void interface_signals(Context& c, const Signals& s) {
    auto& decl = c["IF_SIGNAL_DECLS"];
    auto& zero = c["IF_ZERO_INIT_BODY"];
    auto& driver = c["IF_DRV_CB_SIGNALS"];
    auto& monitor = c["IF_MON_CB_SIGNALS"];
    auto& reset = c["IF_RESET_SIGS_BODY"];
    string names;
    for (const auto* group : {&s.inputs, &s.outputs, &s.ios}) {
        for (auto p : *group) {
            const auto& n = p->name;
            const auto type = "    " + p->sv_var_type() + " ";
            const auto tail = n + unpacked(*p) + ";";
            const bool io = p->direction == "inout";
            add(decl, (io ? "    " + p->sv_net_type() + " " : type) + tail);
            add(monitor, "        input  " + n + ";");
            if (p->direction == "output") {
                add(driver, "        input  " + n + ";");
                continue;
            }
            add(decl, type + "ut_drv_" + tail);
            if (io) {
                add(names, n, ", ");
                add(decl, "    logic ut_oe_" + n + ";");
                add(decl, generate_loop(*p, true, [&](const string& pad, const string& sub) {
                    return pad + "assign " + n + sub + " = (ut_enabled && ut_oe_" + n +
                           ") ? ut_drv_" + n + sub + " : 'z;";
                }));
                add(driver, "        output " + n + "_drv = ut_drv_" + n + ";");
                add(driver, "        output " + n + "_oe  = ut_oe_" + n + ";");
                add(driver, "        input  " + n + ";");
                add(monitor, "        input  " + n + "_oe = ut_oe_" + n + ";");
                add(reset, "        drv_cb." + n + "_drv <= " + p->zero_literal() + ";");
                add(reset, "        drv_cb." + n + "_oe  <= 1'b0;");
            } else {
                string idle = "'0";
                if (p->has_unpacked() || p->is_custom_type()) {
                    idle = "ut_zero_" + n;
                    add(decl, type + "ut_zero_" + tail);
                    if (!p->is_custom_type() || !p->has_unpacked())
                        add(zero, "        " + idle + " = " +
                            (p->is_custom_type() ? p->data_type + "'('0)" : p->zero_literal()) + ";");
                }
                add(decl, "    assign " + n + " = ut_enabled ? ut_drv_" + n + " : " + idle + ";");
                add(driver, "        output " + n + " = ut_drv_" + n + ";");
                add(reset, "        drv_cb." + n + " <= " + idle + ";");
            }
        }
    }
    for(auto p:s.auxiliary_pins)add(decl,"    "+p->sv_var_type()+" "+p->name+unpacked(*p)+";");
    fallback(decl, "    // No data ports in DUT");
    fallback(zero, "        // No unpacked-array zero constants required");
    fallback(driver, "        // No synchronous signals");
    fallback(monitor, "        // No synchronous signals");
    fallback(reset, "        // No input ports to reset");
    c["TB_INOUT_COMMENT_OR_LOGIC"] = names.empty()
        ? "    // Inout tri-state reference example (no inout ports detected in current DUT):\n"
          "    // wire [DATA_W-1:0] pad_io = (ut_enabled && pad_oe) ? pad_drv : 'z;"
        : "    // Inout tri-state hardware gate (ut_enabled && ut_oe_<io>) wired in dut_if for: " + names +
          "\n    // Drive txn.<io>_oe = 1'b1 and txn.<io>_drv = val via Driver; async reset forces 'z in 0ns.";
}

void connections(Context& c, const DutInfo& d, const Signals& s) {
    auto& logic = c["TB_INOUT_COMMENT_OR_LOGIC"];
    auto& pins = c["DUT_PORT_CONNS"];
    std::unordered_map<string, string> members;
    for (const auto& bus : d.interfaces) {
        add(logic, "    " + bus.type + " bus_" + bus.name + "();");
        add(pins, connection(bus.name, "bus_" + bus.name), ",\n");
        for (const auto& f : bus.fields) members[f.flat_name] = bus.name + "." + f.member_name;
    }
    for (const auto& p : d.ports) {
        auto signal = "dut_if_inst." + p.name;
        if (const auto it = members.find(p.name); it != members.end()) {
            auto bus = "bus_" + it->second;
            if (p.direction == "output") std::swap(bus, signal);
            add(logic, "    assign " + bus + " = " + signal + ";");
        } else add(pins, connection(p.name, control(d,p) ? p.name : signal), ",\n");
    }
    auto& ports = c["SVA_PORT_DECLS"];
    auto& binds = c["SVA_BIND_CONNS"];
    ports = "    input logic " + d.clk_name + ",\n    input logic " + d.rst_name;
    binds = connection(d.clk_name, d.has_clk_port ? d.clk_name : "tb_top." + d.clk_name)
        + ",\n" + connection(d.rst_name, d.has_rst_port ? d.rst_name : "tb_top." + d.rst_name);
    for (auto p : s.all) {
        add(ports, "    input " + p->sv_var_type() + " " + p->name + unpacked(*p), ",\n");
        const auto it = members.find(p->name);
        add(binds, connection(p->name, it == members.end() ? p->name : it->second), ",\n");
    }
    auto& checks = c["SVA_AUTO_CHECKS"];
    const auto event = "@("+d.clk_edge+" " + d.clk_name + ") disable iff (" + c.at("SVA_DISABLE_EXPR") + ")";
    const auto has_rule=[&](std::string_view kind){return std::any_of(d.sva_rules.begin(),d.sva_rules.end(),
        [&](const SvaRule& rule){return rule.enabled&&(kind.empty()||rule.kind==kind);});};
    const bool f10=has_rule("")&&d.elastic.enabled();
    for (auto p : s.outputs) {
        const auto& n = p->name;
        bool response_data=false,handshake=false;
        if(f10){
            const auto& e=d.elastic;
            response_data=std::find(e.response_payload.begin(),e.response_payload.end(),n)!=e.response_payload.end();
            if(e.tagged())response_data=response_data||n==e.ports.at("response_epoch")||n==e.ports.at("response_seq");
            handshake=n==e.ports.at("request_ready")||n==e.ports.at("response_valid");
        }
        const auto predicate=response_data?"("+d.elastic.ports.at("response_valid")+" !== 1'b1) || ":string{};
        const auto duplicate=response_data&&has_rule("DATA_KNOWN")?"DATA_KNOWN":
                             handshake&&has_rule("CTRL_KNOWN")?"CTRL_KNOWN":"";
        const auto error = "else if (!dut_scb::masked_sample(\"" + n + "\")) report_sva_error(\"a_no_xz_" +
                           n + "\", $sformatf(\"Output ";
        const string finish = " contains X/Z at time %0t\", $time));";
        if (!p->has_unpacked()) {
            const auto action=string(duplicate).empty()?error+"'"+n+"'"+finish:
                "else if (!dut_scb::masked_sample(\""+n+"\")) svut_f10_report_once(\""+duplicate+"\", \""+
                (response_data?"response":"handshake")+"\");";
            add(checks, "    property p_no_xz_" + n + ";\n        " + event +
                "\n        "+predicate+"!$isunknown(" + n + ");\n    endproperty\n    a_no_xz_" + n +
                ": assert property (p_no_xz_" + n + ")\n        " + action, "\n\n");
        } else {
            add(checks, generate_loop(*p, false, [&](const string& pad, const string& sub) {
                return pad + "a_no_xz_" + n + ": assert property (" + event + " " + predicate + "!$isunknown(" +
                       n + sub + "))\n" + pad + "    " + error + "array '" + n + "' element" + finish;
            }), "\n\n");
        }
    }
    fallback(checks, "    // No output ports detected for automatic X/Z assertions");
}

// A scalar emits plain statements. An unpacked array emits a single foreach.
struct Elements {
    string indices, sub, label, offset;
    explicit Elements(const PortInfo& p) {
        const auto rank = p.unpacked_dim_list().size();
        for (std::size_t i = 0; i < rank; ++i) {
            const auto index = "i" + to_string(i);
            add(indices, index, ", ");
            sub += "[" + index + "]";
            label += "[%0d]";
            offset += " + " + index;
        }
    }
    string loop(const string& target, std::initializer_list<string> lines, int spaces = 8) const {
        const string pad(spaces, ' ');
        string out;
        if (!indices.empty()) add(out, pad + "foreach (" + target + "[" + indices + "]) begin");
        for (const auto& line : lines) add(out, pad + (indices.empty() ? "" : "    ") + line);
        if (!indices.empty()) add(out, pad + "end");
        return out;
    }
};

string sprint(const PortInfo& p, const string& name) {
    const Elements e(p);
    const auto args = (e.indices.empty() ? "" : e.indices + ", ") + "this." + name + e.sub;
    return e.loop("this." + name, {"s = {s, $sformatf(\"" + name + e.label +
        (p.is_custom_type() ? "=%p " : "=0x%0h ") + "\", " + args + ")};"});
}

void transactions(Context& c, const Signals& s) {
    auto& inputs = c["TXN_IN_RAND_DECLS"];
    auto& outputs = c["TXN_OUT_DECLS"];
    auto& constraints = c["TXN_DEFAULT_CONSTRAINTS"];
    auto& copy_in = c["TXN_COPY_INPUTS"];
    auto& copy_out = c["TXN_COPY_OUTPUTS"];
    auto& show_in = c["TXN_SPRINT_IN_BODY"];
    auto& show_out = c["TXN_SPRINT_OUT_BODY"];
    auto& compare = c["TXN_COMPARE_BODY"];
    auto& diff = c["SCB_DIFF_BODY"];
    auto& field_names = c["SCB_FIELD_NAMES"];
    auto& audit = c["SCB_AUDIT_BODY"];
    auto& event_fields = c["SCB_EVENT_BODY"];
    auto& widths = c["SCB_OUTPUT_WIDTHS"];
    auto& rules = c["SCB_OUTPUT_RULES"];
    auto copy = [](const string& n) { return "        this." + n + " = rhs." + n + ";"; };
    for (auto group : {&s.inputs, &s.ios}) {
        for (auto p : *group) {
            string field = p->name;
            if (p->direction == "inout") {
                add(inputs, "    rand logic " + field + "_oe;");
                add(constraints, "        soft " + field + "_oe == 1'b0;");
                add(copy_in, copy(field + "_oe"));
                add(show_in, "        s = {s, $sformatf(\"" + field + "_oe=%0b \", this." + field + "_oe)};");
                field += "_drv";
            }
            add(inputs, "    rand " + p->sv_var_type() + " " + field + unpacked(*p) + ";");
            add(copy_in, copy(field));
            add(show_in, sprint(*p, field));
        }
    }
    for (auto group : {&s.ios, &s.outputs}) {
        for (auto p : *group) {
            const auto& n = p->name;
            add(outputs, "    " + p->sv_var_type() + " " + n + unpacked(*p) + ";");
            add(outputs, "    bit check_" + n + " = 1'b0;");
            add(copy_out, copy(n));
            add(copy_out, copy("check_" + n));
            add(show_out, sprint(*p, n));
        }
    }
    for (auto group : {&s.outputs, &s.ios}) {
        for (auto p : *group) {
            const Elements e(*p);
            const auto& n = p->name;
            const auto f = n + e.sub;
            const string fmt = p->is_custom_type() ? "%p" : "0x%0h";
            add(compare, "        if (this.check_" + n + ") begin");
            add(compare, e.loop("this." + n, {"checked_cnt++;",
                "if (this." + f + " !== rhs." + f + ") all_match = 1'b0;"}, 12));
            add(compare, "        end");
            const auto label = e.indices.empty() ? "\"" + n + "\""
                : "$sformatf(\"" + n + e.label + "\", " + e.indices + ")";
            // Witness original values before F06 modifies its private copies.
            add(event_fields, "        begin");
            add(event_fields, "            typedef " + p->sv_var_type() + " element_t;");
            add(event_fields, "            typedef logic [$bits(element_t)-1:0] event_bits_t;");
            add(event_fields, "            event_bits_t event_mask = '1;");
            add(event_fields, "            bit event_required = ch.required_fields.exists(\"" + n + "\");");
            add(event_fields, "            if (slot != null) foreach (slot.active_rules[i]) begin");
            add(event_fields, "                if (slot.active_rules[i].field_name == \"" + n + "\") begin");
            add(event_fields, "                    event_mask = event_bits_t'(slot.active_rules[i].mask);");
            add(event_fields, "                    event_required = 1;");
            add(event_fields, "                end");
            add(event_fields, "            end");
            add(event_fields, "            if (event_required || exp.check_" + n + ") begin");
            add(event_fields, e.loop("exp." + n, {
                "compare_event(ch_name, exp, act, " + label + ", $bits(event_bits_t),",
                "    $sformatf(\"%b\", event_bits_t'(exp." + f + ")),",
                "    $sformatf(\"%b\", event_bits_t'(act." + f + ")),",
                "    $sformatf(\"%b\", event_mask), exp.check_" + n + ", event_required);"
            }, 16));
            add(event_fields, "            end");
            add(event_fields, "        end");
            add(widths, "        if (field_name == \"" + n + "\") return $bits(" + p->sv_var_type() + ");");
            add(rules, "        if (rule.field_name == \"" + n + "\") begin");
            add(rules, "            typedef " + p->sv_var_type() + " element_t;");
            add(rules, "            typedef logic [$bits(element_t)-1:0] bits_t;");
            add(rules, "            bits_t lhs, rhs;");
            add(rules, "            enabled = exp.check_" + n + ";");
            add(rules, e.loop("exp." + n, {
                "lhs = bits_t'(exp." + f + ");",
                "rhs = bits_t'(act." + f + ");",
                "for (int b = 0; b < $bits(bits_t); b++) begin",
                "    if (!rule.mask[b]) begin lhs[b] = 0; rhs[b] = 0; end",
                "end",
                "exp." + f + " = element_t'(lhs);",
                "act." + f + " = element_t'(rhs);",
                "has_unknown |= $isunknown(lhs) || $isunknown(rhs);",
                "has_diff |= lhs !== rhs;",
                "if (!issue_seen && (!enabled || has_unknown || has_diff))",
                "    first_issue(!enabled ? \"SKIP\" : (has_unknown ? \"UNKNOWN\" : \"DIFF\"),",
                "                rule.kind, exp, act, " + label + ", $sformatf(\"%0h\", lhs), $sformatf(\"%0h\", rhs));"
            }, 12));
            add(rules, "        end");
            // Fold all elements into one port obligation. Format only the first failing element.
            add(field_names, "        if (field_name == \"" + n + "\") return 1'b1;");
            add(audit, "        must_check = ch.required_fields.exists(\"" + n + "\");");
            add(audit, "        enabled = exp.check_" + n + ";");
            add(audit, "        if (must_check || (legacy_failed && enabled)) begin");
            // A typedef may hide an unpacked bit-stream type, which %h cannot format directly.
            if (p->is_custom_type())
                add(audit, "            typedef logic [$bits(" + p->sv_var_type() + ")-1:0] svut_field_bits;");
            auto sample = [&](const string& obj) {
                const auto value = obj + "." + f;
                return p->is_custom_type() ? "svut_field_bits'(" + value + ")" : value;
            };
            add(audit, "            has_unknown = 0;");
            add(audit, "            has_diff = 0;");
            add(audit, e.loop("exp." + n, {
                "has_unknown |= $isunknown(exp." + f + ") || $isunknown(act." + f + ");",
                "has_diff |= exp." + f + " !== act." + f + ";",
                "if (!issue_seen && (has_diff || (must_check && (!enabled || has_unknown))))",
                "    first_issue(!enabled ? \"SKIP\" : (must_check && has_unknown ? \"UNKNOWN\" : \"DIFF\"),",
                "                ch_name, exp, act, " + label + ",",
                "                $sformatf(\"%0h\", " + sample("exp") + "), $sformatf(\"%0h\", " + sample("act") + "));"
            }, 12));
            add(audit, "            if (must_check) begin");
            add(audit, "                if (ch.required_fields[\"" + n +
                       "\"].record(enabled, has_unknown, has_diff)) failed = 1'b1;");
            add(audit, "            end");
            add(audit, "        end");
            add(diff, "        if (!exp.check_" + n + ") diff_s = {diff_s, \"  [SKIP] " + n + " (check=0)\\n\"};");
            add(diff, "        else begin");
            add(diff, e.loop("exp." + n, {"diff_s = {diff_s, $sformatf(\"  [%s] %-20s | EXP: " + fmt +
                " | ACT: " + fmt + "\\n\", exp." + f + " !== act." + f + " ? \"DIFF\" : \" OK \", " +
                label + ", exp." + f + ", act." + f + ")};"}, 12));
            add(diff, "        end");
        }
    }
    fallback(event_fields, "        // No comparable output ports");
    fallback(inputs, "    // No input payload signals");
    fallback(outputs, "    // No output signals");
    fallback(constraints, "        // Add default soft constraints here");
    fallback(copy_out, "        // No port fields to copy");
    fallback(compare, "        // No output payload fields");
    fallback(show_in, "        s = {s, \"(no inputs) \"};");
    fallback(show_out, "        s = {s, \"(no outputs)\"};");
    fallback(diff, "        diff_s = {diff_s, \"  (No comparable output ports)\\n\"};");
    c["TXN_COPY_BODY"] = copy_in + "\n" + copy_out;
}

void driver_monitor(Context& c, const Signals& s) {
    const string base = "        vif.drv_cb.ut_drive_epoch <= vif.ut_epoch;\n"
                        "        vif.drv_cb.ut_valid_slot  <= 1'b";
    auto& payload = c["DRV_DRIVE_PAYLOAD_BODY"] = base + "1;";
    auto& idle = c["DRV_DRIVE_IDLE_BODY"] = base + "0;";
    auto& sample_in = c["MON_SAMPLE_IN_BODY"];
    auto& sample_out = c["MON_SAMPLE_OUT_BODY"];
    auto& rm = c["RM_DEFAULT_CALC_BODY"];
    for (auto p : s.inputs) {
        const auto& n = p->name;
        add(payload, "        vif.drv_cb." + n + " <= txn." + n + ";");
        add(idle, "        vif.drv_cb." + n + " <= " +
            (p->has_unpacked() || p->is_custom_type() ? "vif.ut_zero_" + n : "'0") + ";");
        add(sample_in, "        in_txn." + n + " = vif.mon_cb." + n + ";");
    }
    for (auto p : s.ios) {
        const auto& n = p->name;
        add(payload, "        vif.drv_cb." + n + "_drv <= txn." + n + "_drv;");
        add(payload, "        vif.drv_cb." + n + "_oe  <= txn." + n + "_oe;");
        add(idle, "        vif.drv_cb." + n + "_oe  <= 1'b0;");
        add(sample_in, "        in_txn." + n + "_oe = vif.mon_cb." + n + "_oe;");
    }
    for (auto group : {&s.outputs, &s.ios}) {
        for (auto p : *group) {
            const auto& n = p->name;
            add(sample_out, "        out_txn." + n + " = vif.mon_cb." + n + ";");
            if (p->direction == "output" && p->is_custom_type())
                add(rm, "        // Custom typedef '" + n + "': keep default-initialized value");
            else add(rm, "        exp_txn." + n + " = " + p->zero_literal() + ";");
        }
    }
    fallback(sample_in, "        // No input ports");
    fallback(sample_out, "        // No output ports");
    fallback(rm, "        // No output fields");
}

void stimulus(Context& c, const Ports& inputs) {
    auto& directed = c["STIM_DIRECTED_BODY"];
    auto& boundary = c["STIM_BOUNDARY_BODY"];
    auto& toggle = c["STIM_TOGGLE_BODY"];
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const auto& p = *inputs[i];
        const auto name = "txn." + p.name;
        if (p.is_custom_type()) {
            for (auto dest : {&directed, &boundary, &toggle})
                add(*dest, "        // Custom typedef '" + p.name + "': keep randomized value");
        } else if (p.is_scalar()) {
            add(directed, "        " + name + " = 1'(step_idx + " + to_string(i) + ");");
            add(boundary, "        " + name + " = step_idx[0];");
            add(toggle, "        " + name + " = ~step_idx[0];");
        } else {
            const Elements e(p);
            const auto f = name + e.sub;
            const auto bits = "$bits(" + f + ")";
            const auto pattern = f + " = dut_pattern#(" + bits + ")::";
            add(directed, e.loop(name, {f + " = " + bits + "'(step_idx + " + to_string(i) + e.offset + ");"}));
            add(boundary, e.loop(name, {pattern + "boundary(corner_sel, " + f + ");"}));
            add(toggle, e.loop(name, {pattern + "toggle(step_idx);"}));
        }
    }
    for (auto dest : {&directed, &boundary, &toggle}) fallback(*dest, "        // Keep randomized fields");
}

// Emit coverpoints and the parallel hit masks used by regression reports together.
void signal_coverage(Context& c, const Ports& ports, const string& direction, std::size_t& count) {
    const string txn = direction == "IN" ? "sample_in_txn" : "sample_out_txn";
    auto& hits = c["COV_" + direction + "_HITS"];
    auto& group = c["COV_" + direction + "_COVERPOINTS_BODY"];
    auto& helper = c["COV_HELPERS_BODY"];
    auto& declarations = c["COV_HIT_DECLS"];
    auto point = [&](const string& name, const string& size) {
        auto mask = "hits_" + to_string(count++);
        add(declarations, "    bit [7:0] " + mask + ";");
        add(c["COV_HIT_REPORT"], "                $fdisplay(fd, \"" + direction + " " + name +
            " %0d %0h\", " + size + ", " + mask + ");");
        return mask;
    };
    auto sample = [&](const string& stmt) { add(hits, "                " + stmt); };
    for (auto p : ports) {
        const auto& n = p->name;
        const auto v = txn + "." + n;
        const auto label = "cp_" + n;
        const auto cp = "        " + label;
        const auto known = "if (!$isunknown(" + v + ")) ";
        if (p->is_custom_type()) {
            add(group, "        // Custom typedef '" + n +
                "' skipped in generic covergroup; add domain coverpoints as needed", "\n\n");
        } else if (p->has_unpacked()) {
            const auto classifier = "classify_" + n + "(" + txn + ")";
            sample(point(label + "_arr", "4") + "[" + classifier + "] = 1;");
            const Elements e(*p);
            const auto field = "item." + n + e.sub;
            add(helper, "    function automatic bit [1:0] classify_" + n + "(dut_txn item);\n"
                "        bit any_x = 1'b0, nonzero = 1'b0, nonones = 1'b0;");
            add(helper, e.loop("item." + n, {"any_x   |= $isunknown(" + field + ");",
                "nonzero |= (" + field + " !== '0);", "nonones |= (" + field + " !== '1);"}));
            add(helper, "        return any_x ? 2'd3 : (!nonzero ? 2'd0 : (!nonones ? 2'd2 : 2'd1));\n    endfunction");
            add(group, cp + "_arr: coverpoint " + classifier + " {\n"
                "            bins all_zero = {2'd0};\n"
                "            bins mid_val  = {2'd1};\n"
                "            bins all_ones = {2'd2};\n"
                "            bins has_xz   = {2'd3};\n        }", "\n\n");
        } else if (p->is_scalar()) {
            const auto mask = point(label, "4");
            const auto prev = "prev_" + mask;
            add(declarations, "    logic " + prev + " = 1'bx;");
            sample(known + mask + "[" + v + "] = 1;");
            sample("if (" + prev + " === 1'b0 && " + v + " === 1'b1) " + mask + "[2] = 1;");
            sample("if (" + prev + " === 1'b1 && " + v + " === 1'b0) " + mask + "[3] = 1;");
            sample(prev + " = " + v + ";");
            add(group, cp + ": coverpoint " + v + " {\n"
                "            bins zero = {1'b0};\n"
                "            bins one  = {1'b1};\n"
                "            bins toggle_01 = (1'b0 => 1'b1);\n"
                "            bins toggle_10 = (1'b1 => 1'b0);\n        }", "\n\n");
        } else {
            const auto width = "$bits(" + v + ")";
            const auto bins = "(" + width + " < 3 ? (1 << " + width + ") : 8)";
            const auto mask = point(label, bins);
            const auto shift = "(" + width + " > 3 ? " + width + " - 3 : 0)";
            auto index = "int'($unsigned(" + v + ") >> " + shift + ")";
            const auto& type = p->data_type;
            if (p->is_signed || type == "byte" || type == "shortint" || type == "int" ||
                type == "longint" || type == "integer") index += " ^ (" + bins + " >> 1)";
            sample(known + mask + "[" + index + "] = 1;");
            const auto corner = point(label + "_corner", p->is_signed ? "5" : "3");
            const auto base = cp + ": coverpoint " + v +
                " {\n            option.auto_bin_max = 8;\n        }\n" + cp + "_corner: coverpoint ";
            if (p->is_signed) {
                const auto classifier = "classify_signed_" + n + "(" + txn + ")";
                sample(corner + "[" + classifier + "] = 1;");
                add(helper, "    function automatic bit [2:0] classify_signed_" + n + "(dut_txn item);\n"
                    "        localparam int W = $bits(item." + n + ");\n"
                    "        logic signed [W-1:0] min_neg = W'(1'b1) << (W - 1);\n"
                    "        logic signed [W-1:0] max_pos = ~min_neg;\n"
                    "        if (item." + n + " == '0)      return 3'd0;\n"
                    "        if (item." + n + " == '1)      return 3'd1;\n"
                    "        if (item." + n + " == min_neg) return 3'd2;\n"
                    "        if (item." + n + " == max_pos) return 3'd3;\n"
                    "        return 3'd4;\n    endfunction");
                add(group, base + classifier + " {\n"
                    "            bins zero     = {3'd0};\n"
                    "            bins neg_one  = {3'd1};\n"
                    "            bins min_neg  = {3'd2};\n"
                    "            bins max_pos  = {3'd3};\n"
                    "            bins mid_vals = {3'd4};\n        }", "\n\n");
            } else {
                sample(known + corner + "[" + v + " == '0 ? 0 : (" + v + " == '1 ? 2 : 1)] = 1;");
                add(group, base + "(" + v + " == '0 ? 2'd0 : (" + v + " == '1 ? 2'd2 : 2'd1)) {\n"
                    "            bins all_zero = {2'd0};\n"
                    "            bins mid_val  = {2'd1};\n"
                    "            bins all_ones = {2'd2};\n        }", "\n\n");
            }
        }
    }
    if (hits.empty()) {
        sample(point("cp_handshake_seen", "1") + "[0] = 1;");
        add(group, "        cp_handshake_seen: coverpoint 1'b1 {\n            bins hit = {1'b1};\n        }", "\n\n");
    }
}
} // namespace

Context build_context(const DutInfo& dut, const std::string& timestamp) {
    validate_auxiliary_ownership(dut);
    Context c;
    c["GEN_TIMESTAMP"] = timestamp;
    const Signals signals(dut);
    metadata(c, dut);
    interface_signals(c, signals);
    connections(c, dut, signals);
    transactions(c, signals);
    driver_monitor(c, signals);
    stimulus(c, signals.inputs);
    std::size_t count = 0;
    signal_coverage(c, signals.inputs, "IN", count);
    signal_coverage(c, signals.outputs, "OUT", count);
    c["COV_POINT_COUNT"] = std::to_string(count);
    fallback(c["COV_HELPERS_BODY"], "    // No unpacked array helper classifiers needed");
    elastic::context(c,dut);
    sva::context(c,dut);
    scenarios::replay_context(c,dut);
    golden::capture_context(c,dut);
    csr::context(c,dut);
    responders::context(c,dut);
    coverage::context(c,dut);
    multiclock::context(c,dut);
    dpi_model::context(c,dut);
    burst::context(c,dut);
    return c;
}
} // namespace svut
