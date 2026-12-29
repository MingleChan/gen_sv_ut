#!/usr/bin/env python3
"""Independent evidence audit of UX04 actual keyboard matrix and bulk CTest."""
import argparse
import collections
import hashlib
import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

def groups(log,test_binary=None):
    result = collections.defaultdict(list)
    text=log.read_text()
    match=re.search(r"(?m)^(\d+): Test command:.*"+re.escape(test_binary),text) if test_binary else None
    prefix=match.group(1)+":" if match else None
    if test_binary:
        assert prefix, f"missing exact registered test command {test_binary}"
    for raw in text.splitlines():
        if prefix and not raw.startswith(prefix):
            continue
        raw = re.sub(r"^\d+:\s*", "", raw)
        if not raw.startswith("{"):
            continue
        try:
            row = json.loads(raw)
        except json.JSONDecodeError:
            continue
        if isinstance(row, dict) and "phase" in row:
            result[row["phase"]].append(row)
    return result

def by_profile(rows, expected):
    value = {row["profile"]:row for row in rows}
    assert len(rows) == len(value) == len(expected) and set(value) == set(expected)
    return value

def image(path, physical=None):
    from PIL import Image
    with Image.open(path) as im:
        im.load()
        assert im.width >= 320 and im.height >= 260
        if physical:
            assert abs(im.width-physical[0])<=1 and abs(im.height-physical[1])<=1, (path,im.size,physical)

def verify_matrix(evidence):
    rows = json.loads((evidence / "summary.json").read_text())
    cases={f"logical-{w}x{h}-scale{s}" for w,h in ((800,560),(1280,760),(1920,1080)) for s in (1,1.25,1.5,2)}
    cases|={f"physical-3840x2160-scale{s}" for s in (1,1.25,1.5,2)}|{"mixed-left100-right200"}
    assert len(rows)==17 and {r["case"] for r in rows}==cases
    assert all(r["probe"]=="PASS" and r["studio"]=="PASS" and not r["native_physical_monitors"] for r in rows)
    all_profiles = 0
    for row in rows:
        dest=evidence/row["case"]
        specs=row["requested"]
        raw_probe=next(json.loads(x) for x in reversed((dest/"screen-probe.log").read_text().splitlines()) if x.startswith("{"))
        assert raw_probe==row["measured"] and raw_probe["platform"]=="offscreen" and not raw_probe["nativePhysicalMonitors"]
        assert len(raw_probe["matrix"])==len(specs) and raw_probe["mixed"]==(row["case"]=="mixed-left100-right200")
        if row["case"]=="mixed-left100-right200":
            assert [(p["name"],p["width"],p["height"],p["scale"]) for p in specs]==[("left-100",1280,760,1),("right-200",3840,2160,2)]
        else:
            m=re.fullmatch(r"(logical|physical)-(\d+)x(\d+)-scale(.*)",row["case"])
            kind,w,h,scale=m.group(1),int(m.group(2)),int(m.group(3)),float(m.group(4))
            assert len(specs)==1 and specs[0]["name"]==row["case"] and specs[0]["scale"]==scale
            if kind=="logical":w,h=round(w*scale),round(h*scale)
            assert (specs[0]["width"],specs[0]["height"])==(w,h)
        for measured,spec in zip(raw_probe["matrix"],specs):
            assert measured["screen"]==spec["name"] and measured["screenDpr"]==measured["windowDpr"]==spec["scale"]
            assert measured["geometry"]["width"]==round(spec["width"]/spec["scale"]) and measured["geometry"]["height"]==round(spec["height"]/spec["scale"])
            assert measured["actualMouseClick"] is True
            assert abs(measured["grabWidth"]-measured["widgetWidth"]*spec["scale"])<=1 and abs(measured["grabHeight"]-measured["widgetHeight"]*spec["scale"])<=1
        expected={s["name"]+"-"+theme:s for s in specs for theme in ("light","dark")}
        actual=groups(dest/"studio.log")
        profiles=by_profile(actual["physical-qt-profile"],expected)
        for name, p in profiles.items():
            spec=expected[name]
            assert p["dpr"]==spec["scale"] and p["logical-width"]<=round(spec["width"]/spec["scale"]) and p["logical-height"]<=round(spec["height"]/spec["scale"])
        compact={k for k,p in profiles.items() if p["logical-width"]<1050}
        by_profile(actual["compact-escape"],compact)
        wide=by_profile(actual["wide-first-error-keyboard"],expected)
        full=by_profile(actual["complete-path-keyboard"],expected)
        esc=by_profile(actual["esc-return-context"],expected)
        staged=by_profile(actual["keyboard-staged-current-retry"],expected)
        assert all(x["zero-automatic-run"] and x["actual-focus"]!="<none>" for x in staged.values())
        stop=by_profile(actual["keyboard-stop"],expected)
        retry=by_profile(actual["keyboard-retry"],expected)
        screenshots=actual["actual-screenshot"]
        names={r["id"] for r in screenshots}
        assert len(screenshots)==len(names)==6*len(expected)
        for name in expected:
            for suffix in ("-actual-failed-overview","-129bit-selected","-129bit-tail-visible","-complete-path-and-task","-actual-keyboard-stop","-actual-keyboard-retry"):
                assert name+suffix in names
                profile=profiles[name]
                image(dest/(name+suffix+".png"),(profile["logical-width"]*profile["dpr"],profile["logical-height"]*profile["dpr"]))
            x=wide[name]
            assert x["width"]==129 and x["seed"]=="00042" and x["selected-raw-copy"] and x["actual-line-tail-visible"]
            assert x["expected"]=="0x100000000000000000000000000000029" and x["actual"]=="0x10000000000000000000000000000002a"
            assert full[name]["absolute-path-copy-matched"] and full[name]["original-seed-copy-matched"] and full[name]["focus-restored"]
            assert esc[name]["same-project"] and esc[name]["focus"]!="<none>"
            assert stop[name]["actual-held-process-stopped"] and stop[name]["archived-process"]=="stopped" and stop[name]["original-log-preserved"] and stop[name]["zero-postcancel-dut-execution"]
            y=retry[name]
            assert y["parent"]==x["run"] and y["child"]!=x["run"] and y["same-seed"] and y["physical-compare"] and y["nonformal"]
            for evidence_row,suffix in ((x,"-parent-physical"),(y,"-child-physical")):
                raw=(dest/(name+suffix+".log")).read_bytes()
                assert hashlib.sha256(raw).hexdigest()==evidence_row["raw-sha256"]
                assert x["expected"].encode() in raw and x["actual"].encode() in raw and b"SIMULATION FAIL" in raw
        complete=actual["matrix-keyboard-complete"]
        assert len(complete)==1 and complete[0]["theme-screen-combinations"]==len(expected)
        all_profiles += len(expected)
    assert all_profiles==36
    return all_profiles

def verify_bulk(log,xml,shots):
    tests=[x for x in ET.parse(xml).getroot().findall(".//testcase") if x.get("name")=="ux04_bulk_contract"]
    assert len(tests)==1 and tests[0].get("status")=="run" and tests[0].find("failure") is None and tests[0].find("skipped") is None
    # Require raw bulk trace groups from the tested binary; screenshot and
    # independent compiled preview are observed by the real Qt test.
    g=groups(log,"ux04_bulk_contract_test")
    legal=g["100-row-legal"]
    assert len(legal)==1 and legal[0]["cells"]==200 and legal[0]["actual-independent-memh"]
    before=g["invalid-pre-paste-different-focus"]
    assert len(before)==1 and before[0]["row"]==1 and before[0]["field"]=="pin.x"
    bad=g["100-row-invalid-rollback"]
    assert len(bad)==1 and bad[0]["raw-zero-residue"] and bad[0]["preview-zero-residue"] and bad[0]["single-undo"] and bad[0]["row"]==100 and bad[0]["field"]=="pin.y" and bad[0]["actual-focus"] and bad[0]["same-task"]
    assert "范围" in bad[0]["allowed-range"] and "100" in bad[0]["allowed-range"] and "pin.y" in bad[0]["allowed-range"] and re.search(r"(?:^|[^0-9a-zA-Z])0(?:[^0-9a-zA-Z]|$)",bad[0]["allowed-range"])
    assert "0x1ffffffffffffffffffffffffffffffff" in bad[0]["allowed-range"].lower() or "680564733841876926926749214863536422911" in bad[0]["allowed-range"]
    assert len(g["bulk-boundary"])==1
    assert {v["id"] for v in g["actual-screenshot"]}=={"UX04-legal-100","UX04-invalid-focused"}
    for name in ("UX04-legal-100","UX04-invalid-focused"):
        image(shots/(name+".png"))

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--matrix",type=Path,required=True)
    p.add_argument("--bulk-log",type=Path,required=True)
    p.add_argument("--bulk-junit",type=Path,required=True)
    p.add_argument("--bulk-images",type=Path,required=True)
    a=p.parse_args()
    n=verify_matrix(a.matrix)
    verify_bulk(a.bulk_log,a.bulk_junit,a.bulk_images)
    print(f"UX04-01 all 17 actual QPA profiles, {n} logical screen/theme combinations; actual keyboard path, wide physical compare, stop and retry.")
    print("UX04-02 actual 100x2 paste/one undo/atomic malformed batch with visible row/field/range and focus.")
    print("No native monitor, commercial backends or designer pilot certification.")
if __name__=="__main__":
    main()
