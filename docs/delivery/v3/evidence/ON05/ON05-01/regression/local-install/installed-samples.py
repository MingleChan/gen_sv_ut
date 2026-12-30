#!/usr/bin/env python3
"""Check all 10 F1 cases against the independent expected exit, variant and audit outcome."""
from pathlib import Path
import json,sys,subprocess,hashlib
home=Path(sys.argv[1]).resolve()
cli=home/'apps/bin/svut'
logs=home/'logs'
models=['alu-pipeline','rv-fifo','csr-datapath','round-robin-arbiter','external-sram']
def require(ok,why):
    if not ok:raise ValueError(why)
def read(path):return json.loads(path.read_bytes())
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def call(folder,action,*args,code=0):
    result=subprocess.run([cli,'blueprint',action,*args],cwd=home,capture_output=True,timeout=90)
    (folder/(action+'.json')).write_bytes(result.stdout)
    (folder/(action+'.err')).write_bytes(result.stderr)
    (folder/(action+'.exit')).write_text(str(result.returncode)+'\n')
    require(result.returncode==code,str((folder.name,action,result.returncode,result.stderr[-160:])))
    return json.loads(result.stdout)
require((logs/'start.exit').read_text().strip()=='0','installed startup')
require({r['id']for r in read(logs/'catalog.json')['blueprints']}==set(models),'installed examples')
rows=[]
for model in models:
    for variant in ('normal','fault'):
        name=model+'-'+variant
        folder=logs/name
        folder.mkdir()
        dest=home/name
        call(folder,'generate',model,dest,'--variant',variant)
        call(folder,'preview',dest)
        result=call(folder,'run',dest,code=int(variant=='fault'))
        print(name,result['status'],flush=True)
        require(result['status']==('smoke_pass' if variant=='normal' else 'fault_reproduced') and
                result['formal_signoff'] is False,name)
        run=dest/'reports/run-1'
        for leaf in ('simulation.log','result.json','quick.vcd','golden-light.sv','simulation.log.provenance.json'):
            require((run/leaf).stat().st_size>0,leaf)
            (folder/leaf).write_bytes((run/leaf).read_bytes())
        rows.append(dict(model=model,variant=variant,status=result['status'],formal_signoff=False,
                         log=sha(run/'simulation.log'),vcd=sha(run/'quick.vcd')))
(logs/'samples.json').write_text(json.dumps(rows,indent=2)+'\n')
