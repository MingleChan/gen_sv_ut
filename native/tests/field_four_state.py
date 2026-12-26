"""Icarus module-level test of generated SV, not a simulation of class/mailbox code."""
import re
import subprocess

# Per-run single rule. Keep the original comparison, reduction, counters and log formats.
def module_source(scb):
    def method(name):
        m = re.search(r"function (?:bit|string|void) " + name + r"\(.*?endfunction", scb, re.S)
        assert m, name
        return m.group().replace("function ", "function automatic ", 1)

    # Replace class handles with packed values and a presence bit. Icarus 12 has
    # no string.tolower() or class logger. Hex is case-insensitive on the wire.
    issue = method("first_issue").replace(" != null", ".present").replace(".tolower()", "")
    issue = issue.split("if (port_name != field_name")[0] + "endfunction"
    audit = method("audit_fields").replace("dut_scb_chan ch", "string rule")
    audit = re.sub(r'ch.required_fields.exists\(("[^"]+")\)', r'(rule == \1)', audit)
    audit = re.sub(r'ch.required_fields\["[^"]+"\]\.record', 'record', audit)
    # Module arrays replace unpacked class members. Icarus 12 misreads
    # $isunknown(mem[i][j]) even on zero; evaluate the same four bits first.
    for obj in ("exp", "act"):
        audit = audit.replace(f"{obj}.lanes", f"{obj}_lanes")
        item = f"{obj}_lanes[i0][i1]"
        audit = audit.replace(f"$isunknown({item})", f"$isunknown({obj}_element)")
    loop = "foreach (exp_lanes[i0, i1]) begin"
    audit = audit.replace(loop, loop + """
                logic [3:0] exp_element, act_element;
                exp_element = exp_lanes[i0][i1];
                act_element = act_lanes[i0][i1];""")
    counters = scb.split("class dut_scb_field;")[1].split("function bit record")[0]
    trailer = next(line for line in scb.splitlines() if "[SVUT_FIELDS_END_V1]" in line)
    return f"""module isolated;
    typedef struct packed {{
        bit present;
        int unsigned txn_id;
        longint unsigned svut_cycle;
        logic carry_o;
        logic [7:0] result_o;
        logic pad;
        bit check_carry_o, check_result_o, check_lanes, check_pad;
    }} dut_txn;
    dut_txn exp, act;
    logic [3:0] exp_lanes [1:0][2:3], act_lanes [1:0][2:3];
    bit issue_seen;
    {counters}
    {method('record')}
    {method('report')}
    {method('known_field')}
    {method('channel_token')}
    {method('port_token')}
    {issue}
    {audit}

    task automatic run_sample(input string rule, input bit enabled,
                              input logic expected, actual, input bit want_failure);
        bit failed;
        exp.carry_o = expected;
        act.carry_o = actual;
        exp.check_carry_o = enabled;
        failed = audit_fields("ADD", rule, exp, act, enabled && (expected !== actual));
        if (failed != want_failure) $fatal(1, "wrong strict verdict");
    endtask

    initial begin
        reg [255:0] scenario;
        string port_name;
        int count;
        if (!$value$plusargs("CASE=%s", scenario)) $fatal(1);
        if (!known_field("carry_o") || !known_field("result_o") || known_field("data_i") ||
            known_field("bad") || channel_token("_ok9$") != "_ok9$" ||
            channel_token("9bad") != "-" || channel_token("A B") != "-" ||
            channel_token("A-B") != "-" || channel_token("$bad") != "-" ||
            port_token("lanes[0][2]") != "lanes") $fatal(1, "token error");
        exp = '0; act = '0;
        exp.present = 1; act.present = 1;
        exp.txn_id = 17; act.txn_id = 999; act.svut_cycle = 42;
        exp.check_result_o = 1;
        count = 1;
        port_name = "carry_o";
        case (scenario)
            "optional": begin
                run_sample("", 0, 1, 0, 0);
                run_sample("", 1, 1'bx, 1'bx, 0);
                count = 0;
            end
            "known": run_sample("carry_o", 1, 1, 1, 0);
            "mixed": begin
                run_sample("carry_o", 0, 1, 0, 1);
                repeat (9) run_sample("carry_o", 1, 0, 0, 0);
            end
            "same_x": run_sample("carry_o", 1, 1'bx, 1'bx, 1);
            "same_z": run_sample("carry_o", 1, 1'bz, 1'bz, 1);
            "exp_z": run_sample("carry_o", 1, 1'bz, 0, 1);
            "act_x": run_sample("carry_o", 1, 1, 1'bx, 1);
            "exp_x": run_sample("carry_o", 1, 1'bx, 1, 1);
            "act_z": run_sample("carry_o", 1, 0, 1'bz, 1);
            "array", "array_x": begin
                port_name = "lanes";
                exp.check_lanes = 1;
                foreach (exp_lanes[i,j]) begin
                    exp_lanes[i][j] = 0;
                    act_lanes[i][j] = 0;
                end
                if (scenario == "array_x") begin
                    exp_lanes[0][2] = 'z;
                    act_lanes[0][2] = 'z;
                    act_lanes[0][3] = 1;
                end
                if (audit_fields("ADD", port_name, exp, act, scenario == "array_x") != (scenario == "array_x"))
                    $fatal(1, "array verdict");
            end
            "diff": begin
                run_sample("carry_o", 1, 1, 0, 1);
                exp.txn_id = 18; act.svut_cycle = 45;
                run_sample("carry_o", 1, 1'bx, 0, 1);
            end
            "legacy_diff": begin
                exp.result_o = 'hab; act.result_o = 'hcd;
                if (audit_fields("ADD", "", exp, act, 1)) $fatal(1, "optional strict failure");
                count = 0;
            end
            "no_cycle": begin
                act.svut_cycle = '1;
                run_sample("carry_o", 1, 1, 0, 1);
            end
            "missing": begin act.present = 0; first_issue("MISSING", "ADD", exp, act); end
            "extra": begin exp.present = 0; first_issue("EXTRA", "ADD", exp, act); end
            default: $fatal(1);
        endcase
        if (count) report("ADD", port_name, scenario == "missing");
        {trailer}
    end
endmodule
"""


def run(folder, scb, audit=None):
    source = folder / "isolated.sv"
    source.write_text(module_source(scb), encoding="utf8")
    subprocess.run(["iverilog", "-g2012", "-s", "isolated", "-o", "simv", source],
                   cwd=folder, check=True, timeout=20)
    # Each line is matched exactly, including order and the lack of a logger prefix.
    cases = [
        ("F01", "optional", None, None),
        ("F02", "known", (1, 1, 0, 0, 0), None),
        ("F03", "mixed", (10, 9, 1, 0, 0), ("SKIP", 17, 42, "carry_o", "1", "0")),
        ("F04", "same_x", (1, 1, 0, 1, 0), ("UNKNOWN", 17, 42, "carry_o", "x", "x")),
        ("F04", "same_z", (1, 1, 0, 1, 0), ("UNKNOWN", 17, 42, "carry_o", "z", "z")),
        ("F04", "exp_z", (1, 1, 0, 1, 1), ("UNKNOWN", 17, 42, "carry_o", "z", "0")),
        ("F04", "act_x", (1, 1, 0, 1, 1), ("UNKNOWN", 17, 42, "carry_o", "1", "x")),
        ("F04", "exp_x", (1, 1, 0, 1, 1), ("UNKNOWN", 17, 42, "carry_o", "x", "1")),
        ("F04", "act_z", (1, 1, 0, 1, 1), ("UNKNOWN", 17, 42, "carry_o", "0", "z")),
        ("F04", "array", (1, 1, 0, 0, 0), None),
        ("F04", "array_x", (1, 1, 0, 1, 1), ("UNKNOWN", 17, 42, "lanes", "z", "z")),
        ("F05", "diff", (2, 2, 0, 1, 2), ("DIFF", 17, 42, "carry_o", "1", "0")),
        ("F05", "legacy_diff", None, ("DIFF", 17, 42, "result_o", "ab", "cd")),
        ("F05", "no_cycle", (1, 1, 0, 0, 1), ("DIFF", 17, "-", "carry_o", "1", "0")),
        ("F05", "missing", (1, 0, 1, 0, 0), ("MISSING", 17, "-", "-", "-", "-")),
        ("F05", "extra", (0, 0, 0, 0, 0), ("EXTRA", "-", 42, "-", "-", "-")),
    ]
    for req, case, counts, issue in cases:
        lines = subprocess.check_output(["vvp", "simv", "+CASE=" + case], cwd=folder,
                                        text=True, timeout=10).splitlines()
        expected = []
        if issue:
            expected.append("[SVUT_ISSUE_V1] KIND=%s CH=ADD TXN=%s CYCLE=%s FIELD=%s EXP=%s ACT=%s" % issue)
        if counts:
            port = "lanes" if case.startswith("array") else "carry_o"
            expected += [f"[SVUT_FIELD_V1] CH=ADD FIELD={port} REQUIRED=%d CHECKED=%d MISSED=%d UNKNOWN=%d DIFF=%d" % counts,
                         "[SVUT_FIELDS_END_V1] COUNT=1"]
        assert lines == expected, (case, lines, expected)
        if audit:
            # No synthetic terminal PASS. This intentionally tests a partial log.
            import json
            path = folder / "sample.log"
            path.write_text("\n".join(lines) + "\n", encoding="utf8")
            result = subprocess.run([audit, "audit", path, "--json"], text=True,
                                    capture_output=True, timeout=10)
            record = json.loads(result.stdout)
            assert record["verdict"] == ("FAIL" if issue and issue[0] != "SKIP" else "UNVERIFIED"), record
            assert len(record["fields"]) == int(bool(counts)), record
            if issue:
                assert record["first_issue"]["kind"] == issue[0], record
        print(req, case, "vvp isolated PASS")
        for line in lines:
            print(line)
