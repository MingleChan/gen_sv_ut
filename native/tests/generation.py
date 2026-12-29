"""Black-box P3 output, CLI, state and template parity with the Python baseline."""
import contextlib
import datetime
import difflib
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import subprocess
import shutil
import sys
import tempfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
EXE = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(ROOT))
from gen_sv_ut import main as generate


def run(cwd, *args, success=True):
    p = subprocess.run([EXE, *args], cwd=cwd, capture_output=True, encoding="utf8", timeout=30)
    if (p.returncode == 0) != success or p.returncode not in (0, 1, 2):
        raise AssertionError((args, p.returncode, p.stderr))
    return p


def snapshot(root):
    return {p.relative_to(root).as_posix(): p.read_bytes()
            for p in root.rglob("*") if p.is_file()}


def native_reference(tmp):
    """Render the original Python generator with only the P7 Makefile changes."""
    tpl = tmp/"native-reference"
    if not tpl.exists():
        shutil.copytree(ROOT/"templates", tpl)
        (tpl/"sim/uvs_tools.py.tpl").unlink()
        make = tpl/"sim/Makefile.tpl"
        body = make.read_text(encoding="utf8").replace("PYTHON ?= python3", "SVUT ?= svut")
        for old, new in [("uvs_tools.py $(UVS)", "compile $(UVS)"),
                         ("-u uvs_tools.py regress", "regress"), ("uvs_tools.py report", "report")]:
            body = body.replace("$(PYTHON) "+old, '"$(SVUT)" uvs '+new)
        make.write_text(body, encoding="utf8", newline="\n")
    return ["-t", str(tpl)]


def compare(tmp, key, rtl, extra=(), lint=False):
    dest, ref = tmp / key, tmp / (key + "_ref")
    args = ["-f", str(rtl), *map(str, extra)]
    if "-t" not in args and "--template_dir" not in args:
        args.extend(native_reference(tmp))
    # Differential checks are strictly for the frozen template contract.
    # The installed-native and feature suites exercise the evolving built-in root.
    actual = run(tmp, *args, "-o", dest)
    files = snapshot(dest)
    state = json.loads(files[".ut-state.json"])
    created = datetime.datetime.strptime(state["created"], "%Y-%m-%d %H:%M:%S")
    for path, digest in state["files"].items():
        assert digest == hashlib.sha256(files[path]).hexdigest(), path
    assert files.keys() == set(state["files"]) | {".ut-state.json"}

    # Match the native timestamp in the reference so even hashes and state
    # formatting can be checked without masking any output bytes.
    stdout, stderr = io.StringIO(), io.StringIO()
    with patch("core.generator.datetime.datetime") as clock, contextlib.redirect_stdout(stdout), \
            contextlib.redirect_stderr(stderr):
        clock.now.return_value = created
        assert generate([*args, "-o", str(ref)]) == 0, stderr.getvalue()
    expected = snapshot(ref)
    assert files.keys() == expected.keys(), key
    for path in sorted(files):
        if files[path] != expected[path]:
            diff = difflib.unified_diff(expected[path].decode().splitlines(True),
                                        files[path].decode().splitlines(True), "python", "native")
            raise AssertionError(f"{key}/{path}\n" + "".join(diff)[:1500])
    assert stderr.getvalue() == actual.stderr, key
    assert stdout.getvalue().replace(str(ref.resolve()), str(dest.resolve())) == actual.stdout, key
    if lint and importlib.util.find_spec("pyslang"):
        subprocess.run([sys.executable, ROOT / "benchmarks/lint.py"], cwd=dest / "sim", check=True)
    if key == "demo_alu":
        with contextlib.redirect_stdout(io.StringIO()) as output:
            assert generate([*args, "-o", str(dest), "--update"]) == 0
            assert "Written: 0 files" in output.getvalue()
        assert files == snapshot(dest)
    print(key, len(files), "files matched")
    return len(files)


def main(tmp):
    total = 0
    for rtl in sorted((ROOT / "examples").glob("*.sv")):
        total += compare(tmp, rtl.stem, rtl, lint=True)
    rtl = tmp / "dut.sv"
    cases = {
        "signed": "module dut(input clk,rst_n,input logic signed [7:0] a,b, output logic signed [8:0] y); assign y=a+b; endmodule",
        "array": "module dut(input clk,rst_n,input logic [3:0] a [0:1][0:1], output logic [3:0] y [0:1][0:1]); assign y=a; endmodule",
        "tristate": "module dut(input clk,rst_n,inout tri [7:0] io, output logic y); assign y=io[0]; endmodule",
        "typedefs": "package kinds; typedef enum logic {ADD,SUB} op_t; typedef struct packed {logic [7:0] a,b;} pair_t; endpackage\nmodule dut import kinds::*; (input clk,rst_n, input op_t op, input pair_t val, output logic [7:0] y); assign y=op==ADD?val.a+val.b:val.a-val.b; endmodule",
        "macro": "`define WIDTH(a,b) ((a)+(b))\nmodule dut #(parameter W=2)(input clk,rst_n,input logic [`WIDTH(W,2)-1:0] data,output logic [W-1:0] q);assign q=data[W-1:0];endmodule",
        "comb": "module dut(input logic [7:0] a,b,output logic [7:0] sum,output logic carry);assign {carry,sum}=a+b;endmodule",
        "legacy": "module dut(y,a); parameter W=4; localparam D=W+1; input [D:0] a; output y; reg y; endmodule",
        "no_data": "module dut(input clk, rst_n); endmodule",
        "empty": "module dut; endmodule",
        "mixed": "module dut(input clk,reset,input int i, input byte b, inout tri [2:0] bus [0:1][1:0], output q); endmodule",
    }
    for name, source in cases.items():
        rtl.write_text(source, encoding="utf8")
        total += compare(tmp, name, rtl, lint=name in {"signed", "array", "tristate", "typedefs", "macro", "comb"})

    inc = tmp / "头文件 space"
    inc.mkdir()
    (inc / "w.svh").write_text("`define W 8\n")
    rtl = inc / "中文 #1.sv"
    rtl.write_text('`include "w.svh"\n`ifdef ENABLE\nmodule selected #(parameter W=`W, localparam N=W+1)'
                   '(input ck,clear,input [N:0] d[1:0],inout pad,output y); endmodule\n`endif')
    extra = ["-I", tmp, "-I", inc, "-DENABLE", "-D", "X=3", "--clk", "ck", "--rst", "clear",
             "--rst_pol", "high", "-m", "selected"]
    total += compare(tmp, "参数", rtl, extra)
    total += compare(tmp, "external", rtl, [*extra, "-t", ROOT / "templates"])
    custom = tmp / "tpl"
    (custom / "sub").mkdir(parents=True)
    tpl = custom / "sub" / "part.sv.tpl"
    tpl.write_bytes(b"@@IF has_params@@@@FOR k IN params@@@@k.name@@:@@k.kind@@:@@k.type@@:@@k.default@@"
                    b"@@IFNOT k.is_local@@@@FOR p IN data_inputs@@@@p.name@@:@@p.sv_type@@:@@k.name@@"
                    b"@@IF p.has_unpacked@@@@p.unpacked_dim@@@@ENDIF@@@@ENDFOR@@@@ENDIF@@@@ENDFOR@@@@ENDIF@@\r\n"
                    b"@@FOR p IN all_ports@@@@p.name@@/@@p.direction@@/@@p.is_scalar@@ @@ENDFOR@@\n"
                    b"@@FOR i IN inouts@@@@i.name@@@@ENDFOR@@@@FOR o IN outputs@@@@o.name@@@@ENDFOR@@\n"
                    b"@@has_clk_port@@ @@has_rst_port@@ @@has_inouts@@ @@TXN_COPY_BODY@@")
    (custom / "Makefile.tpl").write_text("# TODO [必改-复核]： 检查\n", encoding="utf8")
    for size in (0, 1, 55, 56, 63, 64, 65, 119, 120, 127, 128, 129):
        (custom / "sub" / f"hash{size}.tpl").write_bytes(b"x" * size)
    total += compare(tmp, "nested", rtl, [*extra, "--template_dir", custom])

    run(tmp, "-f", ROOT / "examples/increment.sv", *native_reference(tmp))
    assert (tmp / "ut_increment/.ut-state.json").exists()
    existing = tmp / "demo_alu"
    (existing / "manual").write_text("preserve")
    before = snapshot(existing)
    for flag in ([], ["--force", "--update"], ["--gui"]):
        run(tmp, "-f", ROOT / "examples/demo_alu.sv", "-o", existing, *native_reference(tmp), *flag, success=False)
        assert before == snapshot(existing)

    # Detect a file/directory collision before publishing the tree.
    conflict = custom / "sub.tpl"
    conflict.write_text("collision")
    run(tmp, "-f", rtl, *extra, "-t", custom, "-o", "collision", success=False)
    assert not (tmp / "collision").exists()
    conflict.unlink()

    for invalid in ["@@IF has_params@@" * 300 + "@@ENDIF@@" * 300, "@@IF has_params@@", "@@ENDFOR@@", "@@IF has_params@@@@ENDFOR@@", "@@BAD@@"]:
        tpl.write_text(invalid)
        run(tmp, "-f", rtl, *extra, "-t", custom, "-o", "bad", success=False)
        assert not (tmp / "bad").exists()
    (tmp / "empty_templates").mkdir()
    for opts in [["-t", "empty_templates"], ["--rst_pol", "other"], ["-I", "absent"], ["-D1INVALID"]]:
        run(tmp, "-f", ROOT / "examples/demo_alu.sv", "-o", "bad", *opts, success=False)
        assert not (tmp / "bad").exists()
    print(f"Matched {total} files, including state and SHA-256. Lint enabled: {bool(importlib.util.find_spec('pyslang'))}")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        main(Path(directory))
