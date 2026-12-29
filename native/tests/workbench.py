"""P5 headless differential tests. Only temporary project copies are modified."""
import contextlib
import copy
import difflib
import importlib.util
import hashlib
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from generation import ROOT, run, native_reference
from gui import config, patcher, sync

sys.path.insert(0, str(ROOT/"tests"))
from test_live_sync import PARENT, CHILDREN

CFG = "ut_gui_config.json"
PROTO = "tb/env/dut_protocol.sv"
TXN = "tb/env/dut_txn.sv"
PKG = "tb/env/dut_pkg.sv"


def snapshot(root):
    return {p.relative_to(root).as_posix(): (p.stat().st_mtime_ns, p.read_bytes() if p.is_file() else None)
            for p in root.rglob("*")}


def same(a, b):
    if a != b:
        def pretty(obj):
            if not isinstance(obj, str):
                obj = json.dumps(obj, ensure_ascii=False, indent=2, sort_keys=True)
            return obj.splitlines(True)
        raise AssertionError("".join(difflib.unified_diff(pretty(a), pretty(b), "python", "native"))[:2000])


def edit(path, old, new):
    text = path.read_text(encoding="utf8")
    assert old in text, old
    path.write_text(text.replace(old, new), encoding="utf8", newline="\n")


def put(tmp, doc):
    tmp.joinpath("edit.json").write_text(json.dumps(doc, ensure_ascii=False), encoding="utf8")
    return tmp/"edit.json"


def create(tmp, name):
    out = tmp/name
    run(tmp, "-f", ROOT/"examples/increment.sv", "-o", out, *native_reference(tmp))
    return out


def export(root, *flags):
    before = snapshot(root)
    cfg = json.loads(run(root.parent, "sync", root, *flags).stdout)
    if "--save" not in flags:
        assert before == snapshot(root)
    return cfg


def reference(root):
    cfg = dict(dut=config.load(root)["dut"], gui=config.default_gui_cfg(), generated_tcs=[])
    sync.sync_from_code(root, cfg)
    return cfg


def compare(root):
    ref, native = reference(root), export(root)
    for key in ("gui", "file_hashes", "sync_version", "generated_tcs"):
        same(ref[key], native[key])
    for key, value in ref["sync_meta"].items():
        same(value, native["sync_meta"][key])
    assert native["file_stats"] == ref["file_stats"]
    return native


def patch(out, doc=None, *, write=True, ok=True, shared=False):
    before = snapshot(out)
    args = ["patch", out]
    if doc is not None:
        args.append(put(out.parent, doc))
    if write:
        args.append("--apply")
    if shared:
        args.append("--allow-shared-rm")
    p = run(out.parent, *args, success=ok)
    if not write or not ok:
        assert before == snapshot(out)
    return p


def draft(out, doc):
    before = snapshot(out/"tb")
    data = json.loads(run(out.parent, "draft", out, put(out.parent, doc)).stdout)
    assert before == snapshot(out/"tb")
    assert data["gui"]["draft"] and config.load(out)["gui"] == data["gui"]
    return data


def lint(root):
    if importlib.util.find_spec("pyslang"):
        subprocess.run([sys.executable, ROOT/"benchmarks/lint.py"], cwd=root/"sim", check=True)


def roundtrip(tmp):
    out = create(tmp, "原生 UT")
    ref = tmp/"ref"
    shutil.copytree(out, ref)
    data = compare(out)
    assert not (out/CFG).exists()
    rows = [
        dict(name="comb", beats="1", lat="0", cond="!din[0]"),
        dict(name="packet", beats="2", lat="2 4", cond="in_valid && din[0]"),
        dict(name="pipe", beats="1", lat="3 5", cond="din[1]"),
        dict(name="single", beats="1", lat="1", cond="in_valid && !din[0]"),
    ]
    data["gui"].update(in_cond="in_valid", instrs=rows, stim=[
        dict(sig="din", typ="inside", val="(0,[1:8])"),
        dict(sig="in_valid", typ="dist", val="(0:10,1:90)")],
        cases=[dict(name=r["name"], kind=r["name"], custom=[dict(sig="din", val="2")], rm_code="")
               for r in rows])
    cfg = reference(ref)
    cfg["gui"] = copy.deepcopy(data["gui"])
    with contextlib.redirect_stdout(io.StringIO()):
        patcher.apply_all(ref, cfg)
    assert "dut_protocol.sv" in patch(out, data, write=False).stdout
    saved = draft(out, data)
    same(saved["gui"], export(out)["gui"])
    patch(out, data, ok=False)  # pre-draft revision
    patch(out)
    assert not config.load(out)["gui"].get("draft")
    assert snapshot(ref/"tb").keys() == snapshot(out/"tb").keys()
    for source in (ref/"tb").rglob("*.sv"):
        dest = out/source.relative_to(ref)
        same(source.read_text(encoding="utf8"), dest.read_text(encoding="utf8"))
        assert source.read_bytes() == dest.read_bytes()
    updated = compare(out)
    lint(out)
    before = snapshot(out)
    assert "Written: 0" in patch(out).stdout
    assert before == snapshot(out)
    updated["gui"]["cases"] = []
    updated["gui"]["stim"] = [dict(sig="din", typ="fixed", val="'hB"),
                               dict(sig="in_valid", typ="rand", val="")]
    patch(out, updated)
    for row in rows:
        assert not (out/"tb/tests"/("tc_"+row["name"]+".sv")).exists()
    assert (out/"tb/tests/tc_sanity.sv").is_file()
    assert (out/PKG).read_text(encoding="utf8").count('"tc_sanity.sv"') == 1
    compare(out)
    lint(out)
    print("Managed cases: comb/pipe/multiple outputs/multicycle, 4 stimulus types, drafts, no-op, deletion")


def ordering(tmp):
    out = create(tmp, "ordering")
    doc = export(out)
    names = ["zed", "alpha"]
    doc["gui"]["cases"] = [dict(name=n, kind="", custom=[], rm_code="") for n in names]
    patch(out, doc)
    assert [r["name"] for r in export(out)["gui"]["cases"]] == names
    before = snapshot(out)
    assert "Written: 0" in patch(out).stdout and before == snapshot(out)
    source = out/"tb/tests/tc_zed.sv"
    with source.open("a", encoding="utf8") as f:
        f.write("// local annotation\n")
    original = source.read_bytes(), source.stat().st_mtime_ns
    doc = export(out)
    doc["gui"]["in_cond"] = "in_valid"
    patch(out, doc)
    assert original == (source.read_bytes(), source.stat().st_mtime_ns)
    # A literal mentioning the marker does not authorize file deletion.
    edit(source, "// GUI-GENERATED-TESTCASE (ut_gui)", 'string s = "// GUI-GENERATED-TESTCASE (ut_gui)";')
    doc = export(out)
    assert any(r["name"] == "tc_zed" and r["meta"]["origin"] == "external" for r in doc["gui"]["cases"])
    doc["gui"]["cases"] = []
    patch(out, doc, ok=False)
    print("Case order, unrelated edits, literal marker protection")


def managed_rebuild_ownership(tmp):
    """Only byte-proven v4 sources may be replaced by a same-name draft."""
    rm = ("virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);\n"
          "    exp_txn.check_result_o = 1'b1;\nendfunction")
    alu = ROOT/"examples/demo_alu.sv"
    probe = Path(sys.argv[2]).resolve() if len(sys.argv)>2 else None

    def inspect(out, expect_safe, reason=""):
        if not probe:
            return
        before = snapshot(out)
        result = subprocess.run([probe, "case-identities", out], check=True,
                                capture_output=True, encoding="utf8", timeout=20)
        identities = json.loads(result.stdout)
        identity = identities["tc_add_carry"]
        assert identity["name"] == "tc_add_carry" and identity["source_file"] == case_path.as_posix()
        assert identity["managed_v4"] and identity["rebuild_safe"] == expect_safe, identity
        assert reason in identity["rebuild_reason"], identity
        if expect_safe:
            assert identity["rebuild_reason"] == ""
        assert identity["source_digest"] == hashlib.sha256((out/case_path).read_bytes()).hexdigest()
        assert identity["original_row"]["name"] == "add_carry"
        assert identity["original_row"]["kind"] == "ADD"
        assert identity["original_row"]["custom"] == [dict(sig="data_a_i", val="16'd7")]
        assert "exp_txn.check_result_o" in identity["original_row"]["rm_code"]
        assert not identities["tc_sanity"]["managed_v4"] and not identities["tc_sanity"]["rebuild_safe"]
        assert "_case_identities" not in json.loads((out/CFG).read_text(encoding="utf8"))
        assert before == snapshot(out)

    case_path = Path("tb/tests/tc_add_carry.sv")
    siblings = (Path("tb/tests/tc_add_smoke.sv"), Path("tb/tests/tc_xor_mask.sv"))

    def setup(mode):
        out = tmp/("managed-rebuild-"+mode)
        run(tmp, "-f", alu, "-o", out, *native_reference(tmp))
        data = export(out)
        data["gui"].update(in_cond="valid_i", instrs=[
            dict(name="ADD", beats="1", lat="2", cond="valid_i && !opcode_i"),
            dict(name="XOR", beats="1", lat="2", cond="valid_i && opcode_i"),
        ], cases=[
            dict(name="add_smoke", kind="ADD", custom=[], rm_code=""),
            dict(name="add_carry", kind="ADD", custom=[dict(sig="data_a_i", val="16'd7")], rm_code=rm),
            dict(name="xor_mask", kind="XOR", custom=[], rm_code=""),
        ])
        patch(out, data)
        assert (out/PKG).read_bytes().count(b'"tc_add_carry.sv"') == 1
        return out

    def rebind(data):
        cases = data["gui"]["cases"]
        index = next(i for i, r in enumerate(cases) if r["name"] == "add_carry")
        cases[index] = dict(name="TC_ADD_CARRY", kind="XOR",
                            custom=[dict(sig="data_a_i", val="16'd12")], rm_code="")

    out = setup("clean")
    inspect(out, True)
    before = snapshot(out)
    doc = export(out)
    rebind(doc)
    assert "tc_add_carry.sv" in patch(out, doc, write=False).stdout
    if probe:
        args = [probe, "inject-case-rebuild", out, put(tmp, doc)]
        fault = subprocess.run(args, capture_output=True, encoding="utf8", timeout=20)
        assert fault.returncode == 1 and "injected same-path rebuild failure" in fault.stderr, fault
        # Replacing/rolling back entries necessarily touches directory mtimes,
        # but no file bytes, file timestamps, or path membership may change.
        after_fault = snapshot(out)
        comparable = lambda data: {p: None if entry[1] is None else entry for p, entry in data.items()}
        assert comparable(after_fault) == comparable(before), sorted(
            p for p in before.keys() | after_fault.keys()
            if comparable(before).get(p) != comparable(after_fault).get(p))
    patch(out, doc)
    rows = export(out)["gui"]["cases"]
    assert [(r["kind"], r["custom"]) for r in rows if r["name"] == "add_carry"] == [
        ("XOR", [dict(sig="data_a_i", val="16'd12")])]
    assert (out/PKG).read_bytes().count(b'"tc_add_carry.sv"') == 1
    assert [(out/sib).read_bytes() for sib in siblings] == [before[sib.as_posix()][1] for sib in siblings]

    for mode in ("annotation", "annotation-removal", "duplicate-include", "class-collision", "raw-bytes"):
        out = setup(mode)
        previous_revision = export(out)["_revision"]
        case = out/case_path
        if mode in ("annotation", "annotation-removal"):
            with case.open("ab") as f:
                f.write(b"// user-maintained note, not generated\n")
        elif mode == "duplicate-include":
            p = out/PKG
            marker = b'endpackage'
            raw = p.read_bytes()
            assert raw.count(marker) == 1
            p.write_bytes(raw.replace(marker, b'    `include "tc_add_carry.sv"\n'+marker))
        elif mode == "class-collision":
            (out/"tb/tests/manual.svh").write_text("class TC_ADD_CARRY; endclass\n", encoding="utf8")
        else:
            case.write_bytes(case.read_bytes().replace(b"\n", b"\r\n"))
        # Fresh revision: stale-document rejection is not ownership validation.
        doc = export(out)
        if mode != "raw-bytes":
            assert doc["_revision"] != previous_revision
        assert "tc_add_carry" in doc["generated_tcs"]
        if mode == "annotation-removal":
            doc["gui"]["cases"] = [r for r in doc["gui"]["cases"] if r["name"] != "add_carry"]
        else:
            rebind(doc)
        before = snapshot(out)
        expected = {"annotation": "not byte-identical", "annotation-removal": "not byte-identical",
                    "duplicate-include": "unique managed include", "class-collision": "ambiguous class",
                    "raw-bytes": "not byte-identical"}[mode]
        inspect(out, False, expected)
        # Request-side metadata is not an authorization, even with a valid revision.
        doc["_case_identities"] = {"tc_add_carry": {"managed_v4": True, "rebuild_safe": True}}
        for write in (False, True):
            rejected = patch(out, doc, write=write, ok=False)
            assert expected in rejected.stderr, rejected.stderr
            assert snapshot(out) == before

    out = setup("duplicate-prefix")
    doc = export(out)
    doc["gui"]["cases"].append(dict(name="tc_tc_extra", kind="ADD", custom=[], rm_code=""))
    assert "Invalid case name" in patch(out, doc, write=False, ok=False).stderr
    print("Managed v4 same-name rebuild, raw byte ownership, duplicate include and class protection")


def external(tmp):
    out = create(tmp, "external")
    parent, children = out/"tb/tests/common.sv", out/"tb/tests/children.sv"
    parent.write_text(PARENT)
    children.write_text(CHILDREN)
    doc = compare(out)
    a, b = doc["gui"]["cases"]
    assert a["meta"]["rm_shared"] and b["meta"]["rm_param"] == 3
    b["custom"][1]["val"] = "7"
    patch(out, doc)
    assert parent.read_text() == PARENT and "txn.in_valid" not in children.read_text()
    edit(parent, "1'b1", "1'b0")
    doc = compare(out)
    a, b = doc["gui"]["cases"]
    assert b["custom"][1]["val"] == "7"
    a["rm_code"] = a["rm_code"].replace("1'b0", "1'b1")
    assert "tc_two" in patch(out, doc, write=False).stderr
    # I05. Shared-RM approval never authorizes overwriting a post-preview edit.
    reviewed = parent.read_bytes()
    parent.write_bytes(reviewed + b"// edit from another designer\n")
    assert "Stale document" in patch(out, doc, shared=True, ok=False).stderr
    assert parent.read_bytes() == reviewed + b"// edit from another designer\n"
    parent.write_bytes(reviewed)
    assert "Shared RM" in patch(out, doc, ok=False).stderr
    conflict = copy.deepcopy(doc)
    conflict["gui"]["cases"][1]["rm_code"] += "// incompatible\n"
    patch(out, conflict, shared=True, ok=False)
    patch(out, doc, shared=True)
    a, b = compare(out)["gui"]["cases"]
    assert a["rm_code"] == b["rm_code"] and "1'b1" in a["rm_code"]
    children.write_text(CHILDREN.replace("super.build();", "super.build(); env.add_rm(other, '{});")
                         .replace("txn.din = 2;", "if (flag) txn.din = 2;"))
    doc = compare(out)
    b = doc["gui"]["cases"][1]
    assert b["meta"]["multi_rm"] and b["meta"]["complex_custom"]
    b["custom"].append(dict(sig="din", val="11"))
    patch(out, doc, ok=False)
    children.write_text(CHILDREN.replace("super.customize_txn(txn);", "")
                        .replace("txn.din = 2;", "txn.din = 2; super.customize_txn(txn);"))
    parent.write_text(PARENT.replace("pkg::child_rm rm;", "dut_rm_base rm = create_rm();")
                      .replace("    virtual function void build", """
    virtual function dut_rm_base create_rm();
        child_rm real_rm;
        real_rm = new();
        return real_rm;
    endfunction
    virtual function void build"""))
    compare(out)
    header = parent.with_suffix(".svh")
    parent.rename(header)
    header.write_text(PARENT.replace("calc_pipe_expected", "unused"))
    a = compare(out)["gui"]["cases"][0]
    assert a["meta"]["rm_fn"] == "calc_expected" and a["meta"]["rm_file"].endswith(".svh")
    header.unlink()
    assert not compare(out)["gui"]["cases"][0]["custom"]
    print("External cases: inherited assignments, factory, super order, .svh, shared and ambiguous RM, deletion")


def builtin(tmp):
    out = create(tmp, "builtin")
    source = out/"tb/tests/manual.sv"
    source.write_text("""class tc_local extends base_test;
    `DUT_REGISTER_TEST(tc_local)
    function void build();
        dut_rm_comb model;
        super.build();
        model = new();
        env.add_rm(model);
    endfunction
endclass
""")
    doc = export(out)
    row, = doc["gui"]["cases"]
    assert not row["rm_code"] and row["meta"]["rm_def_class"] == "dut_rm_base"
    doc["gui"]["instrs"] = [dict(name="fast", beats="1", lat="0", cond="in_valid"),
                            dict(name="slow", beats="1", lat="1", cond="!in_valid")]
    row["kind"] = "slow"
    assert "Incompatible instruction" in patch(out, doc, ok=False).stderr
    row["kind"] = "fast"
    row["rm_code"] = """virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);
    exp_txn = init_exp_from_in(in_txn);
    exp_txn.dout = in_txn.din + 1;
endfunction"""
    patch(out, doc, ok=False)
    patch(out, doc, shared=True)
    assert "env.add_rm(model, '{\"fast\"});" in source.read_text()
    doc = compare(out)
    row, = doc["gui"]["cases"]
    assert "USER_CODE_BEGIN: rm0" in row["rm_code"] and row["kind"] == "fast"
    row["rm_code"] = row["rm_code"].replace("din + 1", "din + 2")
    patch(out, doc, shared=True)
    rtl = tmp/"new_output.sv"
    rtl.write_text((ROOT/"examples/increment.sv").read_text().replace("] dout", "] extra, dout"))
    run(tmp, "-f", rtl, "-o", out, *native_reference(tmp), "--update")
    model = (out/"tb/env/dut_rm.sv").read_text(encoding="utf8")
    assert "din + 2;" in model and "exp_txn.extra" in model
    print("Local binding, incompatible kind, builtin RM region preserved across RTL update")


def conflicts(tmp):
    out = create(tmp, "conflicts")
    doc = export(out)
    doc["gui"]["in_cond"] = "in_valid"
    doc["gui"]["run"]["seed"] = "39"
    draft(out, doc)
    edit(out/PROTO, "return (vif.mon_cb.ut_slot_active === 1'b1);",
         "return (vif.mon_cb.ut_slot_active === 1'b1) && (vif.mon_cb.din[1]);")
    before = snapshot(out)
    run(tmp, "sync", out, "--save", success=False)
    patch(out, ok=False)
    assert before == snapshot(out)
    accepted = export(out, "--accept-disk", "--save")
    assert accepted["gui"]["in_cond"] == "din[1]" and accepted["gui"]["run"]["seed"] == "39"
    patch(out)
    stale = export(out)
    extra = out/"tb/tests/manual.svh"
    extra.write_text("class tc_protected extends base_test;\n    " + chr(96) +
                     "DUT_REGISTER_TEST(tc_protected)\nendclass\n")
    patch(out, stale, ok=False)
    data = export(out)
    for value in ("sanity", "../escape", "protected"):
        bad = copy.deepcopy(data)
        bad["gui"]["cases"].append(dict(name=value, kind="", custom=[], rm_code=""))
        patch(out, bad, ok=False)
    data["gui"]["cases"][0]["name"] = "renamed"
    patch(out, data, ok=False)
    extra.unlink()
    doc = export(out)
    for field, rows in [
        ("instrs", [dict(name="bad", beats="-1", lat="3")]),
        ("instrs", [dict(name="one"), dict(name="one")]),
        ("stim", [dict(sig="dout", typ="rand", val="")]),
        ("stim", [dict(sig="din", typ="dist", val="(3)")]),
        ("cases", [dict(name="a", kind="unknown")]),
        ("cases", [dict(name="a", rm_code="// function void calc_expected")]),
    ]:
        bad = copy.deepcopy(doc)
        bad["gui"][field] = rows
        patch(out, bad, ok=False)
    (out/"tb/tests/tc_sanity.sv").unlink()
    assert not export(out)["sync_meta"]["builtin_cases"]
    print("Stale versions, protected names, invalid edits, explicit draft conflict resolution, builtin removal")


def legacy(tmp):
    out = create(tmp, "legacy")
    gui = config.default_gui_cfg()
    gui["in_cond"] = "in_valid"
    config.save(out, {"gui": gui})
    first = export(out, "--save")
    assert first["gui"]["draft"] and first["gui"]["in_cond"] == "in_valid"
    assert export(out)["gui"] == first["gui"]
    # A change in a different editor tab must not discard the draft.
    edit(out/TXN, "constraint c_user_custom {", "constraint c_user_custom {\n        din == 7;")
    both = export(out, "--save")
    assert both["gui"]["stim"] == [dict(sig="din", typ="fixed", val="7")]
    assert both["gui"]["in_cond"] == "in_valid"
    patch(out)
    compare(out)
    # A dynamic table must not be mistaken for a static one and replaced.
    edit(out/PROTO, "tbl = ", "if (mode) tbl = ")
    unknown = export(out)
    assert unknown["sync_meta"]["proto_unparsed"]["instrs"]
    unknown["gui"]["instrs"] = [dict(name="unsafe")]
    patch(out, unknown, ok=False)
    print("Config-only legacy edit, disjoint draft merge, nonrepresentable protocol protection")


def manual(tmp):
    out = create(tmp, "manual")
    edit(out/TXN, "constraint c_user_custom {", """constraint c_user_custom {
        soft in_valid == 0;
        if (in_valid) { din == 4; }
        din dist { [3:8] :/ 10 };
        1 == in_valid;
        din inside {1, [2:12]};""")
    edit(out/PROTO, """tbl = '{ '{"default", 0, '{0}} };""",
         """tbl.delete();
        tbl.push_back('{name:"OP", in_beats:1, out_lat:'{2, 4}});""")
    edit(out/PROTO, 'return kind == "default" && beat.beat_valid;',
         'if (kind == "OP") return (beat.in_valid && beat.din[2]); else return 0;')
    doc = compare(out)
    assert len(doc["gui"]["stim"]) == 2
    doc["gui"]["stim"] = [dict(sig="din", typ="dist", val="([1:3]:5,9:2)")]
    patch(out, doc)
    text = (out/TXN).read_text(encoding="utf8")
    for code in ("soft in_valid == 0;", "if (in_valid) { din == 4; }", "[3:8] :/ 10", "[1:3] := 5"):
        assert code in text
    compare(out)
    print("Named push_back, if/else, manual constraints and nonrepresentable logic")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        roundtrip(tmp)
        ordering(tmp)
        managed_rebuild_ownership(tmp)
        external(tmp)
        builtin(tmp)
        conflicts(tmp)
        legacy(tmp)
        manual(tmp)
