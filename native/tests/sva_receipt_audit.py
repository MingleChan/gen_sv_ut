#!/usr/bin/env python3
"""F10 raw audit receipts are restriction-only, including F08 offline capture.

Run actual native CLI. The minimal field proof and F08 envelope are constructed
negative transport fixtures; no claim these are a real simulation. An optional
actual F08 raw capture repeats the same mutation on real physical evidence.
"""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

p=argparse.ArgumentParser(description=__doc__)
p.add_argument("svut",type=Path)
p.add_argument("--offline-capture",type=Path)
args=p.parse_args()
cli=args.svut.resolve()

F="[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0"
E="[SVUT_FIELDS_END_V1] COUNT=1"
P="[TB_TOP] SIMULATION PASS"
COMPLETE=[F,E,P]
TAG="[SVUT_SVA_V1] "
K="RV_VALID_HOLD"
N=TAG+f"KIND={K} CHECK=request STATE=NOT_EXECUTED"
U=TAG+f"KIND={K} CHECK=request STATE=UNREACHED"
X=TAG+f"KIND={K} CHECK=request STATE=EXERCISED"
X2=TAG+f"KIND={K} CHECK=response STATE=EXERCISED"
D=TAG+f"KIND={K} STATE=DISABLED"
S="[SVA][F10_NOT_EXECUTED] RV_VALID_HOLD request"
SU="[SVA][F10_UNREACHED] RV_VALID_HOLD request"

# Exact physical receipt source/first line/count must survive order and
# duplicate encodings, with no positive escalation from typed EXERCISED.
CASES=[
    ("legacy",COMPLETE,"COMPLETE",None),
    ("receipt-alone-missing-action",[N,*COMPLETE],"FAIL",("F10_NOT_EXECUTED",1,1)),
    ("receipt-alone-unreached",[U,*COMPLETE],"FAIL",("F10_UNREACHED",1,1)),
    ("receipt-and-sibling",[N,S,*COMPLETE],"FAIL",("F10_NOT_EXECUTED",1,1)),
    ("sibling-before-receipt",[S,N,*COMPLETE],"FAIL",("F10_NOT_EXECUTED",1,1)),
    ("sibling-only-old",[S,*COMPLETE],"FAIL",("F10_NOT_EXECUTED",1,1)),
    ("unreached-and-sibling",[U,SU,*COMPLETE],"FAIL",("F10_UNREACHED",1,1)),
    ("two-distinct-checks",[N,N.replace("request","response"),S,S.replace("request","response"),*COMPLETE],"FAIL",("F10_NOT_EXECUTED",2,1)),
    ("independent-first-cause",["[SVA][older] earlier",N,S,*COMPLETE],"FAIL",("older",1,1)),
    ("actual-positive-with-field-proof",[X,X2,*COMPLETE],"COMPLETE",None),
    ("positive-without-field-proof",[X,X2,P],"UNVERIFIED",None),
    ("disabled-whole-class",[D,*COMPLETE],"COMPLETE",None),
    ("distinct-port-enabled-disabled",[TAG+"KIND=RESET_CONTROL CHECK=out_a STATE=DISABLED",TAG+"KIND=RESET_CONTROL CHECK=out_b STATE=EXERCISED",*COMPLETE],"COMPLETE",None),
    ("duplicate-identical",[X,X,*COMPLETE],"INVALID",None),
    ("contradictory-receipts",[X,N,*COMPLETE],"INVALID",None),
    ("contradictory-old-sibling",[X,S,*COMPLETE],"INVALID",None),
    ("conflicting-sibling-state",[N,SU,*COMPLETE],"INVALID",None),
    ("disabled-and-exercised",[D,X,*COMPLETE],"INVALID",None),
    ("duplicate-disabled",[D,D,*COMPLETE],"INVALID",None),
    ("malformed-state",[N.replace("NOT_EXECUTED","MAYBE"),*COMPLETE],"INVALID",None),
    ("unknown-kind",[N.replace(K,"UNKNOWN_RULE"),*COMPLETE],"INVALID",None),
    ("unknown-check",[N.replace("CHECK=request","CHECK=not_a_side"),*COMPLETE],"INVALID",None),
    ("truncated-receipt",[TAG+f"KIND={K} STATE=NOT_EXECUTED",*COMPLETE],"INVALID",None),
    ("extra-field",[X+" MORE=1",*COMPLETE],"INVALID",None),
    ("duplicate-field",[X+" STATE=EXERCISED",*COMPLETE],"INVALID",None),
    ("bad-prefix",["noise "+N,*COMPLETE],"INVALID",None),
    ("bad-version",[N.replace("_V1]","_V2]"),*COMPLETE],"INVALID",None),
    ("trailing-space",[X+" ",*COMPLETE],"INVALID",None),
    ("late-receipt",[*COMPLETE,N],"INVALID",None),
]

# F08's raw gate used by scenario-run permits only INCOMPLETE + no sources
# + capture complete. A negative SVA RECEIPT with or without its old companion
# must not slip through that gate; actual event identity is checked separately.
ev=dict(schema="svut.event.v2",run_id="f08-test-run",task_id="tc_01",
        event_seq=1,domain=None,epoch=None,tick=None,sim_time_fs=None,sample_region=None,
        channel=None,input_seq=None,beat=None,event="SAMPLE",field=None,width=None,
        expected=None,actual=None,compare_mask=None,result="NONE")
offline=[
    "[SVUT_EVENTS_BEGIN_V2]",
    "[SVUT_F08_BEGIN_V1] {}",
    "[SVUT_EVENT_V2] "+json.dumps(ev),
    "[SVUT_F08_ROW_V1] {}",
    "[SVUT_F08_END_V1] COUNT=1",
    "[SVUT_OBLIGATION_V1] CH=default BEAT=0 FIELD=dout REQUIRED=1 CHECKED=0 MISSED=1 UNKNOWN=0 DIFF=0 UNREACHED=0 WAIVED=0 MASK=ff REASON=-",
    "[SVUT_OBLIGATIONS_END_V1] COUNT=1",
    "[SVUT_EVENTS_END_V2] COUNT=1",
    "[TB_TOP] OFFLINE_CAPTURE_COMPLETE"
]


def probe(root,name,rows):
    path=root/(name+".log")
    path.write_bytes(("\r\n".join(rows)+"\r\n").encode())
    result=subprocess.run([str(cli),"audit",str(path),"--json","--execution","SUCCESS","--qualification","FULL"],
                          text=True,capture_output=True,timeout=30)
    try: return json.loads(result.stdout)
    except ValueError: raise AssertionError((name,result.returncode,result.stdout,result.stderr))


def single(root,name,rows,expected,cause):
    j=probe(root,name,rows)
    assert j["verdict"]==expected and j["judgment"]["audit"]==expected,(name,j)
    assert not j["judgment"]["formal_pass"] and j["judgment"]["qualification"]!="FULL",(name,j)
    typed=[row for row in rows if row.startswith(TAG)]
    if expected=="COMPLETE" and typed:
        assert len(j["sva_receipts"])==len(typed),(name,j)
        assert all(row["state"] in ("EXERCISED","DISABLED") for row in j["sva_receipts"]),(name,j)
    elif not typed and name=="legacy":
        assert "sva_receipts" not in j,j
    if cause:
        n,count,line=cause
        assert j["judgment"]["first_cause"]["kind"]==n,(name,j)
        source=next(c for c in j["judgment"]["failure_sources"] if c["source"]=="SVA" and c["kind"]==n)
        assert (source["count"],source["line"])==(count,line),(name,source,j)
    return j

with tempfile.TemporaryDirectory(prefix="f10-receipt-audit-") as tmp:
    root=Path(tmp)
    for name,rows,expected,cause in CASES:
        single(root,name,rows,expected,cause)
    for label,baseline in [("minimal-offline",offline)]+([("actual-offline",args.offline_capture.read_text().splitlines())] if args.offline_capture else []):
        original=single(root,label,baseline,"INCOMPLETE",None)
        assert original["offline_pending"] and original["offline_capture_complete"] and original["event_evidence"]["complete"]
        assert not original["judgment"]["failure_sources"],original
        end=next(i for i,line in enumerate(baseline) if line.strip()=="[TB_TOP] OFFLINE_CAPTURE_COMPLETE")
        for failure in [N,U]:
            negative=baseline[:end]+[failure]+baseline[end:]
            rejected=single(root,label+failure.split("STATE=")[1],negative,"FAIL",None)
            assert any(c["source"]=="SVA" for c in rejected["judgment"]["failure_sources"]),rejected
            # A contradictory exported-success terminal independently cannot
            # override negative receipts or the offline restriction.
            negative[end+1]=P
            single(root,label+"-contradictory",negative,"INVALID",None)
    print(f"F10 typed receipt audit restrictions, dedup, malformed and F08 properRaw boundary: {len(CASES)+5*(1+bool(args.offline_capture))} PASS")
