"""Recoverable original E06 targeted smoke test; no full acceptance claims."""
import argparse
import copy
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

def invoke(*args, ok=True):
    proc = subprocess.run(list(map(str, args)), capture_output=True, text=True)
    print(">", " ".join(map(str, args)), "rc", proc.returncode)
    assert (proc.returncode == 0) == ok, (proc.stdout, proc.stderr)
    return proc

p=argparse.ArgumentParser()
p.add_argument("cli", type=Path)
p.add_argument("rtl", type=Path)
p.add_argument("--studio", type=Path)
p.add_argument("--group-probe", type=Path)
a=p.parse_args()
with tempfile.TemporaryDirectory(prefix="e06-工程 ") as td:
    root=Path(td)
    project=root/"legacy v4"
    invoke(a.cli,"-f",a.rtl,"-o",project)
    files={str(f.relative_to(project)):f.read_bytes() for f in project.rglob("*") if f.is_file()}
    preview=json.loads(invoke(a.cli,"project-ir","preview",project).stdout)
    assert preview["document"]["schema"]=="svut.project.v1"
    assert {str(f.relative_to(project)):f.read_bytes() for f in project.rglob("*") if f.is_file()}==files
    ir=project/"svut.project.json"
    invoke(a.cli,"project-ir","migrate",project,"--accept",preview["review_digest"])
    assert ir.is_file()
    saved=ir.read_bytes()
    loaded=json.loads(saved)
    assert loaded["project_id"]
    for name,original in files.items():assert (project/name).read_bytes()==original
    invoke(a.cli,"project-ir","validate",ir)
    if a.studio:assert json.loads(invoke(a.studio,"--project-ir",project).stdout)==loaded
    moved=root/"搬迁 工程"
    shutil.move(project,moved)
    assert json.loads(invoke(a.cli,"project-ir","inspect",moved).stdout)==loaded
    preview=json.loads(invoke(a.cli,"project-ir","preview",moved).stdout)
    invoke(a.cli,"project-ir","migrate",moved,"--accept",preview["review_digest"])
    assert (moved/ir.name).read_bytes()==saved
    invalid=root/"bad.json"
    invalid.write_text(saved.decode().replace('"schema":','"schema":"svut.project.v1","schema":',1))
    bad=invoke(a.cli,"project-ir","validate",invalid,ok=False)
    assert "/schema" in bad.stderr and "duplicate" in bad.stderr.lower()
    loaded["schema"]="svut.project.v2"
    invalid.write_text(json.dumps(loaded))
    assert "/schema" in invoke(a.cli,"project-ir","validate",invalid,ok=False).stderr
    original=json.loads(saved)
    def reject(mutator,path):
        candidate=copy.deepcopy(original)
        mutator(candidate)
        invalid.write_text(json.dumps(candidate))
        failure=invoke(a.cli,"project-ir","validate",invalid,ok=False)
        assert failure.returncode>0, "invalid input must not crash"
        assert path in failure.stderr, failure.stderr
    reject(lambda d:d["ports"][0]["width"].update(state="UNRESOLVED",bits=1),"/ports/0/width")
    reject(lambda d:d["clock_domains"][0].update(port_id="nonexistent"),"/clock_domains/0/port_id")
    reject(lambda d:d["clock_domains"][0].pop("port_id"),"/clock_domains/0/port_id")
    reject(lambda d:d["clock_domains"][0].update(port_id=None),"/clock_domains/0/port_id")
    def ownership_collision(d):
        row=copy.deepcopy(d["sources"][0])
        row["id"]="duplicate-path-new-id"
        d["sources"].append(row)
        d["ownership"][row["id"]]={"kind":"external","regions":[]}
    reject(ownership_collision,"/sources/")
    reject(lambda d:d["dut"].update(source_order=["nonexistent"]),"/dut/source_order/0")
    reject(lambda d:d["dut"].update(parameter_set_id="nonexistent"),"/dut/parameter_set_id")
    reject(lambda d:d["sources"][0].update(path="../escape.sv"),"/sources/0/path")
    output=next(p for p in original["ports"] if p["direction"]=="output")
    reject(lambda d:d["clock_domains"][0].update(port_id=output["id"]),"/clock_domains/0/port_id")
    reject(lambda d:d["coverage"].append(dict(id="bad-cover",port_id=output["id"],mask="0b"+"1"*100)),f"/coverage/{len(original['coverage'])}/mask")
    reject(lambda d:d["parameter_sets"][0]["values"].update(P_UNKNOWN="4"),"/parameter_sets/0/values/P_UNKNOWN")
    invalid.write_text(saved.decode().replace('"width": {','"width": {"bits":1,',1))
    failure=invoke(a.cli,"project-ir","validate",invalid,ok=False)
    assert "/ports/0/width/bits" in failure.stderr, failure.stderr
    future=copy.deepcopy(original)
    future["schema_minor"]=3
    future["extensions"]["future"]={"opaque":"保留","nested":[1,2]}
    invalid.write_text(json.dumps(future,ensure_ascii=False))
    assert json.loads(invoke(a.cli,"project-ir","validate",invalid).stdout)==future
    patch_project=root/"IR patch project"
    invoke(a.cli,"-f",a.rtl,"-o",patch_project)
    review=json.loads(invoke(a.cli,"project-ir","preview",patch_project).stdout)
    invoke(a.cli,"project-ir","migrate",patch_project,"--accept",review["review_digest"])
    before_ir=json.loads((patch_project/ir.name).read_text())
    config=json.loads(invoke(a.cli,"sync",patch_project).stdout)
    config["gui"]["instrs"]=[dict(name="ADD",beats="1",lat="2 4",cond="")]
    edit=root/"patch.json"
    edit.write_text(json.dumps(config))
    invoke(a.cli,"draft",patch_project,edit)
    assert json.loads((patch_project/ir.name).read_text())==before_ir, "draft promoted to IR"
    config=json.loads(invoke(a.cli,"sync",patch_project).stdout)
    edit.write_text(json.dumps(config))
    snapshot={str(f.relative_to(patch_project)):f.read_bytes() for f in patch_project.rglob("*") if f.is_file()}
    invoke(a.cli,"patch",patch_project,edit)
    assert snapshot=={str(f.relative_to(patch_project)):f.read_bytes() for f in patch_project.rglob("*") if f.is_file()}
    invoke(a.cli,"patch",patch_project,edit,"--apply")
    revised=json.loads((patch_project/ir.name).read_text())
    assert revised["project_id"]==before_ir["project_id"]
    assert revised["instructions"][0]["configuration"]["lat"]=="2 4", revised["instructions"]
    invoke(a.cli,"patch",patch_project,edit,"--apply",ok=False)
    config=json.loads(invoke(a.cli,"sync",patch_project).stdout)
    assert config["gui"]["instrs"][0]["lat"]=="2 4"
    # The canonical declaration (not a legacy GUI JSON) directly drives
    # a formal multi-output timing change through reviewed writeback.
    desired=copy.deepcopy(revised)
    desired["instructions"][0]["configuration"]["lat"]="3 7"
    desired_file=root/"desired-ir.json";desired_file.write_text(json.dumps(desired))
    before={str(f.relative_to(patch_project)):f.read_bytes() for f in patch_project.rglob("*") if f.is_file()}
    ir_preview=json.loads(invoke(a.cli,"project-ir","patch",patch_project,desired_file).stdout)
    assert ir_preview["document"]["instructions"][0]["configuration"]["lat"]=="3 7"
    assert before=={str(f.relative_to(patch_project)):f.read_bytes() for f in patch_project.rglob("*") if f.is_file()}
    invoke(a.cli,"project-ir","patch",patch_project,desired_file,"--accept","invalid",ok=False)
    assert before=={str(f.relative_to(patch_project)):f.read_bytes() for f in patch_project.rglob("*") if f.is_file()}
    invoke(a.cli,"project-ir","patch",patch_project,desired_file,"--accept",ir_preview["review_digest"])
    canonical=json.loads((patch_project/ir.name).read_text())
    assert canonical["instructions"][0]["id"]==revised["instructions"][0]["id"]
    assert canonical["instructions"][0]["configuration"]["lat"]=="3 7"
    assert canonical["dut"]["compile_identity"]!=revised["dut"]["compile_identity"]
    assert "{3, 7}" in (patch_project/"tb/env/dut_protocol.sv").read_text()
    if a.studio:assert json.loads(invoke(a.studio,"--project-ir",patch_project).stdout)==canonical
    if a.group_probe:
        # Real reviewed v4->v5 grouping, followed by E06 migration from
        # source. Different custom values must not vanish or cross TC IDs.
        group_v4=root/"group v4";group_v5=root/"group v5"
        invoke(a.cli,"-f",a.rtl,"-o",group_v4)
        edit_doc=json.loads(invoke(a.cli,"sync",group_v4).stdout)
        edit_doc["gui"]["in_cond"]="valid_i"
        edit_doc["gui"]["instrs"]=[dict(name="COPY",beats="1",lat="2",cond="valid_i")]
        edit_doc["gui"]["cases"]=[dict(name=name,kind="COPY",custom=[dict(sig="data_a_i",val=value)],rm_code="")
            for name,value in (("copy_a","1"),("copy_b","3"))]
        edit_group=root/"group-edit.json";edit_group.write_text(json.dumps(edit_doc))
        invoke(a.cli,"patch",group_v4,edit_group,"--apply")
        invoke(a.group_probe,"trial",group_v4,group_v5)
        graph=json.loads(invoke(a.group_probe,"graph",group_v5).stdout)
        assert graph["schema"]==5 and len(graph["cases"])==2
        before={str(f.relative_to(group_v5)):(f.read_bytes(),f.stat().st_mtime_ns) for f in group_v5.rglob("*") if f.is_file()}
        preview=json.loads(invoke(a.cli,"project-ir","preview",group_v5).stdout)
        invoke(a.cli,"project-ir","migrate",group_v5,"--accept",preview["review_digest"])
        group_doc=json.loads(invoke(a.cli,"project-ir","inspect",group_v5).stdout)
        after={str(f.relative_to(group_v5)):(f.read_bytes(),f.stat().st_mtime_ns) for f in group_v5.rglob("*") if f.is_file() and f.name!=ir.name}
        assert after==before
        assert {x["id"] for x in group_doc["scenarios"]}=={x["id"] for x in graph["cases"]}
        assert len(group_doc["models"])==1
        for name,value in (("copy_a","1"),("copy_b","3")):
            node=next(x for x in group_doc["scenarios"] if x["name"]==name)
            assert node["configuration_state"]=="resolved" and not node["opaque"],node
            assert node["configuration"]==dict(name=name,kind="COPY",custom=[dict(sig="data_a_i",val=value)]),node
            assert node["configuration_provenance"]["custom_sources"]["data_a_i"]["class"]=="tc_"+name
            source=next(x for x in group_doc["sources"] if x["id"]==node["source_id"])
            assert source["path"]==node["path"]
            actual=(group_v5/source["path"]).read_text()
            assert f"class tc_{name} " in actual and f"txn.data_a_i = {value};" in actual
        if a.studio:assert json.loads(invoke(a.studio,"--project-ir",group_v5).stdout)==group_doc
    revised=canonical
    proto=patch_project/"tb/env/dut_protocol.sv"
    proto.write_text(proto.read_text()+"\n// external amendment\n")
    invoke(a.cli,"sync",patch_project,ok=False)
    assert json.loads((patch_project/ir.name).read_text())==revised
print("E06 migration, schema, identity and joint writeback negatives passed")
