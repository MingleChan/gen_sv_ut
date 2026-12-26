"""I01 R01 R02 portable filelists and deterministic snapshots."""
from pathlib import Path
import json
import shutil
import subprocess
import sys
import tempfile

exe=Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as work:
    folder=Path(work)
    root=folder/"源 root"
    (root/"rtl").mkdir(parents=True)
    (root/"top.f").write_text('-F rtl/lib.f\n-f end.f\n')
    (root/"end.f").write_text('rtl/top.sv\n')
    (root/"rtl/lib.f").write_text('+incdir+. +define+W=16\n"pkg file.sv" // comment\n')
    for p in ["rtl/pkg file.sv","rtl/top.sv","rtl/util.svh"]:
        (root/p).write_text("// example\n")
    spec=dict(case="tc_add",tool="UVS 2026.2",top="demo_alu",seed=103,transactions=50,
              parameters={"W":"16"},defines={"SIM":"1"},args=["+WAVE"],files=[],filelists=["top.f"])
    run=folder/"run.json"
    saved=folder/"saved.json"
    run.write_text(json.dumps(spec))
    def cmd(check=False,rc=0):
        cp=subprocess.run([exe,"manifest",root,run,*(["--check",saved] if check else [])],
                          capture_output=True,text=True,timeout=5)
        assert cp.returncode==rc,(cp.args,cp.stdout,cp.stderr)
        return json.loads(cp.stdout)
    initial=cmd()
    assert initial==cmd() and str(folder) not in json.dumps(initial)
    assert [o["value"] for o in initial["order"] if o["kind"]=="source"]==["rtl/pkg file.sv","rtl/top.sv"]
    assert initial["order"][3]["line"]==2 and initial["order"][2]["value"]=="W=16"
    assert len(initial["files"])==6
    saved.write_text(json.dumps(initial))
    root=shutil.copytree(root,folder/"second")
    assert cmd(True)==dict(match=True,changes=[])
    def changes(op,path):
        assert dict(op=op,path=path) in cmd(True,1)["changes"]
    p=root/"rtl/util.svh"
    p.write_text("// Example\n")
    changes("replace","/files/rtl~1util.svh")
    p.unlink()
    changes("remove","/files/rtl~1util.svh")
    p.write_text("// example\n")
    (root/"other.sv").touch()
    changes("add","/files/other.sv")
    (root/"other.sv").unlink()
    for k,v in [("seed",0),("transactions",42),("tool","other"),("defines",{"SIM":"0"})]:
        run.write_text(json.dumps({**spec,k:v}))
        assert cmd(True,1)["changes"][0]["path"].startswith("/run/"+k)
    for bad in [{"seed":-1},{"tool":"/tmp/private"},{"transactions":0},{"extra":"bad"},{"files":["../run.json"]}]:
        run.write_text(json.dumps({**spec,**bad}))
        assert cmd(True,1)["match"] is False
    run.write_text(json.dumps(spec))
    if sys.platform!="win32":
        (root/"bad.sv").symlink_to(run)
        assert not cmd(True,1)["match"]
        (root/"bad.sv").unlink()
    for bad in ["-f top.f","-X","-I missing","$(touch boom)","missing.sv",'"x.sv']:
        (root/"end.f").write_text("\n"+bad)
        assert "end.f:2:" in cmd(True,1)["error"]
    (root/"end.f").write_text("rtl/top.sv\n")
    for bad in ["{",'{"x":1,"x":2}',"[]"]:
        saved.write_text(bad)
        assert not cmd(True,1)["match"]
    print("I01 R01 R02: nested lists, relocation, content drift, metadata, malformed and missing inputs passed")
