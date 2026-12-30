"""Cross-check each issued archive, original failure, independent CLI reread, and current GUI capture."""
from pathlib import Path, PurePosixPath
import hashlib,json,subprocess,sys,tempfile,zipfile,shutil

base=Path(sys.argv[1]); out=Path(sys.argv[2]); cli=Path(sys.argv[3]) if len(sys.argv)>3 else base/'svut'
def data(p): return p.read_bytes()
def j(p): return json.loads(data(p))
def sha(b):return hashlib.sha256(b).hexdigest()
inputs=base if (base/'actions.jsonl').exists() else base/'evidence'
trace=[json.loads(line) for line in (inputs/'actions.jsonl').read_text().splitlines()]
original=j(inputs/'producer/judgment.json'); original_raw=data(inputs/'producer/simulation.log')
assert sha(original_raw)==original['raw_sha256']
assert b'REQUIRED=50 CHECKED=50 MISSED=0 UNKNOWN=0 DIFF=1' in original_raw and b'TXN=38 CYCLE=38 FIELD=dout EXP=0x0026 ACT=0x0027' in original_raw
assert original['original_result']['audit']=='FAIL' and not original['original_result']['formal_pass']
# At the active half-cycle, sample the settled source and output wires before
# the bench moves to the next vector at the falling edge.
def physical_samples(path):
    scopes=[];signals={};state={};settled={};time=None
    import re
    for line in path.read_text().splitlines():
        cols=line.split()
        if cols[:1]==['$scope']:scopes.append(cols[2])
        elif cols[:1]==['$upscope']:scopes.pop()
        elif cols[:1]==['$var']:signals['.'.join(scopes+[cols[4]])]=cols[3]
        elif line.startswith('#'):
            if time is not None:settled[time]=state.copy()
            time=int(line[1:])
        elif line.startswith('b'):
            val,code=line[1:].split();state[code]=val
        elif re.match(r'^[01xz]\S+$',line):state[line[1:]]=line[0]
    settled[time]=state.copy()
    result=[]
    for value in range(50):
        sample=settled[value*2+1]
        assert sample[signals['check.clk']]=='1' and sample[signals['check.in_valid']]=='1'
        assert int(sample[signals['check.dut.din']],2)==value
        measured=int(sample[signals['check.dut.dout']],2)
        if measured!=value+1:result.append([value+1,value+1,measured])
    return result
diffs=physical_samples(inputs/'producer/observed.vcd')
assert diffs==[[38,38,39]]
assert next(r for r in trace if r['action']=='changed-authority-environment-rejects-prior-approval')['zip-created'] is False
assert next(r for r in trace if r['action']=='grant-full-local-export-after-file-preview')['files-reviewed']
realrun=next(r['run'] for r in trace if r['action']=='physical-f4-failure')
def inventory(directory):
    return {str(f.relative_to(directory)):sha(data(f)) for f in directory.rglob('*') if f.is_file()}
def verify(directory,case):
    before=inventory(directory)
    proc=subprocess.run([cli,'evidence','verify',directory],capture_output=True)
    machine=json.loads(proc.stdout)
    assert machine==j(inputs/(case+'-gui.json'))==j(inputs/(case+'-cli.json'))
    assert proc.returncode==(0 if machine['integrity']=='VERIFIED' else 1) and inventory(directory)==before
    row=next(r for r in trace if r['action']=='receiver-visible-fields-match-cli' and r['case']==case)
    assert machine['integrity'] in row['labels']['integrity'] and machine['replay_qualification'] in row['labels']['replay']
    if '--all-receipts' in sys.argv:
        published=j(inputs/(case+'-source-inventory.json'))
        expected={name:value.split(':')[0] for name,value in published.items() if not value.startswith('dir:')}
        assert before==expected,(case,before.keys()^expected.keys())
        assert row['directory-entries']==len(published) and row['unchanged-after-cli'] and 0<row['picker-to-fields-ns']<=120*10**9
        assert all((inputs/(case+'-'+kind+'.png')).read_bytes().startswith(b'\x89PNG') for kind in ('raw-json','verification'))
        labels=row['labels']
        history=machine['historical']
        if history:
            judgment=history['judgment']
            assert all(w in labels['identity'] for w in [history['run_id'],history['seed'],history['case'],judgment['audit'],judgment['qualification'],judgment['execution']])
        else:
            assert '未知' in labels['identity'] and 'manifest.json' in labels['dependencies']
        if 'error' in machine:assert machine['error'] in labels['dependencies']
        for field in ('missing','invalid','extra','blockers'):
            assert all(item in labels['dependencies'] for item in machine.get(field,[]))
        if machine.get('replay',{}).get('instructions'):
            assert machine['replay']['instructions'] in labels['dependencies']
    if machine['historical'] is not None:
        assert machine['historical']['run_id']==realrun and machine['historical']['case']=='tc_sanity' and machine['historical']['seed']=='00041'
        projected=machine['historical']['judgment']
        for key in ['status','execution','audit','qualification','formal_pass','smoke_pass','reason','failure_sources']:
            assert projected[key]==original['original_result'][key]
        assert projected['staleness']==original['original_result']['staleness']['state']
        assert machine['historical']['raw_log_sha256']==sha(original_raw)
    return {'integrity':machine['integrity'],'replay':machine['replay_qualification'],'exit':proc.returncode,'file_count':len(before)}
facts={}
with tempfile.TemporaryDirectory(dir=out) as tmp:
    root=Path(tmp)
    for grade in ['diagnostic','reproduction','full']:
        dest=root/grade;dest.mkdir()
        with zipfile.ZipFile(inputs/(grade+'.zip')) as z:
            m=json.loads(z.read('manifest.json'));assert m==j(inputs/(grade+'-manifest.json'))
            declared={row['path']:row for row in m['files']}
            assert set(z.namelist())==set(declared)|{'manifest.json'} and len(z.namelist())==len(set(z.namelist()))
            for member in z.namelist():
                name=PurePosixPath(member);assert not name.is_absolute() and '..' not in name.parts
                p=dest/member;p.parent.mkdir(parents=True,exist_ok=True)
                payload=z.read(member)
                if member in declared:assert (sha(payload),len(payload))==(declared[member]['sha256'],declared[member]['bytes'])
                p.write_bytes(payload)
            assert m['historical']==j(dest/'diagnostic/history.json')
            assert m['historical']['raw_log_sha256']==sha(original_raw)
            assert bool(m.get('authorized_files')) == (grade=='full')
        facts[grade]=verify(dest,grade)
    for case in ['changed-byte','missing-attachment','missing-manifest','extra-command']:
        target=root/case
        shutil.copytree(root/'full',target)
        if case=='changed-byte':
            p=target/'diagnostic/redacted-log.ndjson';b=data(p);p.write_bytes((b'Y' if b.startswith(b'X') else b'X')+b[1:])
        elif case=='missing-attachment': (target/'project/tb/env/dut_rm.sv').unlink()
        elif case=='missing-manifest': (target/'manifest.json').unlink()
        else:
            received=b"#!/bin/sh\nprintf 'untrusted package executed\\n' >> \"$GP01_RECEIVER_EXECUTION_MARKER\"\n"
            (target/'run-untrusted.sh').write_bytes(received)
        if case=='changed-byte' and '--all-receipts' in sys.argv:
            assert (target/'diagnostic/redacted-log.ndjson').read_bytes()==(inputs/'changed-byte.ndjson').read_bytes()
        facts[case]=verify(target,case)
    if '--all-receipts' in sys.argv:
        facts['full-from-results']=verify(root/'full','full-from-results')
        for item in sorted((inputs/'metadata').glob('*.json')):
            manifest=j(item)
            grade=manifest['grade']
            case=item.stem
            target=root/case
            shutil.copytree(root/grade,target)
            (target/'manifest.json').write_bytes(item.read_bytes())
            exact_digest=manifest.pop('manifest_sha256')
            compact=json.dumps(manifest,sort_keys=True,ensure_ascii=False,separators=(',',':')).encode()
            assert sha(compact)==exact_digest
            facts[case]=verify(target,case)
assert j(inputs/'full-from-results-gui.json')==j(inputs/'full-gui.json')
if '--metadata' in sys.argv:
    negatives=['diagnostic-replay-claim','malformed-blockers','no-blockers','no-replay',
               'no-replay-qualification','non-contained-full-replay-claim','reproduction-replay-claim',
               'self-contained-with-blockers','wrong-native-replay-directory']
    for name in negatives:
        report=j(inputs/(name+'-cli.json'))
        assert report==j(inputs/(name+'-gui.json')) and report['integrity']=='INVALID' and report['replay_qualification']=='BLOCKED'
        seen=next(r for r in trace if r['action']=='receiver-visible-fields-match-cli' and r['case']==name)
        assert 'INVALID' in seen['labels']['integrity'] and 'BLOCKED' in seen['labels']['replay']
        assert j(inputs/(name+'-source-inventory.json')).get('manifest.json')
        if '--all-receipts' not in sys.argv:
            facts[name]={'integrity':report['integrity'],'replay':report['replay_qualification'],'raw_gui_and_cli_equal':True}
if '--all-receipts' in sys.argv:
    shown=[r for r in trace if r['action']=='receiver-visible-fields-match-cli']
    assert len(shown)==len(facts)==len({r['case'] for r in shown})==17
    assert {r['case'] for r in shown}==set(facts)
    assert next(r for r in trace if r['action']=='actual-directory-picker-cancel')['existing-result-unchanged']
    done=next(r for r in trace if r['action']=='finished')
    assert done['source-project-and-history-unchanged'] and done['no-recipient-tool-or-transfer-command']
print(json.dumps({'physical_run': realrun,'physical_50_vcd_differences':diffs,'physical_log_sha256':sha(original_raw),'members':facts},indent=2))
