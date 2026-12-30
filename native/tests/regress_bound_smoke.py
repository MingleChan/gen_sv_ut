"""ON03: actual scoped GNU Make/Icarus/vvp smoke cannot accept a broken parent binding.
Controlled UVS shape only transports actual independently measured RTL; no
commercial simulator or protected site grant is claimed.
"""
import argparse
import hashlib
import html.parser
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile

p=argparse.ArgumentParser();p.add_argument('cli',type=Path);p.add_argument('iverilog',type=Path);p.add_argument('vvp',type=Path);p.add_argument('--evidence',type=Path);a=p.parse_args()
cli,iverilog,vvp=map(Path.resolve,(a.cli,a.iverilog,a.vvp));make=shutil.which('make')
assert make and os.name=='posix'
class Judgments(html.parser.HTMLParser):
    def __init__(self,raw):super().__init__();self.rows=[];self.feed(raw)
    def handle_starttag(self,t,attrs):
        at=dict(attrs)
        if t=='tr' and 'data-judgment' in at:self.rows.append(json.loads(at['data-judgment']))
if a.evidence:
    # Each invocation owns its complete artifact set. Running CTest twice
    # in the same build must neither overwrite nor mix earlier raw logs.
    a.evidence.mkdir(parents=True,exist_ok=True)
    a.evidence=Path(tempfile.mkdtemp(prefix="run-",dir=a.evidence))
    print("ON03 evidence",a.evidence,flush=True)
with tempfile.TemporaryDirectory(prefix='on03-bound-smoke-') as temp:
    root=Path(temp);project=root/'project';sim=project/'sim';rtl=root/'increment.sv';bindir=root/'bin';bindir.mkdir()
    rtl_bytes=(Path(__file__).resolve().parents[2]/'examples/increment.sv').read_bytes();rtl.write_bytes(rtl_bytes)
    bench=root/'check.sv';bench.write_text('''module check;
logic clk=0,rst_n=1,in_valid=1;
logic [15:0] din=40,dout;
string tc;
increment dut(.*);
initial begin
  if(!$value$plusargs("TC=%s",tc)) $fatal(1,"missing case");
  #1;
  if(tc=="tc_fail") begin
    if(dout===16'd42) $fatal(1,"controlled failure disappeared");
    $display("[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=1 CYCLE=1 FIELD=dout EXP=0x002a ACT=0x%04h",dout);
    $display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1");
    $display("[SVUT_FIELDS_END_V1] COUNT=1");
    $display("[TB_TOP] SIMULATION FAIL");
  end else begin
    $display("[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
    if(dout!==16'd41) $fatal(1,"independent expected value mismatch");
    $display("[SVUT_OBLIGATION_V1] CH=ADD BEAT=0 FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0 UNREACHED=0 WAIVED=0 MASK=ffff REASON=-");
    $display("[SVUT_OBLIGATIONS_END_V1] COUNT=1");
    $display("[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
    $display("[TB_TOP] SIMULATION PASS");
  end
  $finish;
end
endmodule
''')
    uvs=bindir/'uvs';uvs.write_text('#!/bin/sh\nset -eu\n'+shlex.join([str(iverilog),'-g2012','-s','check','-o','check.vvp',str(rtl),str(bench)])+'\n'+'''cat > uvsim <<'EOF'
#!/bin/sh
set -eu
log=;tc=;seed=;want=0
for x do
 if [ "$want" = log ];then log=$x;want=0;continue;fi
 if [ "$want" = seed ];then seed=$x;want=0;continue;fi
 case "$x" in -logfile)want=log;; -fixed_seed)want=seed;; +TC=*)tc=$x;;esac
done
mkdir -p "$(dirname "$log")"
'''+shlex.quote(str(vvp))+''' check.vvp "$tc" > "$log"
printf '%s %s\\n' "$tc" "$seed" >> "$(dirname "$log")/actual.trace"
# Mutate the real input after actual DUT vvp execution, before child exits.
case "$BINDING_TEST_MUTATION" in
 graph) printf '\\n// actual graph mutation after physical execution\\n' >> "$BINDING_RTL";;
 install) mkdir -p "$(dirname "$log")/.triage-stage";;
 none) :;;
 *) exit 19;;
esac
cat "$log"
EOF
chmod +x uvsim
''');uvs.chmod(0o755)
    env={k:v for k,v in os.environ.items() if not k.startswith('SVUT_') and k not in ('MAKEFLAGS','MFLAGS','GNUMAKEFLAGS','MAKEOVERRIDES','MAKEFILES','SKIP_COMP')}
    env.update(PATH=str(bindir)+os.pathsep+env['PATH'],SVUT=str(cli),SVUT_QUALIFICATION='FULL',SVUT_REGRESS_POLICY='allow-smoke',BINDING_RTL=str(rtl),MODE='normal')
    def run(name,args,cwd,environment=env):
        r=subprocess.run([str(x) for x in args],cwd=cwd,env=environment,text=True,capture_output=True,timeout=60)
        if a.evidence:
            (a.evidence/(name+'.stdout')).write_text(r.stdout);(a.evidence/(name+'.stderr')).write_text(r.stderr)
            (a.evidence/(name+'.argv.json')).write_text(json.dumps([str(x) for x in args]))
        return r
    assert run('create',[cli,'project-ir','create',rtl,project],root).returncode==0
    scenarios=[('intact','none','tc_smoke','SMOKE_PASS',True),('graph-drift','graph','tc_smoke','UNCHECKED',False),
               ('install-failed','install','tc_smoke','UNCHECKED',False),('mixed-drift','graph','tc_smoke tc_fail','UNCHECKED',False)]
    for i,(name,mutation,cases,status,accepted) in enumerate(scenarios,1):
        rtl.write_bytes(rtl_bytes)
        run_id=f'b030000{i}-0000-4000-8000-000000000000';location='log/run-'+run_id; logs=sim/location
        e={**env,'SVUT_RUN_EVENTS':run_id,'SVUT_EVENT_RUN':run_id,'BINDING_TEST_MUTATION':mutation}
        result=run(name,[make,'--no-print-directory','regress','MODE=normal','TXN_NUM=17','REGRESS_TCS='+cases,'REGRESS_SEEDS=0007',
            'REGRESS_WAVE=0','REGRESS_COV=0','REGRESS_JOBS=1','LOG_DIR='+location,'WAVE_DIR=wave/run-'+run_id],sim,e)
        print(name,'actual Make rc',result.returncode,flush=True)
        assert (result.returncode==0)==accepted,(name,result.stdout,result.stderr)
        assert (logs/'triage_run.json').is_file()==accepted,(name,result.stdout,result.stderr)
        j=json.loads((logs/'regress_policy.json').read_text()); assert j['accepted']==accepted and j['counts']['PASS']==0 and j['counts'][status]==1,j
        assert j['counts']['TOTAL']==len(cases.split()) and j['counts']['FAIL']==('tc_fail' in cases),j
        side=json.loads((logs/'judgment_tc_smoke_0007.json').read_text()); raw=(logs/'sim_tc_smoke_0007.log').read_bytes()
        original=side['original_result'];assert original['status']==status and original['audit']=='COMPLETE' and original['qualification']=='LIMITED' and not original['formal_pass'],original
        assert original['smoke_pass']==accepted and original['staleness']['state']==('CURRENT' if accepted else 'STALE'),original
        assert side['raw_sha256']==hashlib.sha256(raw).hexdigest() and b'[SVUT_BACKEND_V1]' in raw and b'CHECKED=1' in raw and b'[TB_TOP] SIMULATION PASS' in raw,side
        assert ('run_manifest_sha256' in side)==accepted,side
        assert len((logs/'actual.trace').read_text().splitlines())==len(cases.split())
        assert result.stdout.count(f'END tc_smoke 0007 {status}')==1
        if not accepted:assert 'END tc_smoke 0007 SMOKE_PASS' not in result.stdout
        report=run(name+'-report',[cli,'uvs','report',logs],sim,e); assert report.returncode==0,(report.stdout,report.stderr)
        judgments=Judgments((logs/'report.html').read_text()).rows
        assert original in judgments,(original,judgments)
        if 'tc_fail' in cases:
            failure=json.loads((logs/'judgment_tc_fail_0007.json').read_text())['original_result']
            assert failure['status']=='FAIL' and failure['audit']=='FAIL' and not failure['formal_pass'],failure
            assert any(x['status']=='FAIL' and x['audit']=='FAIL' for x in judgments),judgments
        if a.evidence:shutil.copytree(logs,a.evidence/name)
print('ON03 scoped actual Icarus smoke: intact allows once; graph drift and blocked manifest never emit accepted smoke; mixed measured FAIL preserved, raw hashes and report parity')
