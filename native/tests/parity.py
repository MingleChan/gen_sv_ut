"""Compare the native model's text and state projection with core/model.py."""
import difflib
import itertools
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from core.model import DutInfo, ParamInfo, PortInfo, dut_to_dict


def row(tag, *fields):
    return tag + " " + " ".join(json.dumps(f, ensure_ascii=False) for f in fields)


def main():
    dut = DutInfo("probe", Path("工作 目录/dut.sv"))
    rows, expected = [], []
    for fields in [("W", "parameter", "int", "32"),
                   ("D", "localparam", "", "(1 << W)"),
                   ("M", "parameter", "logic [7:0]", "8'hff")]:
        p = ParamInfo(*fields)
        dut.params.append(p)
        rows.append(row("param", *fields))
        expected.extend([str(int(p.is_local)), p.decl_str()])

    types = ["", "logic", "wire", "reg", "bit", "tri", "wand", "wor", "byte",
             "shortint", "int", "longint", "integer", "time", "pkg::t", " wire "]
    dims = [("", ""), ("[0 : 0]", ""), ("[W-1:0]", "[0:3]"),
            ("[2:0][7:0]", "[0:idx[2]] [1:0]")]
    for i, (typ, sign, (packed, unpacked)) in enumerate(itertools.product(types, (0, 1), dims)):
        fields = (f"p{i}", ("input", "output", "inout")[i % 3], typ, sign, packed, unpacked)
        p = PortInfo(*fields)
        dut.ports.append(p)
        rows.append(row("port", *fields))
        expected.append("".join(str(int(x)) for x in (p.is_custom_type, p.is_scalar, p.has_unpacked)))
        expected.extend([*p.unpacked_dim_list, p.sv_var_type(), p.sv_net_type(),
                         p.zero_literal(), p.ones_literal()])

    s = dut_to_dict(dut)
    expected.extend([s["module"], s["dut_file"],
                     f"{s['clk_name']}{int(s['has_clk_port'])}{s['rst_name']}{int(s['has_rst_port'])}{dut.rst_pol}"])
    expected.extend("{kind} {name} {text}".format(**p) for p in s["params"])
    expected.extend("{name} {direction} {text}".format(**p) for p in s["ports"])
    result = subprocess.run([sys.argv[1]], input="\n".join(rows) + "\n",
                            stdout=subprocess.PIPE, encoding="utf8", check=True)
    actual = result.stdout.splitlines()
    if actual != expected:
        raise SystemExit("\n".join(difflib.unified_diff(expected, actual, "python", "native", lineterm="")))
    print(f"Matched {len(dut.params)} parameters, {len(dut.ports)} ports, {len(expected)} lines")


if __name__ == "__main__":
    main()
