#!/usr/bin/env python3
"""Partial metadata corruption, duplicate replay identity, missing evidence; no hostile signed-storage claim."""
import argparse,json,os,tempfile,subprocess,html.parser
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('cli',type=Path);p.add_argument('--out',type=Path);a=p.parse_args();exe=a.cli.resolve()
complete='[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100\n'
class Report(html.parser.HTMLParser):
 def __init__(self,text):super().__init__();self.rows=[];self.feed(text)
 def handle_starttag(self,t,aa):
  d=dict(aa)
  if t=='tr' and 'data-judgment' in d:self.rows.append(json.loads(d['data-judgment']))
cases=[]
with tempfile.TemporaryDirectory() as tmp:
 w=Path(tmp);fake=w/'fake-make';fake.write_text('#!/bin/sh\ncp case.log log/sim_caseA_9.log || exit 13\nexit "$QA_RC"\n');fake.chmod(0o755)
 proof=w/'log/judgment_caseA_9.json';summary=w/'log/regress_summary.log';raw=w/'log/sim_caseA_9.log';report=w/'log/report.html'
 def run(*cmd,env=None):return subprocess.run([exe,*cmd],cwd=w,capture_output=True,text=True,timeout=10,env=env)
 def fresh(rc=0):
  (w/'case.log').write_text(complete)
  run('uvs','regress',fake,'log','demo','1','caseA','9','0','0','100','NEVER',env={**os.environ,'QA_RC':str(rc)})
  return json.loads(proof.read_text())
 def check(name,expect):
  # An explicit report refusal (rc nonzero) is also fail-closed when no HTML
  # falsely advertising a green verdict remains.
  if report.exists():report.unlink()
  r=run('uvs','report','log')
  rows=Report(report.read_text()).rows if report.exists() else []
  ok=expect(rows) if rows else r.returncode!=0
  cases.append(dict(case=name,rc=r.returncode,rows=rows,passed=ok))
 d=fresh(7);d['execution']='SUCCESS';proof.write_text(json.dumps(d));check('metadata_execution_only_edit',lambda x:all(not j['formal_pass'] for j in x))
 d=fresh();summary.write_text('  DUT: demo | UVS 回归开始 (WAVE=0, COV=0, JOBS=1, TASKS=2)\n  caseA SEED=9 : PASS\n  caseA SEED=9 : PASS\n');check('duplicate_task_identity',lambda x:sum(j['formal_pass'] for j in x)<=1 and any(not j['formal_pass'] for j in x))
 d=fresh();proof.unlink();check('missing_process_proof',lambda x:all(not j['formal_pass'] for j in x))
 d=fresh();external=w/'same.log';external.write_text(raw.read_text());raw.unlink();raw.symlink_to(external);check('symlink_raw_log',lambda x:all(not j['formal_pass'] for j in x));raw.unlink()
 d=fresh();external=w/'same.json';external.write_text(proof.read_text());proof.unlink();proof.symlink_to(external);check('symlink_process_proof',lambda x:all(not j['formal_pass'] for j in x));proof.unlink()
 d=fresh();raw.write_text('[TB_TOP] SIMULATION FAIL\n');check('changed_raw_retains_original',lambda x:len(x)==1 and x[0]['audit']=='COMPLETE' and not x[0]['formal_pass'] and x[0]['staleness']['state']=='STALE')
 d=fresh(7);d['original_result']['formal_pass']=True;proof.write_text(json.dumps(d));check('self_contradictory_original',lambda x:all(not j['formal_pass'] for j in x))
 guard=w/'guard.txt';guard.write_text('guard')
 temp=proof.with_suffix('.json.tmp');temp.unlink(missing_ok=True);temp.symlink_to(guard)
 r=run('uvs','regress',fake,'log','demo','1','caseA','9','0','0','100','NEVER',env={**os.environ,'QA_RC':'0'})
 cases.append(dict(case='temporary_proof_no_symlink_overwrite',rc=r.returncode,passed=guard.read_text()=='guard' and not proof.is_symlink()))
payload=dict(passed=sum(c['passed'] for c in cases),total=len(cases),cases=cases)
if a.out:a.out.write_text(json.dumps(payload,indent=2,ensure_ascii=False)+'\n')
for c in cases:print(c['case'],c['passed'])
exit(int(payload['passed']!=payload['total']))
