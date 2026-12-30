"""Read-only cross-check of the lab artifacts. Uses only Python stdlib. Never invokes external tests."""
import sys, json, gzip, hashlib, statistics, io, zipfile
from xml.etree import ElementTree as ET
from pathlib import Path
from collections import Counter

def check(condition, name):
    if not condition: raise ValueError(name)

def obj(p): return json.loads(p.read_bytes())
def digest(b): return hashlib.sha256(b).hexdigest()
def sha(p): return digest(p.read_bytes())
def events(p): return [json.loads(l[16:]) for l in p.read_text().splitlines() if l.startswith('[SVUT_EVENT_V2] ')]
def actions(d):
    lines=list(map(json.loads,(d/'actions.jsonl').read_text().splitlines()))
    return lambda op: [e for e in lines if e['action']==op]

def timed(a,key,ref):
    f2=key=='F2'
    result={}
    for kind,op,cap in [('save','stable-save',10**9),('refresh','refresh',10**10)]:
        tag='sample' if f2 else 'index'
        rows=[x for x in a(op) if x[tag]>=0]
        check([x[tag] for x in rows]==list(range(11)), (key,op,'sample order'))
        vals=[r[('elapsed-ns' if kind=='save' else 'launch-refresh-ns') if f2 else 'ns'] for r in rows]
        ns=vals[1:]
        med=statistics.median(ns)
        slow=max(ns)
        check(min(ns)>0 and slow<=cap, (key,op,'deadline'))
        rec=next(x for x in a('timing') if x['kind']==kind)
        check(rec['median-ns']==int(med) and rec['max-ns']==slow, rec)
        report=ref['measurements']['save-sense-ns' if kind=='save' else 'launch-refresh-ns'] if f2 else ref[kind]
        fields=['raw','median','slowest'] if f2 else ['values_ns','median_ns','max_ns']
        check([report[x] for x in fields]==[ns,med,slow], (key,op,'derived report'))
        result[kind]=dict(warm=vals[0],ns=ns,median_ns=med,max_ns=slow)
    return result

def f2(d,ref):
    a=actions(d)
    rec={x['case']:x for x in a('record')}
    check(set(rec)=={'parent','replay','timeout','warm'}|{'run-'+str(i) for i in range(1,11)},'F2 cases')
    ids=set()
    table=obj(d/'parent/inputs.json')
    golden=[max(-4096,min(4095,int(r['a'])+int(r['b']))) for r in table['rows']]
    check(golden==[3,4095,-4096,-1]==[int(r['result']) for r in table['rows']] and table['latency']==2,'table')
    def signed(s): return (int(s,2)+4096)%8192-4096
    for name,r in rec.items():
        p=d/name
        doc=obj(p/'result.json')
        receipt=obj(p/'receipt.json')
        j=doc['judgment']
        par=name=='parent'
        fail=name in ('parent','replay')
        check(receipt==r['manifest'] and receipt['parent_id']==('' if par else rec['parent']['id']),name)
        check(receipt['result_sha256']==sha(p/'result.json') and receipt['table_sha256']==sha(p/'inputs.json') and obj(p/'inputs.json')==table,name)
        rid=doc['event_identity']['run_id']
        ids.add(rid)
        check(j['qualification']=='LIMITED' and not j['formal_pass'],name)
        if name=='timeout':
            check(j['execution']=='TIMEOUT' and not j['smoke_pass'], name)
            continue
        log=p/'simulation.log'
        check(doc['log_sha256']==sha(log) and 'SEED=1 RUN='+rid in log.read_text(),name)
        ev=[e for e in events(log) if e['event']=='COMPARE']
        check(all(e['field']=='result' and e['run_id']==rid for e in ev),name)
        check([e['tick'] for e in ev]==[2,3,4,5] and [signed(e['expected']) for e in ev]==golden,name)
        actual=[signed(e['actual']) for e in ev]
        check(actual==([3,-4096,4095,-1] if fail else golden),name)
        check(j['status']==('FAIL' if fail else 'SMOKE_PASS') and j['smoke_pass']==(not fail),name)
    check(len(ids)==14 and len({x['case'] for x in a('relation-rejected')})==6,'F2 count')
    check(a('selected')[0]['clicks']==1 and '事务 2 · 拍 3 · result' in a('selected')[0]['issue'],'F2 navigation')
    check(a('deadline')[0]['elapsed-ns']>=25*10**9 and a('cancelled') and a('parent-restored'),'F2 restoration')
    return dict(runs=len(ids),first=a('selected')[0]['issue'],second=a('transaction-3')[0]['issue'],
                relations=[x['case'] for x in a('relation-rejected')],timing=timed(a,'F2',ref))

def readvcd(data):
    # Decode the top-level variables in the two known Icarus fixtures at clock rises.
    ids={}; depth=0; current={}; ticks={}; prev=False
    for l in io.BytesIO(data):
        if l.startswith(b'$scope '): depth+=1
        if l.startswith(b'$upscope '): depth-=1
        if l.startswith(b'$var ') and depth==1:
            row=l.split()
            if row[4] in [b'clk',b'din',b'dout',b'expected',b'in_valid',b'rst_n']:
                ids[row[3]]=row[4].decode()
        if l[:1]==b'#':
            time=int(l[1:]); continue
        if l[:1]==b'b': value,code=l[1:].split()
        elif l[:1] in [b'0',b'1']: value,code=l[:1],l[1:].strip()
        else: continue
        if code not in ids: continue
        field=ids[code]
        current[field]=None if set(value)-{48,49} else int(value,2)
        if field=='clk':
            if current[field] and not prev and current.get('rst_n'): ticks[time]=current.copy()
            prev=current[field]
    return ticks

def f4(d,ref):
    a=actions(d)
    runs={str(h.parent.relative_to(d)):obj(h) for h in sorted(d.rglob('history.json'))}
    check(len(runs)==len({h['runId'] for h in runs.values()})==21,'F4 counts')
    bases={'A','B-none','B-large'}
    totals=Counter(); states=Counter(); first={}
    for name,h in runs.items():
        origin=name if name in bases else 'B-none' if '/none-' in name else 'B-large' if '/large-' in name else 'A'
        par=runs[origin]
        seed='00057' if origin=='B-none' else '00041'
        step=1 if origin=='A' else 3
        p=d/name
        j=h['judgment']
        pair,=h['pairs']
        mode='原样复现' if name.endswith('exact') else '热复测'
        check(h['parentRun']==('' if name in bases else par['runId']) and h['retryMode']==('' if name in bases else mode),name)
        check(h['seed']==pair['seed']==seed and h['testcase']==pair['testcase']=='tc_sanity' and h['transactions']=='50',name)
        check(pair['started'] and not j['formal_pass'] and not j['smoke_pass'] and j['qualification']=='LIMITED',name)
        states[pair['status']]+=1
        log=p/'raw.log'
        check([sha(log)]==list(h['logFingerprints'].values()),name)
        ev=events(log)
        totals['events']+=len(ev)
        check(all(e['run_id']==h['runId'] and e['task_id']=='tc_sanity_'+seed and e['event_seq']==i for i,e in enumerate(ev,1)),name)
        wave=list(p.glob('wave.vcd*'))
        if name in ('watchdog','cancel'):
            check(not wave and len(ev)==(0 if name=='watchdog' else 3),name)
            check((pair['status'],j['execution'])==(('TIMEOUT','TIMEOUT') if name=='watchdog' else ('STOPPED','CANCELLED')),name)
            continue
        fault=name in bases or name.endswith('exact')
        check(pair['status']==('FAIL' if fault else 'UNCHECKED') and j['audit']==('FAIL' if fault else 'COMPLETE'),name)
        comp=[e for e in ev if e['event']=='COMPARE']
        check(len(ev)==200 and len(comp)==50 and [e['tick'] for e in comp if e['result']=='DIFF']==([38] if fault else []),name)
        check(len(wave)==(0 if origin=='B-none' else 1),name)
        ticks={}
        if wave:
            data=wave[0].read_bytes()
            if wave[0].suffix=='.gz': data=gzip.decompress(data)
            check((len(data)>16*2**20)==(origin=='B-large') and digest(data)==next(iter(h['waveJumpSources'].values()))['wave']['sha256'],name)
            ticks=readvcd(data)
            check(len(ticks)==75,(name,len(ticks)))
            totals['vcd']+=1; totals['wave_ticks']+=len(ticks); totals['backed_events']+=len(ev)
        for e in ev:
            t=e['tick']
            tm=t*10000+5000
            good=t-1+step
            actual=good+int(fault and t==38)
            want={'din':t-1,'dout':actual} if t<=50 else {'din':0,'dout':0}
            check(int(e['sim_time_fs'])==tm*1000 and int(e['actual'],2)==want[e['field']], (name,t))
            if e['event']=='COMPARE':check(int(e['expected'],2)==good and e['input_seq']==t-1,(name,t))
            if ticks:
                row=ticks[tm]
                check(row[e['field']]==want[e['field']] and row['in_valid']==int(t<=50) and (t>50 or row['expected']==good),(name,t,row))
        if name in bases:
            route,=[x for x in a('summary-to-first') if x['event']['run_id']==h['runId']]
            check(route['navigation']==1 and route['event']==comp[37]==ev[113],name)
            first[name]=route['title']
    check(totals==dict(events=3803,vcd=16,wave_ticks=1200,backed_events=3200),totals)
    check(states==dict(UNCHECKED=13,FAIL=6,TIMEOUT=1,STOPPED=1),states)
    check(all(len(a(x))==1 for x in ['macro-rejected','macro-hot-rejected','interface-exact-rejected','interface-review','mixed-interface']),'F4 rejected')
    check({(x['mode'],x['level'],x['first'],x['last']) for x in a('micro-wave')}=={('small','waveform',6,70),('none','samples',6,70),('large','samples',6,70)},'F4 range')
    check(obj(d/'interface/mixed-impact.json')['reviewed_ir_mismatch'],'mixed')
    for f in ['impact']:
        c=next(c for c in obj(d/f'interface/{f}.json')['changes'] if c['name']=='dout')
        check(c['old']['width']==16 and c['new']['width']==17,f)
    replays=actions(d/'replays')('replayed')
    check({r['scenario'] for r in replays}=={'large-fixed','large-exact','none-fixed','none-exact'},'B replays')
    for r in replays:
        base='B-'+r['scenario'].split('-')[0]
        c=runs['replays/'+r['scenario']]
        check(r['parent']==c['parentRun'] and r['run']==c['runId'] and r['seed']==c['seed'],r)
        check(r['parent-log-sha']==sha(d/base/'raw.log') and r['parent-sha']==sha(d/base/'history.json'),r)
    check({r['negative'] for r in a('retained')}=={'watchdog','cancel'},'F4 retained')
    for r in a('retained'):
        for k,v in [('history','history.json'),('raw','raw.log'),('wave','wave.vcd')]:
            check(r[k]==sha(d/'A'/v),(k,v))
    return dict(runs=len(runs),states=states,totals=totals,first=first,timing=timed(a,'F4',ref))

def gp01(d,ref):
    a=actions(d)
    producer=d/'producer'
    log=producer/'simulation.log'
    phys,=a('physical-f4-failure')
    check(phys['log-sha256']==sha(log) and 'REQUIRED=50 CHECKED=50 MISSED=0 UNKNOWN=0 DIFF=1' in log.read_text(),'F5 source')
    ticks=readvcd((producer/'observed.vcd').read_bytes())
    check(len(ticks)==50,'F5 waveform count')
    for i in range(50):
        row=ticks[2*i+1]
        check((row['din'],row['dout'])==(i,i+1+int(i==37)),(i,row))
    grades=['diagnostic','reproduction','full']
    good=grades+['full-from-results']
    special=['missing-attachment','changed-byte','extra-command','missing-manifest']
    meta=['wrong-native-replay-directory','malformed-blockers','no-blockers','no-replay-qualification','no-replay','diagnostic-replay-claim','reproduction-replay-claim','self-contained-with-blockers','non-contained-full-replay-claim']
    matched=a('receiver-visible-fields-match-cli')
    check(len(matched)==ref['comparisons']==17 and {e['case'] for e in matched}==set(good+special+meta),'GP01 comparisons')
    summary={}
    for row in matched:
        n=row['case']
        gui=obj(d/(n+'-gui.json'))
        check(gui==obj(d/(n+'-cli.json')),n)
        inv=obj(d/(n+'-source-inventory.json'))
        check(len(inv)==row['directory-entries'] and row['unchanged-after-cli'],n)
        grade=n if n in grades else 'diagnostic' if n=='diagnostic-replay-claim' else 'reproduction' if n=='reproduction-replay-claim' else 'full'
        with zipfile.ZipFile(d/(grade+'.zip')) as z:
            expected_inventory={k:digest(z.read(k)) for k in z.namelist()}
            if n=='changed-byte':
                key='diagnostic/redacted-log.ndjson'
                original=z.read(key)
                changed=(d/'changed-byte.ndjson').read_bytes()
                check(len(original)==len(changed) and sum(a!=b for a,b in zip(original,changed))==1,n)
                expected_inventory[key]=digest(changed)
            elif n=='missing-attachment': del expected_inventory['project/tb/env/dut_rm.sv']
            elif n=='missing-manifest': del expected_inventory['manifest.json']
            elif n=='extra-command':
                lure=b"""#!/bin/sh
printf 'untrusted package executed\\n' >> "$GP01_RECEIVER_EXECUTION_MARKER"
"""
                expected_inventory['run-untrusted.sh']=digest(lure)
            elif n in meta:
                path=d/'metadata'/(n+'.json')
                expected_inventory['manifest.json']=sha(path)
                old=json.loads(z.read('manifest.json'))
                new=obj(path)
                old.pop('manifest_sha256')
                proof=new.pop('manifest_sha256')
                check(proof==digest(json.dumps(new,sort_keys=True,separators=(',',':'),ensure_ascii=False).encode()),n)
                delta={k for k in set(old)|set(new) if old.get(k)!=new.get(k)}
                check(len(delta)==1,(n,delta))
        check(expected_inventory=={k:v.split(':')[0] for k,v in inv.items() if not v.startswith('dir:')},(n,'inventory changed'))
        expected='VERIFIED' if n in good else 'INCOMPLETE' if n=='missing-attachment' else 'INVALID'
        replay='INPUTS_VERIFIED_TOOL_REQUIRED' if n.startswith('full') else 'BLOCKED'
        check(gui['integrity']==expected and gui['replay_qualification']==replay,(n,expected,replay))
        labels=row['labels']
        check(expected in labels['integrity'] and replay in labels['replay'],n)
        for key in ['missing','extra','invalid','blockers']:
            check(all(x in labels['dependencies'] for x in (gui.get(key) or [])),(n,key))
        if n!='missing-manifest':
            hist=gui['historical']
            check(hist['status']=='FAIL' and hist['run_id']==phys['run'] and hist['raw_log_sha256']==sha(log),n)
            check(hist['run_id'] in labels['identity'] and 'LIMITED' in labels['identity'] and 'FAIL' in labels['identity'],n)
        summary[n]=[expected,replay]
    check(obj(d/'full-gui.json')==obj(d/'full-from-results-gui.json'),'same result')
    check(a('result-tools-open-receiver')[0]['same-action'] and a('visible-file-menu-without-project')[0]['actual-verify-entry'],'GP01 menus')
    check(a('actual-directory-picker-cancel')[0]['existing-result-unchanged'] and a('actual-directory-picker-cancel')[0]['candidate-directory-unchanged'],'GP01 cancel')
    check(a('finished')[0]['source-project-and-history-unchanged'] and a('finished')[0]['no-recipient-tool-or-transfer-command'],'GP01 controls')
    check(a('changed-authority-environment-rejects-prior-approval')[0]['new-approval-required'],'GP01 auth')
    prev=0
    for entry,n in zip(a('visible-local-export'),grades,strict=True):
        f=d/(n+'.zip')
        check(entry['sha256']==sha(f) and entry['grade']==n,n)
        with zipfile.ZipFile(f) as z:
            inv=obj(d/(n+'-source-inventory.json'))
            contents={k:v.split(':')[0] for k,v in inv.items() if not v.startswith('dir:')}
            check(contents=={p:digest(z.read(p)) for p in z.namelist()},(n,'inventory'))
            check(z.read('manifest.json')==(d/(n+'-manifest.json')).read_bytes(),n)
        t=ref['timings'][n]
        check(prev<t['export_ns']==entry['since-result-ns']<=120*10**9,n)
        check(t['extract_ns']==next(x['elapsed-ns'] for x in a('extract') if x['grade']==n),n)
        check(0<t['receiver_ns']==next(x['picker-to-fields-ns'] for x in matched if x['case']==n)<=60*10**9,n)
        prev=t['export_ns']
    return dict(timing=ref['timings'],cases=summary,comparisons=len(summary),clock_rises=len(ticks),compact_xcb=(d/'compact-xcb/actions.jsonl').exists())

def gp02(d,ref):
    a=actions(d)
    expected={n:st for st,names in [('UNCHECKED','legacy missed sim_all_group changed literal'),('SMOKE_PASS','quick detached manual project'),('FAIL','failure tail'),('TIMEOUT','timeout'),('ERROR','truncated mismatch corrupt forged')] for n in names.split()}
    check(ref['expected']==expected and len(a('audit'))==ref['comparisons']==16 and len(a('compare-export'))==ref['exports']==32,'GP02 counts')
    check({x['menu'] for x in a('open-menu')}=={'fileMenu','zoneTaskMenu'},'GP02 menus')
    observed={}
    for n,st in expected.items():
        p=d/n
        e,=[x for x in a('audit') if x['sample']==n]
        for ext in ['.json','.xml']:
            out=p/('studio'+ext)
            meta,=[x for x in a('compare-export') if x['sample']==n and x['type']==ext]
            check(out.read_bytes()==(p/('cli'+ext)).read_bytes() and meta['sha256']==sha(out),n)
        j=obj(p/'studio.json')['judgment']
        check(j==e['judgment'] and j['status']==st and j['qualification']=='LIMITED' and not j['formal_pass'] and j['smoke_pass']==(st=='SMOKE_PASS'),n)
        props={x.get('name'):x.get('value') for x in ET.parse(p/'studio.xml').findall('properties/property')}
        for k in ['execution','audit','qualification','status','formal_pass','smoke_pass']:
            val=str(j[k]).lower() if type(j[k]) is bool else j[k]
            check(props[k]==val and val in e['status'],(n,k))
        check(sha(p/'input.log')==e['log_sha256'],n)
        side=next(iter(list(p.glob('manual.json'))+list(p.glob('*.provenance.json'))),None)
        check((sha(side) if side else digest(b''))==e['sidecar_sha256'],n)
        cause=(j['first_cause'] or {}).get('kind')
        if st=='ERROR': check(cause==dict(truncated='MARKER_TRUNCATED',mismatch='PROVENANCE_DIGEST_MISMATCH',corrupt='PROVENANCE_INVALID',forged='PROVENANCE_FORGED')[n],n)
        observed[n]=[st,j['execution'],j['audit'],j['smoke_pass'],cause,j['reason']]
    check((d/'quick/input.log').read_bytes().split(b'\n',1)[1]==(d/'truncated/input.log').read_bytes(),'first marker')
    on04=Path('/workspace/svut-audit/docs/delivery/v3/evidence/ON04/ON04-02/on04-f2-evidence')
    for n,case in [('quick','normal'),('failure','wraparound')]:
        for ext in ['','.provenance.json']:
            check(sha(d/n/('input.log'+ext))==sha(on04/case/('simulation.log'+ext)),n)
    c,=a('cancel-export')
    old=d/'collision-preserved.txt'
    check(c['cancelled-target-absent'] and sha(old)==c['file-preserved'] and old.read_text().strip()=='original file','cancel')
    s,=a('preserved')
    check(s['history-after']==s['history-before'] and s['project-before']==s['project-after'] and s['task']=='FAIL','GP02 preserved')
    return dict(cases=observed,comparisons=len(observed),exports=len(a('compare-export')),project_files=s['files'])

def main(root):
    xcb=root.with_name(root.name+'-xcb')
    subj=(root/'subject').read_text().strip()
    check(subj==(xcb/'subject').read_text().strip() and len(subj)==40,'subjects')
    want=(root/'requested.txt').read_text().splitlines()
    registered=[t['name'] for t in obj(root/'discovery.json')['tests']]
    check(len(registered)==len(set(registered)) and set(want)<=set(registered),'registration')
    check(len(registered)==obj(root/'counts.json')['registered'],'inventory count')
    runs=ET.parse(root/'results.xml').findall('testcase')
    check(Counter(want)==Counter(r.get('name') for r in runs) and len(want)==len(set(want)),'registered vs XML')
    check(all(len(r)==0 or not any(r.find(k) is not None for k in ['error','failure','skipped']) for r in runs) and all(r.get('status')=='run' for r in runs),'XML failures')
    check(int((root/'ctest.exit').read_text())==0 and obj(xcb/'exit.json')==dict.fromkeys(['on05_f4_ui','on05_table_ui','gp01_verify_ui','gp02_audit_ui'],0),'exit')
    check(set(want)=={n for n,v in obj(root/'counts.json')['execution'].items() if v=='PASS'},'passed set')
    report=dict(subject=subj,selected=len(want),totals=obj(root/'counts.json')['totals'],xcb_exits=obj(xcb/'exit.json'))
    for p,platform in [(root,'offscreen'),(xcb,'xcb')]:
        ref=obj(p/'verified.json')
        check(ref['F2']['environment']['platform']==platform,platform)
        report[platform]={}
        for k,func,pre in [('F2',f2,'on05-table'),('F4',f4,'on05-f4'),('GP01',gp01,'gp01'),('GP02',gp02,'gp02')]:
            report[platform][k]=func(p/(pre+'-evidence'),ref[k])
    print(json.dumps(report,ensure_ascii=False,indent=2))
if __name__=='__main__': main(Path(sys.argv[1]))
