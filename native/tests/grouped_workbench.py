"""Headless V2 graph/grouping safety tests. Requires only generated fixtures."""
from pathlib import Path
import hashlib
import importlib.util
import json
import shutil
import subprocess
import sys
import tempfile

from generation import ROOT, native_reference, run
from gui import config, sync
from core import output

PROBE = Path(sys.argv[2]).resolve()
CFG = "ut_gui_config.json"
PKG = "tb/env/dut_pkg.sv"


def invoke(cwd, command, project, *args, expected=0):
    result = subprocess.run([PROBE, command, project, *args], cwd=cwd,
                            capture_output=True, text=True, encoding="utf8", timeout=30)
    assert result.returncode == expected, (command, result.stdout, result.stderr)
    return json.loads(result.stdout) if expected == 0 else result.stderr


def snapshot(root):
    return {p.relative_to(root).as_posix():(p.read_bytes(),p.stat().st_mtime_ns)
            for p in root.rglob("*") if p.is_file()}


def dump(path, obj):
    path.write_text(json.dumps(obj, ensure_ascii=False), encoding="utf8")


def create(tmp, rtl):
    dest = tmp/"v4"
    run(tmp,"-f",rtl,"-o",dest,*native_reference(tmp))
    draft = json.loads(run(tmp,"sync",dest).stdout)
    draft["gui"]["instrs"]=[dict(name=name, beats="1", lat="2", cond=cond) for name,cond in (
        ("ADD", "valid_i && !opcode_i"), ("XOR", "valid_i && opcode_i"))]
    draft["gui"]["in_cond"]="valid_i"
    draft["gui"]["cases"]=[
        dict(name="add_smoke",kind="ADD",custom=[dict(sig="opcode_i",val="0")],rm_code=""),
        dict(name="add_carry",kind="ADD",custom=[dict(sig="data_a_i",val="16'hffff")],rm_code=""),
        dict(name="xor_mask",kind="XOR",custom=[dict(sig="opcode_i",val="1")],rm_code="")]
    edit = tmp/"edit.json"
    dump(edit,draft)
    run(tmp,"patch",dest,edit,"--apply")
    cfg=json.loads((dest/CFG).read_text(encoding="utf8"))
    cfg["futureField"]={"preserve":1}
    cfg["gui"]["instrs"][0]["visualHint"]="A"
    cfg["gui"]["cases"][0]["notes"]="test metadata"
    dump(dest/CFG,cfg)
    return dest


def rejected(func):
    try:
        func()
    except ValueError as exc:
        assert "schema" in str(exc).lower(), str(exc)
    else:
        raise AssertionError("unsupported schema admitted")


def test(tmp):
    rtl = tmp/"独立 ALU.sv"
    shutil.copyfile(ROOT/"examples/demo_alu.sv",rtl)
    legacy=create(tmp,rtl)
    old=snapshot(legacy)
    graph=invoke(tmp,"graph",legacy)
    assert graph["schema"]==4
    assert len(graph["cases"])==3 and len(graph["instructions"])==2
    assert [x for x in graph["instructions"] if x["name"]=="ADD"][0]["resolved"] is False
    assert invoke(tmp,"graph",legacy)==graph and snapshot(legacy)==old
    draft=invoke(tmp,"preview",legacy)
    assert draft["conflicts"]==[], draft["conflicts"]
    assert draft==invoke(tmp,"preview",legacy) and snapshot(legacy)==old

    cfg=json.loads(draft["changes"][CFG])
    assert cfg["sync_version"]==5 and cfg["layout"]=="instruction-files-v1"
    assert cfg["futureField"]["preserve"]==1 and cfg["gui"]["instrs"][0]["visualHint"]=="A"
    assert cfg["gui"]["cases"][0]["notes"]=="test metadata"
    assert all("rm_code" not in row for row in cfg["gui"]["cases"])
    owners={row["name"]:cfg["ownership"][row["id"]] for row in cfg["gui"]["instrs"]}
    add,xor=owners["ADD"],owners["XOR"]
    assert len(add["members"])==2 and len(xor["members"])==1
    assert len(add["key"])==8 and len(xor["key"])==12 # forced key collision
    for group in (add,xor):
        change=draft["changes"][group["path"]]
        assert change.count("class "+group["rmClass"]+" extends dut_rm_pipe #(2);")==1
        assert sum(change.count("DUT_REGISTER_TEST("+name+")") for name in
                   ("tc_add_smoke","tc_add_carry","tc_xor_mask"))==len(group["members"])
        assert change.count('rm_inst = new("'+group["rmClass"]+'");')==len(group["members"])
        assert hashlib.sha256(change.encode()).hexdigest()==group["baseDigest"]
    assert draft["changes"][PKG].count("tc_sanity.sv")==1
    assert all(draft["changes"][key] is None for key in
               ("tb/tests/tc_add_smoke.sv","tb/tests/tc_add_carry.sv","tb/tests/tc_xor_mask.sv"))

    (legacy/"sim/log").mkdir()
    (legacy/"sim/log/old.log").write_text("not an input",encoding="utf8")
    old=snapshot(legacy)
    target=tmp/"trial"
    assert "reviewed" in invoke(tmp,"trial",legacy,target,"wrong-digest",expected=1)
    assert not target.exists() and snapshot(legacy)==old
    assert "isolated" in invoke(tmp,"trial",legacy,legacy/"nested",expected=1)
    assert not (legacy/"nested").exists() and snapshot(legacy)==old
    assert "injected" in invoke(tmp,"trial",legacy,target,"inject-stage",expected=1)
    assert not target.exists() and snapshot(legacy)==old
    trial=invoke(tmp,"trial",legacy,target)
    g=invoke(tmp,"graph",target)
    assert g==draft["graph"] and g["schema"]==5 and len(g["cases"])==3
    assert len(trial["digest"])==64 and not (target/"sim/log").exists()
    assert (target/"tb/tests/tc_sanity.sv").read_bytes()==(legacy/"tb/tests/tc_sanity.sv").read_bytes()
    assert (target/"rtl/dut/standalone.sv").read_bytes()==rtl.read_bytes()
    assert (target/"group-review/originals/tb/tests/tc_add_smoke.sv.txt").read_bytes()==(legacy/"tb/tests/tc_add_smoke.sv").read_bytes()
    assert snapshot(legacy)==old
    if importlib.util.find_spec("pyslang"):
        subprocess.run([sys.executable, ROOT/"benchmarks/lint.py"], cwd=target/"sim", check=True)
        print("Independent slang parse and elaboration passed (not UVS/UVD)")

    trial_snapshot=snapshot(target)
    for args in (("sync",target),("sync",target,"--save"),("patch",target,"--apply"),
                 ("-f",rtl,"-o",target,"--update"),("-f",rtl,"-o",target,"--force"),
                 ("migrate",legacy,target,"--apply"),("migrate",target,legacy,"--apply")):
        assert "schema" in run(tmp,*args,success=False).stderr
        assert snapshot(target)==trial_snapshot and snapshot(legacy)==old
    newer=json.loads((target/CFG).read_text(encoding="utf8"))
    rejected(lambda: config.load(target))
    rejected(lambda: config.save(target,config.default_gui_cfg()))
    rejected(lambda: sync.update_snapshot(target,newer))
    rejected(lambda: sync.sync_from_code(target,newer))
    rejected(lambda: output.commit(target,{"tb/test.sv":"cannot be written"}))
    rejected(lambda: output.publish(target,{}, {},force=True))
    assert snapshot(target)==trial_snapshot
    assert "isolated" in invoke(tmp,"trial",legacy,target,expected=1)
    assert snapshot(target)==trial_snapshot

    # A grouped marker plus an altered body does not prove ownership.
    af=target/add["path"]
    af.write_bytes(af.read_bytes()+b"// changed\n")
    assert "changed grouped" in invoke(tmp,"graph",target,expected=1)
    inject=tmp/"source-changed"
    assert "File changed" in invoke(tmp,"trial",legacy,inject,"source-changed",expected=1)
    assert not inject.exists()
    # Same length, changed byte, no automatic normalization.
    altered=legacy/"tb/tests/tc_add_smoke.sv"
    assert "byte-identical" in "\n".join(invoke(tmp,"preview",legacy)["conflicts"])
    altered.write_bytes(old["tb/tests/tc_add_smoke.sv"][0])

    # A recognized skeleton with a different model must not pick a winner.
    document=json.loads(run(tmp,"sync",legacy).stdout)
    for row in document["gui"]["cases"]:
        if row["name"]=="add_carry":
            row["rm_code"]="virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);\n    exp_txn = init_exp_from_in(in_txn);\n    exp_txn.check_carry_o = 1'b1;\nendfunction\n"
    dump(tmp/"different.json",document)
    run(tmp,"patch",legacy,tmp/"different.json","--apply")
    failed=invoke(tmp,"preview",legacy)
    assert "legacy RM definitions differ" in "\n".join(failed["conflicts"]) and not failed.get("changes")
    print("v4 projection, v5 ownership/readback, 3 TC/2 RM, isolated copy, unsafe legacy writes and conflicts guarded")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        test(Path(directory))
