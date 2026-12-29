#!/usr/bin/env python3
import argparse,json,subprocess,tempfile
from pathlib import Path
from extra_fixtures import EXTRA
p=argparse.ArgumentParser();p.add_argument('probe',type=Path);p.add_argument('--out',type=Path);a=p.parse_args()
exe=a.probe.resolve();tests=json.loads(Path(__file__).with_name('legacy-audit-fixtures.json').read_text())
tests.extend(EXTRA)
records=[]
with tempfile.TemporaryDirectory() as f:
 log=Path(f)/'case.log'
 for newlines in ('crlf-end','lf-noend'):
  sep=b'\r\n' if newlines=='crlf-end' else b'\n'
  for ix,(expected,lines) in enumerate(tests):
   data=sep.join(x.encode() for x in lines)+(sep if newlines=='crlf-end' else b'');log.write_bytes(data)
   results={mode:json.loads(subprocess.check_output([exe,mode,log])) for mode in ('file','line','byte','block')}
   bad={mode for mode,r in results.items() if r!=results['file']}
   if results['file']['verdict']!=expected:bad.add('oracle')
   records.append({'case':ix,'separators':newlines,'errors':sorted(bad)})
payload=dict(cases=len(records),errors=sum(bool(x['errors']) for x in records),examples=[x for x in records if x['errors']][:10])
print(payload)
if a.out:a.out.write_text(json.dumps(payload,indent=2)+'\n')
exit(int(bool(payload['errors'])))
