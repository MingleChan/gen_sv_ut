"""D08 real Icarus DUT/field failure diagnostic eligibility, never commercial signoff.
The controlled UVS-shaped adapter invokes real Icarus/vvp through the stock
Makefile and native regression. The bench checks increment RTL against an
independent constant, intentionally perturbed for failure cases. No test
creates a protected site grant or promotes a local fixture to formal PASS.
"""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile

p=argparse.ArgumentParser()
p.add_argument('cli',type=Path)
p.add_argument('iverilog',type=Path)
p.add_argument('vvp',type=Path)
p.add_argument('--evidence',type=Path)
a=p.parse_args()
cli,iverilog,vvp=map(Path.resolve,(a.cli,a.iverilog,a.vvp))
make=shutil.which('make')
assert make and os.name=='posix'
sha=lambda b:hashlib.sha256(b).hexdigest()
with tempfile.TemporaryDirectory(prefix='d08-measured-') as temp:
    d=Path(temp)
    rtl=d/'increment.sv'
    shutil.copyfile(Path(__file__).resolve().parents[2]/'examples/increment.sv',rtl)
    project=d/'project'; sim=project/'sim'; bindir=d/'bin'; bindir.mkdir()
    env={k:v for k,v in os.environ.items() if not k.startswith('SVUT_') and k not in ('MAKEFLAGS','MFLAGS','GNUMAKEFLAGS','MAKEOVERRIDES','MAKEFILES','SKIP_COMP')}
    env.update(PATH=str(bindir)+os.pathsep+env['PATH'],SVUT_QUALIFICATION='FULL',SVUT=str(cli),MODE='normal')
    if a.evidence: a.evidence.mkdir(parents=True,exist_ok=True)
    def run(name,args,cwd,env=env,success=True):
        r=subprocess.run([str(x) for x in args],cwd=cwd,env=env,text=True,capture_output=True,timeout=60)
        if a.evidence:
            (a.evidence/(name+'.stdout')).write_text(r.stdout)
            (a.evidence/(name+'.stderr')).write_text(r.stderr)
            (a.evidence/(name+'.argv.json')).write_text(json.dumps([str(x) for x in args]))
        assert (r.returncode==0)==success,(name,r.returncode,r.stdout[-2500:],r.stderr[-2500:])
        return r
    run('create',[cli,'project-ir','create',rtl,project],d)
    bench=d/'bench.sv'
    bench.write_text('''module measured;
logic clk=0,rst_n=1,in_valid=1;
logic [15:0] din=40,dout;
string tc;
increment dut(.*);
initial begin
  if (!$value$plusargs("TC=%s",tc)) $fatal(1,"case absent");
  #1;
  if (tc=="tc_good") begin
    if (dout!==16'd41) $fatal(1,"independent expected value broken");
    $display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0");
    $display("[SVUT_FIELDS_END_V1] COUNT=1");
    $display("[TB_TOP] SIMULATION PASS");
  end else begin
    if (dout===16'd42) $fatal(1,"controlled expected failure disappeared");
    if (tc=="tc_smoke") $display("[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
    $display("[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=1 CYCLE=1 FIELD=dout EXP=0x002a ACT=0x%04h",dout);
    if (tc!="tc_zero") begin
      if (tc=="tc_smoke") begin
        $display("[SVUT_OBLIGATION_V1] CH=ADD BEAT=0 FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1 UNREACHED=0 WAIVED=0 MASK=ffff REASON=-");
        $display("[SVUT_OBLIGATIONS_END_V1] COUNT=1");
        $display("[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
      end else begin
        $display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1");
        $display("[SVUT_FIELDS_END_V1] COUNT=1");
      end
    end
    $display("[TB_TOP] SIMULATION FAIL");
  end
  $finish;
end
endmodule
''')
    # This script is only the test transport. Compiled output is actual
    # Icarus RTL+bench and every simulation launch executes actual vvp.
    adapter=bindir/'uvs'
    adapter.write_text('#!/bin/sh\nset -eu\n'+shlex.join([str(iverilog),'-g2012','-s','measured','-o','d08.vvp',str(rtl),str(bench)])+'\n'+
        '''cat > uvsim <<'EOF'
#!/bin/sh
set -eu
log=;tc=;want=0
for x do
 if [ "$want" = 1 ]; then log=$x;want=0;continue;fi
 case "$x" in -logfile)want=1;; +TC=*)tc=$x;;esac
done
mkdir -p "$(dirname "$log")"
'''+shlex.quote(str(vvp))+''' d08.vvp "$tc" > "$log"
cat "$log"
EOF
chmod +x uvsim
''')
    adapter.chmod(0o755)
    run_id='d0800001-0000-4000-8000-000000000000'
    loc='run-'+run_id; logs=sim/'log'/loc
    cases=['tc_bad','tc_good','tc_zero','tc_smoke']; seeds=['0007','7']
    run('physical-regression',[make,'--no-print-directory','regress','MODE=normal','TXN_NUM=17',
        'REGRESS_TCS='+' '.join(cases),'REGRESS_SEEDS='+' '.join(seeds),'REGRESS_WAVE=0','REGRESS_COV=0',
        'REGRESS_JOBS=2','LOG_DIR=log/'+loc,'WAVE_DIR=wave/'+loc],sim,
        {**env,'SVUT_RUN_EVENTS':run_id,'SVUT_EVENT_RUN':run_id,'SVUT_REGRESS_POLICY':'strict'},success=False)
    bound_raw=(logs/'triage_run.json').read_bytes(); bound=json.loads(bound_raw); ctx=bound['context']
    manifest=dict(version=2,kind='regression',target='regress',runId=run_id,projectKey=ctx['project'],logSubdirectory=loc,
        transactions=ctx['transactions'],sourceRevision=ctx['revision'],sourceFingerprint=ctx['build_inputs'],
        sourceMake=ctx['rules_and_make'],sourceOptions=ctx['model_and_options'],sourceProfile=ctx['profile'],
        sourceProblem='',collected=True,total=len(cases)*len(seeds),pairs=[],logFingerprints={})
    expected={'tc_bad':'FAIL','tc_good':'UNCHECKED','tc_zero':'FAIL','tc_smoke':'FAIL'}
    for tc in cases:
        for seed in seeds:
            tag=tc+'_'+seed; raw=logs/('sim_'+tag+'.log'); side=logs/('judgment_'+tag+'.json')
            r=raw.read_bytes(); b=side.read_bytes(); j=json.loads(b)['original_result']
            assert j['status']==expected[tc] and j['qualification']=='LIMITED' and not j['formal_pass'],j
            if tc!='tc_good': assert b'ACT=0x0029' in r,r
            if tc=='tc_smoke': assert b'[SVUT_BACKEND_V1]' in r and b'[SVUT_BACKEND_END_V1]' in r,r
            manifest['pairs'].append(dict(testcase=tc,seed=seed,status=j['status'],judgment=j))
            manifest['logFingerprints'][loc+'/'+raw.name]=sha(r)
            if a.evidence: shutil.copyfile(raw,a.evidence/raw.name);shutil.copyfile(side,a.evidence/side.name)
    manifest_path=d/'history.json'; manifest_path.write_text(json.dumps(manifest))
    def triage(name):
        j=json.loads(run(name,[cli,'triage','--history',project,manifest_path],sim,success=False).stdout)
        assert j['context_verified'],j
        return {(m['case'],m['seed']):m for g in j['groups'] for m in g['members']}
    m=triage('triage-original')
    assert set(m)=={(tc,s) for tc in cases for s in seeds}
    assert {k for k,v in m.items() if v['retryable']}=={('tc_bad',s) for s in seeds},m
    for s in seeds:
        item=m['tc_bad',s]; assert item['qualification']=='LIMITED'
        assert sha((project/item['log']).read_bytes())==item['raw_sha256']
        assert sha((project/item['sidecar']).read_bytes())==item['sidecar_sha256']
        assert sha(bound_raw)==item['run_manifest_sha256']
        assert item['transactions']=='17' and item['parent_run']==run_id
    bad=logs/'sim_tc_bad_0007.log'; original=bad.read_bytes(); bad.write_bytes(original+b'\n')
    assert not triage('triage-modified-raw')['tc_bad','0007']['retryable']; bad.write_bytes(original)
    side=logs/'judgment_tc_bad_0007.json'; original_side=side.read_bytes()
    fake=json.loads(original_side); fake['seed']='7'; side.write_text(json.dumps(fake))
    assert not triage('triage-modified-sidecar')['tc_bad','0007']['retryable']; side.write_bytes(original_side)
    forged=copy.deepcopy(manifest); forged['pairs'][0]['judgment']['qualification']='FULL'; manifest_path.write_text(json.dumps(forged))
    assert not triage('triage-forged-archive')['tc_bad','0007']['retryable']; manifest_path.write_text(json.dumps(manifest))
    assert triage('triage-restored')['tc_bad','0007']['retryable']
    assert (logs/'triage_run.json').read_bytes()==bound_raw
    if a.evidence:
        (a.evidence/'triage_run.json').write_bytes(bound_raw)
        shutil.copyfile(manifest_path,a.evidence/'history.json')
    print('D08 actual Icarus DUT: 8 tasks; only 2 measured non-smoke LIMITED failures retryable; 2 normals, 2 zero-checks, 2 real smoke denied; exact raw/sidecar/parent hashes, seed and tamper denial; no formal PASS')
