"""F06. Check generated projects, run four-state SV and optionally run the class pipeline."""
import argparse
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
ENV = Path("tb/env")
SCB = ENV / "dut_scb.sv"
MON = ENV / "dut_monitor.sv"
RM = ENV / "dut_rm.sv"
PROTO = ENV / "dut_protocol.sv"
RTL = """module obligation_dut(input logic clk, rst_n, input logic [7:0] data_i,
                      output logic carry_o, output logic [7:0] result_o);
endmodule
"""

RULES = """
        if (!$test$plusargs("legacy")) begin
            require_output("ADD", 0, "result_o", 'hf, "odd");
            require_output("ADD", 0, "result_o", 'hf, "odd"); // idempotent
            require_output("ADD", 1, "result_o", 'hf0);
            require_output("ADD", 2, "result_o", 'hf0);
            if ($test$plusargs("unreached"))
                require_output("ADD", 0, "carry_o", '1, "never");
            else if ($test$plusargs("waiver"))
                require_output("ADD", 0, "carry_o", '1, "", "保留 bit");
            else if ($test$plusargs("mixed"))
                require_field("ADD", "carry_o");
        end
"""
CONDITIONS = """
        if (predicate == "odd") return head.data_i[0];
        if (predicate == "never") return head.data_i == 8'hff;
"""
CALC = """
        if ($test$plusargs("silent") && kind == "ADD") begin
            exp_txn = null;
            return;
        end
        if ($test$plusargs("drop") && kind == "ADD" && win[0].data_i == 'h15 && out_beat_idx == 0) begin
            exp_txn = null;
            return;
        end
        exp_txn.check_carry_o = 1;
        exp_txn.check_result_o = 1;
        if (kind == "XOR") exp_txn.result_o = win[0].data_i;
        else case (out_beat_idx)
            0: begin
                exp_txn.result_o = win[0].data_i;
                exp_txn.check_result_o = win[0].data_i[0] && !$test$plusargs("skip");
            end
            1: exp_txn.result_o = {win[0].data_i[3:0], 4'h1};
            2: exp_txn.result_o = 'ha1;
        endcase
        if ($test$plusargs("legacy")) exp_txn.check_result_o = 0;
"""


def run(args, cwd, rc=0, timeout=30):
    result = subprocess.run(args, cwd=cwd, text=True, capture_output=True, timeout=timeout)
    if result.returncode != rc:
        raise AssertionError((args, result.returncode, result.stdout[-2000:], result.stderr[-4000:]))
    return result.stdout


def edit(path, old, new, count=1):
    text = path.read_text(encoding="utf8")
    assert text.count(old) == count, (old, path)
    path.write_text(text.replace(old, new), encoding="utf8")


def configure(project):
    for path, key, body in [(SCB, "required_fields", RULES), (MON, "output_conditions", CONDITIONS),
                            (RM, "rm1", CALC)]:
        marker = "// USER_CODE_BEGIN: " + key
        edit(project / path, marker, marker + body)


def protocol(project):
    path = project / PROTO
    edit(path, """tbl = '{ '{"default", 0, '{0}} };""",
         """tbl = '{ '{"ADD", 1, '{2, 0, 2}}, '{"XOR", 1, '{0}} };""")
    edit(path, 'return kind == "default" && beat.beat_valid;',
         """if (kind == "ADD") return beat.data_i[7:4] == 1;
        return kind == "XOR" && beat.data_i[7];""")
    edit(path, "return auto_out_fire;", 'return auto_out_fire && !$test$plusargs("filter");')


def build_class(tmp, project, verilator):
    # Verilator 5.054 cannot trigger a virtual-interface event or bind an
    # associative-array queue to a const ref. Keep the actual scheduling and
    # comparison code; the bench has one interface and the window is read-only.
    edit(project / MON, "-> vif.mon_step_ev;", "-> mon_step_ev;")
    edit(project / RM, "@(vif.mon_step_ev)", "@(mon_step_ev)", 2)
    edit(project / RM, "const ref dut_txn win", "input dut_txn win")
    run([verilator, "--binary", "-CFLAGS", "-std=c++20", "-Wno-fatal",
         "--Mdir", tmp / "obj", "-j", "1", "--top-module", "obligation_bench",
         "-I" + str(project / ENV), HERE / "obligation_bench.sv"], tmp, timeout=240)
    return tmp / "obj/Vobligation_bench"


def check_audit(tmp, svut, output, verdict):
    log = tmp / "run.log"
    log.write_text(output, encoding="utf8")
    result = json.loads(run([svut, "audit", log, "--json"], tmp, int(verdict != "COMPLETE")))
    assert result["verdict"] == verdict, (output, result)
    return result


def rule(beat, required, missed=0, unknown=0, diff=0, unreached=0, waived=0,
         field="result_o", mask="f", reason=""):
    return dict(channel="ADD", beat=beat, field=field, required=required, checked=required - missed,
                missed=missed, unknown=unknown, diff=diff, unreached=unreached, waived=waived,
                mask=mask, reason_hex=reason.encode().hex() or "-", reason=reason)


def exercise_class(tmp, svut, exe):
    for case in ("normal no_fire mixed waiver legacy unreached reset silent silent_all drop filter skip diff "
                 "bad_port bad_index bad_kind blank bad_mask overflow conflict overlap bad_cond bypass").split():
        flags = ["+BYPASS_SCB"] if case == "bypass" else []
        output = run([exe, "+CASE=" + case, "+" + case, *flags], tmp)
        passed = case in {"normal", "no_fire", "mixed", "waiver", "legacy", "unreached", "reset"}
        assert output.count("[TB_TOP] SIMULATION ") == 1 and (
            "[TB_TOP] SIMULATION " + ("PASS" if passed else "FAIL") in output), (case, output)
        verdict = "COMPLETE" if passed else "FAIL"
        if case in {"unreached", "reset"}:
            verdict = "INCOMPLETE"
        if case == "legacy":
            verdict = "UNVERIFIED"
        result = check_audit(tmp, svut, output, verdict)
        if case == "legacy":
            assert not result["obligations"] and "[SVUT_" not in output and "MATCH: 7" in output
        elif case in {"bad_port", "bad_index", "bad_kind", "blank", "bad_mask", "overflow", "conflict",
                      "overlap", "bad_cond", "bypass"}:
            assert "[ERROR]" in output, output
        else:
            missing = case in {"silent", "silent_all", "filter"}
            first_missed = missing or case in {"skip", "drop"}
            expected = [rule(0, int(case != "reset"), int(first_missed), diff=int(case == "diff"), unreached=1),
                        rule(1, 2, 2 * missing, mask="f0"),
                        rule(2, 1 if case == "reset" else 2, 2 * missing, mask="f0")]
            if case in {"waiver", "unreached"}:
                waived = case == "waiver"
                expected.append(rule(0, 0, field="carry_o", mask="1", waived=2 * waived,
                                     unreached=2 * (not waived), reason="保留 bit" if waived else ""))
            assert result["obligations"] == expected, (case, result, expected, output)
            if case == "mixed":
                assert len(result["fields"]) == 1 and result["fields"][0]["checked"] == 6
                assert output.index("[SVUT_OBLIGATIONS_END_V1]") < output.index("[SVUT_FIELD_V1]")
            if not passed:
                issue = result["first_issue"]
                kind = {"diff": "DIFF", "filter": "MISSING"}.get(case, "SKIP")
                assert issue["kind"] == kind and issue["field"] == "result_o" and issue["txn"] == "1"
                assert issue["cycle"] == ("-" if case == "filter" else "2"), output
            if case == "silent_all":
                assert "ACT=6 EXP=0 IDLE=0" in output
            if case == "no_fire":
                assert "IN=1 ACT=7 EXP=7 IDLE=1" in output
            if case == "drop":
                assert "MATCH: 6" in output and "MISMATCH: 0" in output
        print("F06 class", case, "PASS", verdict)


def four_state(tmp, project, svut):
    """Flatten class storage only. Run the generated mask loop, strict reduction,
    ordinary comparison, accounting and report in a four-state module."""
    scb = (project / SCB).read_text(encoding="utf8")
    txn = (project / ENV / "dut_txn.sv").read_text(encoding="utf8")

    def method(text, start):
        body = text[text.index(start):].split("endfunction", 1)[0]
        return body.replace("function ", "function automatic ", 1) + "endfunction"

    apply = method(scb, "function bit apply_output_rule")
    apply = apply.replace("dut_output_rule rule, dut_txn exp, dut_txn act", "").replace("rule.", "")
    compare = txn.split("if (rhs == null) return 1'b0;", 1)[1].split("return all_match;", 1)[0]
    compare = compare.replace("checked_cnt", "fields").replace("this.", "exp.").replace("rhs.", "act.")
    trailer = next(line for line in scb.splitlines() if "[SVUT_OBLIGATIONS_END_V1]" in line)
    source = f"""module four_state;
    typedef struct packed {{
        logic [7:0] result_o;
        logic carry_o;
        bit check_carry_o, check_result_o;
    }} dut_txn;
    dut_txn exp, act;
    string kind, field_name, reason, scenario;
    logic [1023:0] mask;
    int beat, rule_count, fields;
    bit issue_seen, all_match, failed;
    {scb.split("class dut_scb_field;")[1].split("function bit record")[0]}
    {scb.split("dut_output_mask_t mask;")[1].split("function bit register_head")[0]}
    {method(scb, "function bit record")}
    {method(scb, "function bit register_head")}
    {method(scb, "function void report_output")}
    function automatic void first_issue(string code, ch, dut_txn e, a, string field, lhs, rhs);
        issue_seen = 1;
        $display("[SVUT_ISSUE_V1] KIND=%s CH=%s TXN=1 CYCLE=2 FIELD=%s EXP=%s ACT=%s",
                 code, ch, field, lhs, rhs);
    endfunction
    {apply}
    initial begin
        if (!$value$plusargs("CASE=%s", scenario)) $fatal(1);
        kind = "ADD"; field_name = "result_o"; mask = 'hf; rule_count = 1;
        exp = '0; act = '0; exp.check_result_o = 1;
        exp.result_o = 8'hz5; act.result_o = 8'hx5;
        if (scenario == "inside") act.result_o = 8'h0x;
        if (scenario == "same") begin exp.result_o = 8'h0x; act.result_o = 8'h0x; end
        if (scenario == "z") exp.result_o = 8'h0z;
        if (scenario == "xz") begin exp.result_o = 8'h0x; act.result_o = 8'h0z; end
        if (scenario == "waive") reason = "reserved";
        if (register_head(scenario != "never") && scenario != "silent") begin
            failed = apply_output_rule();
            all_match = 1;
            {compare}
            if (fields != 1 || (scenario == "outside" && (!all_match || issue_seen)))
                $fatal(1, "legacy comparison disagrees");
        end
        report_output();
        {trailer}
        if (failed || pending != 0) $display("[TB_TOP] SIMULATION FAIL");
        else $display("[TB_TOP] SIMULATION PASS");
    end
endmodule
"""
    (tmp / "four.sv").write_text(source, encoding="utf8")
    run(["iverilog", "-g2012", "-s", "four_state", "-o", "simv", "four.sv"], tmp)
    for case, expected, verdict in [
            ("outside", rule(0, 1), "COMPLETE"),
            ("inside", rule(0, 1, unknown=1, diff=1), "FAIL"),
            ("same", rule(0, 1, unknown=1), "FAIL"),
            ("z", rule(0, 1, unknown=1, diff=1), "FAIL"),
            ("xz", rule(0, 1, unknown=1, diff=1), "FAIL"),
            ("silent", rule(0, 1, missed=1), "FAIL"),
            ("never", rule(0, 0, unreached=1), "INCOMPLETE"),
            ("waive", rule(0, 0, waived=1, reason="reserved"), "INCOMPLETE")]:
        output = run(["vvp", "simv", "+CASE=" + case], tmp)
        result = check_audit(tmp, svut, output, verdict)
        assert result["obligations"] == [expected], (case, result, output)
        if expected["unknown"]:
            assert result["first_issue"]["kind"] == "UNKNOWN"
        print("F06 four-state", case, "PASS", verdict)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("svut", type=Path)
    parser.add_argument("--verilator", type=Path)
    parser.add_argument("--legacy-parity", action="store_true", help="compare both engines using the frozen legacy templates")
    args = parser.parse_args()
    svut = args.svut.resolve()
    with tempfile.TemporaryDirectory(prefix="svut-f06-") as folder:
        tmp = Path(folder)
        rtl = tmp / "obligation_dut.sv"
        project, reference = tmp / "native", tmp / "python"
        configs = [(project, [svut])]
        if args.legacy_parity:
            configs = [(project, [svut, "-t", ROOT / "templates"]),
                       (reference, [sys.executable, "-B", ROOT / "gen_sv_ut.py"])]
        for target, cmd in configs:
            rtl.write_text(RTL, encoding="utf8")
            generate = [*cmd, "-f", rtl, "-o", target]
            run(generate, tmp)
            configure(target)
            rtl.write_text(RTL.replace("input logic [7:0]", "input logic added_i, input logic [7:0]"), encoding="utf8")
            run([*generate, "--update"], tmp)
            for path, body in [(SCB, RULES), (MON, CONDITIONS), (RM, CALC)]:
                assert body in (target / path).read_text(encoding="utf8"), path
            assert "Written: 0" in run([*generate, "--update"], tmp)
        if args.legacy_parity:
            actual = {p.relative_to(project): p.read_bytes() for p in (project / "tb").rglob("*.sv")}
            expected = {p.relative_to(reference): p.read_bytes() for p in (reference / "tb").rglob("*.sv")}
            assert actual == expected, sorted(k for k in actual.keys() | expected.keys() if actual.get(k) != expected.get(k))
            print("F06 frozen legacy native/Python generation and protected update PASS")
            return
        print("F06 native generation and protected update PASS")
        protocol(project)
        assert "mon.connect_obligations(scb);" in (project / ENV / "dut_env.sv").read_text(encoding="utf8")
        assert 'dut_scb::masked_sample("result_o")' in (project / "tb/sva/dut_sva.sv").read_text(encoding="utf8")
        if importlib.util.find_spec("pyslang"):
            run([sys.executable, "-B", ROOT / "benchmarks/lint.py"], project / "sim")
            print("F06 configured project + SVA elaboration PASS")
        else:
            print("SKIP full project elaboration (pyslang unavailable)")
        four_state(tmp, project, svut)
        if args.verilator:
            exercise_class(tmp, svut, build_class(tmp, project, args.verilator.resolve()))
        else:
            print("SKIP class simulation (use --verilator PATH)")


if __name__ == "__main__":
    main()
