#!/usr/bin/env python3
"""Independently audit complete named UX03 UI trace/JUnit; not a product test."""
import argparse, collections, json, re, xml.etree.ElementTree as ET
from pathlib import Path

def main():
    p=argparse.ArgumentParser()
    p.add_argument("junit",type=Path)
    p.add_argument("--verbose-log",type=Path,required=True)
    p.add_argument("--images",type=Path)
    a=p.parse_args()
    root=ET.parse(a.junit).getroot()
    tests=[x for x in root.findall(".//testcase") if x.get("name")=="ux03_overview_contract"]
    assert len(tests)==1 and tests[0].get("status")=="run" and tests[0].find("failure") is None and tests[0].find("skipped") is None
    groups=collections.defaultdict(list)
    raw=a.verbose_log.read_text()
    match=re.search(r"(?m)^(\d+): Test command:.*ux03_overview_contract_test",raw)
    prefix=match.group(1)+":" if match else None
    for line in raw.splitlines():
        if prefix and not line.startswith(prefix):continue
        line=re.sub(r"^\d+:\s*","",line).strip()
        if not line.startswith("{"):continue
        try: row=json.loads(line)
        except json.JSONDecodeError:continue
        if isinstance(row,dict) and row.get("phase"):
            groups[row["phase"]].append(row)
    assert not groups["diagnostic-only"]
    states={"empty","empty-return","binding-incomplete","no-effective-check","invalid-expectation",
            "ready","unsaved-priority","hot-ready","executing","executing-reentry",
            "functional-fail","modified-retest","executing-over-old-failure","completed-limited",
            "interface-conflict-priority","bad-evidence"}
    budget=groups["entry-budget-pass"]
    assert len(budget)==len(states) and {x["state"] for x in budget}==states
    assert all(x["primaryCount"]==1 and 0<=x["secondaryCount"]<=2 for x in budget)
    assert all(x["secondaryCount"]==2 for x in budget if x["state"] in ("empty","empty-return"))
    obs=groups["state-budget"]
    assert len(obs)==len(states) and {x["state"] for x in obs}==states
    risk=groups["always-visible-risk"]
    assert len(risk)==len(states)-2 and {x["state"] for x in risk}==states-{"empty","empty-return"}
    assert all("LIMITED" in x["text"] for x in risk)
    assert len(groups["examples-cancel-no-launch"])==1 and groups["examples-cancel-no-launch"][0]["returned-three-category-start"]
    no_action=groups["no-action-actual-open"]
    assert len(no_action)==1 and no_action[0]["held_original_workers"]>0 and no_action[0]["reason"] and no_action[0]["zero-launch"]
    assert len(groups["no-action-open-resolved"])==1 and groups["no-action-open-resolved"][0]["actual-loaded"]
    assert len(groups["binding-action"])==1 and groups["binding-action"][0]["actual-port-candidates"]
    assert len(groups["primary-add-expectation"])==2
    ready=groups["ready-one-real-submit"]
    assert len(ready)==1 and ready[0]["actual-launch-delta"]>0 and "应检 4，已检 4" in ready[0]["actual-table-status"] and "表格冒烟通过" in ready[0]["actual-table-status"]
    assert len(groups["draft-review-no-write"])==1 and groups["draft-review-no-write"][0]["actual-nonmodal-review"]
    busy=groups["busy-zero-reentry"]
    assert len(busy)==1 and busy[0]["actual-launches-before"]==busy[0]["actual-launches-after"] and busy[0]["real-adapter-simulations"]>0
    assert any(x["busy"] and x["enabled"]==0 for x in groups["run-launch-budget"])
    assert all(x["enabled"]==0 if x["busy"] else x["enabled"]==x["visible"]==1 for x in groups["run-launch-budget"])
    assert len(groups["busy-open-blocked"])==1
    second=groups["busy-retake-priority"]
    assert len(second)==1 and second[0]["before"]==second[0]["after"] and second[0]["old-fail-retained"]
    fail=groups["failed-first-error-route"]
    assert len(fail)==1 and fail[0]["field"]=="dout" and fail[0]["expected"]=="0x0029" and fail[0]["actual"]=="0x002a" and fail[0]["seed"]=="00041"
    escalated=groups["hot-qualification-escalation-attempt"]
    assert len(escalated)==1 and escalated[0]["parent-actual"]=="LIMITED" and escalated[0]["ambient-request"]=="FULL" and not escalated[0]["parent-formal"]
    capped=groups["hot-qualification-cap-verified"]
    assert len(capped)==1 and capped[0]["requested"]=="FULL" and capped[0]["child-actual"]=="LIMITED" and not capped[0]["child-formal"] and capped[0]["same-parent-and-seed"] and capped[0]["original-bytes-preserved"]
    done=groups["completed-limited-original-preserved"]
    assert len(done)==1 and done[0]["actual-audit"]=="COMPLETE" and done[0]["actual-qualification"]=="LIMITED" and done[0]["historical-fail-retained"] and not done[0]["commercial-formal"]
    assert len(groups["interface-conflict-block"])==1 and groups["interface-conflict-block"][0]["no-launch-or-write"]
    assert len(groups["bad-evidence-cause-route"])==1 and groups["bad-evidence-cause-route"][0]["no-formal-pass"]
    tampered=groups["tampered-parent-block"]
    assert len(tampered)==1 and tampered[0]["actual-parent-audit"]=="FAIL" and tampered[0]["actual-parent-qualification"]=="LIMITED" and "原始日志已变化" in tampered[0]["actual-denial"] and tampered[0]["zero-launch"] and tampered[0]["immutable-receipt"] and tampered[0]["history-original-judgment-retained"] and tampered[0]["selected-proof-revoked"] and tampered[0]["visible-selected-proof-reason"] and "已定位经核对" not in tampered[0]["visible-selected-proof-reason"]
    restored=groups["tampered-parent-restored"]
    assert len(restored)==1 and re.fullmatch(r"[0-9a-f]{64}",restored[0]["raw-sha256"]) and restored[0]["exact-original-bytes"] and restored[0]["immutable-receipt"] and restored[0]["zero-launch"] and restored[0]["selected-exact-proof-reverified"]
    cancels=groups["advanced-cancel-zero-write"]
    assert len(cancels)==2 and {x["modified"] for x in cancels}=={True,False}
    assert len(groups["advanced-isolation"])==1 and groups["advanced-isolation"][0]["other-project-defaults"]
    summary=groups["advanced-collapsed-summary"]
    assert len(summary)==1 and all(x in summary[0]["visible"] for x in ["clk","negedge","rst_n","high"])
    assert len(groups["actual-open"])>=2
    assert len(groups["boundary"])==1 and "not commercial" in groups["boundary"][0]["scope"]
    if a.images:
        from PIL import Image
        expected={"UX03-"+s for s in states}|{"UX03-empty-examples","UX03-loading-no-action","UX03-first-error-destination",
            "UX03-import-default","UX03-import-other-default","UX03-import-nondefault-collapsed","UX03-import-nondefault-restored","UX03-tampered-parent-block"}
        actual={x["id"] for x in groups["actual-screenshot"]}
        assert actual==expected and len(groups["actual-screenshot"])==len(expected)
        for name in sorted(actual):
            with Image.open(a.images/(name+".png")) as im:
                im.load()
                assert im.width>=320 and im.height>=260
        print("Decoded genuine Qt PNG frames:",len(actual))
    print("UX03-01 complete: 11 product states and conflict/invalid/open variants, all visible budgets, actual gated run no repeated launch/project switch, exact physical compare/retest/error and visible limitations.")
    print("UX03-02 complete: actual chooser/advanced fold values/summary/restore/cancel, real project isolation and no canceled import writes.")
    print("Boundary: controlled real Icarus test DUT and Linux Qt offscreen, no commercial or designer qualification.")
    print("CTest actual complete duration",tests[0].get("time"),"seconds.")
if __name__=="__main__":main()
