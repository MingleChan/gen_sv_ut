"""Run the quickstart's independent TSV against both installed targets in fresh path names."""
import hashlib,json,shutil,subprocess,sys,os
from pathlib import Path
cli=Path(sys.argv[1]).resolve()
repo=Path(sys.argv[2]).resolve()
app=Path(sys.argv[3]).resolve()
base=Path.cwd()
def check(value,where):
    if not value:raise ValueError(where)
def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()
guide=repo/"docs/V3_QUICKSTART.md"
text=guide.read_text()
matrix=text.split('~~~text\n')[1].split('\n~~~')[0]
fields=['in_valid','a','b','result']
items=[dict(zip(fields,line.split('\t'),strict=True)) for line in matrix.splitlines()]
check(len(items)==4 and [int(x['result']) for x in items]==[3,4095,-4096,-1],"golden")
print('CLI',digest(cli),'guide',digest(guide))
for state in ('normal','wrap'):
    source=base/(state+' source 副本')
    shutil.copytree(repo/'native/tests/fixtures/on02',source)
    rtl=source/'rtl/sat_add13.sv'
    if state=='wrap':
        old="saturated <= sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum;"
        new="saturated <= sum;"
        check(old in text and new in text and rtl.read_text().count(old)==1,"DUT edit")
        rtl.write_text(rtl.read_text().replace(old,new))
    project=base/(state+' project 工程')
    def invoke(cmd,*args,rc=0,name,starts=False):
        proc=subprocess.run([cmd,*args],capture_output=True,timeout=60)
        (base/(state+'-'+name+'.json')).write_bytes(proc.stdout)
        (base/(state+'-'+name+'.err')).write_bytes(proc.stderr)
        (base/(state+'-'+name+'.exit')).write_text(str(proc.returncode)+'\n')
        check(proc.returncode==rc,(name,proc.returncode,proc.stderr[-300:],proc.stdout[:300]))
        return None if starts else json.loads(proc.stdout)
    invoke(cli,'project-ir','create',source/'top.f',project,'-m','sat_add13','--clk','clk','--edge','posedge','--rst','rst_n','--rst_pol','low',name='create')
    layout=invoke(cli,'backend','table-layout',project,name='layout')
    check([c['name'] for c in layout['columns'] if c['signed']]==['a','b','result'],'ports')
    table=project/'svut.table.json'
    table.write_text(json.dumps(dict(schema='svut.table.v1',binding=layout['binding'],latency=2,
                                    input_valid='in_valid',output_valid='out_valid',masks={'result':'0x1fff'},rows=items),
                                indent=2,sort_keys=True)+'\n')
    snapshot=[digest(p) for p in (table,rtl,project/'svut.project.json')]
    invoke(app,'--check-gui','-o',project,name='startup',starts=True)
    evidence=base/(state+'-evidence')
    evidence.mkdir()
    r=invoke(cli,'backend','quick',project,'--profile','table','--table',table,'--evidence',evidence,
             rc=int(state=='wrap'),name='quick')
    check([digest(p) for p in (table,rtl,project/'svut.project.json')]==snapshot,'input changed')
    o,=r['audit']['obligations']
    check(o['checked']==o['required']==4 and not o['missed'] and not o['unknown'] and
          o['diff']==(2 if state=='wrap' else 0),'counter')
    j=r['judgment']
    check(not j['formal_pass'] and j['qualification']=='LIMITED' and j['smoke_pass']==(state=='normal'),'verdict')
    if state=='wrap':
        check(r['audit']['first_issue']==dict(channel='quick',txn='2',cycle='3',field='result',kind='DIFF',expected='0fff',actual='1000'),'first')
    check(r['log_sha256']==digest(evidence/'simulation.log'),'log')
    print(state,j['status'],o['checked'],o['diff'],r['audit']['first_issue'],snapshot[0],flush=True)

