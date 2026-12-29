"""P02 canonical identity, real timing mouse workflow, and review boundaries."""
import argparse
import copy
import json
import pathlib
import subprocess
import tempfile

p=argparse.ArgumentParser()
p.add_argument("cli",type=pathlib.Path)
p.add_argument("--ui",type=pathlib.Path)
p.add_argument("--shots",type=pathlib.Path)
a=p.parse_args()
cli=a.cli.resolve()

def run(*args,ok=True):
    args=list(map(str,args))
    r=subprocess.run(args,capture_output=True,text=True,timeout=90)
    print(">",*args,"rc",r.returncode,flush=True)
    assert (r.returncode==0)==ok,(r.stdout,r.stderr)
    return r.stdout

def expect(doc,lat):
    node=next(n for n in doc["instructions"] if n["name"]=="PACKET")
    assert node["configuration"]["lat"]==lat,node
    channel=next(c for c in doc["channels"] if node["id"] in c.get("instruction_ids",[]))
    beats=node.get("output_beats",[])
    assert len(beats)==3,"P02 missing stable output beat identities"
    assert [b["ordinal"] for b in beats]==[0,1,2],beats
    assert all(b["channel_id"]==channel["id"] for b in beats),beats
    assert len({b["id"] for b in beats})==3,beats
    return node["id"], beats

def snapshot(root):
    return {str(f.relative_to(root)):f.read_bytes() for f in root.rglob("*") if f.is_file()}

with tempfile.TemporaryDirectory(prefix="p02-timing-") as td:
    root=pathlib.Path(td)
    rtl=root/"packet.sv"
    rtl.write_text("""module packet(input logic clk,rst_n,valid_i,
        input logic [7:0] data_i,output logic [7:0] result_o);
        assign result_o=data_i;
    endmodule
    """)
    project=root/"project"
    run(cli,"project-ir","create",rtl,project)
    cfg=json.loads(run(cli,"sync",project))
    cfg["gui"]["instrs"]=[{"name":"PACKET","beats":"3","lat":"4 2 2","cond":"valid_i"}]
    request=root/"request.json"
    request.write_text(json.dumps(cfg))
    run(cli,"patch",project,request,"--apply")
    ir=project/"svut.project.json"
    before=json.loads(ir.read_bytes())
    stable=expect(before,"4 2 2")
    original=snapshot(project)
    desired=copy.deepcopy(before)
    desired["instructions"][0]["configuration"]["lat"]="4 0 2"
    request.write_text(json.dumps(desired))
    review=json.loads(run(cli,"project-ir","patch",project,request))
    assert expect(review["document"],"4 0 2")==stable
    assert snapshot(project)==original
    assert review["document"]["obligations"]==before["obligations"]
    assert "tb/env/dut_protocol.sv" in {x["path"] for x in review["files"]}
    assert "svut.project.json" in {x["path"] for x in review["files"]}
    for bad in ("4 -1 2","4 2147483648 2"):
        desired["instructions"][0]["configuration"]["lat"]=bad
        request.write_text(json.dumps(desired))
        run(cli,"project-ir","patch",project,request,ok=False)
        assert snapshot(project)==original
    desired["instructions"][0]["configuration"]["lat"]="4 0 2"
    desired["instructions"][0]["output_beats"][0]["id"]=stable[1][1]["id"]
    request.write_text(json.dumps(desired))
    run(cli,"project-ir","patch",project,request,ok=False)
    assert snapshot(project)==original
    if a.ui:
        shots=a.shots.resolve() if a.shots else root/"shots"
        shots.mkdir(parents=True,exist_ok=True)
        run(a.ui.resolve(),project,shots)
    else:
        desired["instructions"][0]["output_beats"]=stable[1]
        request.write_text(json.dumps(desired))
        run(cli,"project-ir","patch",project,request,"--accept",review["review_digest"])
    current=json.loads(run(cli,"project-ir","inspect",project))
    assert expect(current,"4 0 2")==stable
    assert current["obligations"]==before["obligations"]
    assert "{4, 0, 2}" in (project/"tb/env/dut_protocol.sv").read_text()
    for path in ("tb/env/dut_scb.sv","tb/env/dut_rm.sv","tb/env/dut_monitor.sv"):
        assert (project/path).read_bytes()==original[path],path
    assert current["dut"]["compile_identity"]!=before["dut"]["compile_identity"]
    assert json.loads(run(cli,"sync",project))["gui"]["instrs"][0]["lat"]=="4 0 2"
    legacy=root/"legacy"
    run(cli,"-f",rtl,"-o",legacy)
    doc=json.loads(run(cli,"sync",legacy))
    doc["gui"]["instrs"]=[dict(name="PACKET",beats="3",lat="4 2 2",cond="valid_i")]
    request.write_text(json.dumps(doc));run(cli,"patch",legacy,request,"--apply")
    assert not json.loads(run(cli,"sync",legacy)).get("_timing_drag")
    if a.ui:run(a.ui.resolve(),legacy,shots,"readonly")
    # Make a real source-owned channel, not hand-forged opaque metadata.
    path=legacy/"tb/env/dut_protocol.sv"
    path.write_text(path.read_text()+"\n// additional user-owned protocol comment\n")
    migration=json.loads(run(cli,"project-ir","preview",legacy))
    run(cli,"project-ir","migrate",legacy,"--accept",migration["review_digest"])
    migrated=json.loads((legacy/"svut.project.json").read_text())
    assert migrated["channels"][0]["opaque"]
    assert not json.loads(run(cli,"sync",legacy)).get("_timing_drag")
    if a.ui:run(a.ui.resolve(),legacy,shots,"readonly")
    # Guard actual independently configured elastic and auxiliary projects.
    from p08_protocol import rtl as elastic_rtl,config as elastic_config
    elastic_source=root/"elastic.sv";elastic_source.write_text(elastic_rtl(False))
    cfgfile=root/"elastic.json";cfgfile.write_text(json.dumps(elastic_config(False)))
    elastic_project=root/"elastic"
    run(cli,"project-ir","create",elastic_source,elastic_project,"--elastic",cfgfile)
    assert not json.loads(run(cli,"sync",elastic_project)).get("_timing_drag")
    from p10_responders import CONFIG
    aux_source=pathlib.Path(__file__).with_name("p10_full_dut.sv");aux_config=root/"aux.json"
    aux_config.write_text(json.dumps(CONFIG))
    aux=root/"auxiliary"
    run(cli,"project-ir","create",aux_source,aux,"--responders",aux_config)
    assert not json.loads(run(cli,"sync",aux)).get("_timing_drag")
print("P02 real source/IR review, identities, legacy/opaque/elastic/aux read-only passed")
