"""Replay detached audit on exact source bytes and compare live CLI, archived GUI and XML."""
from pathlib import Path
import hashlib, json, subprocess, sys, tempfile, xml.etree.ElementTree as ET

base=Path(sys.argv[1]); cli=Path(sys.argv[2]); work=Path(sys.argv[3])
frozen=Path('docs/delivery/v3/evidence/ON04/ON04-02/on04-f2-evidence')
def b(p):return p.read_bytes()
def digest(x):return hashlib.sha256(x).hexdigest()
def obj(p):return json.loads(b(p))
truth={
    'legacy':('COMPLETE','UNCHECKED'), 'quick':('COMPLETE','SMOKE_PASS'),
    'detached':('COMPLETE','SMOKE_PASS'),'manual':('COMPLETE','SMOKE_PASS'),
    'failure':('FAIL','FAIL'),'missed':('INCOMPLETE','UNCHECKED'),'timeout':('FAIL','TIMEOUT'),
    'truncated':('INVALID','ERROR'),'mismatch':('INVALID','ERROR'),'corrupt':('INVALID','ERROR'),
    'forged':('INVALID','ERROR'),'sim_all_group':('UNVERIFIED','UNCHECKED'),'changed':('COMPLETE','UNCHECKED'),
    'tail':('FAIL','FAIL'),'literal':('COMPLETE','UNCHECKED'),'project':('COMPLETE','SMOKE_PASS'),
}
normal=b(frozen/'normal/simulation.log.provenance.json')
fault=b(frozen/'wraparound/simulation.log.provenance.json')
modified=json.loads(normal);modified['qualification']='FULL'
forged=(json.dumps(modified,sort_keys=True,ensure_ascii=False,indent=4)+'\n').encode()
sides={'quick':normal,'manual':normal,'project':normal,'failure':fault,'mismatch':fault,'corrupt':b'{invalid','forged':forged}
trace=[json.loads(row) for row in (base/'actions.jsonl').read_text().splitlines()]
assert {r['sample'] for r in trace if r['action']=='audit'}==set(truth)
assert {r['menu'] for r in trace if r['action']=='open-menu' and r['visible-audit']}=={'fileMenu','zoneTaskMenu'}
assert len([r for r in trace if r['action']=='compare-export'])==32
facts={}
for case,(wanted_audit,wanted_status) in truth.items():
    ev=next(x for x in trace if x['action']=='audit' and x['sample']==case)
    raw=b(base/case/'input.log')
    side=sides.get(case,b'')
    if '--archived-inputs' in sys.argv:
        case_dir=base/case
        files=[p for p in [case_dir/'manual.json',case_dir/'input.log.provenance.json'] if p.exists()]
        assert len(files)==int(bool(side)) and (not side or side==b(files[0]))
        side=b(files[0]) if files else b''
    assert digest(raw)==ev['log_sha256'] and digest(side)==ev['sidecar_sha256']
    if case in ['quick','manual','detached','forged','corrupt','mismatch','project']: assert raw==b(frozen/'normal/simulation.log')
    if case=='failure':
        assert raw==b(frozen/'wraparound/simulation.log') and b'TXN=2 CYCLE=3 FIELD=result EXP=0fff ACT=1000' in raw
    if case=='truncated': assert raw==b(frozen/'normal/simulation.log').split(b'\n',1)[1]
    if case=='tail': assert len(raw)>65536 and b'DIFF=1' not in raw[:65536] and b'DIFF=1' in raw[65536:]
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        root=Path(tmp); p=root/(case+' 中文 日志.log');p.write_bytes(raw)
        args=[str(cli),'audit',str(p)]
        if side:
            prov=root/(p.name+('.手选.json' if case in ['mismatch','manual'] else '.provenance.json'))
            prov.write_bytes(side)
            if case in ['mismatch','manual']:args+=['--provenance',str(prov)]
        for option,ext in [('--json','json'),('--junit','xml')]:
            result=subprocess.run([*args,option],capture_output=True)
            assert result.returncode==int(wanted_audit!='COMPLETE') and result.stdout==b(base/case/('cli.'+ext))==b(base/case/('studio.'+ext)),case
            exported=next(x for x in trace if x['action']=='compare-export' and x['sample']==case and x['type']=='.'+ext)
            assert exported['sha256']==digest(result.stdout)
        assert b(p)==raw and (not side or b(prov)==side)
    report=obj(base/case/'studio.json'); m=report['judgment']
    assert m==ev['judgment'] and m['audit']==wanted_audit and m['status']==wanted_status
    assert m['qualification']=='LIMITED' and m['formal_pass'] is False and m['smoke_pass']==(wanted_status=='SMOKE_PASS')
    assert all(token in ev['status'] for token in [m['execution'],m['audit'],m['qualification'],'formal_pass=false'])
    xml=ET.parse(base/case/'studio.xml')
    props={p.get('name'):p.get('value') for p in xml.findall('properties/property')}
    for key in ['execution','audit','qualification','status','formal_pass','smoke_pass']:
        assert props[key]==(str(m[key]).lower() if isinstance(m[key],bool) else m[key]),(case,key)
    assert xml.getroot().get('failures')==str(int(wanted_audit!='COMPLETE'))
    if case in ['truncated','mismatch','forged','corrupt']:
        kind={'truncated':'MARKER_TRUNCATED','mismatch':'PROVENANCE_DIGEST_MISMATCH','forged':'PROVENANCE_FORGED','corrupt':'PROVENANCE_INVALID'}[case]
        assert any(j['kind']==kind for j in m['failure_sources'])
    facts[case]={'execution':m['execution'],'audit':m['audit'],'status':m['status'],'source_sha256':ev['log_sha256'],'sidecar_sha256':ev['sidecar_sha256']}
preserved=next(r for r in trace if r['action']=='preserved')
assert preserved['history-before']==preserved['history-after'] and preserved['project-before']==preserved['project-after'] and preserved['task']=='FAIL'
collision=next(r for r in trace if r['action']=='cancel-export')
assert collision['cancelled-target-absent'] and collision['file-preserved']==digest(b'original file\n')
if '--archived-inputs' in sys.argv:
    assert b(base/'changed/after-selection.log')==b'[TIMEOUT] changed after reading\n'
    assert b(base/'collision-preserved.txt')==b'original file\n'
if (base/'test.exit').exists():
    assert (base/'test.exit').read_text().strip()=='0'
elif (base.parent/'results.xml').exists():
    suite=ET.parse(base.parent/'results.xml'); tests=suite.findall('.//testcase[@name="gp02_audit_ui"]')
    assert len(tests)==1 and tests[0].get('status')=='run' and not list(tests[0].iter('failure'))
else:
    assert '--raw-gui' in sys.argv and any(r['action']=='preserved' for r in trace)
print(json.dumps({'test_exit':0,'log_inputs':len(facts),'byte_identical_live_cli_exports':2*len(facts),'records':facts,'preservation':preserved},ensure_ascii=False,indent=2))
