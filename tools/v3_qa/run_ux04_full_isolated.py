#!/usr/bin/env python3
"""Execute all exact U02 profile cases with one copied UX04 runner/binaries.

Two disjoint commands, same actual runner, unchanged cases/probes/assertions,
independent Qt processes. No result manufactured and no shared build writes.
"""
import argparse, concurrent.futures, importlib.util, json, os, shutil, subprocess, sys
from pathlib import Path

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--copy",type=Path,required=True)
    p.add_argument("--evidence",type=Path,required=True)
    a=p.parse_args()
    c=a.copy.resolve(); d=a.evidence.resolve();d.mkdir(parents=True,exist_ok=True)
    spec=importlib.util.spec_from_file_location("u02",c/"u02_matrix.py")
    u02=importlib.util.module_from_spec(spec);spec.loader.exec_module(u02)
    cases=list(u02.cases());singles=cases[:-1];mixed=cases[-1]
    assert len(cases)==17 and mixed=="mixed-left100-right200"
    # Allocate 9 actual virtual screens per worker: seven+mixed, nine.
    # Alternate the first fourteen single-screen cases to distribute DPR.
    left=singles[:14:2]+[mixed];right=singles[1:14:2]+singles[14:]
    assert set(left).isdisjoint(right) and set(left)|set(right)==set(cases)
    def run(key,selection):
        dest=d/key
        cmd=[sys.executable,"-B",str(c/"u02_matrix.py"),"--probe",str(c/"u02_screen_probe"),
             "--studio-test",str(c/"ux04_keyboard_contract_test"),"--cli",str(c/"svut"),
             "--fixture",str(c/"wide_increment.sv"),"--evidence",str(dest)]
        for x in selection:cmd+=["--case",x]
        (d/(key+"-argv.json")).write_text(json.dumps(cmd,ensure_ascii=False,indent=2))
        with (d/(key+"-runner.log")).open("w") as log:
            rc=subprocess.run(cmd,stdout=log,stderr=subprocess.STDOUT).returncode
        (d/(key+"-exit.txt")).write_text(str(rc)+"\n")
        rows=json.loads((dest/"summary.json").read_text())
        return key,selection,rc,rows
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        futures=[pool.submit(run,"part-A",left),pool.submit(run,"part-B",right)]
        results=[f.result() for f in futures]
    merged=d/"matrix";merged.mkdir(exist_ok=True)
    all_rows=[]
    for key,selection,rc,rows in results:
        assert set(r["case"] for r in rows)==set(selection) and len(rows)==len(selection)
        original=d/key
        shutil.copy2(original/"summary.json",merged/(key+"-summary.json"))
        for r in rows:
            shutil.move(str(original/r["case"]),str(merged/r["case"]))
        all_rows.extend(rows)
        print(key,rc,[(r["case"],r["probe"],r["studio"],r.get("failure","")) for r in rows],flush=True)
    assert len(all_rows)==17 and len({r["case"] for r in all_rows})==17
    by_case={r["case"]:r for r in all_rows}
    (merged/"summary.json").write_text(json.dumps([by_case[n] for n in cases],ensure_ascii=False,indent=2))
    if any(rc!=0 for _,_,rc,_ in results) or any(r["probe"]!="PASS" or r["studio"]!="PASS" for r in all_rows):
        print("Actual full matrix RED; retained all failed profile evidence",flush=True)
        return 1
    print("Actual full matrix all 17 profiles complete",flush=True)
    return 0
if __name__=="__main__":
    sys.exit(main())
