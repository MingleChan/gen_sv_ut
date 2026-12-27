"""Parent acceptance on two real native generations of a changing two-stream DUT."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()
hdl = """module bus #(parameter W=65)(input logic clk_a, clk_b, rst_n,
input logic rx_valid_i, output logic rx_ready_o, input logic [W-1:0] rx_data_i,
output logic tx_valid_o, input logic tx_ready_i, output logic [W-1:0] tx_data_o);
endmodule
"""


def run(*args):
    return subprocess.run([cli, *args], cwd=root, check=True, capture_output=True,
                          timeout=20).stdout


def tree(directory):
    return {p.relative_to(directory): p.read_bytes() for p in directory.rglob("*") if p.is_file()}


with tempfile.TemporaryDirectory(prefix="import verification ") as folder:
    root = Path(folder)
    old, new = root / "初版", root / "修订"
    for dest, text in [(old, hdl), (new, hdl.replace("W=65", "W=17").replace(
            "tx_data_o);", "tx_word_o, output logic ack_o);"))]:
        design = dest.with_suffix(".sv")
        design.write_text(text, encoding="utf-8")
        run("-f", design, "-o", dest)
    rm = old / "tb/env/dut_rm.sv"
    code = rm.read_text(encoding="utf-8").replace("// USER_CODE_BEGIN: rm0",
        """// USER_CODE_BEGIN: rm0
        exp_txn.tx_data_o = in_txn.rx_data_i;
        exp_txn.check_tx_data_o = 1'b1;
        // exp_txn.tx_data_o = '0;""")
    rm.write_text(code, encoding="utf-8")
    before = tree(old), tree(new)
    auto = json.loads(run("bind", old))
    assert auto["clock"]["requires_confirmation"] and auto["clock"]["selected"] is None
    assert auto["reset"]["selected"]["polarity"] == "low"
    channels = {row["name"]: row for row in auto["channels"]}
    assert channels["rx"]["ready"] == "rx_ready_o" and channels["tx"]["ready"] == "tx_ready_i"
    for project, width in [(old, 65), (new, 17)]:
        pins = json.loads(run("bind", project))["ports"]
        assert next(p["width"] for p in pins if p["name"] == "rx_data_i") == width
    choices = root / "choices.json"
    choices.write_text('{"clock":{"port":"clk_b","edge":"negedge"}}', encoding="utf-8")
    adopted = run("bind", old, "--bindings", choices)
    choices.write_bytes(adopted)
    assert run("bind", old, "--bindings", choices) == adopted
    assert json.loads(adopted)["clock"]["selected"]["edge"] == "negedge"
    assert before == (tree(old), tree(new))
    print("I02/I03: two clock candidates, negedge override, two independent streams, 65/17-bit widths")
    report = json.loads(run("impact", old, new))
    changes = {c["name"]: c for c in report["changes"]}
    assert changes["tx_data_o"]["change"] == "removed"
    assert changes["tx_word_o"]["change"] == "added"
    assert "parameter_dependency" in changes["rx_data_i"]["reasons"]
    assert changes["rx_data_i"]["old"]["width"] == 65
    assert changes["rx_data_i"]["new"]["width"] == 17
    refs = [r for r in changes["tx_data_o"]["references"] if r["category"] == "rm"]
    assert {r["role"] for r in refs} == {"expected_value", "check_enable"}, refs
    assert len(refs) == 2
    for ref in refs:
        assert ref["side"] == "old" and ref["file"] == "tb/env/dut_rm.sv"
        line = code.splitlines()[ref["line"] - 1]
        assert not line.strip().startswith("//") and line[ref["column"] - 1:].startswith(ref["symbol"])
    gaps = {g["name"]: g["missing"] for g in report["unconfigured"]}
    assert {"expected_value", "check_enable"} <= set(gaps["ack_o"])
    assert before == (tree(old), tree(new))
    print("I04: 65->17, two live RM references, comment ignored, unconfigured ack_o, unchanged sources")
