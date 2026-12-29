#!/usr/bin/env python3
"""Independent audit of real UX01 CTest output, not an activation test."""
import argparse
import collections
import csv
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET

def main():
    p=argparse.ArgumentParser()
    p.add_argument("junit",type=Path)
    p.add_argument("routes",type=Path)
    p.add_argument("--verbose-log",type=Path,required=True,help="raw CTest -V log; CTest truncates passing stdout in JUnit")
    a=p.parse_args()
    ids=[r[1] for r in list(csv.reader(a.routes.read_text().splitlines(),delimiter="|"))[1:15]]
    assert len(ids)==len(set(ids))==14
    suite=ET.parse(a.junit).getroot()
    expected={"action_routes","ux01_action_contract","test_inventory_contract"}
    tests={t.attrib["name"]:t for t in suite.findall(".//testcase")}
    assert set(tests)==expected
    assert all(t.attrib.get("status")=="run" and t.find("failure") is None and t.find("skipped") is None for t in tests.values())
    raw=a.verbose_log.read_text()
    assert "--later-states" not in raw and "100% tests passed out of 3" in raw
    rows=[]
    for line in raw.splitlines():
        line=re.sub(r"^\d+:\s*","",line).strip()
        if line.startswith('{"detail":'):
            rows.append(json.loads(line))
    assert rows and not any(r["phase"]=="diagnostic-only" for r in rows)
    state_map={}
    for state in ["no-project","ordinary","historical-failure","busy"]:
        state_map[state]=[r for r in rows if r["phase"]==state]
        assert {r["id"] for r in state_map[state]}==set(ids)
        assert len(state_map[state])==14
        assert all("old,new,path exact rank 1" in r["detail"] for r in state_map[state])
        print(f"{state}: {len(state_map[state])} actual menu state comparisons, 42 exact GUI searches")
    parity=[r for r in rows if r["phase"]=="mouse-palette-parity"]
    assert len(parity)==14 and {r["id"] for r in parity}==set(ids)
    print("actual destination parity:",len(parity))
    shortcuts={r["id"] for r in rows if r["phase"]=="shortcut"}
    assert {"run.open","input.sample"}<=shortcuts
    denied=collections.Counter()
    for row in [r for r in rows if r["phase"]=="disabled-zero-effect"]:
        d=row["detail"]
        denied[d.split()[0]]+=1
        m=re.search(r"tree entries=(\d+) unchanged; wrapped launch attempts before=(\d+) after=(\d+); no route change",d)
        assert m and int(m[1])>0 and m[2]==m[3],d
    assert dict(denied)=={"no-project":13,"ordinary":2,"historical-failure":2,"busy":13},denied
    print("denied direct+palette checks:",json.dumps(dict(denied)),sum(denied.values()))
    mutations=[r for r in rows if r["phase"]=="rejected-mutant"]
    assert len(mutations)==4 and {r["id"] for r in mutations}=={"check.dpi","run.open","run.sweep","case.scene"}
    print("actual Window registry mutations:",[(r["id"],r["detail"]) for r in mutations])
    assert {r["id"] for r in rows if r["phase"]=="write-protection"}=={"project.filelist","project.makefile"}
    assert {r["id"] for r in rows if r["phase"]=="approval-preserved"}=={"check.python","result.assist","project.restore","result.export"}
    process=[r for r in rows if r["phase"]=="process-observer"]
    assert len(process)==4 and [r["id"] for r in process]==["fixture"]*3+["busy"]
    for row in process:
        m=re.search(r"before=(\d+) after=(\d+)",row["detail"])
        assert m and int(m[2])>int(m[1]),row
    assert any(r["phase"]=="boundary" for r in rows)
    print("Current Qt QA gate three named tests executed, actual guards and approval boundaries.")
    print("Not full regression. Qt offscreen menus use real mouse-open and keyboard selection; physical popup pointer/native display not established.")
if __name__=="__main__":
    main()
