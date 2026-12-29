#!/usr/bin/env python3
"""Independently check actual missing-Icarus UI repair result and proof."""
import argparse, collections, hashlib, json, re, xml.etree.ElementTree as ET
from pathlib import Path

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--junit",type=Path,required=True)
    p.add_argument("--verbose-log",type=Path,required=True)
    p.add_argument("--evidence",type=Path,required=True)
    a=p.parse_args()
    tests=[t for t in ET.parse(a.junit).getroot().findall(".//testcase") if t.get("name")=="on01_missing_tools_contract"]
    assert len(tests)==1 and tests[0].get("status")=="run" and tests[0].find("failure") is None and tests[0].find("skipped") is None
    raw=a.verbose_log.read_text()
    m=re.search(r"(?m)^(\d+): Test command:.*on01_missing_tools_contract_test",raw)
    prefix=m.group(1)+":" if m else None
    g=collections.defaultdict(list)
    for line in raw.splitlines():
        if prefix and not line.startswith(prefix):continue
        line=re.sub(r"^\d+:\s*","",line).strip()
        if not line.startswith("{"):continue
        try: row=json.loads(line)
        except json.JSONDecodeError:continue
        if isinstance(row,dict) and row.get("phase"):g[row["phase"]].append(row)
    def single(key):
        assert len(g[key])==1
        return g[key][0]
    observed=single("missing-compiler-observed")
    assert observed["actual-state"]=="tool_error" and not observed["run-enabled"] and observed["visible-compiler-field"]=="iverilog" and ("iverilog" in observed["reason"].lower() or "icarus compiler" in observed["reason"].lower() or "Icarus 编译器" in observed["reason"])
    missing=single("missing-compiler-block")
    assert all(missing[k] for k in ["zero-DUT-compile-and-execute","complete-generated-project-unchanged","no-run-report","no-fallback"])
    repair=single("actual-explicit-path-recheck")
    assert all(repair[k] for k in ["compiler-probe","runtime-probe","zero-DUT-execution","parent-PATH-still-missing-compiler"])
    run=single("repaired-actual-L1")
    assert all(run[k] for k in ["actual-compiler-path-bound","actual-runtime-path-bound","actual-physical-DUT","verification-pass","parent-PATH-unchanged"])
    assert run["qualification"]=="LIMITED" and not run["formal-signoff"]
    from PIL import Image
    ids={"ON01-actual-missing-tool","ON01-user-selected-explicit-paths","ON01-real-tool-recheck-ready","ON01-real-repaired-smoke"}
    assert len(g["actual-screenshot"])==len(ids) and {x["id"] for x in g["actual-screenshot"]}==ids
    for name in ids:
        with Image.open(a.evidence/(name+".png")) as im:im.load();assert im.width>=320 and im.height>=260
    names={"explicit-tool-trace.log","physical-simulator-output.log","actual-simulation.log","actual-blueprint-result.json"}
    assert len(g["actual-raw-evidence"])==4 and {x["id"] for x in g["actual-raw-evidence"]}==names
    for row in g["actual-raw-evidence"]:
        b=(a.evidence/row["id"]).read_bytes();assert hashlib.sha256(b).hexdigest()==row["sha256"]
    trace=(a.evidence/"explicit-tool-trace.log").read_text()
    assert all(x in trace for x in ["compiler-probe","runtime-probe","compiler-physical","runtime-physical"])
    result=json.loads((a.evidence/"actual-blueprint-result.json").read_text())
    assert result["status"]=="smoke_pass" and result["id"]=="alu-pipeline" and not result["formal_signoff"] and result["verification_pass"]
    backend=result["backend_result"];j=backend["judgment"]
    assert j["qualification"]=="LIMITED" and j["smoke_pass"] and not j["formal_pass"]
    assert "用户选择 tools/iverilog" in backend["backend"]["compiler"]["path"]
    assert "用户选择 tools/vvp" in backend["backend"]["runtime"]["path"]
    expected=backend["exported_evidence"]["simulation.log"]
    assert hashlib.sha256((a.evidence/"actual-simulation.log").read_bytes()).hexdigest()==expected
    print("ON01-02 actual missing compiler, user-selected explicit path, real version recheck, physical local L1; no silent backend fallback, no DUT execution or project writes before repair.")
if __name__=="__main__":
    main()
