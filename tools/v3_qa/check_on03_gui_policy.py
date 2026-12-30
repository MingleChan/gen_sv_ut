#!/usr/bin/env python3
"""Audit the exact full local F3 GUI policy test (not formal site qualification)."""
import argparse
import collections
import hashlib
import html.parser
import json
import re
from pathlib import Path
import xml.etree.ElementTree as ET

class Report(html.parser.HTMLParser):
    def __init__(self,s):
        super().__init__();self.rows=[];self.feed(s)
    def handle_starttag(self,tag,attrs):
        d=dict(attrs)
        if tag=="tr" and "data-judgment" in d:self.rows.append(json.loads(d["data-judgment"]))

def main():
    p=argparse.ArgumentParser();p.add_argument("--junit",type=Path,required=True);p.add_argument("--verbose-log",type=Path,required=True);p.add_argument("--evidence",type=Path,required=True);a=p.parse_args()
    tests=[x for x in ET.parse(a.junit).getroot().findall(".//testcase") if x.get("name")=="on03_gui_policy_contract"]
    assert len(tests)==1 and tests[0].get("status")=="run" and tests[0].find("failure") is None and tests[0].find("skipped") is None
    raw=a.verbose_log.read_text()
    prefix=re.search(r"(?m)^(\d+): Test command:.*on03_gui_policy_contract_test",raw)
    assert prefix,"missing exact test command"
    prefix=prefix.group(1)+":"
    groups=collections.defaultdict(list)
    for line in raw.splitlines():
        if not line.startswith(prefix):continue
        text=line[len(prefix):].lstrip()
        if not text.startswith("{"):continue
        try:row=json.loads(text)
        except json.JSONDecodeError:continue
        if isinstance(row,dict) and "phase" in row:groups[row["phase"]].append(row)
    assert not groups["diagnostic-only"]
    normal={"PASS":0,"SMOKE_PASS":1,"UNCHECKED":0,"FAIL":0,"ERROR":0,"TIMEOUT":0}
    negative={"PASS":0,"SMOKE_PASS":1,"UNCHECKED":2,"FAIL":1,"ERROR":1,"TIMEOUT":1}
    expected={
        "default-strict-poisoned-env":("strict",False,normal),
        "explicit-allow-smoke-once":("allow-smoke",True,normal),
        "next-default-strict":("strict",False,normal),
        "negative-strict":("strict",False,negative),
        "negative-allow-still-rejected":("allow-smoke",False,negative)}
    runs=groups["actual-gui-regression"];assert len(runs)==len(expected) and {x["id"] for x in runs}==set(expected)
    assert len({x["run"] for x in runs})==5
    for row in runs:
        policy,accepted,bins=expected[row["id"]]
        assert row["transactions"]=="137"
        assert row["policy"]==policy and row["buckets"]==bins and row["aggregate-accepted"] is accepted
        assert (row["exit"]==0) is accepted and row["one-history-record"] and row["next-strict"] and not row["formal"]
        assert row["exact-child-launches"]==sum(bins.values())
    revalidated=groups["actual-history-raw-revalidated"]
    assert len(revalidated)==15 and len({(x["id"],x["seed"]) for x in revalidated})==15
    assert all(x["id"] in expected and x["original"]==x["effective"] and not x["formal"] for x in revalidated)
    selected=groups["actual-ui-history-selected"]
    assert len(selected)==15 and len({(x["run"],x["seed"]) for x in selected})==15
    assert all(x["run"] in {r["run"] for r in runs} and "原始种子 "+x["seed"] in x["actual-label"] and "历史原判："+x["original"] in x["actual-label"] and "当前核验："+x["current"] in x["actual-label"] for x in selected)
    assert all("资格 LIMITED" in x["actual-label"] for x in selected if x["current"]=="SMOKE_PASS")
    assert len(groups["actual-policy-task-visibility"])==1 and all(groups["actual-policy-task-visibility"][0][k] for k in ("single-hidden","compile-hidden","zero-launch"))
    assert groups["actual-regression-navigation"]==[{"phase":"actual-regression-navigation","mode-reset":True,
        "quick-reset":True,"palette":True,"menu":True}]
    active=groups["actual-frozen-active-policy"];assert len(active)==5 and {x["id"] for x in active}==set(expected)
    assert all(x["next-strict"] and x["selector-hidden"] and ("本次策略：严格" if expected[x["id"]][0]=="strict" else "本次策略：允许冒烟（非正式）") in x["active"] for x in active)
    tamper=groups["actual-smoke-history-tamper-restore"];assert len(tamper)==1 and all(tamper[0][k] for k in ("old-current-proof-revoked","same-raw-restored","original-record-preserved","zero-launch"))
    cli=groups["actual-cli-parity"];assert len(cli)==3
    expected_cli={"strict":("strict",1,normal),"allow":("allow-smoke",0,normal),"negative-allow":("allow-smoke",1,negative)}
    assert {x["id"] for x in cli}==set(expected_cli)
    for row in cli:
        policy,code,bins=expected_cli[row["id"]]
        assert row["policy"]==policy and row["exit"]==code and row["buckets"]==bins and row["same-seeds"] and not row["formal"]
    physical=groups["real-input-physical"];assert len(physical)==2 and {x["seed"] for x in physical}=={"0009","0010"}
    controlled=groups["controlled-input-negative"];assert len(controlled)==4 and {x["seed"] for x in controlled}=={"0011","0012","0013","0014"} and all(x["not-physical"] for x in controlled)
    receipts=groups["actual-raw-sha256"];assert len(receipts)==len({x["id"] for x in receipts})
    retained={r["id"] for r in receipts}
    for row in runs+cli:
        name=("" if row in runs else "cli-")+row["id"]+"-policy.json"
        assert name in retained
        data=json.loads((a.evidence/name).read_text())
        assert data["schema"]=="svut.regression.policy.v1" and data["run_id"]==row["run"]
        assert data["policy"]==row["policy"] and data["accepted"] is (row["exit"]==0)
        assert data["counts"]==dict(row["buckets"],TOTAL=sum(row["buckets"].values()))
    source={}
    for row in physical:
        seed=row["seed"];report=json.loads((a.evidence/f"physical-{seed}.json").read_text())
        data=(a.evidence/f"physical-{seed}.log").read_bytes()
        assert report["actual_level"]=="L1" and report["backend"]["verified_executable"] and report["judgment"]["qualification"]=="LIMITED" and not report["judgment"]["formal_pass"]
        assert hashlib.sha256(data).hexdigest()==row["sha256"]==report["log_sha256"] and report["log"].encode()==data
        source[seed]=data
    for row in controlled:
        data=(a.evidence/f"controlled-{row['seed']}.log").read_bytes();assert hashlib.sha256(data).hexdigest()==row["sha256"];source[row["seed"]]=data
    expected_status={"0009":"SMOKE_PASS","0010":"FAIL","0011":"UNCHECKED","0012":"ERROR","0013":"TIMEOUT","0014":"UNCHECKED"}
    html_count=0;proof_count=0
    for row in receipts:
        name=row["id"];data=(a.evidence/name).read_bytes();assert hashlib.sha256(data).hexdigest()==row["sha256"]
        if m:=re.search(r"-(\d{4})-raw\.log$",name):assert data==source[m.group(1)]
        if m:=re.search(r"-(\d{4})-proof\.json$",name):
            seed=m.group(1);proof=json.loads(data);j=proof["original_result"]
            assert proof["seed"]==seed and proof["raw_sha256"]==hashlib.sha256(source[seed]).hexdigest()
            assert j["status"]==expected_status[seed] and not j["formal_pass"];proof_count+=1
        if name.endswith("-report.html"):
            rows=Report(data.decode()).rows;assert len(rows) in (1,6) and all(not j["formal_pass"] for j in rows)
            expected_statuses=[expected_status[s] for s in (["0009"] if len(rows)==1 else expected_status)]
            assert sorted(j["status"] for j in rows)==sorted(expected_statuses);html_count+=1
    assert html_count==8 and proof_count==38
    from PIL import Image
    screens=groups["actual-screenshot"];assert len(screens)==20 and len({x["id"] for x in screens})==20
    for row in screens:
        with Image.open(a.evidence/(row["id"]+".png")) as im:im.load();assert im.width>=320 and im.height>=250
    trace=(a.evidence/"actual-adapter-launches.log").read_text().splitlines()
    sim=[x.split("\t") for x in trace if x.startswith("sim\t")];assert len(sim)==24 and all(len(x)==6 and x[1]=="tc_sanity" for x in sim)
    assert all(row[3] in ("strict","allow-smoke") and row[4]=="0" for row in sim[:-1])
    assert sim[-1][2:5]==["0009","strict","0"] and sim[-1][5]!=sim[0][5]
    assert len(groups["actual-draft-isolation"])==1 and all(groups["actual-draft-isolation"][0][k] for k in ("one-copy-execution","official-bytes-and-history-preserved","copy-cleaned","no-formal-history"))
    missing=groups["actual-no-commercial-backend"];assert len(missing)==1 and missing[0]["zero-controlled-adapter-launch"] and missing[0]["zero-accepted-history"]
    assert missing[0]["not-started-hud"] and missing[0]["visible-reason-source"] in ("visible-diagnostics-cell","visible-explicit-label") and re.search(r"\buvs\b",missing[0]["actual-reason"],re.I)
    scope=groups["scope"];assert len(scope)==1 and scope[0]["actual-physical-icarus-inputs"] and scope[0]["actual-stock-make-and-cli"] and not scope[0]["commercial-qualified"]
    assert scope[0]["authorized-site-full-mixed"].startswith("BLOCKED")
    print("ON03 local scope: actual GUI+stock Make and matching CLI, 24 controlled actual adapter executions, source-bound Icarus inputs, six distinct buckets, one-shot reset, poison env, real draft/no-tool guards. Actual protected commercial PASS mixed positive remains BLOCKED.")
if __name__=="__main__":main()
