"""D06 and D07. Use the production audit and triage path on real files."""
from pathlib import Path
import json
import subprocess
import sys
import tempfile

SVUT = Path(sys.argv[1]).resolve()
context = dict(model="rm_2", rules="rule_1", parameters="W=16")
good = """[SVUT_FIELD_V1] CH=ADD FIELD=carry_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0
[SVUT_FIELDS_END_V1] COUNT=1
[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100
"""
bad = """[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=17 CYCLE=42 FIELD=carry_o EXP=1 ACT=0
[TB_TOP] SIMULATION FAIL  |  DUT: demo_alu  |  TIME: 100
"""

def row(seed, log="bad", **other):
    return {"case":"tc_add","seed":seed,"log":log,**other}

def run(tasks, previous=None, *, ctx=context, rc=1, reject=False):
    def save(name, items, configuration):
        Path(name).write_text(json.dumps(dict(schema="svut.triage.v1",context=configuration,tasks=items)))
    save("current.json",tasks,ctx)
    cmd=[SVUT,"triage","current.json"]
    if previous is not None:
        save("old.json",previous,context)
        cmd.extend(["--baseline","old.json"])
    p=subprocess.run(cmd,text=True,capture_output=True,timeout=30)
    if reject:
        assert p.returncode and not p.stdout,p
        return
    assert p.returncode==rc,(p.stderr,p.returncode,p.stdout[:400])
    return json.loads(p.stdout)

def check():
    Path("good").write_text(good)
    Path("bad").write_text(bad)
    Path("legacy").write_text("[TB_TOP] SIMULATION PASS\n")
    Path("bad data").write_text(bad.replace("carry_o","result_o"))
    Path("xor").write_text(bad.replace("ADD","XOR"))
    Path("unclassified").write_text("[TB_TOP] SIMULATION FAIL\n")
    tasks = [row(n) for n in range(2005)]
    tasks.extend([row(2005,"bad data"),row(2006,"xor"),row(2007,timing="late_1"),
                  row(2008,"unclassified"),row(2009,"unclassified"),row(2010,"good")])
    out=run(tasks)
    assert out["tasks"]==2011 and len(out["groups"])==6
    assert sorted(len(g["members"]) for g in out["groups"])==[1,1,1,1,1,2005]
    assert sorted(t["seed"] for g in out["groups"] for t in g["members"])==list(range(2010))
    assert out["changes"]==[] and out["baseline"]=="none"
    print("D06: 2011 pairs, 6 failure groups, all 2010 retry keys preserved")
    old=[row(1),row(2),row(3),row(4,"good"),row(5),row(6,"legacy"),row(7)]
    now=[row(1),row(2,"bad data"),row(3,"good"),row(4),row(6,"good"),row(7,"legacy"),row(8)]
    diff=run(now,old)
    assert {item["seed"]:item["state"] for item in diff["changes"]}=={
        1:"persistent",2:"changed_failure",3:"resolved",4:"new_failure",5:"not_run",
        6:"now_verified",7:"unverified",8:"new_failure"}
    assert run([row(1,"good")],[row(1)],rc=0)["changes"][0]["state"]=="resolved"
    assert run([row(3,"good")],old)["groups"]==[] # Missing tasks force nonzero.
    for k in context:
        mismatch=run([row(1,"good")],old,ctx={**context,k:"different"})
        assert mismatch["changes"]==[] and mismatch["baseline"]=="incompatible"
    for badrows in ([],[row(1),row(1)],[row(-1)],[row(1<<32)],[row(2,"not-found")],
                    [row(1,"../bad")],[row(1,str(Path("good").resolve()))]):
        run(badrows,reject=True)
    if sys.platform!="win32":
        Path("link").symlink_to("good")
        run([row(1,"link")],reject=True)
    print("D07: comparable, changed, missing, unverified, incompatible and rejected inputs passed")

if __name__=="__main__":
    import os
    with tempfile.TemporaryDirectory() as folder:
        old=os.getcwd()
        try:
            os.chdir(folder)
            check()
        finally:
            os.chdir(old)
