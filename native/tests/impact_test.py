"""I04. Generate two real projects, then verify the read-only JSON index."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

svut = Path(sys.argv[1]).resolve()
exe = os.environ.get("SVUT_IMPACT_EXE", str(svut))


def impact(*args, rc=0):
    p = subprocess.run([exe, "impact", *args], capture_output=True, text=True, timeout=20)
    assert p.returncode == rc, (p.returncode, p.stdout, p.stderr)
    obj = json.loads(p.stdout)
    if rc:
        assert obj.get("error") and "changes" not in obj, obj
    else:
        assert obj["schema"] == "svut.impact.v1"
    return obj


def generate(root, new):
    rtl = root.with_suffix(".sv")
    rtl.write_text(f"""module test #(parameter int W={4 if new else 8}, parameter int N=W*2,
    parameter int {'GAIN' if new else 'BIAS'}=1)(
    input logic clk, input logic rst_n, input logic [W-1:0] data_i,
    input logic {'key_i' if new else 'tag_i'},
    {'output' if new else 'input'} logic mode,
    output logic [N-1:0] result_o,
    output logic [3:0] lanes [0:{2 if new else 1}],
    output logic [$clog2(W)-1:0] addr_o,
    output logic [1:0][{2 if new else 3}:0] bundle,
    {'output logic carry_o, output logic fresh_o, output logic split_o' if new else 'output logic obsolete_o'}
);
endmodule
""")
    subprocess.run([svut, "-f", rtl, "-o", root], check=True, stdout=subprocess.PIPE, timeout=20)
    rtl.unlink()  # impact must not need the original RTL.


def inject(path, anchor, snippet):
    s = path.read_text()
    assert s.count(anchor) == 1
    path.write_text(s.replace(anchor, anchor + "\n" + snippet))


def snapshot(root):
    return {f.relative_to(root): (f.stat().st_mtime_ns, hashlib.sha256(f.read_bytes()).hexdigest())
            for f in root.rglob("*") if f.is_file()}


with tempfile.TemporaryDirectory() as d:
    base = Path(d)
    old, new = base / "旧工程", base / "new tree"
    generate(old, False)
    generate(new, True)
    inject(old / "tb/env/dut_txn.sv", "constraint c_user_custom {", """
        // tag_i && data_i
        /* tag_i
           data_i */
        this.tag_i == data_i[W-1]; // HIT_constraint
        foreach (data_i[tag_i]) data_i[tag_i] == 1; // LOOP
""")
    inject(old / "tb/env/dut_rm.sv", "// USER_CODE_BEGIN: rm0", """
        int tag_i, W;
        string msg = "in_txn.tag_i and exp_txn.obsolete_o";
        tag_i = W;
        fake.tag_i = tag_i;
        exp_txn.obsolete_o = in_txn.tag_i; // HIT_rm
        exp_txn.check_obsolete_o = 1'b1;
""")
    inject(old / "tb/env/dut_protocol.sv", "// USER_CODE_BEGIN: protocol0", """
        int tag_i;
        tag_i = 1;
        txn.tag_i = txn.data_i[0]; // HIT_instruction
""")
    inject(old / "tb/sva/dut_sva.sv", "// USER_CODE_BEGIN: assertions", """
    initial begin : local_test
        logic tag_i;
        assert (tag_i);
    end
    property has_local(logic tag_i);
        @(posedge clk) tag_i;
    endproperty
    assert property (@(posedge clk) tag_i |-> data_i[0]); // HIT_assertion
""")
    inject(new / "tb/env/dut_rm.sv", "// USER_CODE_BEGIN: rm0", """
        exp_txn.result_o = in_txn.data_i;
        exp_txn.check_result_o = 1'b1;
        exp_txn.fresh_o = 0;
        exp_txn.check_fresh_o = 1'b0;
        if (exp_txn.check_fresh_o == 1) exp_txn.fresh_o = 1;
        exp_txn.split_o = 0;
        // exp_txn.check_carry_o = 1;
        in_txn.check_carry_o = 1;
""")
    inject(new / "tb/env/dut_rm.sv", "// USER_CODE_BEGIN: rm1", """
        exp_txn.check_split_o = 1;
        exp_txn.mode = win[0].data_i[0];
""")
    (new / "tb/tests/custom.svh").write_text("""
class my_model extends dut_rm_base;
    function void calc_expected(dut_txn src, ref dut_txn dst);
        dst.lanes[0] = src.data_i;
        dst.check_lanes = 1;
        begin
            int src;
            src = 0;
        end
    endfunction
endclass
""")
    before = snapshot(base)
    same = impact(old, old)
    assert not same["changes"] and not same["unconfigured"]
    out = impact(old, new)
    assert out == impact(old, new)
    assert before == snapshot(base)
    by = {x["name"]: x for x in out["changes"]}
    assert set(by) == set("W N GAIN BIAS data_i key_i tag_i mode result_o lanes addr_o bundle carry_o fresh_o split_o obsolete_o".split()), by
    for key in ("tag_i", "obsolete_o", "BIAS"):
        assert by[key]["change"] == "removed" and by[key]["new"] is None
    for key in ("key_i", "carry_o", "GAIN"):
        assert by[key]["change"] == "added" and by[key]["old"] is None
    assert by["mode"]["reasons"] == ["direction"]
    assert by["lanes"]["reasons"] == ["unpacked"]
    assert by["N"]["reasons"] == ["parameter_dependency"]
    assert "parameter_dependency" in by["addr_o"]["reasons"] and by["addr_o"]["new"]["width"] is None
    for key, a, b in [("data_i", 8, 4), ("result_o", 16, 8), ("bundle", 8, 6)]:
        assert (by[key]["old"]["width"], by[key]["new"]["width"]) == (a, b), by[key]
    refs = by["tag_i"]["references"]
    assert len(refs) == 4 and {r["category"] for r in refs} == {"constraint", "rm", "assertion", "instruction"}, refs
    for change in by.values():
        for r in change["references"]:
            line = ((old if r["side"] == "old" else new) / r["file"]).read_bytes().splitlines()[r["line"]-1]
            assert line[r["column"]-1:].startswith(r["symbol"].encode()), r
            if change["name"] == "tag_i":
                assert r["side"] == "old" and ("HIT_" + r["category"]).encode() in line, r
    assert [r["category"] for r in by["W"]["references"]] == ["constraint"], by["W"]
    assert any(r["symbol"] == "check_obsolete_o" for r in by["obsolete_o"]["references"])
    assert any(r["file"] == "tb/tests/custom.svh" for r in by["lanes"]["references"])
    gaps = {x["name"]: x["missing"] for x in out["unconfigured"]}
    assert gaps["key_i"] == ["input_reference"]
    assert gaps["carry_o"] == ["expected_value", "check_enable"]
    assert gaps["fresh_o"] == gaps["mode"] == ["check_enable"]
    assert gaps["split_o"] == ["same_rm"]
    assert not set(gaps).intersection({"data_i", "lanes", "result_o", "obsolete_o"})
    impact(old, rc=2)
    state = new / ".ut-state.json"
    saved = json.loads(state.read_text())
    state.unlink()
    impact(old, new, rc=1)
    state.write_text("{")
    impact(old, new, rc=1)
    saved["ports"]["mode"] = "input logic"
    state.write_text(json.dumps(saved))
    impact(old, new, rc=1)
    saved["ports"]["mode"] = "output logic"
    saved["dut"]["ports"][1] = saved["dut"]["ports"][0]
    state.write_text(json.dumps(saved))
    impact(old, new, rc=1)
    print("I04 passed: 16 changes, 4 exact tag_i references, configuration, read-only and failure cases")
