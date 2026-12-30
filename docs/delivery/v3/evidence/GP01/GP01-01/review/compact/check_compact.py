"""Check raster and action geometry, copied raw reports, and the actual read-only handoff."""
from pathlib import Path
from PIL import Image
import argparse
import hashlib
import json
import shutil
import subprocess
import tempfile
import zipfile

parser=argparse.ArgumentParser()
for name in ("wave","workspace","repo","cli"):
    parser.add_argument("--"+name,required=True,type=Path)
args=parser.parse_args()
wave=args.wave
work=args.workspace
load=lambda p:json.loads(p.read_bytes())
digest=lambda b:hashlib.sha256(b).hexdigest()
sha=lambda p:digest(p.read_bytes())
actions=lambda p:[json.loads(line) for line in (p/"actions.jsonl").read_text().splitlines()]
code=lambda p:int((p/"test.exit").read_text())

def check_stage(folder,stage,success):
    rows=actions(folder)
    frame,=[r for r in rows if r["action"]=="compact-window" and r["stage"]==stage]
    name=stage+".png"
    capture,=[r for r in rows if r["action"]=="actual-window" and r["file"]==name]
    path=folder/name
    with Image.open(path) as img:
        img.load()
        w,h=img.size
        assert (w,h)==(frame["width"],frame["height"])==(capture["width"],capture["height"])
        x,y=frame["close-x"]-frame["left"],frame["close-y"]-frame["top"]
        button=img.crop((x-19,y-9,x+19,y+9)).convert("RGB")
        assert sum(max(button.getpixel((cx,cy)))<175 for cy in range(button.height) for cx in range(button.width))>12
    sw,sh=frame["screen-width"],frame["screen-height"]
    inside=0<=frame["left"] and frame["left"]+w<=sw and 0<=frame["top"] and frame["top"]+h<=sh
    hit=0<=frame["close-x"]<sw and 0<=frame["close-y"]<sh
    assert (sw,sh)==(800,560) and inside==success and hit==success
    return {"stage":stage,"platform":frame["platform"],"screen":[sw,sh],"captured_frame":[w,h],
            "close_center":[frame["close-x"],frame["close-y"]],"center_on_screen":hit,
            "frame_on_screen":inside,"capture_sha256":sha(path)}

red=wave/"compact-red"
long_x=wave/"compact-xcb2"
full=wave/"compact2"/"out"
assert code(red)==134 and code(wave/"compact2")==code(long_x)==0
failure=check_stage(red/"out/compact","empty",False)
assert not any(r["action"]=="compact-receiver" for r in actions(red/"out/compact"))
assert "bounds.contains(frame)" in (red/"out/compact.log").read_text()
expected=load(full/"full-cli.json")
assert expected["integrity"]=="VERIFIED" and expected["historical"]["judgment"]["audit"]=="FAIL"
assert not expected["historical"]["judgment"]["formal_pass"] and expected["replay_qualification"]=="INPUTS_VERIFIED_TOOL_REQUIRED"
green={}
for label,directory in [("offscreen",full/"compact"),("retained-xcb",long_x/"out"),("runner-xcb",full/"compact-xcb")]:
    rows=actions(directory)
    assert [r["stage"] for r in rows if r["action"]=="compact-window"]==["empty","verified","expanded"]
    stages=[check_stage(directory,stage,True) for stage in ("empty","verified","expanded")]
    assert all(r["platform"]==("offscreen" if label=="offscreen" else "xcb") for r in stages)
    finish,=[r for r in rows if r["action"]=="compact-receiver"]
    assert finish["characters"]>240 and finish["closed"] and finish["unchanged"] and finish["copied-path"]
    copy=directory/"copied.json"
    assert load(copy)==expected and copy.read_bytes()==(full/"full-gui.json").read_bytes()
    assert finish["copied-report"]==sha(copy)
    green[label]={"stages":stages,"copied_path_characters":finish["characters"],"closed_by_click":finish["closed"],
                  "unchanged":finish["unchanged"],"copied_json_sha256":sha(copy),"json_value_equal_to_cli":True}

folder,=[p.parent for p in long_x.rglob("manifest.json")]
assert len(str(folder))==green["retained-xcb"]["copied_path_characters"]
with zipfile.ZipFile(full/"full.zip") as archive:
    expected_members={n:digest(archive.read(n)) for n in archive.namelist()}
def inventory(source):
    return {p.relative_to(source).as_posix():sha(p) for p in source.rglob("*") if p.is_file()}
actual=inventory(folder)
assert actual==expected_members and len(actual)==30
with tempfile.TemporaryDirectory(dir=work) as tmp:
    target=Path(tmp)/"handoff"
    shutil.copytree(folder,target)
    result=subprocess.run([args.cli,"evidence","verify",target],capture_output=True)
    assert result.returncode==0 and result.stdout==(full/"full-cli.json").read_bytes()
    assert json.loads(result.stdout)==load(long_x/"out/copied.json") and inventory(target)==actual
assert inventory(folder)==actual
saved={}
for line in (long_x/"inputs.sha256").read_text().splitlines():
    h,p=line.split("  ",1);assert sha(Path(p))==h;saved[Path(p).name]=h
gp02=wave/"gp02-800"
assert code(gp02)==0
launcher=(wave/"gp02-small.sh").read_text()
assert "QT_QPA_PLATFORM=xcb" in launcher and "-screen 0 800x560x24 -dpi 96" in launcher
g2=load(work/"gp02-16.json")
assert int((work/"gp02-16.exit").read_text())==0 and g2["log_inputs"]==16 and g2["byte_identical_live_cli_exports"]==32
tagged=actions(gp02/"out")
for r in tagged:
    if r["action"]!="actual-window":continue
    with Image.open(gp02/"out"/r["file"]) as img:assert img.size==(r["width"],r["height"])
g1=load(work/"gp01-17.json")
assert int((work/"gp01-17.exit").read_text())==0 and len(g1["members"])==17
data={"reviewed_git":subprocess.check_output(["git","-C",args.repo,"rev-parse","HEAD"],text=True).strip(),
      "gp01_development_subject":(long_x/"subject").read_text().strip(),
      "gp01_precommit_modified_sources":bool((long_x/"status").read_text().strip()),
      "red_test_exit":code(red),"red":failure,"gp01_fixed_runs":green,"independent_cli_exit":result.returncode,
      "preserved_handoff_files":len(actual),"complete_archive_raw_gui_bytes":(full/"full-gui.json").stat().st_size,
      "compact_cli_raw_bytes":(full/"full-cli.json").stat().st_size,"cli_historical_verdict":expected["historical"]["judgment"],
      "gp01_full_size_receiver_operations_checked":len(g1["members"]),"gp01_binary_zip_cli_digests":saved,
      "gp02":{"development_subject":(gp02/"subject").read_text().strip(),"geometry_from_launcher":[800,560],
              "geometry_in_dialog_captures":[740,490],"audit_cases":g2["log_inputs"],"exact_json_and_junit":g2["byte_identical_live_cli_exports"],
              "unchanged_project_files":g2["preservation"]["files"],"actual_dialog_or_menu_captures":sum(r["action"]=="actual-window" for r in tagged)}}
print(json.dumps(data,ensure_ascii=False,indent=2))
