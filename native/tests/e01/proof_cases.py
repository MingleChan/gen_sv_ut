#!/usr/bin/env python3
"""Partial metadata corruption, duplicate replay identity, missing evidence; no hostile signed-storage claim."""
import argparse,json,os,tempfile,subprocess,html.parser
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('cli',type=Path);p.add_argument('--out',type=Path);a=p.parse_args();exe=a.cli.resolve()
complete='[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100\n'
class Report(html.parser.HTMLParser):
 def __init__(self,text):super().__init__();self.rows=[];self.claims=[];self.feed(text)
 def handle_starttag(self,t,aa):
  d=dict(aa)
  if t=='tr' and 'data-judgment' in d:
   self.rows.append(json.loads(d['data-judgment']))
   self.claims.append(json.loads(d['data-original-judgment']))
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
 d=fresh(7);d['execution']='SUCCESS';proof.write_text(json.dumps(d));check('metadata_execution_only_edit',lambda x:all(not j['formal_pass'] and j['audit']=='INVALID' for j in x))
 d=fresh();summary.write_text('  DUT: demo | UVS 回归开始 (WAVE=0, COV=0, JOBS=1, TASKS=2)\n  caseA SEED=9 : PASS\n  caseA SEED=9 : PASS\n');check('duplicate_task_identity',lambda x:len(x)==2 and all(not j['formal_pass'] and j['audit']=='INVALID' for j in x))
 d=fresh();proof.unlink();check('missing_process_proof',lambda x:all(not j['formal_pass'] for j in x))
 d=fresh();external=w/'same.log';external.write_text(raw.read_text());raw.unlink();raw.symlink_to(external);check('symlink_raw_log',lambda x:all(not j['formal_pass'] for j in x));raw.unlink()
 d=fresh();external=w/'same.json';external.write_text(proof.read_text());proof.unlink();proof.symlink_to(external);check('symlink_process_proof',lambda x:all(not j['formal_pass'] for j in x));proof.unlink()
 d=fresh();raw.write_text('[TB_TOP] SIMULATION FAIL\n');check('changed_raw_retains_original',lambda x:len(x)==1 and x[0]['audit']=='COMPLETE' and not x[0]['formal_pass'] and x[0]['staleness']['state']=='STALE')
 d=fresh(7);d['original_result']['formal_pass']=True;proof.write_text(json.dumps(d));check('self_contradictory_original',lambda x:all(not j['formal_pass'] and j['audit']=='INVALID' for j in x))
 # Coherent *old* writable FULL/SMOKE claims, not a forged new test
 # authority: match the exact raw bytes and historical internal classifier,
 # but current results must downgrade and preserve original JSON separately.
 for name,qual,smoke_claim in [('coherent_legacy_full','FULL',False),('coherent_legacy_smoke','LIMITED',True)]:
  d=fresh()
  for key in ('qualification_request','qualification_basis'):
   d.pop(key,None);d['original_result'].pop(key,None)
  old=d['original_result'];old.update(qualification=qual,formal_pass=not smoke_claim,smoke_pass=smoke_claim,
       status='SMOKE_PASS' if smoke_claim else 'PASS')
  d.update(qualification=qual,smoke=smoke_claim)
  captured=json.dumps(d)+'\n';proof.write_text(captured)
  summary.write_text('  DUT: demo | UVS 回归开始 (WAVE=0, COV=0, JOBS=1, TASKS=1)\n  caseA SEED=9 : '+old['status']+'\n')
  original_raw=raw.read_bytes();run('uvs','report','log');parsed=Report(report.read_text())
  current=parsed.rows[0];claim=parsed.claims[0]
  ok=(len(parsed.rows)==1 and claim==old and current['audit']=='COMPLETE' and current['qualification']=='LIMITED'
      and current['status']=='UNCHECKED' and not current['formal_pass'] and not current['smoke_pass']
      and current['staleness']['state']=='CURRENT' and raw.read_bytes()==original_raw and proof.read_text()==captured)
  cases.append(dict(case=name,rows=parsed.rows,original_claim=claim,passed=ok))
  # A conflicting replacement cannot upgrade either; the original remains
  # a historical assertion, not a new judgment on the replacement bytes.
  raw.write_text('[TB_TOP] SIMULATION FAIL\n');run('uvs','report','log');parsed=Report(report.read_text())
  stale=parsed.rows[0]
  cases.append(dict(case=name+'_stale',rows=parsed.rows,original_claim=parsed.claims[0],passed=(
    parsed.claims[0]==old and stale['audit']=='COMPLETE' and not stale['formal_pass'] and not stale['smoke_pass']
    and stale['staleness']['state']=='STALE' and proof.read_text()==captured)))
 # Actual canonical native regression binds a shared parent manifest even
 # when this controlled local transport yields only lightweight evidence.
 # Its original smoke claim must not become current in a report/history
 # reader after the captured ordinary (nonaux) parent disappears or changes.
 project=w/'bound-project';rtl=Path(__file__).resolve().parents[3]/'examples/increment.sv'
 created=run('project-ir','create',rtl,project)
 assert created.returncode==0,created
 sim=project/'sim';tool=sim/'uvs';tool.write_text('#!/bin/sh\nexit 0\n');tool.chmod(0o755)
 light=w/'bound-light.log'
 light.write_text('[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1\n'
                  '[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0 UNREACHED=0 WAIVED=0 MASK=1 REASON=-\n'
                  '[SVUT_OBLIGATIONS_END_V1] COUNT=1\n[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1\n'
                  '[TB_TOP] SIMULATION PASS\n')
 transport=sim/'make-bound'
 transport.write_text('#!/bin/sh\nset -eu\nfor a do case "$a" in TC=*) tc=${a#TC=};; SEED=*) seed=${a#SEED=};; LOG_DIR=*) dir=${a#LOG_DIR=};; esac; done\n'+
                      'cp "$QA_LOG" "$dir/sim_${tc}_${seed}.log"\n')
 transport.chmod(0o755)
 run_id='a0110001-1111-4111-8111-111111111111';location='log/run-'+run_id
 e={k:v for k,v in os.environ.items() if not k.startswith('SVUT_') and k not in ('MAKEFLAGS','MFLAGS','GNUMAKEFLAGS','MAKEOVERRIDES','MAKEFILES')}
 e.update(SVUT_EVENT_RUN=run_id,SVUT_RUN_EVENTS=run_id,MODE='normal',PATH=str(sim)+os.pathsep+e['PATH'],QA_LOG=str(light))
 result=subprocess.run([exe,'uvs','regress',transport,location,'increment','1','caseA','9','0','0','17','NEVER','--policy','allow-smoke'],
                       cwd=sim,env=e,text=True,capture_output=True,timeout=30)
 assert result.returncode==0,result
 folder=sim/location;parent=folder/'triage_run.json';original_parent=parent.read_bytes()
 side=folder/'judgment_caseA_9.json';saved_side=side.read_bytes();recorded=json.loads(saved_side)['original_result']
 assert recorded['smoke_pass'] and not recorded['formal_pass'] and json.loads(saved_side)['run_manifest_sha256']
 before_raw=(folder/'sim_caseA_9.log').read_bytes()
 def bound_report(name,expect):
  response=subprocess.run([exe,'uvs','report',location],cwd=sim,env=e,text=True,capture_output=True,timeout=30)
  assert response.returncode==0,response
  parsed=Report((folder/'report.html').read_text())
  current=parsed.rows[0]
  ok=len(parsed.rows)==1 and parsed.claims[0]==recorded and not current['formal_pass'] and expect(current)
  assert side.read_bytes()==saved_side and (folder/'sim_caseA_9.log').read_bytes()==before_raw
  cases.append(dict(case=name,rows=parsed.rows,original_claim=parsed.claims[0],passed=ok))
 bound_report('bound_parent_current_smoke',lambda j:j['smoke_pass'] and j['status']=='SMOKE_PASS')
 parent.unlink()
 bound_report('bound_parent_absent_current_revoked',lambda j:not j['smoke_pass'] and j['audit']=='COMPLETE' and j['status']=='UNCHECKED' and j['staleness']['state']=='STALE')
 altered=original_parent.replace(b'"transactions":"17"',b'"transactions":"18"')
 assert altered!=original_parent and len(altered)==len(original_parent)
 parent.write_bytes(altered)
 bound_report('bound_parent_other_context_rejected',lambda j:not j['smoke_pass'] and j['audit']=='INVALID')
 parent.write_bytes(original_parent)
 bound_report('bound_parent_restored_current_smoke',lambda j:j['smoke_pass'] and j['status']=='SMOKE_PASS')
 # The actual HTML exporter processes at least 16 rows in its worker
 # pool. Count the shared production parent's actual kernel file opens on
 # Linux, not a product-maintained counter, and require two independent
 # reads total, even for this 64-task scoped regression.
 many_run='a0110064-1111-4111-8111-111111111111';many_loc='log/run-'+many_run
 e.update(SVUT_EVENT_RUN=many_run,SVUT_RUN_EVENTS=many_run)
 seeds=[str(i) for i in range(1,65)]
 many=subprocess.run([exe,'uvs','regress',transport,many_loc,'increment','4','caseA',' '.join(seeds),'0','0','17','NEVER','--policy','allow-smoke'],
                     cwd=sim,env=e,text=True,capture_output=True,timeout=30)
 assert many.returncode==0,many
 many_folder=sim/many_loc;many_parent=many_folder/'triage_run.json'
 assert len(json.loads(many_parent.read_text())['pairs'])==64
 counter=None;opens=closes=None
 import sys
 if sys.platform.startswith('linux'):
  import ctypes,struct
  libc=ctypes.CDLL(None,use_errno=True);libc.inotify_init1.argtypes=[ctypes.c_int]
  libc.inotify_add_watch.argtypes=[ctypes.c_int,ctypes.c_char_p,ctypes.c_uint32]
  counter=libc.inotify_init1(os.O_NONBLOCK|os.O_CLOEXEC)
  assert counter>=0 and libc.inotify_add_watch(counter,os.fsencode(many_parent),0x20|0x10)>=0
 try:
  response=subprocess.run([exe,'uvs','report',many_loc],cwd=sim,env=e,text=True,capture_output=True,timeout=30)
  assert response.returncode==0,response
  if counter is not None:
   opens=closes=0
   while True:
    try:notice=os.read(counter,32768)
    except BlockingIOError:break
    at=0
    while at<len(notice):
     _,mask,_,length=struct.unpack_from('iIII',notice,at);at+=16+length
     assert not mask&0x4000,'inotify overflow'
     opens+=bool(mask&0x20);closes+=bool(mask&0x10)
 finally:
  if counter is not None:os.close(counter)
 parsed=Report((many_folder/'report.html').read_text())
 assert len(parsed.rows)==64
 ok=(all(j['smoke_pass'] and not j['formal_pass'] for j in parsed.rows) and
     parsed.rows==parsed.claims and (counter is None or (opens==closes==2)))
 cases.append(dict(case='bound_parallel_report_two_parent_reads',rows=len(parsed.rows),opens=opens,closes=closes,passed=ok))
 guard=w/'guard.txt';guard.write_text('guard')
 temp=proof.with_suffix('.json.tmp');temp.unlink(missing_ok=True);temp.symlink_to(guard)
 r=run('uvs','regress',fake,'log','demo','1','caseA','9','0','0','100','NEVER',env={**os.environ,'QA_RC':'0'})
 cases.append(dict(case='temporary_proof_no_symlink_overwrite',rc=r.returncode,passed=guard.read_text()=='guard' and not proof.is_symlink()))
payload=dict(passed=sum(c['passed'] for c in cases),total=len(cases),cases=cases)
if a.out:a.out.write_text(json.dumps(payload,indent=2,ensure_ascii=False)+'\n')
for c in cases:print(c['case'],c['passed'])
exit(int(payload['passed']!=payload['total']))
