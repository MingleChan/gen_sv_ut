"""E03 generated SV checks with explicit backend distinctions."""
import argparse
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import obligation_regression as f06

def invoke(args, cwd, rc=0, timeout=240):
    proc = subprocess.run(args, cwd=cwd, text=True, capture_output=True, timeout=timeout)
    if proc.returncode != rc:
        raise AssertionError((args, proc.returncode, proc.stdout[-4000:], proc.stderr[-6000:]))
    return proc.stdout

def rows(log):
    return [json.loads(line.split(" ", 1)[1]) for line in log.splitlines()
            if line.startswith("[SVUT_EVENT_V2] ")]

def audit(tmp, svut, output, verdict):
    log = tmp / "events.log"
    log.write_text(output, encoding="utf-8")
    result = json.loads(invoke([svut, "audit", log, "--json", "--event-window"], tmp, int(verdict != "COMPLETE")))
    assert result["verdict"] == verdict, (result, output)
    assert result["event_evidence"]["complete"], result
    return result

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("svut", type=Path)
    parser.add_argument("--verilator", type=Path)
    args = parser.parse_args()
    svut = args.svut.resolve()
    with tempfile.TemporaryDirectory(prefix="svut-e03-producer-") as folder:
        tmp = Path(folder)
        rtl, project = tmp / "obligation_dut.sv", tmp / "project"
        rtl.write_text(f06.RTL, encoding="utf-8")
        invoke([svut, "-f", rtl, "-o", project], tmp)
        f06.configure(project)
        f06.protocol(project)
        scb = (project / f06.SCB).read_text(encoding="utf-8")
        top = (project / "tb/tb_top.sv").read_text(encoding="utf-8")
        assert "dut_scb::begin_events();" in top and "dut_scb::end_events();" in top
        assert scb.index("emit_original_fields(ch_name") < scb.index("exp_txn = exp_txn.clone()")
        assert "$sformatf(\"%b\", event_bits_t'(exp.result_o))" in scb
        if importlib.util.find_spec("pyslang"):
            log = invoke([sys.executable, "-B", f06.ROOT / "benchmarks/lint.py"], project / "sim")
            print("Formal configured production project + SVA elaboration:", log.strip())

        raw = scb[scb.index('compare_event(ch_name, exp, act, "result_o"'):]
        raw = raw[:raw.index(";")]
        exp_expr = '$sformatf("%b", event_bits_t\'(exp.result_o))'
        act_expr = '$sformatf("%b", event_bits_t\'(act.result_o))'
        mask_expr = '$sformatf("%b", event_mask)'
        assert all(x in raw for x in (exp_expr, act_expr, mask_expr)), raw
        er = exp_expr.replace("event_bits_t'(exp.result_o)", "exp")
        ar = act_expr.replace("event_bits_t'(act.result_o)", "act")
        module = f"""module four_state;
  logic [8:0] exp = 9'bxz0011010, act = 9'bzx0011010, event_mask = 9'b001111111;
  initial begin
    $display("RAW %s %s %s", {er}, {ar}, {mask_expr});
    exp[4]=1'bx; act[4]=1'bz;
    $display("RAW %s %s %s", {er}, {ar}, {mask_expr});
  end
endmodule
"""
        (tmp / "raw.sv").write_text(module, encoding="utf-8")
        invoke(["iverilog", "-g2012", "-s", "four_state", "-o", "raw", "raw.sv"], tmp)
        physical = invoke(["vvp", "raw"], tmp)
        assert "RAW xz0011010 zx0011010 001111111" in physical, physical
        assert "RAW xz00x1010 zx00z1010 001111111" in physical, physical
        print("Icarus four-state actual formatter evidence:", physical.strip())
        if not args.verilator:
            print("Class pipeline not tested (no --verilator)")
            return
        # Same two narrowly scoped compatibility changes as F06's accepted bench.
        f06.edit(project / f06.MON, "-> vif.mon_step_ev;", "-> mon_step_ev;")
        f06.edit(project / f06.RM, "@(vif.mon_step_ev)", "@(mon_step_ev)", 2)
        f06.edit(project / f06.RM, "const ref dut_txn win", "input dut_txn win")
        bench = (f06.HERE / "obligation_bench.sv").read_text(encoding="utf-8")
        bench = bench.replace("        in_box = new();", "        dut_scb::begin_events();\n        in_box = new();")
        bench = bench.replace("        pass = scb.check_and_report();", "        pass = scb.check_and_report();\n        dut_scb::end_events();")
        (tmp / "producer.sv").write_text(bench, encoding="utf-8")
        invoke([args.verilator.resolve(), "--binary", "-CFLAGS", "-std=c++20", "-Wno-fatal",
                "--timescale", "1ns/1ps", "--Mdir", tmp / "obj", "-j", "1",
                "--top-module", "obligation_bench", "-I" + str(project / f06.ENV),
                tmp / "producer.sv"], tmp, timeout=240)
        exe = tmp / "obj/Vobligation_bench"
        for case, verdict in [("normal", "COMPLETE"), ("diff", "FAIL"), ("reset", "INCOMPLETE"), ("silent", "FAIL")]:
            output = invoke([exe, "+CASE="+case, "+"+case, "+SVUT_EVENT_RUN=e03", "+SVUT_EVENT_TASK="+case], tmp, timeout=30)
            rs = rows(output)
            assert rs and [x["event_seq"] for x in rs] == list(range(1, len(rs)+1)), output
            assert all(x["run_id"]=="e03" and x["task_id"]==case for x in rs), rs
            cmp = [x for x in rs if x["event"]=="COMPARE"]
            assert cmp, output
            if case in ("normal", "diff"):
                assert any(x["width"]==8 and x["compare_mask"]=="00001111" and x["expected"]=="00010101"
                           and x["actual"] in ("10100101","10100100") for x in cmp), cmp
                assert all(x["domain"]=="clk" and isinstance(x["epoch"],int) and
                           int(x["sim_time_fs"]) > 0 and x["sample_region"]=="clocking_1step" for x in cmp), cmp
            result=audit(tmp,svut,output,verdict)
            print("Generated monitor/RM/SCB pipeline:", case, verdict, "events=",len(rs),
                  "first=", result["event_evidence"]["first_error"])
            if case=="diff":
                assert result["event_evidence"]["first_error"]["result"]=="DIFF", result
            print("raw sample",cmp[0])

if __name__ == "__main__":
    main()
