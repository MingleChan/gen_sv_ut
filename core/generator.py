import datetime
from typing import Any, Dict, List, Tuple

from .model import DutInfo, PortInfo

def _expand_foreach(port: PortInfo, expr_base: str, indent: str, body_fn) -> List[str]:
    """Generates element-wise SV statements, wrapping in `foreach` for unpacked arrays."""
    ndims = len(port.unpacked_dim_list) if port.unpacked_dim else 0
    if ndims == 0:
        return [indent + line for line in body_fn("", [])]
    indices = [f"i{k}" for k in range(ndims)]
    sub = "".join(f"[{idx}]" for idx in indices)
    inner = [indent + "    " + line for line in body_fn(sub, indices)]
    return [f"{indent}foreach ({expr_base}[{', '.join(indices)}]) begin"] + inner + [f"{indent}end"]


class UtContextBuilder:
    """Constructs scalar `@@VAR_NAME@@` context and structured `@@FOR`/`@@IF` data."""

    @classmethod
    def build(cls, dut: DutInfo, *, lazy=False) -> Tuple[Dict[str, str], Dict[str, Any]]:
        ctx: Dict[str, str] = {}

        # Basic metadata & clock/reset
        ctx["TOP_MODULE"] = dut.module_name
        ctx["TOP_MODULE_UPPER"] = dut.module_name.upper()
        path = dut.dut_file.resolve().as_posix()
        ctx["DUT_FILE_PATH"] = f'"{path}"' if any(c in path for c in ' #') else path
        ctx["GEN_TIMESTAMP"] = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        ctx["PKG_IMPORTS"] = (
            "\n".join(f"    {imp}" for imp in dut.pkg_imports)
            if dut.pkg_imports
            else "    // No external package imports detected in DUT"
        )

        # RTL filelist extras (+incdir+, +define+)
        rtl_extra_lines: List[str] = []
        for inc_d in dut.include_dirs:
            rtl_extra_lines.append(f"+incdir+{inc_d.resolve().as_posix()}")
        for dfn in dut.defines:
            rtl_extra_lines.append(f"+define+{dfn}")
        ctx["RTL_EXTRA_LINES"] = (
            "\n".join(rtl_extra_lines)
            if rtl_extra_lines
            else "// (No -I / -D options specified)"
        )

        ctx["CLK_NAME"] = dut.clk_name
        ctx["RST_NAME"] = dut.rst_name
        ctx["RST_POL"] = dut.rst_pol
        ctx["RST_ACTIVE_EDGE"] = "negedge" if dut.rst_pol == "low" else "posedge"
        ctx["RST_ACTIVE_VAL"] = "1'b0" if dut.rst_pol == "low" else "1'b1"
        ctx["RST_INACTIVE_VAL"] = "1'b1" if dut.rst_pol == "low" else "1'b0"
        ctx["SVA_DISABLE_EXPR"] = f"!{dut.rst_name}" if dut.rst_pol == "low" else dut.rst_name

        # Parameters
        if dut.params:
            ctx["PKG_PARAM_DECLS"] = "\n".join(
                f"    {p.decl_str(with_semicolon=True)}" for p in dut.params
            )
            if_param_lines = ",\n".join(
                f"    {p.decl_str(with_semicolon=False)}" for p in dut.params
            )
            ctx["IF_PARAM_DECL"] = f"#(\n{if_param_lines}\n) "
        else:
            ctx["PKG_PARAM_DECLS"] = "    // No parameters declared in DUT"
            ctx["IF_PARAM_DECL"] = ""

        overridable_params = [p for p in dut.params if not p.is_local]
        if overridable_params:
            inst_lines = ",\n".join(f"        .{p.name}({p.name})" for p in overridable_params)
            ctx["IF_PARAM_INST"] = f" #(\n{inst_lines}\n    )"
        else:
            ctx["IF_PARAM_INST"] = ""

        # Classify non-clk/non-rst ports
        sig_ports = [
            p for p in dut.ports
            if not (
                (dut.has_clk_port and p.name == dut.clk_name)
                or (dut.has_rst_port and p.name == dut.rst_name)
            )
        ]
        in_ports = [p for p in sig_ports if p.direction == "input"]
        out_ports = [p for p in sig_ports if p.direction == "output"]
        inout_ports = [p for p in sig_ports if p.direction == "inout"]

        # Interface signal declarations with 0ns `ut_enabled` async-reset hardware gating!
        # For unpacked arrays or custom types, declare a pre-initialized `ut_zero_<p>` variable
        # so the continuous `assign` ternary never uses an untyped `'{default: '0}` expression.
        if_sig_lines: List[str] = []
        if_zero_init_lines: List[str] = []
        drv_cb_lines: List[str] = []
        mon_cb_lines: List[str] = []
        rst_sig_lines: List[str] = []

        for p in in_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            if_sig_lines.append(f"    {p.sv_var_type()} {p.name}{unp};")
            if_sig_lines.append(f"    {p.sv_var_type()} ut_drv_{p.name}{unp};")
            if p.has_unpacked or p.is_custom_type:
                if_sig_lines.append(f"    {p.sv_var_type()} ut_zero_{p.name}{unp};")
                if p.is_custom_type and not p.has_unpacked:
                    if_zero_init_lines.append(f"        ut_zero_{p.name} = {p.data_type}'('0);")
                elif not p.is_custom_type:
                    if_zero_init_lines.append(f"        ut_zero_{p.name} = {p.zero_literal()};")
                if_sig_lines.append(
                    f"    assign {p.name} = ut_enabled ? ut_drv_{p.name} : ut_zero_{p.name};"
                )
            else:
                if_sig_lines.append(
                    f"    assign {p.name} = ut_enabled ? ut_drv_{p.name} : '0;"
                )
            drv_cb_lines.append(f"        output {p.name} = ut_drv_{p.name};")
            mon_cb_lines.append(f"        input  {p.name};")
            if p.has_unpacked or p.is_custom_type:
                rst_sig_lines.append(f"        drv_cb.{p.name} <= ut_zero_{p.name};")
            else:
                rst_sig_lines.append(f"        drv_cb.{p.name} <= '0;")

        for p in out_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            if_sig_lines.append(f"    {p.sv_var_type()} {p.name}{unp};")
            drv_cb_lines.append(f"        input  {p.name};")
            mon_cb_lines.append(f"        input  {p.name};")

        for p in inout_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            if_sig_lines.append(f"    {p.sv_net_type()} {p.name}{unp};")
            if_sig_lines.append(f"    {p.sv_var_type()} ut_drv_{p.name}{unp};")
            if_sig_lines.append(f"    logic ut_oe_{p.name};")
            if not p.has_unpacked:
                if_sig_lines.append(
                    f"    assign {p.name} = (ut_enabled && ut_oe_{p.name}) ? ut_drv_{p.name} : 'z;"
                )
            else:
                # Multi-dim unpacked inout tri-state expansion
                g_indent = "    "
                el_idx = ""
                for di in range(len(p.unpacked_dim_list)):
                    gn = f"g_{di}"
                    if_sig_lines.append(
                        f"{g_indent}for (genvar {gn} = $low({p.name}, {di+1}); {gn} <= $high({p.name}, {di+1}); {gn}++) begin : gen_io_{p.name}_{di}"
                    )
                    g_indent += "    "
                    el_idx += f"[{gn}]"
                if_sig_lines.append(
                    f"{g_indent}assign {p.name}{el_idx} = (ut_enabled && ut_oe_{p.name}) ? ut_drv_{p.name}{el_idx} : 'z;"
                )
                for _ in range(len(p.unpacked_dim_list)):
                    g_indent = g_indent[:-4]
                    if_sig_lines.append(f"{g_indent}end")
            drv_cb_lines.append(f"        output {p.name}_drv = ut_drv_{p.name};")
            drv_cb_lines.append(f"        output {p.name}_oe  = ut_oe_{p.name};")
            drv_cb_lines.append(f"        input  {p.name};")
            mon_cb_lines.append(f"        input  {p.name};")
            mon_cb_lines.append(f"        input  {p.name}_oe = ut_oe_{p.name};")
            rst_sig_lines.append(f"        drv_cb.{p.name}_drv <= {p.zero_literal()};")
            rst_sig_lines.append(f"        drv_cb.{p.name}_oe  <= 1'b0;")

        ctx["IF_SIGNAL_DECLS"] = (
            "\n".join(if_sig_lines) if if_sig_lines else "    // No data ports in DUT"
        )
        ctx["IF_ZERO_INIT_BODY"] = (
            "\n".join(if_zero_init_lines)
            if if_zero_init_lines
            else "        // No unpacked-array zero constants required"
        )
        ctx["IF_DRV_CB_SIGNALS"] = (
            "\n".join(drv_cb_lines) if drv_cb_lines else "        // No synchronous signals"
        )
        ctx["IF_MON_CB_SIGNALS"] = (
            "\n".join(mon_cb_lines) if mon_cb_lines else "        // No synchronous signals"
        )
        ctx["IF_RESET_SIGS_BODY"] = (
            "\n".join(rst_sig_lines) if rst_sig_lines else "        // No input ports to reset"
        )

        # TB inout comment / tri-state control guidance
        if inout_ports:
            io_names = ", ".join(p.name for p in inout_ports)
            ctx["TB_INOUT_COMMENT_OR_LOGIC"] = (
                f"    // Inout tri-state hardware gate (ut_enabled && ut_oe_<io>) wired in dut_if for: {io_names}\n"
                f"    // Drive txn.<io>_oe = 1'b1 and txn.<io>_drv = val via Driver; async reset forces 'z in 0ns."
            )
        else:
            ctx["TB_INOUT_COMMENT_OR_LOGIC"] = (
                "    // Inout tri-state reference example (no inout ports detected in current DUT):\n"
                "    // wire [DATA_W-1:0] pad_io = (ut_enabled && pad_oe) ? pad_drv : 'z;"
            )

        # DUT instantiation connections in tb_top
        conn_lines: List[str] = []
        members = {}
        for name,(typ,fields) in dut.interfaces.items():
            ctx["TB_INOUT_COMMENT_OR_LOGIC"] += f"\n    {typ} bus_{name}();"
            conn_lines.append(f"        .{name}(bus_{name})")
            members.update({flat:(name,field) for flat,field in fields.items()})
        for p in dut.ports:
            if p.name in members:
                bus,field = members[p.name]
                left,right = f"bus_{bus}.{field}",f"dut_if_inst.{p.name}"
                if p.direction == 'output':
                    left,right = right,left
                ctx["TB_INOUT_COMMENT_OR_LOGIC"] += f"\n    assign {left} = {right};"
            elif dut.has_clk_port and p.name == dut.clk_name:
                conn_lines.append(f"        .{p.name}({dut.clk_name})")
            elif dut.has_rst_port and p.name == dut.rst_name:
                conn_lines.append(f"        .{p.name}({dut.rst_name})")
            else:
                conn_lines.append(f"        .{p.name}(dut_if_inst.{p.name})")
        ctx["DUT_PORT_CONNS"] = ",\n".join(conn_lines)

        # SVA module ports, bind connections, and assertions (supports multi-dim arrays + valid gating)
        sva_port_lines: List[str] = [
            f"    input logic {dut.clk_name}",
            f"    input logic {dut.rst_name}",
        ]
        sva_bind_lines: List[str] = [
            f"        .{dut.clk_name}({dut.clk_name if dut.has_clk_port else 'tb_top.' + dut.clk_name})",
            f"        .{dut.rst_name}({dut.rst_name if dut.has_rst_port else 'tb_top.' + dut.rst_name})",
        ]
        for p in sig_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            sva_port_lines.append(f"    input {p.sv_var_type()} {p.name}{unp}")
            signal = ".".join(members[p.name]) if p.name in members else p.name
            sva_bind_lines.append(f"        .{p.name}({signal})")
        ctx["SVA_PORT_DECLS"] = ",\n".join(sva_port_lines)
        ctx["SVA_BIND_CONNS"] = ",\n".join(sva_bind_lines)

        sva_checks: List[str] = []
        for p in out_ports:
            if not p.has_unpacked:
                sva_checks.append(
                    f"    property p_no_xz_{p.name};\n"
                    f"        @(posedge {dut.clk_name}) disable iff ({ctx['SVA_DISABLE_EXPR']})\n"
                    f"        !$isunknown({p.name});\n"
                    f"    endproperty\n"
                    f"    a_no_xz_{p.name}: assert property (p_no_xz_{p.name})\n"
                    f"        else if (!dut_scb::masked_sample(\"{p.name}\")) report_sva_error(\"a_no_xz_{p.name}\", $sformatf(\"Output '{p.name}' contains X/Z at time %0t\", $time));"
                )
            else:
                blk: List[str] = []
                g_ind = "    "
                el_expr = p.name
                for di in range(len(p.unpacked_dim_list)):
                    gn = f"g{di}"
                    blk.append(
                        f"{g_ind}for (genvar {gn} = $low({p.name}, {di+1}); {gn} <= $high({p.name}, {di+1}); {gn}++) begin : gen_sva_{p.name}_{di}"
                    )
                    g_ind += "    "
                    el_expr += f"[{gn}]"
                blk.append(
                    f"{g_ind}a_no_xz_{p.name}: assert property (@(posedge {dut.clk_name}) disable iff ({ctx['SVA_DISABLE_EXPR']}) !$isunknown({el_expr}))\n"
                    f"{g_ind}    else if (!dut_scb::masked_sample(\"{p.name}\")) report_sva_error(\"a_no_xz_{p.name}\", $sformatf(\"Output array '{p.name}' element contains X/Z at time %0t\", $time));"
                )
                for _ in range(len(p.unpacked_dim_list)):
                    g_ind = g_ind[:-4]
                    blk.append(f"{g_ind}end")
                sva_checks.append("\n".join(blk))

        ctx["SVA_AUTO_CHECKS"] = (
            "\n\n".join(sva_checks)
            if sva_checks
            else "    // No output ports detected for automatic X/Z assertions"
        )

        del if_sig_lines, if_zero_init_lines, drv_cb_lines, mon_cb_lines, rst_sig_lines, conn_lines
        del sva_checks, sva_bind_lines, sva_port_lines
        # Transaction (`dut_txn.sv`) fields, per-field check_<out> masks, copy, compare, sprint, scb diff
        txn_in_lines: List[str] = []
        txn_out_lines: List[str] = []
        constraint_lines: List[str] = []
        copy_lines: List[str] = []
        compare_lines: List[str] = []
        sprint_in_lines: List[str] = []
        sprint_out_lines: List[str] = []
        scb_diff_lines: List[str] = []
        field_names: List[str] = []
        audit_lines: List[str] = []
        width_lines: List[str] = []
        rule_lines: List[str] = []

        def sprint(port,field):
            fmt = "%p" if port.is_custom_type else "0x%0h"
            def show(sub,indices):
                label = field + "[%0d]"*len(indices)
                args = ", ".join(indices+[f"this.{field}{sub}"])
                return [f's = {{s, $sformatf("{label}={fmt} ", {args})}};']
            return _expand_foreach(port,"this."+field,"        ",show)

        for p in in_ports + inout_ports:
            field = p.name
            if p.direction == "inout":
                field += "_drv"
                txn_in_lines.append(f"    rand logic {p.name}_oe;")
                constraint_lines.append(f"        soft {p.name}_oe == 1'b0;")
                copy_lines.append(f"        this.{p.name}_oe = rhs.{p.name}_oe;")
                sprint_in_lines.append(f'        s = {{s, $sformatf("{p.name}_oe=%0b ", this.{p.name}_oe)}};')
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            txn_in_lines.append(f"    rand {p.sv_var_type()} {field}{unp};")
            copy_lines.append(f"        this.{field} = rhs.{field};")
            sprint_in_lines.extend(sprint(p,field))

        ctx["TXN_COPY_INPUTS"] = "\n".join(copy_lines)
        copy_lines.clear()
        for p in inout_ports + out_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            txn_out_lines.append(f"    {p.sv_var_type()} {p.name}{unp};")
            txn_out_lines.append(f"    bit check_{p.name} = 1'b0;")
            copy_lines.append(f"        this.{p.name} = rhs.{p.name};")
            copy_lines.append(f"        this.check_{p.name} = rhs.check_{p.name};")
            sprint_out_lines.extend(sprint(p,p.name))

        for p in out_ports + inout_ports:
            val_fmt = "%p" if p.is_custom_type else "0x%0h"
            compare_lines.append(f"        if (this.check_{p.name}) begin")
            compare_lines.extend(
                _expand_foreach(
                    p, f"this.{p.name}", "            ",
                    lambda sub, idxs, nm=p.name: [
                        "checked_cnt++;",
                        f"if (this.{nm}{sub} !== rhs.{nm}{sub}) all_match = 1'b0;",
                    ],
                )
            )
            compare_lines.append("        end")

            def field_label(sub, idxs):
                name = f'"{p.name}"'
                if idxs:
                    label = p.name + '[%0d]'*len(idxs)
                    name = f'$sformatf("{label}", {", ".join(idxs)})'
                return name, f"{p.name}{sub}"

            def output_rule(sub, idxs):
                name, field = field_label(sub, idxs)
                return [
                    f"lhs = bits_t'(exp.{field});",
                    f"rhs = bits_t'(act.{field});",
                    "for (int b = 0; b < $bits(bits_t); b++) begin",
                    "    if (!rule.mask[b]) begin lhs[b] = 0; rhs[b] = 0; end",
                    "end",
                    f"exp.{field} = element_t'(lhs);",
                    f"act.{field} = element_t'(rhs);",
                    "has_unknown |= $isunknown(lhs) || $isunknown(rhs);",
                    "has_diff |= lhs !== rhs;",
                    "if (!issue_seen && (!enabled || has_unknown || has_diff))",
                    '    first_issue(!enabled ? "SKIP" : (has_unknown ? "UNKNOWN" : "DIFF"),',
                    f'                rule.kind, exp, act, {name}, $sformatf("%0h", lhs), $sformatf("%0h", rhs));',
                ]

            width_lines.append(f'        if (field_name == "{p.name}") return $bits({p.sv_var_type()});')
            rule_lines.extend([
                f'        if (rule.field_name == "{p.name}") begin',
                f"            typedef {p.sv_var_type()} element_t;",
                "            typedef logic [$bits(element_t)-1:0] bits_t;",
                "            bits_t lhs, rhs;",
                f"            enabled = exp.check_{p.name};",
                *_expand_foreach(p, f"exp.{p.name}", "            ", output_rule),
                "        end",
            ])

            def audit(sub, idxs):
                name, field = field_label(sub, idxs)
                exp, act = f"exp.{field}", f"act.{field}"
                if p.is_custom_type:
                    exp, act = f"svut_field_bits'({exp})", f"svut_field_bits'({act})"
                return [
                    f"has_unknown |= $isunknown(exp.{field}) || $isunknown(act.{field});",
                    f"has_diff |= exp.{field} !== act.{field};",
                    "if (!issue_seen && (has_diff || (must_check && (!enabled || has_unknown))))",
                    '    first_issue(!enabled ? "SKIP" : (must_check && has_unknown ? "UNKNOWN" : "DIFF"),',
                    f"                ch_name, exp, act, {name},",
                    f'                $sformatf("%0h", {exp}), $sformatf("%0h", {act}));',
                ]

            field_names.append(f"        if (field_name == \"{p.name}\") return 1'b1;")
            audit_lines.extend([
                f'        must_check = ch.required_fields.exists("{p.name}");',
                f"        enabled = exp.check_{p.name};",
                "        if (must_check || (legacy_failed && enabled)) begin",
            ])
            if p.is_custom_type:
                audit_lines.append(f"            typedef logic [$bits({p.sv_var_type()})-1:0] svut_field_bits;")
            audit_lines.extend([
                "            has_unknown = 0;",
                "            has_diff = 0;",
                *_expand_foreach(p, f"exp.{p.name}", "            ", audit),
                "            if (must_check) begin",
                f"                if (ch.required_fields[\"{p.name}\"].record(enabled, has_unknown, has_diff)) failed = 1'b1;",
                "            end",
                "        end",
            ])

            def diff(sub,idxs):
                name, field = field_label(sub, idxs)
                return [f'diff_s = {{diff_s, $sformatf("  [%s] %-20s | EXP: {val_fmt} | ACT: {val_fmt}\\n", '
                        f'exp.{field} !== act.{field} ? "DIFF" : " OK ", {name}, exp.{field}, act.{field})}};']

            scb_diff_lines.append(f'        if (!exp.check_{p.name}) diff_s = {{diff_s, "  [SKIP] {p.name} (check=0)\\n"}};')
            scb_diff_lines.append("        else begin")
            scb_diff_lines.extend(_expand_foreach(p,f"exp.{p.name}","            ",diff))
            scb_diff_lines.append("        end")

        ctx["TXN_IN_RAND_DECLS"] = (
            "\n".join(txn_in_lines) if txn_in_lines else "    // No input payload signals"
        )
        ctx["TXN_OUT_DECLS"] = (
            "\n".join(txn_out_lines) if txn_out_lines else "    // No output signals"
        )
        ctx["TXN_DEFAULT_CONSTRAINTS"] = (
            "\n".join(constraint_lines)
            if constraint_lines
            else "        // Add default soft constraints here"
        )
        ctx["TXN_COPY_OUTPUTS"] = (
            "\n".join(copy_lines) if copy_lines else "        // No port fields to copy"
        )
        ctx["TXN_COMPARE_BODY"] = (
            "\n".join(compare_lines) if compare_lines else "        // No output payload fields"
        )
        ctx["TXN_SPRINT_IN_BODY"] = (
            "\n".join(sprint_in_lines) if sprint_in_lines else '        s = {s, "(no inputs) "};'
        )
        ctx["TXN_SPRINT_OUT_BODY"] = (
            "\n".join(sprint_out_lines) if sprint_out_lines else '        s = {s, "(no outputs)"};'
        )
        ctx["SCB_DIFF_BODY"] = (
            "\n".join(scb_diff_lines)
            if scb_diff_lines
            else '        diff_s = {diff_s, "  (No comparable output ports)\\n"};'
        )

        ctx["TXN_COPY_BODY"] = ctx["TXN_COPY_INPUTS"] + "\n" + ctx["TXN_COPY_OUTPUTS"]
        ctx["SCB_FIELD_NAMES"] = "\n".join(field_names)
        ctx["SCB_AUDIT_BODY"] = "\n".join(audit_lines)
        ctx["SCB_OUTPUT_WIDTHS"] = "\n".join(width_lines)
        ctx["SCB_OUTPUT_RULES"] = "\n".join(rule_lines)
        del field_names, audit_lines, width_lines, rule_lines
        del txn_in_lines, txn_out_lines, constraint_lines, copy_lines, compare_lines
        del sprint_in_lines, sprint_out_lines, scb_diff_lines
        # Driver payload and idle assignments (all input ports treated uniformly; user customizes control pins via TODO)
        drv_payload_lines: List[str] = [
            "        vif.drv_cb.ut_drive_epoch <= vif.ut_epoch;",
            "        vif.drv_cb.ut_valid_slot  <= 1'b1;",
        ]
        drv_idle_lines: List[str] = [
            "        vif.drv_cb.ut_drive_epoch <= vif.ut_epoch;",
            "        vif.drv_cb.ut_valid_slot  <= 1'b0;",
        ]

        for p in in_ports:
            drv_payload_lines.append(f"        vif.drv_cb.{p.name} <= txn.{p.name};")
            if p.has_unpacked or p.is_custom_type:
                drv_idle_lines.append(f"        vif.drv_cb.{p.name} <= vif.ut_zero_{p.name};")
            else:
                drv_idle_lines.append(f"        vif.drv_cb.{p.name} <= '0;")

        for p in inout_ports:
            drv_payload_lines.append(f"        vif.drv_cb.{p.name}_drv <= txn.{p.name}_drv;")
            drv_payload_lines.append(f"        vif.drv_cb.{p.name}_oe  <= txn.{p.name}_oe;")
            drv_idle_lines.append(f"        vif.drv_cb.{p.name}_oe  <= 1'b0;")

        ctx["DRV_DRIVE_PAYLOAD_BODY"] = "\n".join(drv_payload_lines)
        ctx["DRV_DRIVE_IDLE_BODY"] = "\n".join(drv_idle_lines)

        # Monitor sample bodies
        mon_in_lines = [f"        in_txn.{p.name} = vif.mon_cb.{p.name};" for p in in_ports] + [
            f"        in_txn.{p.name}_oe = vif.mon_cb.{p.name}_oe;" for p in inout_ports
        ]
        mon_out_lines = [f"        out_txn.{p.name} = vif.mon_cb.{p.name};" for p in out_ports] + [
            f"        out_txn.{p.name} = vif.mon_cb.{p.name};" for p in inout_ports
        ]
        ctx["MON_SAMPLE_IN_BODY"] = "\n".join(mon_in_lines) if mon_in_lines else "        // No input ports"
        ctx["MON_SAMPLE_OUT_BODY"] = "\n".join(mon_out_lines) if mon_out_lines else "        // No output ports"

        # RM default output initialization
        rm_init_lines: List[str] = []
        for p in out_ports:
            if p.is_custom_type:
                rm_init_lines.append(f"        // Custom typedef '{p.name}': keep default-initialized value")
            else:
                rm_init_lines.append(f"        exp_txn.{p.name} = {p.zero_literal()};")
        for p in inout_ports:
            rm_init_lines.append(f"        exp_txn.{p.name} = {p.zero_literal()};")
        ctx["RM_DEFAULT_CALC_BODY"] = "\n".join(rm_init_lines) if rm_init_lines else "        // No output fields"

        del drv_payload_lines, drv_idle_lines, mon_in_lines, mon_out_lines, rm_init_lines
        # Stimulus library (`directed_stim`, `boundary_stim`, `toggle_stim`) bodies (lint-clean width casts + 8-space indent)
        dir_lines: List[str] = []
        bnd_lines: List[str] = []
        tog_lines: List[str] = []

        for idx_p, p in enumerate(in_ports):
            if p.is_custom_type:
                dir_lines.append(f"        // Custom typedef '{p.name}': keep randomized value")
                bnd_lines.append(f"        // Custom typedef '{p.name}': keep randomized value")
                tog_lines.append(f"        // Custom typedef '{p.name}': keep randomized value")
                continue
            if p.is_scalar:
                dir_lines.append(f"        txn.{p.name} = 1'(step_idx + {idx_p});")
                bnd_lines.append(f"        txn.{p.name} = step_idx[0];")
                tog_lines.append(f"        txn.{p.name} = ~step_idx[0];")
            else:
                dir_lines.extend(
                    _expand_foreach(
                        p, f"txn.{p.name}", "        ",
                        lambda sub, idxs, nm=p.name, k=idx_p: [
                            f"txn.{nm}{sub} = $bits(txn.{nm}{sub})'(step_idx + {k}" + ("".join(f" + {ix}" for ix in idxs)) + ");"
                        ],
                    )
                )
                for lines, method, arg in ((bnd_lines, "boundary", "corner_sel"), (tog_lines, "toggle", "step_idx")):
                    def pattern(sub, indices):
                        field = f"txn.{p.name}{sub}"
                        args = f"{arg}, {field}" if method == "boundary" else arg
                        return [f"{field} = dut_pattern#($bits({field}))::{method}({args});"]
                    lines.extend(_expand_foreach(p, f"txn.{p.name}", "        ", pattern))

        ctx["STIM_DIRECTED_BODY"] = "\n".join(dir_lines) if dir_lines else "        // Keep randomized fields"
        ctx["STIM_BOUNDARY_BODY"] = "\n".join(bnd_lines) if bnd_lines else "        // Keep randomized fields"
        ctx["STIM_TOGGLE_BODY"] = "\n".join(tog_lines) if tog_lines else "        // Keep randomized fields"

        del dir_lines, bnd_lines, tog_lines
        # Decoupled input (`cg_in`) & output (`cg_out`) functional coverage coverpoints & helpers
        cov_helper_lines: List[str] = []

        # get_inst_coverage() has no per-bin query. Collect the generated
        # points in parallel during regression so runs can be unioned.
        hit_decls, hit_report = [], []

        def _track_bins(ports, direction, txn):
            sample = []

            def point(label, size):
                mask = f"hits_{len(hit_report)}"
                hit_decls.append(f"    bit [7:0] {mask};")
                hit_report.append(f'                $fdisplay(fd, "{direction} {label} %0d %0h", {size}, {mask});')
                return mask

            for p in ports:
                if p.is_custom_type:
                    continue
                value = f"{txn}.{p.name}"
                label = f"cp_{p.name}"
                if p.has_unpacked:
                    mask = point(label+"_arr", 4)
                    sample.append(f"{mask}[classify_{p.name}({txn})] = 1;")
                elif p.is_scalar:
                    mask = point(label, 4)
                    prev = f"prev_{mask}"
                    hit_decls.append(f"    logic {prev} = 1'bx;")
                    sample.extend([
                        f"if (!$isunknown({value})) {mask}[{value}] = 1;",
                        f"if ({prev} === 1'b0 && {value} === 1'b1) {mask}[2] = 1;",
                        f"if ({prev} === 1'b1 && {value} === 1'b0) {mask}[3] = 1;",
                        f"{prev} = {value};",
                    ])
                else:
                    # auto_bin_max=8 partitions a power-of-two range by its
                    # high bits. Flip the sign bit for signed ordering.
                    width = f"$bits({value})"
                    count = f"({width} < 3 ? (1 << {width}) : 8)"
                    mask = point(label, count)
                    shift = f"({width} > 3 ? {width} - 3 : 0)"
                    index = f"int'($unsigned({value}) >> {shift})"
                    if p.is_signed or p.data_type in ("byte", "shortint", "int", "longint", "integer"):
                        index += f" ^ ({count} >> 1)"
                    sample.append(f"if (!$isunknown({value})) {mask}[{index}] = 1;")
                    corner = point(label+"_corner", 5 if p.is_signed else 3)
                    if p.is_signed:
                        sample.append(f"{corner}[classify_signed_{p.name}({txn})] = 1;")
                    else:
                        sample.append(f"if (!$isunknown({value})) {corner}[{value} == '0 ? 0 : ({value} == '1 ? 2 : 1)] = 1;")
            if not sample:
                mask = point("cp_handshake_seen", 1)
                sample.append(f"{mask}[0] = 1;")
            ctx[f"COV_{direction}_HITS"] = "\n".join("                "+line for line in sample)

        _track_bins(in_ports, "IN", "sample_in_txn")
        _track_bins(out_ports, "OUT", "sample_out_txn")
        ctx["COV_HIT_DECLS"] = "\n".join(hit_decls)
        ctx["COV_HIT_REPORT"] = "\n".join(hit_report)
        ctx["COV_POINT_COUNT"] = str(len(hit_report))

        def _build_cov_group(ports_grp: List[PortInfo], sample_var: str) -> List[str]:
            grp_lines: List[str] = []
            has_real_cp = False
            for p in ports_grp:
                if p.is_custom_type:
                    grp_lines.append(
                        f"        // Custom typedef '{p.name}' skipped in generic covergroup; add domain coverpoints as needed"
                    )
                elif p.has_unpacked:
                    has_real_cp = True
                    cov_helper_lines.append(f"    function automatic bit [1:0] classify_{p.name}(dut_txn item);")
                    cov_helper_lines.append("        bit any_x = 1'b0, nonzero = 1'b0, nonones = 1'b0;")
                    cov_helper_lines.extend(
                        _expand_foreach(
                            p, f"item.{p.name}", "        ",
                            lambda sub, idxs, nm=p.name: [
                                f"any_x   |= $isunknown(item.{nm}{sub});",
                                f"nonzero |= (item.{nm}{sub} !== '0);",
                                f"nonones |= (item.{nm}{sub} !== '1);",
                            ],
                        )
                    )
                    cov_helper_lines.append("        return any_x ? 2'd3 : (!nonzero ? 2'd0 : (!nonones ? 2'd2 : 2'd1));")
                    cov_helper_lines.append("    endfunction")
                    grp_lines.append(
                        f"        cp_{p.name}_arr: coverpoint classify_{p.name}({sample_var}) {{\n"
                        f"            bins all_zero = {{2'd0}};\n"
                        f"            bins mid_val  = {{2'd1}};\n"
                        f"            bins all_ones = {{2'd2}};\n"
                        f"            bins has_xz   = {{2'd3}};\n"
                        f"        }}"
                    )
                elif p.is_scalar:
                    has_real_cp = True
                    grp_lines.append(
                        f"        cp_{p.name}: coverpoint {sample_var}.{p.name} {{\n"
                        f"            bins zero = {{1'b0}};\n"
                        f"            bins one  = {{1'b1}};\n"
                        f"            bins toggle_01 = (1'b0 => 1'b1);\n"
                        f"            bins toggle_10 = (1'b1 => 1'b0);\n"
                        f"        }}"
                    )
                elif p.is_signed:
                    has_real_cp = True
                    cov_helper_lines.append(f"    function automatic bit [2:0] classify_signed_{p.name}(dut_txn item);")
                    cov_helper_lines.append(f"        localparam int W = $bits(item.{p.name});")
                    cov_helper_lines.append("        logic signed [W-1:0] min_neg = W'(1'b1) << (W - 1);")
                    cov_helper_lines.append("        logic signed [W-1:0] max_pos = ~min_neg;")
                    cov_helper_lines.append(f"        if (item.{p.name} == '0)      return 3'd0;")
                    cov_helper_lines.append(f"        if (item.{p.name} == '1)      return 3'd1;")
                    cov_helper_lines.append(f"        if (item.{p.name} == min_neg) return 3'd2;")
                    cov_helper_lines.append(f"        if (item.{p.name} == max_pos) return 3'd3;")
                    cov_helper_lines.append("        return 3'd4;")
                    cov_helper_lines.append("    endfunction")
                    grp_lines.append(
                        f"        cp_{p.name}: coverpoint {sample_var}.{p.name} {{\n"
                        f"            option.auto_bin_max = 8;\n"
                        f"        }}\n"
                        f"        cp_{p.name}_corner: coverpoint classify_signed_{p.name}({sample_var}) {{\n"
                        f"            bins zero     = {{3'd0}};\n"
                        f"            bins neg_one  = {{3'd1}};\n"
                        f"            bins min_neg  = {{3'd2}};\n"
                        f"            bins max_pos  = {{3'd3}};\n"
                        f"            bins mid_vals = {{3'd4}};\n"
                        f"        }}"
                    )
                else:
                    has_real_cp = True
                    grp_lines.append(
                        f"        cp_{p.name}: coverpoint {sample_var}.{p.name} {{\n"
                        f"            option.auto_bin_max = 8;\n"
                        f"        }}\n"
                        f"        cp_{p.name}_corner: coverpoint "
                        f"({sample_var}.{p.name} == '0 ? 2'd0 : ({sample_var}.{p.name} == '1 ? 2'd2 : 2'd1)) {{\n"
                        f"            bins all_zero = {{2'd0}};\n"
                        f"            bins mid_val  = {{2'd1}};\n"
                        f"            bins all_ones = {{2'd2}};\n"
                        f"        }}"
                    )
            if not has_real_cp:
                grp_lines.append(
                    "        cp_handshake_seen: coverpoint 1'b1 {\n"
                    "            bins hit = {1'b1};\n"
                    "        }"
                )
            return grp_lines

        cov_in_lines = _build_cov_group(in_ports, "sample_in_txn")
        cov_out_lines = _build_cov_group(out_ports, "sample_out_txn")

        ctx["COV_HELPERS_BODY"] = (
            "\n".join(cov_helper_lines)
            if cov_helper_lines
            else "    // No unpacked array helper classifiers needed"
        )
        ctx["COV_IN_COVERPOINTS_BODY"] = "\n\n".join(cov_in_lines)
        ctx["COV_OUT_COVERPOINTS_BODY"] = "\n\n".join(cov_out_lines)

        del cov_helper_lines, cov_in_lines, cov_out_lines
        def structured():
            return cls._structured(dut,in_ports,out_ports,inout_ports)
        return ctx, structured if lazy else structured()

    @staticmethod
    def _structured(dut, in_ports, out_ports, inout_ports):
        # Structured data context for custom user templates using `@@FOR` / `@@IF` / `@@IFNOT`
        def _pdict(p: PortInfo) -> Dict[str, Any]:
            return {
                "name": p.name,
                "direction": p.direction,
                "sv_type": p.sv_var_type(),
                "packed_dim": p.packed_dim,
                "unpacked_dim": p.unpacked_dim,
                "is_scalar": p.is_scalar,
                "has_unpacked": p.has_unpacked,
            }

        records = {p.name:_pdict(p) for p in dut.ports}
        data_ctx: Dict[str, Any] = {
            "params": [
                {"name": p.name, "kind": p.param_kind, "type": p.data_type, "default": p.default_val, "is_local": p.is_local}
                for p in dut.params
            ],
            "all_ports": [records[p.name] for p in dut.ports],
            "data_inputs": [records[p.name] for p in in_ports],
            "outputs": [records[p.name] for p in out_ports],
            "inouts": [records[p.name] for p in inout_ports],
            "has_params": bool(dut.params),
            "has_inouts": bool(inout_ports),
            "has_clk_port": dut.has_clk_port,
            "has_rst_port": dut.has_rst_port,
        }

        return data_ctx
