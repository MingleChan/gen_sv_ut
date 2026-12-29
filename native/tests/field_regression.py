"""FIELD generation, update, static SV checks and isolated four-state simulation.

Usage: python3 native/tests/field_regression.py /path/to/svut [--audit] [--require-tools] [--legacy-parity]
"""
import argparse
import importlib.util
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import field_four_state

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SCB = Path("tb/env/dut_scb.sv")
TXN = Path("tb/env/dut_txn.sv")
BENCH = HERE / "field_scoreboard.sv"


def invoke(command, rtl, project, *opts, conflict=False):
    result = subprocess.run([*command, "-f", rtl, "-o", project, *opts], cwd=project.parent,
                            capture_output=True, encoding="utf8", timeout=30)
    if conflict:
        assert result.returncode != 0 and "conflict" in result.stderr, result
    else:
        assert result.returncode == 0, (result.args, result.stdout, result.stderr)
    return result.stdout


def check_contract(project):
    scb = (project / SCB).read_text(encoding="utf8")
    txn = (project / TXN).read_text(encoding="utf8")
    assert "@@" not in txn + scb
    assert "longint unsigned svut_cycle" in txn and "this.svut_cycle  = rhs.svut_cycle;" in txn
    assert "copy_metadata(rhs);" in txn
    config = scb.split("// USER_CODE_BEGIN: required_fields")[1].split("// USER_CODE_END:")[0]
    assert all(line.strip().startswith("//") for line in config.splitlines() if line.strip())
    assert "configure_required_fields();" in scb and "field_config_error = 1'b1;" in scb
    assert "if (!ch.required_fields.exists(field_name))" in scb
    assert "foreach (ch.required_fields[f])" in scb and ".report(key, f, ch.exp_q.size());" in scb
    assert scb.count("[SVUT_FIELDS_END_V1] COUNT=%0d") == 1
    assert scb.index("count++;") < scb.index("[SVUT_FIELDS_END_V1]")
    assert scb.index('first_issue("EXTRA"') < scb.index("        report_fields();")
    assert scb.index('first_issue("MISSING"') < scb.index("        report_fields();")
    assert "if (audit_fields(ch_name, ch_obj, exp_txn, act_txn, !ok)) ok = 1'b0;" in scb
    assert scb.index("ok = exp_txn.compare_fields") < scb.index("if (audit_fields") < scb.index("else if (ok)")
    assert "if (mismatch_cnt != 0)" in scb and "pass = 1'b0;" in scb
    for message in ("[SCB MISMATCH]", "[SCOREBOARD SUMMARY]", "Trigger Input Snapshot",
                    "0 enabled check_<port>", "0 transactions compared", "BYPASS MODE"):
        assert message in scb, message
    for port in ("carry_o", "result_o", "lanes", "pad"):
        assert f'if (field_name == "{port}")' in scb
        assert scb.count(f'ch.required_fields["{port}"].record(') == 1
    assert 'field_name == "data_i"' not in scb
    assert "foreach (exp.lanes[i0, i1])" in scb
    assert "$isunknown(exp.lanes[i0][i1]) || $isunknown(act.lanes[i0][i1])" in scb
    assert '$sformatf("lanes[%0d][%0d]", i0, i1)' in scb
    print("F01-F05 static contract PASS")


def check_update(command, rtl, project):
    def edit(key, old, new):
        path = project / key
        text = path.read_text(encoding="utf8")
        assert old in text
        path.write_text(text.replace(old, new, 1), encoding="utf8", newline="\n")

    marker = '// require_field("ADD", "carry_o");'
    edit(SCB, marker, marker[3:])
    edit(TXN, "// USER_CODE_BEGIN: constraints", "// USER_CODE_BEGIN: constraints\n    // custom constraint")
    edit(TXN, "// USER_CODE_BEGIN: randomize", "// USER_CODE_BEGIN: randomize\n    // custom randomize")
    old = rtl.read_text(encoding="utf8")
    rtl.write_text(old.replace("output logic carry_o", "output logic added_o, carry_o"), encoding="utf8")
    before = (project / SCB).read_bytes()
    assert "added_o" in invoke(command, rtl, project, "--update", "--dry-run")
    assert before == (project / SCB).read_bytes()
    invoke(command, rtl, project, "--update")
    updated = (project / SCB).read_text(encoding="utf8")
    assert marker not in updated and marker[3:] in updated and 'field_name == "added_o"' in updated
    assert (project / TXN).read_text(encoding="utf8").count("// custom ") == 2
    assert "Written: 0" in invoke(command, rtl, project, "--update")
    edit(SCB, "class dut_scb_field;", "class dut_scb_field; // manual change")
    rtl.write_text(old, encoding="utf8")
    before = [(project / k).read_bytes() for k in (SCB, TXN)]
    invoke(command, rtl, project, "--update", conflict=True)
    assert before == [(project / k).read_bytes() for k in (SCB, TXN)]
    print("F01 protected fields, txn regions, preview, conflict PASS", command[0])


def lint_class(project):
    import pyslang
    driver = pyslang.driver.Driver()
    driver.addStandardArgs()
    assert driver.parseCommandLine(f'slang --top field_scoreboard "+incdir+{project / SCB.parent}" "{BENCH}"')
    assert driver.processOptions() and driver.parseAllSources() and driver.runFullCompilation()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("native", type=Path)
    parser.add_argument("--external", action="store_true", help="read native templates from source")
    parser.add_argument("--audit", action="store_true", help="also parse the isolated logs using svut audit")
    parser.add_argument("--require-tools", action="store_true", help="require pyslang, iverilog and vvp")
    parser.add_argument("--legacy-parity", action="store_true", help="compare both engines using the frozen legacy templates")
    args = parser.parse_args()
    if args.legacy_parity and args.external:
        parser.error("--legacy-parity and --external select different template roots")
    exe = args.native.resolve()
    native = [exe]
    if args.legacy_parity:
        native.extend(["-t", ROOT / "templates"])
    elif args.external:
        native.extend(["-t", ROOT / "native/templates"])
    py = [sys.executable, "-B", ROOT / "gen_sv_ut.py"]
    lint = importlib.util.find_spec("pyslang") is not None
    sim = shutil.which("iverilog") and shutil.which("vvp")
    if args.require_tools and not (lint and sim):
        parser.error("pyslang, iverilog and vvp required")
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        fixture = folder / "field_dut.sv"
        shutil.copyfile(HERE / fixture.name, fixture)
        scalar = folder / "scalar.sv"
        scalar.write_text("module scalar(input clk,rst_n,output logic carry_o,output logic [7:0] result_o); endmodule")
        empty = folder / "empty.sv"
        empty.write_text("module empty(input clk,rst_n); endmodule")
        packed = folder / "packed_types.sv"
        packed.write_text("package types; typedef struct packed {logic [3:0] lo,hi;} pair_t; endpackage\n"
                          "module packed_types import types::*; (input clk,rst_n,output pair_t pair_o); endmodule")
        unpacked = folder / "unpacked_types.sv"
        unpacked.write_text("package types; typedef struct {logic [3:0] lo,hi;} pair_t; endpackage\n"
                            "module unpacked_types import types::*; (input clk,rst_n,output pair_t pairs [1:3]); endmodule")
        for rtl in [fixture, scalar, empty, packed, unpacked, ROOT / "examples/demo_alu.sv"]:
            dest, ref = folder / rtl.stem, folder / (rtl.stem + "_ref")
            invoke(native, rtl, dest)
            if args.legacy_parity:
                invoke(py, rtl, ref)
                for key in (SCB, TXN):
                    assert (dest / key).read_bytes() == (ref / key).read_bytes(), (rtl.name, key)
                print("Frozen legacy Python/native parity PASS", rtl.name)
            if lint and not args.legacy_parity:
                subprocess.run([sys.executable, ROOT / "benchmarks/lint.py"], cwd=dest / "sim",
                               check=True, timeout=30)
        dest = folder / fixture.stem
        check_contract(dest)
        if args.legacy_parity:
            check_update(native, fixture, dest)
            check_update(py, fixture, folder / (fixture.stem + "_ref"))
            assert (dest / SCB).read_bytes() == (folder / (fixture.stem + "_ref") / SCB).read_bytes()
            return
        if lint:
            lint_class(dest)
            print("field_scoreboard.sv static elaboration PASS (not simulated)")
        else:
            print("SKIP static elaboration: pyslang unavailable")
        if sim:
            field_four_state.run(folder, (dest / SCB).read_text(encoding="utf8"),
                                 exe if args.audit else None)
        else:
            print("SKIP isolated simulation: iverilog/vvp unavailable")
        check_update(native, fixture, dest)


if __name__ == "__main__":
    main()
