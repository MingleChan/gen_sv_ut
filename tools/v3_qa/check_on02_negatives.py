#!/usr/bin/env python3
"""Independent audit of the exact full ON02 GUI negative test, not fragments."""
import argparse
import collections
import hashlib
import json
import re
import xml.etree.ElementTree as ET
from pathlib import Path

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--junit",type=Path,required=True)
    p.add_argument("--verbose-log",type=Path,required=True)
    p.add_argument("--evidence",type=Path,required=True)
    a=p.parse_args()
    tests=[t for t in ET.parse(a.junit).getroot().findall(".//testcase") if t.get("name")=="on02_negative_ui_contract"]
    assert len(tests)==1 and tests[0].get("status")=="run" and tests[0].find("failure") is None and tests[0].find("skipped") is None
    raw=a.verbose_log.read_text()
    match=re.search(r"(?m)^(\d+): Test command:.*on02_negative_ui_contract_test",raw)
    prefix=match.group(1)+":" if match else None
    g=collections.defaultdict(list)
    for line in raw.splitlines():
        if prefix and not line.startswith(prefix):
            continue
        line=re.sub(r"^\d+:\s*","",line).strip()
        if not line.startswith("{"):
            continue
        try:
            row=json.loads(line)
        except json.JSONDecodeError:
            continue
        if isinstance(row,dict) and row.get("phase"):g[row["phase"]].append(row)
    assert not g["diagnostic-only"]
    exact={"missing-expected","zero-obligations","signed-overflow","zero-mask","rtl-width-changed","ir-width-changed"}
    before={x["id"]:x for x in g["negative-observed"]}
    done={x["id"]:x for x in g["negative-block-confirmed"]}
    assert len(before)==len(done)==6 and set(before)==set(done)==exact and len(g["negative-observed"])==len(g["negative-block-confirmed"])==6
    assert all(not x["run-enabled"] and not x["old-pass-retained"] for x in before.values())
    assert all(x["zero-new-physical-execution"] and x["original-table-preserved"] and x["reason"]==before[k]["actual-reason"] for k,x in done.items())
    for k,tokens in {"missing-expected":["第 2 行","result","缺少数值"],"zero-obligations":["至少需要一笔有效输入","功能检查"],
                     "signed-overflow":["第 2 行","result","13 位有符号"],"zero-mask":["掩码不能全为零","result"]}.items():
        assert all(s in done[k]["reason"] for s in tokens)
    stale=g["negative-direct-stale-run-blocked"]
    assert len(stale)==2 and {x["branch"] for x in stale}=={"source","ir"}
    assert all(x["zero-new-physical-execution"] and x["original-table-preserved"] and x["reason"] for x in stale)
    reopened=g["negative-reopen-binding"]
    assert len(reopened)==2 and {x["branch"] for x in reopened}=={"source","ir"} and all(x["zero-new-physical-execution"] and x["original-table-preserved"] for x in reopened)
    baseline=g["physical-normal-before-negative"]
    assert len(baseline)==7 and all(x["fresh-actual-4-checks"] and "应检 4，已检 4" in x["actual-status"] and "表格冒烟通过" in x["actual-status"] for x in baseline)
    from PIL import Image
    images={x["id"] for x in g["actual-screenshot"]}
    expected={"ON02-negative-"+x for x in exact}|{"ON02-negative-baseline-"+x for x in ("rows","source","ir")}|{"ON02-negative-reopened-binding-"+x for x in ("source","ir")}
    assert images==expected and len(g["actual-screenshot"])==len(expected)
    for x in images:
        with Image.open(a.evidence/(x+".png")) as im:im.load();assert im.width>=200 and im.height>=80
    receipts=g["actual-raw-sha256"]
    assert len(receipts)==24 and len({x["id"] for x in receipts})==24
    for x in receipts:
        raw=(a.evidence/x["id"]).read_bytes()
        assert hashlib.sha256(raw).hexdigest()==x["sha256"]
        if x["id"].endswith("-physical.log"):
            assert b"FIELD=result REQUIRED=4 CHECKED=4 MISSED=0 UNKNOWN=0 DIFF=0" in raw
        else:
            assert b"iverilog" in raw and b"vvp" in raw
    boundary=g["boundary"]
    assert len(boundary)==1 and boundary[0]["actual-physical-Icarus"] and boundary[0]["negative-ui-contract"] and not boundary[0]["commercial-formal"]
    print("ON02-02: six physical GUI negative variants including separate actual source and canonical IR width changes, seven fresh normal four-comparison runs, eleven Qt frames and all 24 raw checksums. No formal qualification.")
if __name__=="__main__":
    main()
