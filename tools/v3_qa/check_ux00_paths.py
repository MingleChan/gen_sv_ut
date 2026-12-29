#!/usr/bin/env python3
"""Independent readability/trace audit for UX00-02 source evidence (not a test of V3 behavior)."""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from PIL import Image

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def obj(path):
    return json.loads(path.read_text())

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("root",type=Path)
    ap.add_argument("--raw-zip",type=Path)
    a=ap.parse_args()
    manifest=obj(a.root/"files.json")
    assert all(sha(a.root/p)==v for p,v in manifest.items()),"bad manifest"
    images=set(); references=set(); parsed={}
    for path in sorted(a.root.glob("*/*/trace.jsonl")):
        rows=[json.loads(line) for line in path.read_text().splitlines()]
        clicks=backs=0
        for i,r in enumerate(rows):
            assert r["t_ms"] >= 0 and (not i or r["t_ms"]>=rows[i-1]["t_ms"]),path
            clicks+=r["event"]=="click"; backs+=r["event"]=="back"
            assert (clicks,backs)==(r["clicks"],r["backs"]),path
            if r["event"]=="screenshot":
                p=path.parent/(r["detail"]+".png")
                with Image.open(p) as img:
                    img.load() # decode every pixel, not only header
                    assert img.width>0 and img.height>0 
                rel=p.relative_to(a.root).as_posix()
                assert rel in manifest,rel
                references.add(rel)
        assert rows[0]["event"]=="context" and rows[1]["event"]=="screenshot",path
        parsed[path.parent.relative_to(a.root).as_posix()]=rows
        print(f"{path.parent.relative_to(a.root)}: {clicks}/{backs}; {rows[-1]['t_ms']}ms; {rows[-1]['event']}")
    for p in a.root.glob("*/*/*.png"):
        images.add(p.relative_to(a.root).as_posix())
    assert references<=images and len(parsed)==18, "missing raw frame"
    orphan=images-references
    assert orphan=={"old/J6-assert/driver-stop.png"}, "unexpected unreferenced raw frame"
    for rel in orphan:
        with Image.open(a.root/rel) as frame: frame.load()
    print("One unreferenced J6-assert driver-stop debug frame retained; excluded from scored traces.")
    for key,expect in {"old/J1-normal":"completed","old/J1-fault":"completed","old/J2":"interrupted",
        "old/J3":"interrupted","old/J3-F4":"observed","old/J4":"interrupted","old/J4-F4":"interrupted",
        "old/J5-sender":"interrupted","old/J5-sender-F4":"completed","old/J5-receiver":"interrupted",
        "old/J6-assert":"completed","old/J6-sweep":"completed","old/J6-audit":"interrupted",
        "new/J2-normal":"driver_error","new/J2-fault":"driver_error",
        "new/J2-retest-normal":"completed","new/J2-retest-fault":"completed"}.items():
        assert parsed[key][-1]["event"]==expect,key
    for key,expect in [("normal","SMOKE_PASS"),("fault","FAIL")]:
        j=obj(a.root/f"old/J1-{key}/result.json.sanitized.json")
        result=j["backend_result"]["judgment"]
        assert result["status"]==expect and not j["formal_signoff"] and not result["formal_pass"] and result["qualification"]=="LIMITED"
    v=[obj(a.root/f"new/J2-retest-{k}/vectors.json") for k in ("normal","fault")]
    assert v[0]==v[1], "normal and fault tests use identical input/expectation bindings"
    assert [(r["a"],r["b"],r["result"]) for r in v[0]["rows"]]==[("1","2","3"),("4095","1","4095"),("-4096","-1","-4096"),("-3","2","-1")]
    assert v[0]["latency"]==2
    details=parsed["new/J2-retest-fault"][-1]["detail"]
    assert "事务 2 · 拍 3 · result · DIFF · 期望 4095，实测 -4096" in details
    j=obj(a.root/"old/F4-prepare/history.sanitized.json")["judgment"]
    assert j["audit"]=="FAIL" and j["qualification"]=="LIMITED" and not j["formal_pass"]
    log=(a.root/"old/F4-prepare/simulation.sanitized.log").read_text()
    assert "TXN=38 CYCLE=38 FIELD=dout EXP=0x0026 ACT=0x0027" in log and "REQUIRED=50 CHECKED=50" in log and "SIMULATION FAIL" in log
    rec=obj(a.root/"old/J5-sender-F4/zip-receipt.json")
    if a.raw_zip:
        assert sha(a.raw_zip)==rec["zip_sha256"] and a.raw_zip.stat().st_size==rec["bytes"]
        with zipfile.ZipFile(a.raw_zip) as z:
            files={e["path"]:e["sha256"] for e in rec["entries"]}
            assert set(z.namelist())==files.keys() and z.testzip() is None
            assert all(hashlib.sha256(z.read(k)).hexdigest()==d for k,d in files.items())
        print("F5 raw ZIP matches receipt; three attachments integrity verified independently. Receiver GUI still interrupted.")
    print(f"{len(parsed)} valid traces, {len(images)} fully decoded captured images, no false formal qualification.")
    print("Only old baseline capture requirements verified, not ON02, ON05, GP01, GP03, VA01 or VA02.")
if __name__=="__main__":
    main()
