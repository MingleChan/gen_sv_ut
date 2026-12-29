"""Audit the frozen evidence, not a product test or a trust issuer."""
from pathlib import Path
import hashlib,json,struct
root=Path(__file__).resolve().parent
def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
manifest=json.loads((root/'files.json').read_text())
for name, digest in manifest.items():
 p=root/name
 if sha(p)!=digest: raise ValueError('digest mismatch: '+name)
 if p.suffix=='.png':
  b=p.read_bytes()
  assert b[:8]==b'\x89PNG\r\n\x1a\n' and min(struct.unpack('>II',b[16:24]))>0
all_t={}
for p in root.glob('*/*/trace.jsonl'):
 lines=[json.loads(line) for line in p.read_text().splitlines()]
 clicks=backs=0; last=-1
 for row in lines:
  assert row['t_ms']>=last;last=row['t_ms']
  clicks+=row['event']=='click';backs+=row['event']=='back'
  assert (clicks,backs)==(row['clicks'],row['backs'])
  if row['event']=='screenshot': assert (p.parent/(row['detail']+'.png')).is_file()
 assert lines[0]['event']=='context'
 k=p.parent.relative_to(root).as_posix();all_t[k]=lines
def endpoint(k,e): assert all_t[k][-1]['event']==e
for v in ['normal','fault']:
 endpoint('old/J1-'+v,'completed')
 endpoint('new/J2-retest-'+v,'completed')
 assert '应检 4，已检 4' in all_t['new/J2-retest-'+v][-1]['detail']
assert '4095，实测 -4096' in all_t['new/J2-retest-fault'][-1]['detail']
for name in ('J2','J3','J4','J4-F4','J5-sender','J5-receiver','J6-audit'): endpoint('old/'+name,'interrupted')
for name in ('J5-sender-F4','J6-sweep','J6-assert'): endpoint('old/'+name,'completed')
proof=next(r['detail'] for r in all_t['old/J3-F4'] if r['event']=='history_evidence')
assert 'TXN=38 CYCLE=38 FIELD=dout EXP=0x0026 ACT=0x0027' in proof
assert '[TB_TOP] SIMULATION FAIL' in (root/'old/F4-prepare/simulation.sanitized.log').read_text()
j=json.loads((root/'old/F4-prepare/history.sanitized.json').read_text())
assert j['judgment']['audit']=='FAIL' and j['judgment']['qualification']=='LIMITED' and not j['judgment']['formal_pass']
print(f'{len(all_t)} traces, {sum(n.endswith(".png") for n in manifest)} images, {len(manifest)} evidence hashes. Measurements only.')
