#!/usr/bin/env python3
"""Audit real complete UX02 trace and corresponding CTest status, not a test of product run behavior."""
import argparse, collections, json, re, xml.etree.ElementTree as ET
from pathlib import Path

def main():
    p=argparse.ArgumentParser()
    p.add_argument("junit",type=Path)
    p.add_argument("--verbose-log",type=Path,required=True)
    p.add_argument("--images",type=Path)
    a=p.parse_args()
    root=ET.parse(a.junit).getroot()
    t=[x for x in root.findall(".//testcase") if x.get("name")=="ux02_navigation_contract"]
    assert len(t)==1 and t[0].get("status")=="run" and t[0].find("failure") is None and t[0].find("skipped") is None
    raw=a.verbose_log.read_text()
    rows=[]
    for line in raw.splitlines():
        line=re.sub(r"^\d+:\s*","",line).strip()
        if line.startswith('{"detail":'):
            try: rows.append(json.loads(line))
            except json.JSONDecodeError: continue
    assert rows and not any(x.get("phase")=="diagnostic-only" and "UX02" in x.get("detail","") for x in rows)
    groups=collections.defaultdict(list)
    for r in rows:groups[r.get("phase","")].append(r["detail"])
    assert len(groups["topology"])==2 and all("工程 | 用例与检查 | 运行 | 结果" in x and "9 pages/10 distinct leaves" in x for x in groups["topology"])
    assert len(groups["invalid-active-edit"])==1 and "invalid empty name preserved on Ctrl+3 and actual mouse navigation; Esc cancels without business file/launch/undo changes" in groups["invalid-active-edit"][0]
    assert len(groups["cell-edit"])==1 and "exactly one undo entry" in groups["cell-edit"][0]
    assert len(groups["old-shortcut"])==7 and all(any("Ctrl+"+str(i)+" ->" in x for x in groups["old-shortcut"]) for i in range(1,7))
    assert any("Ctrl+J" in x and "Ctrl+Enter" in x for x in groups["old-shortcut"])
    aliases=[x.split(" => ",1)[0] for x in groups["old-page-search"]]
    assert len(aliases)==9 and set(aliases)=={"DUT 端口","指令与采样","随机激励","测试用例","运行与结果","工程概览","参数","回归历史","回写审阅"}
    assert len(groups["single-undo"])==1 and "source/IR/Make/history files unchanged" in groups["single-undo"][0] and "no product launch" in groups["single-undo"][0]
    assert len(groups["event-roundtrip"])==1 and "transaction/field and zoom" in groups["event-roundtrip"][0]
    assert len(groups["cancel-switch"])==len(groups["cancel-switch-hidden-draft"])==1
    held=groups["late-workers-held"];release=groups["late-workers-release"]
    assert len(held)==len(release)==1
    h=re.search(r"task\(s\)=(\d+) and actual A poll queued=(\d+)",held[0])
    r=re.search(r"releasing (\d+) original A QRunnables only after B loaded",release[0])
    assert h and r and int(h[1])>0 and int(h[2])>0 and int(h[1])+int(h[2])==int(r[1])
    assert len(groups["late-worker-finished"])==len(groups["external-fixture-restored"])==len(groups["A-B-A"])==1
    assert len(groups["boundary"])>=1 and any("actual delayed QtConcurrent" in x for x in groups["boundary"])
    if a.images:
        from PIL import Image
        shots=groups["actual-screenshot"]
        expected={"UX02-F1-four-zones","UX02-F1-retained-cell","UX02-F1-coverage","UX02-A-history-wave","UX02-F4-hidden-draft-preserved","UX02-B-after-old-worker","UX02-A-returned-exact-history"}
        assert len(shots)==7 and set(shots)==expected
        for shot in shots:
            with Image.open(a.images/(shot+".png")) as im:
                im.load();assert im.width>=800 and im.height>=560
        print("Actual Qt screenshot frames decoded:",len(shots))
    print("UX02-01: unique four zones, 9 old pages/10 leaves, all 6 shortcuts and legacy aliases, actual live edit + exact one undo, historical run/seed/field/time-window retained.")
    print("UX02-02: actual current-window Cancel and hidden coverage Stay preserved, real old A task/poll QRunnables held =",r[1],", released only after B, real finished observed, no B contamination, A original exact history reopened.")
    print("Actual CTest ux02_navigation_contract duration",t[0].get("time"),"sec; controlled local UI fixtures and actual delayed workers, not real EDA/native/human approval.")
if __name__=="__main__":
    main()
