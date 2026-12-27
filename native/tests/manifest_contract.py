"""I01 R01 R02 portable filelists and deterministic snapshots."""
from pathlib import Path
import hashlib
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
    def cmd(check=False,rc=0,raw=False):
        cp=subprocess.run([exe,"manifest",root,run,*(["--check",saved] if check else [])],
                          cwd=folder,capture_output=True,encoding="utf8",timeout=5)
        assert cp.returncode==rc,(cp.args,cp.stdout,cp.stderr)
        return cp.stdout if raw else json.loads(cp.stdout)
    # R01. Check serialized bytes, not just JSON equality or the number of entries.
    (root/"trace.vcd").write_text("PRIVATE WAVE")
    (root/".env").write_text("PRIVATE ENV")
    text=cmd(raw=True)
    assert text==cmd(raw=True) and str(folder) not in text and "PRIVATE" not in text and "// example" not in text
    initial=cmd()
    assert initial==cmd() and str(folder) not in json.dumps(initial)
    assert [o["value"] for o in initial["order"] if o["kind"]=="source"]==["rtl/pkg file.sv","rtl/top.sv"]
    assert initial["order"][3]["line"]==2 and initial["order"][2]["value"]=="W=16"
    assert len(initial["files"])==6
    assert initial["run"]==spec and initial["schema"]=="svut.manifest.v1"
    for name,digest in initial["files"].items():
        assert digest==hashlib.sha256((root/name).read_bytes()).hexdigest()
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
    for k,v in [("seed",0),("transactions",42),("tool","other"),("defines",{"SIM":"0"}),
                ("parameters",{"W":"32"}),("top","new_top"),("args",["+NEW"]),("case","tc_other")]:
        run.write_text(json.dumps({**spec,k:v}))
        assert cmd(True,1)["changes"][0]["path"].startswith("/run/"+k)
    for bad in [{"seed":-1},{"seed":1<<32},{"seed":1.0},{"tool":"/tmp/private"},{"transactions":0},
                {"transactions":True},{"top":"bad top"},{"case":"  "},{"defines":{"-X":"1"}},
                {"parameters":{"bad key":"v"}},{"args":["$(touch boom)"]},{"extra":"bad"},
                {"files":["../run.json"]},{"files":["/etc/passwd"]},{"files":["rtl/top.sv/"]},
                {"files":["rtl/top.sv/../top.sv"]},{"files":["nonexistent/../rtl/top.sv"]},
                {"files":["rtl/top.sv\x00suffix"]},{"files":[],"filelists":[]}]:
        run.write_text(json.dumps({**spec,**bad}))
        assert cmd(rc=1)["match"] is False,bad
    run.write_text(json.dumps({**spec,"files":["rtl/pkg file.sv"],"filelists":[],"seed":0,"transactions":(1<<32)-1}))
    assert cmd()["run"]["files"]==["rtl/pkg file.sv"]
    run.write_bytes(json.dumps(spec).encode()+b"\0garbage")
    assert not cmd(rc=1)["match"]
    run.write_text(json.dumps(spec))
    if sys.platform!="win32":
        (root/"bad.sv").symlink_to(run)
        assert not cmd(True,1)["match"]
        (root/"bad.sv").unlink()
        (root/"escape").symlink_to(folder,target_is_directory=True)
        (root/"end.f").write_text("escape/run.json")
        assert "end.f:1:" in cmd(rc=1)["error"]
        (root/"escape").unlink()
    # I01. Unsupported switches must never get swallowed as a -D or -I operand.
    for bad in ["-f top.f","-X","-I missing","$(touch boom)","missing.sv",'"x.sv',
                "-f","-D -unsupported","+define+=1","+define+A++B","+incdir+rtl+",
                '"" rtl/top.sv','-I "" rtl',"+define+A=1\0tail","-F ../run.json"]:
        (root/"end.f").write_text("\n"+bad)
        assert "end.f:2:" in cmd(True,1)["error"]
    assert not (folder/"boom").exists() and not (root/"boom").exists()
    (root/"end.f").write_text("-F rtl/lib.f\n")
    (root/"rtl/lib.f").write_text("# cycle\n-f ../end.f\n")
    message=cmd(rc=1)["error"]
    assert "top.f:1:" in message and "rtl/lib.f:2:" in message and "cycle" in message
    (root/"rtl/lib.f").write_text('+incdir+. +define+W=16\n"pkg file.sv" // comment\n')
    (root/"deep.f").write_bytes(b'\xef\xbb\xbf# note\r\n+incdir+rtl+. +define+A+B=2\r\n'
                                b'-Irtl -DVALUE=3 -filelist end.f\r\n')
    (root/"end.f").write_text('rtl/top.sv "rtl/pkg file.sv" # nested\n')
    (root/"top.f").write_text('-F rtl/lib.f\n-f deep.f\n')
    order=cmd()["order"]
    assert [(i["list"],i["line"],i["kind"],i["value"]) for i in order[4:]]==[
        ("top.f",2,"filelist","deep.f"),("deep.f",2,"include","rtl"),("deep.f",2,"include","."),
        ("deep.f",2,"define","A"),("deep.f",2,"define","B=2"),("deep.f",3,"include","rtl"),
        ("deep.f",3,"define","VALUE=3"),("deep.f",3,"filelist","end.f"),
        ("end.f",1,"source","rtl/top.sv"),("end.f",1,"source","rtl/pkg file.sv")]
    (root/"deep.f").unlink()
    for empty in ("", "# no sources\n", "+incdir+rtl +define+FLAG\n"):
        (root/"top.f").write_text(empty)
        assert not cmd(rc=1)["match"]
    (root/"top.f").write_text('-F rtl/lib.f\n-f end.f\n')
    (root/"end.f").write_text("rtl/top.sv\n")
    # R02. Verify all simultaneous changes and never disclose changed values.
    assert cmd(True)==dict(match=True,changes=[])
    (root/"more.SVH").write_text("// upper case")
    (root/"rtl/top.sv").write_text("// ExamplE\n")
    run.write_text(json.dumps({**spec,"tool":"other","args":["+HIDDEN"]}))
    drift=cmd(True,1)["changes"]
    assert {item["path"] for item in drift}=={"/files/more.SVH","/files/rtl~1top.sv","/run/tool","/run/args/0"}
    assert all(set(item)=={"op","path"} for item in drift)
    (root/"more.SVH").unlink()
    (root/"rtl/top.sv").unlink()
    run.write_text(json.dumps(spec))
    assert "rtl/top.sv" in cmd(True,1)["error"]
    (root/"rtl/top.sv").write_text("// example\n")
    # JSON diff considers 103 and 103.0 equal. Replay must reject schema drift.
    raw=json.dumps(initial)
    for bad in ["{",'{"x":1,"x":2}',"[]",raw+"\x00ignored",raw+"{}",
                raw.replace('"seed": 103','"seed": 103.0'),
                raw.replace('"line": 1','"line": 1.0'),
                raw.replace('"seed": 103','"seed": 103, "seed": 103'),
                raw.replace("svut.manifest.v1","svut.manifest.v2"),
                raw.replace(initial["files"]["top.f"],"xyz")]:
        saved.write_text(bad)
        reply=cmd(True,1)
        assert not reply["match"] and "error" in reply, reply
    saved.write_text(raw)
    assert cmd(True)==dict(match=True,changes=[])
    print("I01 R01 R02: ordered nested lists, literal paths, alias rejection, stable export, relocation, drift and malformed manifests passed")
