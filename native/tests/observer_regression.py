"""O01..O04. Generate with current templates, lint full projects, run extracted SV."""
import argparse
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from observer_extract import extract

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
TEMPLATES = ROOT / "templates"
ALU = ROOT / "examples/demo_alu.sv"
PROTO = Path("tb/env/dut_protocol.sv")
MARK = "// USER_CODE_BEGIN: protocol0"
BIND = "`define DEMO_ALU_SVUT_OUT_VALID "


def run(args, cwd, rc=0):
    result = subprocess.run(args, cwd=cwd, capture_output=True, text=True, timeout=30)
    if result.returncode != rc:
        raise AssertionError(result)
    return result.stdout + result.stderr


def generate(tool, out, rtl=ALU, templates=None, update=False):
    extra = ["-t", templates] if templates is not None else []
    run([*tool, "-f", rtl, "-o", out, *extra] + (["--update"] if update else []), out.parent)


def edit(path, before, after):
    text = path.read_text(encoding="utf8")
    assert text.count(before) == 1, before
    path.write_text(text.replace(before, after), encoding="utf8")


def bind(project, pin):
    edit(project / PROTO, MARK, MARK + "\n        " + BIND + pin)


def lint(project, bad=False):
    log = run([sys.executable, "-B", ROOT / "benchmarks/lint.py"], project / "sim", int(bad))
    if bad:
        assert "missing_pin" in log, log
    print("O01 pyslang", project.name, "bad pin rejected" if bad else "PASS")


def update_test(tmp, native, python):
    # Recreate the previous protocol template shape without requiring a git checkout.
    old = tmp / "old"
    shutil.copytree(TEMPLATES, old)
    path = old / PROTO.with_suffix(".sv.tpl")
    text = path.read_text(encoding="utf8")
    for start, end in [("    // 可选物理输出检查", "    static function void apply_ctrl_defaults"),
                       ("    // 物理 valid 独立", "    // 6. 派生访问器")]:
        text = text[:text.index(start)] + text[text.index(end):]
    path.write_text(text, encoding="utf8")
    for i, tool in enumerate((native, python)):
        project = tmp / f"update{i}"
        generate(tool, project, templates=old)
        edit(project / PROTO, MARK, MARK + "\n        txn.valid_i = 1'b1;")
        generate(tool, project, templates=TEMPLATES, update=True)
        assert "txn.valid_i = 1'b1;" in (project / PROTO).read_text(encoding="utf8")
        bind(project, "valid_o")
        # Change the pristine render too, so this exercises region merging.
        shutil.copyfile(TEMPLATES / PROTO.with_suffix(".sv.tpl"), path)
        edit(path, "class dut_protocol;", "class dut_protocol;\n    // simulated upgrade")
        generate(tool, project, templates=old, update=True)
        merged = (project / PROTO).read_text(encoding="utf8")
        assert "simulated upgrade" in merged and MARK + "\n        " + BIND + "valid_o\n" in merged
        assert "txn.valid_i = 1'b1;" in merged
        path.write_text(text, encoding="utf8")
        if importlib.util.find_spec("pyslang"):
            lint(project)
    print("O01 native and Python upgrade preserved protocol0 and binding")


# (kind, channel, cycle, expected, actual). One ISSUE even when more errors follow.
MISSING = ("MISSING", "ADD", 42, 1, 0)
EXTRA = ("EXTRA", "-", 43, 0, 1)


def exercise(tmp, project, pin, audit=None):
    (tmp / "observer_extract.svh").write_text(extract(project), encoding="utf8")
    run(["iverilog", "-g2012", "-s", "observer_tb", "-o", "simv", ALU, HERE / "observer_tb.sv"], tmp)

    def case(req, name, issue=None, *, ticks=44, samples=None, errors=None, delivered=1,
             last=42, pending=0, reject=False):
        failure = issue is not None or reject
        if samples is None:
            samples = ticks if pin else 0
        if errors is None:
            errors = int(issue is not None)
        output = run(["vvp", "simv", "+CASE=" + name], tmp, int(failure))
        lines = output.splitlines()
        if issue:
            kind, channel, cycle, exp, act = issue
            expected = (f"[SVUT_ISSUE_V1] KIND={kind} CH={channel} TXN=- CYCLE={cycle} "
                        f"FIELD={pin} EXP={exp} ACT={act}")
            assert lines.pop(0) == expected, output
            if audit:
                (tmp / "obs.log").write_text(expected + "\n", encoding="utf8")
                result = json.loads(run([audit, "audit", "obs.log", "--json"], tmp, 1))
                assert result["verdict"] == "FAIL" and result["first_issue"] == dict(
                    kind=kind, channel=channel, txn="-", cycle=str(cycle), field=pin,
                    expected=str(exp), actual=str(act)), result
        summary = (f"RESULT ok={int(not failure)} ticks={ticks} samples={samples} errors={errors} "
                   f"delivered={delivered} last={last if delivered else 0} pending={pending}")
        assert lines.pop(0) == summary, output
        if failure:
            assert lines.pop(0).endswith(": OBSERVER_REJECT"), output
            assert all(line.strip().startswith("Time:") for line in lines), output
        else:
            assert not lines, output
        print(req, pin or "unbound", name, "PASS", summary)
        if issue:
            print(expected)

    if not pin:
        case("O01", "legacy")
        case("O01", "filtered", delivered=0)
        case("O04", "drain", ticks=54)
        return
    if pin == "result_o":
        out = run(["vvp", "simv", "+CASE=normal"], tmp, 1)
        assert "requires a single bit" in out and "RESULT" not in out, out
        print("O01 multi-bit binding rejected")
        return
    if pin == "done_o":
        case("O01", "extra", EXTRA)
        return
    case("O01", "normal")
    case("O01", "filtered", delivered=0)
    case("O02", "filtered_missing", MISSING, delivered=0)
    case("O02", "extra", EXTRA)
    case("O02", "missing", MISSING)
    case("O02", "late", MISSING, errors=2)
    case("O02", "burst", ticks=45, delivered=2, last=43)
    case("O02", "shared", ("MISSING", "-", 42, 1, 0), delivered=2)
    case("O02", "unsafe", ("MISSING", "-", 42, 1, 0))
    case("O02", "comb", ticks=2, last=0)
    for value in ("x", "z"):
        case("O03", value + "_due", ("VALID_X", "ADD", 42, 1, value))
        case("O03", value + "_idle", ("VALID_X", "-", 0, 0, value), ticks=1, delivered=0)
    case("O03", "disabled", ticks=1, delivered=0)
    case("O03", "cancel", samples=85, delivered=0)
    case("O03", "after_reset", ("EXTRA", "-", 0, 0, 1), ticks=1, samples=42, delivered=0)
    case("O03", "reset_tail", ticks=1, samples=44)
    case("O03", "sticky", ("EXTRA", "-", 0, 0, 1), ticks=1, samples=2, errors=2, delivered=0)
    case("O04", "stop_early", ticks=43, pending=1, reject=True)
    case("O04", "drain", ticks=55)
    case("O04", "drain_extra", EXTRA, ticks=55)
    case("O04", "drain_last", ("EXTRA", "-", 54, 0, 1), ticks=55)
    case("O04", "bypass", EXTRA, ticks=55)
    case("O04", "timeout", ticks=46, reject=True)
    case("O04", "scb_fail", reject=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("svut", type=Path)
    parser.add_argument("--audit", action="store_true", help="check ISSUE lines with the audit CLI too")
    parser.add_argument("--legacy-parity", action="store_true", help="compare both engines using the frozen legacy templates")
    args = parser.parse_args()
    native = [args.svut.resolve()]
    python = [sys.executable, "-B", ROOT / "gen_sv_ut.py"]
    audit = native[0] if args.audit else None
    with tempfile.TemporaryDirectory(prefix="observer-") as folder:
        tmp = Path(folder)
        demo, ref, plain = tmp / "demo", tmp / "ref", tmp / "plain"
        if args.legacy_parity:
            generate(native, demo, templates=TEMPLATES)
            generate(python, ref)
            for name in ("dut_env.sv", "dut_monitor.sv", "dut_protocol.sv"):
                key = PROTO.parent / name
                assert (demo / key).read_bytes() == (ref / key).read_bytes(), name
            print("O01 frozen legacy Python/native template parity PASS")
            update_test(tmp, native, python)
            return
        generate(native, demo)
        generate(native, plain, ROOT / "examples/increment.sv")
        lint(plain)
        lint(demo)
        exercise(tmp, demo, "", audit)
        bind(demo, "valid_o")
        edit(demo / PROTO, """'{"default", 0, '{0}}""", """'{"ADD", 1, '{2}}""")
        edit(demo / PROTO, 'return kind == "default" && beat.beat_valid;',
             'return kind == "ADD" && beat.beat_valid;')
        lint(demo)
        exercise(tmp, demo, "valid_o", audit)
        binding = MARK + "\n        " + BIND
        for pin in ("missing_pin", "result_o"):
            edit(demo / PROTO, binding + "valid_o", binding + pin)
            if pin == "missing_pin":
                lint(demo, bad=True)
            else:
                exercise(tmp, demo, pin)
            edit(demo / PROTO, binding + pin, binding + "valid_o")
        alias = tmp / "alias"
        rtl = tmp / ALU.name
        rtl.write_text(ALU.read_text(encoding="utf8").replace("valid_o", "done_o"), encoding="utf8")
        generate(native, alias, rtl)
        bind(alias, "done_o")
        lint(alias)
        exercise(tmp, alias, "done_o", audit)


if __name__ == "__main__":
    main()
