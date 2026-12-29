#!/usr/bin/env python3
"""Black-box parity for public CLI, CI/native regression and generated HTML.
Optionally drive externally linked actual Studio RunLedger probe, not a common judge wrapper.
Fixture expected old audit verdicts are frozen at 1c9f668 (117)."""
import argparse, json, os,re,subprocess,tempfile,hashlib
from html.parser import HTMLParser
from pathlib import Path
from extra_fixtures import EXTRA
p=argparse.ArgumentParser();p.add_argument('exe',type=Path);p.add_argument('--studio-probe',type=Path);p.add_argument('--out',type=Path);args=p.parse_args()
exe=args.exe.resolve()
class Html(HTMLParser):
    def __init__(self):super().__init__();self.data=[]
    def handle_starttag(self,t,aa):
        d=dict(aa)
        if t=='tr' and 'data-judgment' in d:self.data.append(json.loads(d['data-judgment']))
legacy=json.loads(Path(__file__).with_name('legacy-audit-fixtures.json').read_text())
legacy.extend(EXTRA)
records=[]
def run(argv,wd,env=None):
    return subprocess.run(argv,cwd=wd,env=env,text=True,capture_output=True,timeout=12)
with tempfile.TemporaryDirectory() as temp:
    wd=Path(temp);logs=wd/'log';logs.mkdir()
    fake=wd/'fake-make';fake.write_text('#!/bin/sh\ncp case.log log/sim_caseA_9.log || exit 13\nexit "$QA_RC"\n');fake.chmod(0o755)
    for i,(expected,lines) in enumerate(legacy):
        raw=('\r\n'.join(lines)+'\r\n').encode();(wd/'case.log').write_bytes(raw)
        errs=[];env={**os.environ,'QA_RC':'0'}
        qa=run([exe,'audit','case.log','--json','--execution','SUCCESS','--qualification','FULL'],wd)
        rg=run([exe,'uvs','regress',fake,'log','demo_alu','1','caseA','9','0','0','100','QA_NEVER_MATCH'],wd,env)
        hr=run([exe,'uvs','report','log'],wd);report=Html();report.feed((logs/'report.html').read_text())
        audit=json.loads(qa.stdout);j=audit['judgment'];h=report.data[0] if len(report.data)==1 else {}
        # Raw stdin expected. C0 protected reference verdict independent of the new shared result.
        if j.get('audit')!=expected or audit['verdict']!=expected:errs.append('legacy audit '+str((j.get('audit'),expected)))
        if qa.returncode!=int(expected!='COMPLETE'):errs.append('legacy CLI rc')
        if hr.returncode or h!=j:errs.append('HTML vs CLI: '+str([k for k in set(h)|set(j) if h.get(k)!=j.get(k)]))
        if rg.returncode!=int(not j['formal_pass']):errs.append('CI aggregation rc')
        if j.get('formal_pass') or j.get('qualification')=='FULL' or j.get('status')=='PASS':errs.append('detached/writable fixture acquired formal authority')
        side=logs/'judgment_caseA_9.json'
        if not side.exists():errs.append('missing actual CI artifact')
        else:
            proof=json.loads(side.read_text())
            if proof.get('original_result')!=j:errs.append('CI captured outcome vs CLI')
        if args.studio_probe:
            proc=run([args.studio_probe.resolve(),str(wd/'case.log'),'0'],wd)
            if proc.returncode or json.loads(proc.stdout)!=j:errs.append('real Studio adapter vs CLI')
        records.append(dict(i=i,raw_sha256=hashlib.sha256(raw).hexdigest(),expected=expected,cli=j['audit'],ci_rc=rg.returncode,errors=errs))
payload={'scope':'real native CLI/CI/HTML'+('/Studio adapter' if args.studio_probe else '; Studio not exercised'),'cases':len(records),'errors':sum(bool(x['errors']) for x in records),'records':records}
if args.out:args.out.write_text(json.dumps(payload,indent=2,ensure_ascii=False)+'\n')
print(payload['scope'],payload['cases'],'cases;',payload['errors'],'failures')
for x in [r for r in records if r['errors']][:6]:print(x)
raise SystemExit(int(payload['errors']>0))
