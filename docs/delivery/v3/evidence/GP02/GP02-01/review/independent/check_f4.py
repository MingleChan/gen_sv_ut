"""Cross-check the actual task, DUT pin values, log identities, navigation and original/child relationships of all 21 F4 runs."""
import gzip
import hashlib
import io
import json
import re
import statistics
import sys
from pathlib import Path

root = Path(sys.argv[1]); enforce_started = '--require-started' in sys.argv


def read(path):
    return path.read_bytes() if path.exists() else gzip.decompress(Path(str(path) + '.gz').read_bytes())


def sha(raw):
    return hashlib.sha256(raw).hexdigest()


def obj(path):
    return json.loads(read(path))


def actions(path):
    return [json.loads(line) for line in read(path).splitlines()]


def verify_wave(raw, step, faulty):
    # Sample real DUT input, enable, clock and output on the fixture's 75 clock edges.
    # Keep only the five DUT nets; the oversized switching net is checked for real transitions separately.
    scope = []; net = {}; value = {}; time = None; seen = {}; switching = None; heavy = 0
    def sample():
        if time is not None and time >= 15000 and (time-15000) % 10000 == 0:
            index = 1+(time-15000)//10000
            if 1 <= index <= 75:
                seen[index] = {key: int(value[code],2) for key,code in net.items()}
    for line in io.BytesIO(raw):
        line = line.strip()
        if line.startswith(b'$scope '): scope.append(line.split()[2])
        elif line.startswith(b'$upscope'): scope.pop()
        elif line.startswith(b'$var '):
            _,_,width,code,name,*_ = line.split()
            if scope == [b'check',b'dut'] and name in (b'clk',b'in_valid',b'rst_n',b'din',b'dout',b'STEP'):
                net[name.decode()] = code
            if scope==[b'check'] and name == b'switching': switching = code
        elif line.startswith(b'#'):
            sample(); time = int(line[1:])
        elif line[:1] in (b'0',b'1',b'x',b'z') and line[1:] in net.values(): value[line[1:]]=line[:1]
        elif line.startswith(b'b'):
            bits,code=line[1:].split()
            if code in net.values(): value[code]=bits
            if code==switching and time is not None and len(bits)>16_000: heavy+=1
    sample()
    assert set(seen)==set(range(1,76))
    for i,x in seen.items():
        active=i<=50; din=i-1 if active else 0
        assert x==dict(clk=1,in_valid=int(active),rst_n=1,din=din,dout=(din+step+int(faulty and din==37)) if active else 0,STEP=step)
    return heavy


parents=('A','B-none','B-large')
originals={p:obj(root/p/'history.json') for p in parents}
assert originals['A']['projectKey'] != originals['B-none']['projectKey'] == originals['B-large']['projectKey']
names=[*parents,'exact','warm',*[f'run-{i}' for i in range(1,11)],'watchdog','cancel',*[f'replays/{m}-{v}' for m in ['none','large'] for v in ['exact','fixed']]]
trace=actions(root/'actions.jsonl'); extra=actions(root/'replays/actions.jsonl')
expected_launch={line.split()[5]:line.split() for path in [root/'A/trace.txt',root/'B-trace.txt',root/'replays/trace.txt'] for line in read(path).decode().splitlines() if line.startswith('sim ')}
assert len(expected_launch)==21
records={}; allids=set(); wave_count=0; tick_count=0; event_count=0; comparisons=0; started_missing=[]; faults=[]; large_bytes=[]
for name in names:
    folder=root/name; h=obj(folder/'history.json'); raw=read(folder/'raw.log'); lines=raw.decode().splitlines(); code=read(folder/'dut.sv'); rid=h['runId']
    parent_name = name if name in parents else ('B-'+name.split('/')[1].split('-')[0] if name.startswith('replays/') else 'A')
    p=originals[parent_name]; step=1 if parent_name=='A' else 3; seed='00057' if parent_name=='B-none' else '00041'; wave='none' if parent_name=='B-none' else 'large' if parent_name=='B-large' else ('small' if name not in ['watchdog','cancel'] else name)
    faulty=name in parents or name=='exact' or name.endswith('-exact'); abort=name in ('watchdog','cancel')
    assert (b'+ (din == 37)' in code)==faulty
    assert rid not in allids and h['seed']==p['seed']==seed and h['testcase']=='tc_sanity' and h['transactions']=='50'
    allids.add(rid); task='tc_sanity_'+seed; key='run-'+rid+'/sim_'+task+'.log'
    assert h['logFingerprints']=={key:sha(raw)} and h['projectKey']==p['projectKey'] and h['sourceRevision']==p['sourceRevision']
    assert expected_launch[rid] == ['sim',str(step),'tc_sanity',seed,'50',rid,wave]
    assert h['parentRun']==('' if name in parents else p['runId'])
    if name not in parents: assert h['retryMode']==('原样复现' if faulty else '热复测')
    info=h['trustIdentity']['origin']; original=p['trustIdentity']['origin']; assert info['project_id']==original['project_id'] and info['parameter_id']==original['parameter_id']
    assert {k for k in original['categories'] if info['categories'][k]!=original['categories'][k]}==(set() if faulty else {'rtl'})
    events=[json.loads(line.split(' ',1)[1]) for line in lines if line.startswith('[SVUT_EVENT_V2] ')]
    comps=[e for e in events if e['event']=='COMPARE']; expected_events=0 if name=='watchdog' else (3 if name=='cancel' else 200)
    assert len(events)==expected_events and len(comps)==(0 if name=='watchdog' else 1 if name=='cancel' else 50)
    event_count+=len(events);comparisons+=len(comps)
    assert list(range(1,len(events)+1))==[e['event_seq'] for e in events]
    assert all(e['run_id']==rid and e['task_id']==task and e['domain']=='clk' and e['epoch']==1 and e['width']==16 and e['sample_region']=='posedge' for e in events)
    expected_diffs=[]
    for item in events:
        tick=item['tick']; active=tick<=50; din=tick-1 if active else 0; golden=din+step if active else 0
        assert int(item['sim_time_fs'])==(tick*10+5)*1_000_000
        actual=int(item['actual'],2); assert actual==(din if item['field']=='din' else golden+int(faulty and din==37))
        if item['event']=='COMPARE':
            assert item['input_seq']==tick-1 and item['field']=='dout' and int(item['expected'],2)==golden and all(v=='1' for v in item['compare_mask'])
            assert (item['result']=='DIFF')==(actual!=golden)
            if actual!=golden: expected_diffs.append([tick,int(item['sim_time_fs']),golden,actual])
    assert expected_diffs==([[38,385_000_000,37+step,38+step]] if faulty else [])
    pair,=h['pairs']; j=h['judgment']; assert pair['judgment']==j and pair['testcase']==h['testcase'] and pair['seed']==seed
    assert j['qualification']=='LIMITED' and not j['smoke_pass'] and not j['formal_pass'] and h['passed']==0
    if not pair['started']: started_missing.append(name)
    if abort:
        wanted=('CANCELLED','INVALID') if name=='cancel' else ('TIMEOUT','FAIL')
        assert (j['execution'],j['audit'])==wanted and 'SIMULATION PASS' not in '\n'.join(lines)
        if name=='cancel': assert not any(s.startswith('[SVUT_EVENTS_END_V2]') for s in lines) and h['stopped']==1
        else: assert any('WATCHDOG TIMEOUT' in s for s in lines)
    else:
        assert ('[SVUT_EVENTS_END_V2] COUNT=200' in lines and f'[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=50 CHECKED=50 MISSED=0 UNKNOWN=0 DIFF={int(faulty)}' in lines)
        assert j['execution']=='SUCCESS' and j['audit']==('FAIL' if faulty else 'COMPLETE') and h['completed']==1
        assert f"[TB_TOP] SIMULATION {'FAIL' if faulty else 'PASS'}" in lines
    path=folder/'wave.vcd'; has_wave=path.exists() or Path(str(path)+'.gz').exists(); full=h.get('fullVcdFingerprints',{}); sources=h.get('waveJumpSources',{})
    assert has_wave==(not abort and wave!='none')
    if has_wave:
        wave_raw=read(path); source=sources[key]; assert source['event_sha256']==sha(raw) and source['run']==rid and source['task']==task and source['wave']['sha256']==sha(wave_raw)
        if wave=='large':
            assert len(wave_raw)>16*1024**2 and int(source['wave']['bytes'])==len(wave_raw) and not full
            large_bytes.append(len(wave_raw))
        else: assert list(full.values())==[sha(wave_raw)]
        heavy=verify_wave(wave_raw,step,faulty); assert (heavy>=1400)==(wave=='large')
        wave_count+=1; tick_count+=75
    else: assert not full and not sources
    if name in parents:
        report,=[r for r in trace if r['action']=='summary-to-first' and r['event']['run_id']==rid]
        choice=[r['event'] for r in trace if r['action']=='select-original-field' and r['event']['run_id']==rid]
        navigate,=[r for r in trace if r['action']=='micro-wave' and r['run']==rid]
        assert report['navigation']==1 and report['event']==events[113] and choice==[events[111],events[113]]
        assert (navigate['first'],navigate['last'])==(6,70) and navigate['level']==('waveform' if wave=='small' else 'samples')
        if wave=='large': assert '外部' in navigate['reason'] and '16 MiB' in navigate['reason']
        if wave=='none': assert '缺失' in navigate['reason']
        if '--summary-wave' in sys.argv:
            note,=[r for r in trace if r['action']=='summary-wave' and r['run']==rid]
            assert note['mode']==wave and '原日志已核对' in note['status']
            if not has_wave: assert '波形未采集' in note['status']
            else:
                label='微波形' if wave=='small' else '跳转外部查看器'
                assert '波形未采集' not in note['status'] and all(token in note['status'] for token in ['VCD',label,'核验'])
    if name.startswith('replays/'):
        matching,=[r for r in extra if r['action']=='replayed' and r['scenario']==folder.name]
        assert (matching['run'],matching['parent'],matching['seed'])==(rid,p['runId'],seed)
        assert matching['parent-sha']==sha(read(root/parent_name/'history.json')) and matching['parent-log-sha']==sha(read(root/parent_name/'raw.log'))
        assert matching['parent-wave-sha']==('' if wave=='none' else sha(read(root/parent_name/'wave.vcd')))
    if expected_diffs: faults.append([name,*expected_diffs[0]])
    records[name]={'run':rid,'parent':h['parentRun'],'seed':seed,'checks':len(comps),'wave':has_wave,'bytes':len(raw),'failure':expected_diffs,'started':pair['started'],'execution':j['execution'],'audit':j['audit']}

assert len(allids)==21 and (len(faults),event_count,comparisons,wave_count,tick_count)==(6,3803,951,16,1200)
if '--no-override' in sys.argv:
    assert b'[TB_TOP] Runtime override' not in read(root/'cancel/raw.log')
for event in [r for r in trace if r['action']=='retained']:
    assert event['history']==sha(read(root/'A/history.json')) and event['wave']==sha(read(root/'A/wave.vcd')) and event['raw']==sha(read(root/'A/raw.log'))
    assert '原始失败保留' in event['after'] and ('CANCELLED' if event['negative']=='cancel' else 'TIMEOUT') in event['after'] and 'FAIL' in event['before']
timing={}
for action,key in [('stable-save','save'),('refresh','refresh')]:
    values=[r['ns'] for r in trace if r['action']==action and r['index']>0]; report,=[r for r in trace if r['action']=='timing' and r['kind']==key]
    assert len(values)==10 and report['median-ns']==int(statistics.median(values)) and report['max-ns']==max(values) and max(values)<=(10**9 if key=='save' else 10**10)
    timing[key]={'median-ns':report['median-ns'],'max-ns':report['max-ns']}
mixed={}
if '--mixed-interface' in sys.argv:
    checked=obj(root/'A/project.json')
    alternate=obj(root/'interface/alternate.json')
    state=obj(root/'interface/alternate-state.json')
    changed=read(root/'interface/changed.sv')
    impact=obj(root/'interface/impact.json')
    combined=obj(root/'interface/mixed-impact.json')
    row,=[r for r in trace if r['action']=='mixed-interface']
    port=lambda doc:next(p for p in doc['ports'] if p['name']=='dout')
    assert port(checked)['width']['bits']==16 and port(alternate)['width']['bits']==17
    assert state['ports']['dout']=='output logic [16:0]' and row['state']==sha(read(root/'interface/alternate-state.json'))
    assert b'output logic [16:0] dout' in changed and sha(changed)==next(p for p in alternate['sources'] if p['kind']=='rtl')['sha256']
    assert row['parent']==records['A']['run'] and '禁止热复测' in row['status'] and '冻结声明' in row['status']
    assert impact['interface_changed'] and impact['changes']
    assert combined['interface_changed'] and combined['reviewed_ir_mismatch'] and not combined['changes']
    assert read(root/'mixed-interface.png').startswith(b'\x89PNG')
    mixed={'reviewed-width':16,'new-width':17,'older-impact-differences':len(combined['changes']),
           'recorded-ui-rejection':True,'run-count':len(allids)}
print(json.dumps({'records':records,'events':event_count,'comparisons':comparisons,'sampled_dut_ticks':tick_count,'wave_count':wave_count,'large_wave_bytes':large_bytes,'timing':timing,'executed_but_started_false':started_missing,'mixed-interface':mixed},indent=2))
if enforce_started and started_missing: sys.exit('recorded hardware transactions in an unstarted task: '+','.join(started_missing))
