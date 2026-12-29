#!/usr/bin/env python3
"""Exercise process evidence/current applicability against actual regression artifacts + HTML."""
import argparse,html.parser,os,json,tempfile,subprocess
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('cli',type=Path);p.add_argument('--out',type=Path);a=p.parse_args();exe=a.cli.resolve()
F='[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0'
base=[F,'[SVUT_FIELDS_END_V1] COUNT=1','[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100']
light=['[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1','[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=result_o REQUIRED=12 CHECKED=12 MISSED=0 UNKNOWN=0 DIFF=0 UNREACHED=0 WAIVED=0 MASK=1fff REASON=-','[SVUT_OBLIGATIONS_END_V1] COUNT=1','[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1','[TB_TOP] SIMULATION PASS']
class Report(html.parser.HTMLParser):
 def __init__(self,text):super().__init__();self.j=[];self.feed(text)
 def handle_starttag(self,t,aa):
  d=dict(aa)
  if t=='tr' and 'data-judgment' in d:self.j.append(json.loads(d['data-judgment']))
cases=[('unapproved_full_request',0,'FULL',0,'',base,'COMPLETE',False,False),('limited',0,'LIMITED',0,'',base,'COMPLETE',False,False),('markerless_manual_smoke_denied',0,'LIMITED',1,'',base,'COMPLETE',False,False),('controlled_light_receipt',0,'LIMITED',1,'',light,'COMPLETE',False,True),('controlled_light_inherited_strict',0,'LIMITED',1,'',light,'COMPLETE',False,True),('unsupported_smoke',0,'UNSUPPORTED',1,'',base,'COMPLETE',False,False),('stale',0,'FULL',0,'RTL revision changed',base,'COMPLETE',False,False),('stale_smoke',0,'LIMITED',1,'stale',base,'COMPLETE',False,False),('stale_controlled_light',0,'LIMITED',1,'stale',light,'COMPLETE',False,False),('tool_return_failed',3,'FULL',0,'',base,'COMPLETE',False,False),('obs_and_flow_sva',0,'FULL',0,'',['[SVUT_ISSUE_V1] KIND=EXTRA CH=- TXN=- CYCLE=8 FIELD=valid_o EXP=0 ACT=1','[FLOW_ISSUE] KIND=GAP CYCLE=2 EPOCH=0 SEQ=1',*base,'[SVA][a_no_xz_result] bad'],'FAIL',False,False),('quoted_sva',0,'FULL',0,'',['[INFO] checks enabled: [SVA] assertions armed',*base],'COMPLETE',False,False),('quoted_flow',0,'FULL',0,'',['[INFO] example failure tag: [FLOW_ISSUE]',*base],'COMPLETE',False,False)]
def run(argv,w,e=None):return subprocess.run([exe,*argv],cwd=w,env=e,text=True,capture_output=True,timeout=10)
records=[]
with tempfile.TemporaryDirectory() as temp:
 w=Path(temp);logs=w/'log';logs.mkdir()
 fake=w/'mock-make';fake.write_text('#!/bin/sh\ncp case.log log/sim_caseA_9.log || exit 13\nexit "$QA_RC"\n');fake.chmod(0o755)
 for name,rc,q,sm,st,lines,expected,formal,smokep in cases:
  err=[]; (w/'case.log').write_text('\n'.join(lines)+'\n')
  env={**{k:v for k,v in os.environ.items() if k!='SVUT_REGRESS_POLICY'},'QA_RC':str(rc),'SVUT_QUALIFICATION':q,'SVUT_SMOKE':str(sm),'SVUT_STALE_REASON':st}
  # Aggregate policy is distinct from the actual per-task backend receipts.
  # Preserve the inherited-light negative and explicit single-run allowance.
  allow=bool(sm and name!='controlled_light_inherited_strict')
  regress=['uvs','regress',fake,'log','demo','1','caseA','9','0','0','100','QA_NEVER_MATCH']
  if allow:regress+=['--policy','allow-smoke']
  status=run(regress,w,env).returncode
  args=['audit','case.log','--json','--execution','FAILED' if rc else 'SUCCESS','--qualification',q]
  if st:args+=['--stale',st]
  cli=json.loads(run(args,w).stdout)['judgment']
  # Detached manual smoke is still a supported classification request, but
  # cannot create a measured light result when the actual receipt is absent.
  if sm:
   manual=json.loads(run([*args,'--smoke'],w).stdout)['judgment']
   if manual['audit']!=expected or manual['formal_pass']!=formal or manual['smoke_pass']!=smokep:err.append('manual smoke gating mismatch')
   if lines==base and ('SMOKE requires' not in manual.get('qualification_basis','') or manual['status']=='SMOKE_PASS'):err.append('manual smoke acquired evidence')
  policy=json.loads((logs/'regress_policy.json').read_text())
  if policy['policy']!=('allow-smoke' if allow else 'strict') or policy['accepted']!=(status==0):err.append('aggregate receipt mismatch')
  hr=run(['uvs','report','log'],w);htmlj=Report((logs/'report.html').read_text()).j[0]
  orig=json.loads((logs/'judgment_caseA_9.json').read_text())['original_result']
  if cli!=htmlj or orig!=cli:err.append('entry mismatch')
  if cli['audit']!=expected or cli['formal_pass']!=formal or cli['smoke_pass']!=smokep:err.append('gating mismatch')
  if q=='FULL' and (cli['qualification']=='FULL' or cli.get('qualification_request')!='FULL' or not cli.get('qualification_basis')):err.append('request treated as authority')
  if status!=int(not(formal or (allow and smokep))):err.append('aggregate gating mismatch')
  if name=='obs_and_flow_sva':
   if [s['source'] for s in cli['failure_sources']][:3]!=['OBS','FLOW','SVA'] or cli['first_cause']['source']!='OBS':err.append('source ordering')
  # Substitute an opposite verdict into a historical log; original decision is immutable, and
  # report must still say STALE with reasons and cannot apply it to current signoff.
  raw=logs/'sim_caseA_9.log';raw.write_text('\n'.join(base if expected=='FAIL' else ['[TB_TOP] SIMULATION FAIL'])+'\n')
  run(['uvs','report','log'],w)
  stale=Report((logs/'report.html').read_text()).j[0]
  if stale['audit']!=orig['audit'] or stale['execution']!=orig['execution'] or stale['first_cause']!=orig['first_cause'] or stale['formal_pass'] or stale['smoke_pass'] or stale['staleness']['state']!='STALE' or not stale['staleness']['reasons']:err.append('historical mutation not isolated')
  records.append({'case':name,'native_regress_rc':status,'audit':cli['audit'],'errors':err})
payload={'count':len(records),'failures':sum(bool(x['errors']) for x in records),'records':records}
if a.out:a.out.write_text(json.dumps(payload,indent=2)+'\n')
print(json.dumps(payload));exit(int(bool(payload['failures'])))
