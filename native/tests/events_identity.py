"""E03 identity transport through generated Makefile and native task scheduler.
The executable below records argv, not physical DUT evidence. Actual event
production is separately tested by events_producer.py.
"""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile

svut=Path(sys.argv[1]).resolve()
root=Path(__file__).resolve().parents[2]
def run(args, cwd, env, ok=True):
    result=subprocess.run(args,cwd=cwd,env=env,text=True,stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT,timeout=40)
    assert (result.returncode==0)==ok,(args,result.returncode,result.stdout[-2000:])
    return result.stdout

with tempfile.TemporaryDirectory(prefix="e03-identity-") as directory:
    tmp=Path(directory)
    env={**os.environ,"SVUT":str(svut)}
    for key in ("SVUT_EVENT_RUN","SVUT_RUN_EVENTS","E03_RUN_ID","SVUT_WAVE_DIR","SVUT_REGRESS_POLICY","SVUT_SMOKE","SVUT_STALE_REASON","SVUT_QUALIFICATION"):
        env.pop(key,None)
    project=tmp/"project"
    run([svut,"-f",root/"examples/demo_alu.sv","-o",project],tmp,env)
    sim=project/"sim"
    exe=sim/"uvsim"
    exe.write_text("#!"+sys.executable+"\n"+'''import json,sys,os
from pathlib import Path
args=sys.argv[1:]
ids=[x.split("=",1)[1] for x in args if x.startswith("+SVUT_EVENT_RUN=")]
tasks=[x.split("=",1)[1] for x in args if x.startswith("+SVUT_EVENT_TASK=")]
assert len(ids)==len(tasks)==1, args
path=Path(args[args.index("-logfile")+1])
if os.environ.get("MOCK_E03_WRONG")=="run": ids[0]="wrong-run"
if os.environ.get("MOCK_E03_WRONG")=="task": tasks[0]=tasks[0].rsplit("_",1)[0]+"_999"
event=dict(schema="svut.event.v2",run_id=ids[0],task_id=tasks[0],
    event_seq=1,domain=None,epoch=None,tick=None,sim_time_fs=None,sample_region=None,
    channel=None,input_seq=None,beat=None,event="SAMPLE",field=None,width=None,
    expected=None,actual=None,compare_mask=None,result="NONE")
path.write_text("[SVUT_EVENTS_BEGIN_V2]\\n[SVUT_EVENT_V2] "+json.dumps(event)+
    "\\n[SVUT_EVENTS_END_V2] COUNT=1\\n"
    "[SVUT_FIELD_V1] CH=default FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\\n"
    "[SVUT_FIELDS_END_V1] COUNT=1\\n[TB_TOP] SIMULATION PASS\\n")
''',encoding="utf8")
    exe.chmod(0o755)
    def pair(logfile):
        data=logfile.read_text().splitlines()
        row=json.loads(data[1].split(" ",1)[1])
        parsed=json.loads(run([svut,"audit",logfile,"--json"],sim,env))
        assert parsed["event_evidence"]["complete"],parsed
        return row["run_id"],row["task_id"]
    first="11111111-1111-4111-8111-111111111111"
    replay="22222222-2222-4222-8222-222222222222"
    for runid, location in ((first,"log/original"),(replay,"log/replay")):
        run(["make","sim","TC=tc_a","SEED=0007",f"LOG_DIR={location}"],sim,
            {**env,"SVUT_EVENT_RUN":runid})
        assert pair(sim/location/"sim_tc_a_0007.log")== (runid,"tc_a_0007")
    assert pair(sim/"log/original/sim_tc_a_0007.log")== (first,"tc_a_0007")
    print("single/replay preserve task spelling, new run UUID, untouched original")
    args=[svut,"uvs","regress","make","log/reg","demo_alu","2",
          "tc_a tc_b","0007 7","0","0","20","NEVER"]
    standalone_runs=set()
    for flags in ({},{},{"SVUT_RUN_EVENTS":first,"SVUT_EVENT_RUN":first}):
        # Real worker and raw event identities, but this argv-recording
        # mock is not a site-authorized simulator. Strict return nonzero;
        # every comparator audit still has complete exact evidence.
        run(args,sim,{**env,**flags},ok=False)
        logs=sorted((sim/"log/reg").glob("sim_*.log"))
        pairs=[pair(log) for log in logs]
        assert len(pairs)==4,pairs
        proofs=list((sim/"log/reg").glob("judgment_*.json"))
        assert len(proofs)==4,proofs
        for proof in proofs:
            j=json.loads(proof.read_text())["original_result"]
            assert j["audit"]=="COMPLETE" and j["qualification"]=="LIMITED" and j["status"]=="UNCHECKED" and not j["formal_pass"] and not j["smoke_pass"],j
        assert (sim/"log/reg/regress_summary.log").read_text().count(": UNCHECKED")==4
        ids={r for r,t in pairs}
        assert len(ids)==1 and {t for r,t in pairs}=={"tc_a_0007","tc_a_7","tc_b_0007","tc_b_7"},pairs
        actual=next(iter(ids))
        if flags:
            assert actual==first,actual
        else:
            assert actual.startswith("run-") and actual not in standalone_runs,actual
            standalone_runs.add(actual)
        print("regression run",actual,"all four task identities",sorted(t for r,t in pairs))
    run(args,sim,{**env,"SVUT_EVENT_RUN":"bad identity"},ok=False)
    run(args,sim,{**env,"SVUT_RUN_EVENTS":first,"SVUT_EVENT_RUN":replay},ok=False)
    print("invalid/mismatching launch identities rejected")
    for wrong in ("run","task"):
        run(args,sim,{**env,"SVUT_EVENT_RUN":first,"MOCK_E03_WRONG":wrong},ok=False)
        proofs=list((sim/"log/reg").glob("judgment_*.json"))
        assert len(proofs)==4,proofs
        for proof in proofs:
            result=json.loads(proof.read_text())["original_result"]
            assert result["audit"]=="INVALID" and not result["formal_pass"],result
        assert (sim/"log/reg/regress_summary.log").read_text().count(": ERROR")==4
        print("complete foreign "+wrong+" evidence rejected for all four tasks")
