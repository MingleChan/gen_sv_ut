"""Independently replay fixed vectors from stored inputs and stimulus and sampled DUT values from VCD."""
from pathlib import Path
import hashlib, json, re, statistics, sys

source = Path(sys.argv[1])
def read(p): return p.read_bytes()
def h(p): return hashlib.sha256(read(p)).hexdigest()
def j(p): return json.loads(read(p))
def signed(value):
    val = int(value, 2)
    return val-8192 if val >= 4096 else val
def wave(p):
    signals, values, samples = {}, {}, {}
    scope, frame = [], None
    for row in p.read_text().splitlines():
        fields = row.split()
        if fields[:1] == ['$scope']: scope.append(fields[2])
        elif fields[:1] == ['$upscope']: scope.pop()
        elif fields[:1] == ['$var']: signals['.'.join(scope + [fields[4]])] = fields[3]
        elif row.startswith('#'):
            if frame is not None: samples[frame] = values.copy()
            frame = int(row[1:]) * 1000
        elif row.startswith('b'):
            value,code = row[1:].split()
            values[code] = value
        elif re.match(r'^[01xz]\S+$',row):
            values[row[1:]] = row[0]
    samples[frame] = values.copy()
    return signals, samples

trace=[json.loads(row) for row in (source/'actions.jsonl').read_text().splitlines()]
events={row['case']:row for row in trace if row['action']=='record'}
assert len(events)==14
info={}
ids=set()
for case,row in events.items():
    d=source/case
    r=j(d/'result.json')
    m=j(d/'receipt.json')
    assert m==row['manifest'] and row['id'].endswith(h(d/'receipt.json'))
    assert all(h(d/name)==m[key] for key,name in [('result_sha256','result.json'),('ir_sha256','project.json'),('table_sha256','inputs.json')])
    assert all(h(d/name)==digest for name,digest in r['exported_evidence'].items())
    assert r['log'].encode()==read(d/'simulation.log')
    assert r['log_sha256']==h(d/'simulation.log')==r['provenance']['log_sha256']
    assert j(d/'simulation.log.provenance.json')==r['provenance']
    assert r['event_identity']['run_id'] not in ids
    ids.add(r['event_identity']['run_id'])
    assert r['event_identity']['task_id']=='table_1' and r['table']['seed']=='1'
    if case!='parent':
        assert m['parent_id']==events['parent']['id']
        assert m['project_key']==events['parent']['manifest']['project_key'] and m['table_sha256']==events['parent']['manifest']['table_sha256']
        assert m['retest']['base_ir_sha256']==events['parent']['manifest']['ir_sha256']
        assert m['retest']['mode']==('exact' if case=='replay' else 'current')
        assert m['retest']['seed']=='1'
        if (d/'child.stdout.json').exists(): assert read(d/'child.stdout.json')==read(d/'result.json')
    assert r['judgment']['qualification']=='LIMITED' and not r['judgment']['formal_pass']
    if case=='timeout':
        assert r['judgment']['execution']=='TIMEOUT' and not r['judgment']['smoke_pass']
        info[case]={'status':'TIMEOUT'}; continue
    assert r['table']['seed_observed']
    log=r['log'].splitlines()
    bound=[x for x in log if x.startswith('[SVUT_TABLE_V1]')]
    assert bound==['[SVUT_TABLE_V1] SEED=1 RUN='+r['event_identity']['run_id']]
    es=[json.loads(x.split(' ',1)[1]) for x in log if x.startswith('[SVUT_EVENT_V2]')]
    assert len(es)==12 and all(x['run_id']==r['event_identity']['run_id'] and x['task_id']=='table_1' for x in es)
    assert [x['event_seq'] for x in es]==list(range(1,13))
    comps=[x for x in es if x['event']=='COMPARE']
    vectors=j(d/'inputs.json')['rows']
    assert [int(x['result']) for x in vectors]==[max(-4096,min(4095,int(x['a'])+int(x['b']))) for x in vectors]
    assert [x['input_seq'] for x in comps]==[1,2,3,4]
    s, v=wave(d/'quick.vcd')
    times=sorted(v)
    def at(name,t):return v[max(k for k in times if k<=t)][s['svut_quick_top.'+name]]
    diffs=[]
    for e in comps:
        t=int(e['sim_time_fs'])
        actual=signed(at('dut.result',t))
        assert at('q_out_valid',t)=='1' and signed(e['actual'])==actual
        row0=vectors[e['input_seq']-1]
        assert signed(e['expected'])==int(row0['result'])
        # Harness drives at falling edge+1 ns.  Inspect the active clock's data just before its rising edge.
        input_time=t-20_000_000-1_001_000
        assert signed(at('q_a',input_time))==int(row0['a']) and signed(at('q_b',input_time))==int(row0['b'])
        if actual!=int(row0['result']): diffs.append([e['input_seq'],e['tick'],t,int(row0['result']),actual])
    if case in ('parent','replay'):
        assert diffs==[[2,3,56000000,4095,-4096],[3,4,66000000,-4096,4095]]
        assert r['judgment']['audit']=='FAIL' and not r['judgment']['smoke_pass']
    else:
        assert not diffs and r['judgment']['audit']=='COMPLETE' and r['judgment']['smoke_pass']
        changes=m['retest']['changes'];assert len(changes)==1
        assert changes[0]['to']==h(d/'sat_add13.sv') and changes[0]['from']==h(source/'sat_add13.original.sv')
    info[case]={'audit':r['judgment']['audit'],'diffs':diffs}
samples=[x for x in trace if x['action']=='refresh' and x['sample']>0]
assert len(samples)==10 and all(x['refreshed'] and x['starts']==1 for x in samples)
timings={}
for name,key,limit in [('save','save-sense-ns',10**9),('refresh','launch-refresh-ns',10**10)]:
    vs=[x[key] for x in samples]; stats={'max-ns':max(vs),'median-ns':int(statistics.median(vs))}
    assert max(vs)<=limit and all(next(r for r in trace if r['action']=='timing' and r['kind']==name)[k]==value for k,value in stats.items())
    timings[name]=stats
assert next(x for x in trace if x['action']=='selected')['clicks']==1
assert all(any(r['action']=='refused' and r['case']==name and r['review']==review for r in trace) for name,review in [('macro',True),('interface',True),('input',False)])
assert next(x for x in trace if x['action']=='cancelled')['count']==2
lineage,=[r for r in trace if r['action']=='lineage']
assert lineage['parent']==events['parent']['id'] and lineage['child']==events['run-10']['id']
assert lineage['parent'] in lineage['visible'] and h(source/'sat_add13.original.sv')[:10] in lineage['visible']
assert h(source/'run-10/sat_add13.sv')[:10] in lineage['visible']
first_and_return=[r for r in trace if r['action']=='open-failure']
assert len(first_and_return)==2 and all(r['visible'] and r['id']==lineage['parent'] for r in first_and_return)
deadline,=[r for r in trace if r['action']=='deadline']
assert deadline['elapsed-ns']>=25_000_000_000 and 'TIMEOUT' in deadline['visible-child']
editor={}
if '--editor' in sys.argv:
    editor,=[r for r in trace if r['action']=='editor-repair']
    original=source/'sat_add13.original.sv';fixed=source/'warm/sat_add13.sv'
    assert editor['before']==h(original) and editor['after']==h(fixed)
    line=editor['line']-1
    assert original.read_text().splitlines()[line].count('ON04_SATURATE_(sum)')==1
    assert 'sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum' in fixed.read_text().splitlines()[line]
    assert editor['save']=='Ctrl+S' and '已保存' in editor['status']
    assert all((source/f'editor-{step}.png').read_bytes().startswith(b'\x89PNG') for step in ['before','pending','saved'])
    stable=next(x for x in trace if x['action']=='stable-save' and x['name']=='warm')
    assert stable['digest']==h(fixed)
    first=next(x for x in trace if x['action']=='refresh' and x['name']=='warm')
    assert first['save-sense-ns']==stable['elapsed-ns'] and 0<stable['elapsed-ns']<=10**9
relations={}
if '--relations' in sys.argv:
    def one(action):
        row,=[item for item in trace if item['action']==action]
        return row
    def width(port):
        return next(p['width']['bits'] for p in port['ports'] if p['name']=='result')
    original=j(source/'parent/project.json')
    edited=j(source/'changed-project.json')
    legacy_state=j(source/'changed-state.json')
    observed=one('mixed-generation')
    assert width(original)==observed['recorded']==13 and width(edited)==observed['new']==14
    assert legacy_state['ports']['result']=='output logic signed [13:0]'
    assert re.search(r'output\s+logic\s+signed\s+\[13:0\]\s+result',(source/'changed-interface.sv').read_text())
    assert h(source/'changed-interface.sv')==next(p['sha256'] for p in edited['sources'] if p['kind']=='rtl')
    assert h(source/'changed-state.json')==observed['state'] and observed['records']==2
    assert observed['held']==events['parent']['id'] and '变更审阅' in observed['reason']
    lost=one('parent-changed'); restored=one('parent-restored')
    assert lost['parent']==restored['parent']==lineage['parent'] and lost['child']==restored['child']==lineage['child']
    prior=read(source/'parent/simulation.log')
    assert hashlib.sha256(prior).hexdigest()==lost['original']==restored['restored']
    assert hashlib.sha256(prior+b'\nchanged test fixture\n').hexdigest()==lost['changed']
    assert '未核验' in lost['reason']
    expected={'different-project':'复测父失败缺失或无法核对','not-failed':'复测父失败缺失或无法核对',
              'changed-exact':'复测类型或实现差异与父失败不符','same-run':'复测重复使用父链的实测运行身份',
              'wrong-difference':'复测类型或实现差异与父失败不符','wrong-base':'复测父子表格或原始工程身份不一致'}
    rejected=[x for x in trace if x['action']=='relation-rejected']
    assert len(rejected)==len(expected)==len({x['id'] for x in rejected})
    assert expected=={x['case']:x['reason'].split(' · ')[-1] for x in rejected}
    legacy=one('archive-only')
    assert legacy['depth']==2 and legacy['legacy'] and not legacy['legacy-link']
    for name in ['mixed-generation','changed-parent','restored-parent']:
        assert (source/(name+'.png')).read_bytes().startswith(b'\x89PNG')
    if '--retained-original' in sys.argv:
        raw=read(source/'run-10/result.json')
        assert j(source/'child-with-changed-parent.json')==json.loads(raw)
        assert lost['child-original']==hashlib.sha256(raw).hexdigest()
        assert '待核对' in lost['counts'] and 'SMOKE_PASS' not in lost['counts']
        both=one('child-also-changed')
        assert both['id']==lineage['child'] and '未核验' in both['reason']
        assert both['changed']==hashlib.sha256(raw+b' ').hexdigest()
        for name in ['changed-parent-original','both-changed']:
            assert (source/(name+'.png')).read_bytes().startswith(b'\x89PNG')
    relations={'generation-widths':[width(original),width(edited)],'rejected-relations':list(expected),
               'frozen-log-sha256':lost['original'],'changed-log-sha256':lost['changed'],'restored-log-sha256':restored['restored'],
               'controlled-archive-depth':legacy['depth'],'legacy-link':legacy['legacy-link']}
print(json.dumps({'editor':editor,'records':len(info),'separate_physical_run_ids':len(ids),'returned_to_original_parent':lineage['parent'],'timeout-ns':deadline['elapsed-ns'],'outcomes':info,'timings':timings,'relations':relations},ensure_ascii=False,indent=2))
