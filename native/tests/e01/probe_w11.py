#!/usr/bin/env python3
"""Independent E01 probes. Runs real CLI, native regression driver and HTML; fixture
producer is a stub, never a real EDA signoff. Logs include CRLF. May run on either
baseline or candidate; baseline red is intentional. No product source edits."""
import argparse,json,os,re,subprocess,sys,tempfile
from pathlib import Path
from html.parser import HTMLParser
p=argparse.ArgumentParser()
p.add_argument('cli',type=Path); p.add_argument('--out',type=Path); p.add_argument('--keep',type=Path)
args=p.parse_args(); exe=args.cli.resolve()
F='[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0'
E='[SVUT_FIELDS_END_V1] COUNT=1'
P='  [TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100'
flow='[FLOW_ISSUE] KIND=GAP CYCLE=2 EPOCH=0 SEQ=1'; sva='[SVA][a_no_xz_result] bad'
tests=[
('control-without-site-authority',[F,E,P],{'COMPLETE'},0,True),
('bare',[P],{'UNVERIFIED'},0,True),('missing-trailer',[F,P],{'UNVERIFIED'},0,True),
('missed',[F.replace('CHECKED=1 MISSED=0','CHECKED=0 MISSED=1'),E,P],{'INCOMPLETE'},0,True),
('unknown',[F.replace('UNKNOWN=0','UNKNOWN=1'),E,P],{'FAIL'},0,True),
('flow',[flow,F,E,P],{'FAIL'},0,True),('late-sva',[F,E,P,sva],{'FAIL'},0,True),
('batch-unattributed',['[TEST_MGR] Running ALL 2 registered testcases',F,E,P,'[TEST_MGR] +TC=all Summary: TOTAL=2 | PASS=2 | FAIL=0'],{'INVALID','UNVERIFIED','INCOMPLETE','FAIL'},0,True),
('late-fail',[F,E,P,'[FAIL] tc_bad'],{'FAIL'},0,True),
('nonzero',[F,E,P],{'COMPLETE'},7,True),('bad-terminal',[F,E,P,P],{'INVALID'},0,True),
('truncated',[F,E],{'UNVERIFIED'},0,True),('empty',[],{'UNVERIFIED'},0,True),
('bypass',[F,E,P.replace('PASS','PASS (BYPASS_SCB UNCHECKED)')],{'UNVERIFIED'},0,True),
('multi-source',[flow,sva,F,E,P],{'FAIL'},0,True),
]
class Rows(HTMLParser):
    def __init__(self): super().__init__(); self.rows=[]; self.row=None; self.cell=None
    def handle_starttag(self,tag,attrs):
        if tag=='tr': self.row=[]; self.rows.append(self.row);self.cell=None
        elif tag in ('th','td') and self.row is not None: self.cell=[]; self.row.append(self.cell)
    def handle_endtag(self,tag):
        if tag=='tr':self.row=None; self.cell=None
        elif tag in ('td','th'): self.cell=None
    def handle_data(self,data):
        if self.cell is not None: self.cell.append(data)
def run(cwd,*cmd):
    return subprocess.run([str(exe),*map(str,cmd)],cwd=cwd,capture_output=True,text=True,timeout=15)
def checked_html(path):
    if not path.exists(): return None
    t=Rows();t.feed(path.read_text());return [[''.join(c).strip() for c in row] for row in t.rows]
def run_all(tmp):
    records=[]; failures=[]
    for name,lines,expected,rc,notpass in tests:
        wd=tmp/name;wd.mkdir(); log=wd/'case.log';log.write_bytes(('\r\n'.join(lines)+'\r\n').encode())
        fake=wd/'fake-make'
        fake.write_text('#!/bin/sh\ncaseid=; seed=; d=\nfor a do case "$a" in TC=*) caseid=${a#TC=};; SEED=*) seed=${a#SEED=};; LOG_DIR=*) d=${a#LOG_DIR=};; esac; done\ncp case.log "$d/sim_${caseid}_${seed}.log" || exit 13\nexit %d\n'%rc)
        fake.chmod(0o755)
        a=run(wd,'audit',log,'--json'); verdict=json.loads(a.stdout).get('verdict')
        tag = 'all' if name=='batch-unattributed' else 'caseA'
        r=run(wd,'uvs','regress',fake,'log','demo_alu','1',tag,'9','0','0','100','TEST_FAIL')
        summary=(wd/'log/regress_summary.log').read_text()
        m=re.search(r'\bSEED=9\s*:\s*(\w+)',summary);state=m.group(1) if m else None
        h=run(wd,'uvs','report','log'); rows=checked_html(wd/'log/report.html')
        row=next((row for row in rows or [] if row and row[0]==tag),None)
        record=dict(case=name,standalone_audit=verdict,audit_rc=a.returncode,regress_rc=r.returncode,
                    task=state,report_rc=h.returncode,report_row=row,errors=[])
        # HTML need not exactly match row layout; a positive regression word is unsafe
        # only if shown as unqualified task verdict, not if it describes execution alone.
        if verdict not in expected or a.returncode!=int(verdict!='COMPLETE'): record['errors'].append('standalone audit mismatch')
        if not row or h.returncode: record['errors'].append('no real HTML result')
        if notpass and (state=='PASS' or r.returncode==0): record['errors'].append('native regression accepted negative')
        if notpass and row and len(row)>2 and row[2].startswith('PASS'): record['errors'].append('HTML advertises PASS as task verdict')
        if record['errors']:failures.append(name)
        records.append(record)
    wd=tmp/'stale-summary';wd.mkdir();(wd/'regress_summary.log').write_text('  caseA SEED=9 : PASS\n')
    h=run(wd,'uvs','report','.');rows=checked_html(wd/'report.html')
    row=next((row for row in rows or [] if row and row[0]=='caseA'),None)
    error = ['HTML promoted stale summary with missing task log'] if row and len(row)>2 and row[2].startswith('PASS') else []
    if not row and h.returncode==0:error.append('silently removed missing-evidence task')
    if error:failures.append('stale-summary')
    records.append(dict(case='stale-summary',report_rc=h.returncode,report_row=row,errors=error))
    data={'negative_screen_only':True,'tool_mode':'fixture producer, native consumers','failed':failures,'cases':records}
    if args.out:args.out.write_text(json.dumps(data,ensure_ascii=False,indent=2)+'\n')
    for x in records: print(x['case'],x.get('standalone_audit'),x.get('task'),'; '.join(x['errors']) or 'OK')
    print(f'{len(records)-len(failures)}/{len(records)} case groups passed')
    return bool(failures)
if args.keep: args.keep.mkdir(parents=True,exist_ok=True);status=run_all(args.keep)
else:
    with tempfile.TemporaryDirectory() as folder:status=run_all(Path(folder))
sys.exit(status)
