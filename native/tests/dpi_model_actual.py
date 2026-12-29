"""F09 true generated model adapter test, not a mock model/receipt.
Uses an independently authored shared C++ library, exact real simulator
svdpi.h, independent SV oracle and actual generated P08 monitor/SCB/RM/driver.
Verilator dynamic SV proves known values only; host DPI words prove raw X/Z
adapter preservation, not the capability of a two-state SV backend.
"""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from p08_protocol import config, rtl
from p08_class import bench, replace, rows

HERE=Path(__file__).resolve().parent
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('cli',type=Path);parser.add_argument('repo',type=Path)
parser.add_argument('verilator',type=Path);parser.add_argument('--evidence',type=Path,required=True)
parser.add_argument('--cxx',default=os.environ.get('CXX','c++'))
parser.add_argument('--ui-fixture',type=Path,help='Retain exact real model/RTL/raw evidence descriptor after successful actual test')
args=parser.parse_args();cli=args.cli.resolve();repo=args.repo.resolve();verilator=args.verilator.resolve()
args.evidence.mkdir(parents=True,exist_ok=True);evidence=Path(tempfile.mkdtemp(prefix='f09-',dir=args.evidence.resolve()))
work=evidence/'work';work.mkdir();marker=work/'loaded.marker'
execution_env=dict(os.environ,F09_FIXTURE_LOADED=str(marker))
print('F09 actual evidence:',evidence,flush=True)

def run(*argv,label,ok=True,cwd=work,timeout=160):
    command=list(map(str,argv));print('F09',label,command,flush=True)
    r=subprocess.run(command,cwd=cwd,text=True,capture_output=True,timeout=timeout,env=execution_env)
    (evidence/(label+'.log')).write_text('COMMAND: '+repr(command)+'\nEXIT: '+str(r.returncode)+'\n'+r.stdout+'\n'+r.stderr,encoding='utf-8')
    assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-5000:],r.stderr[-9000:]);return r

def put(p,text):p.write_text(text,encoding='utf-8')
def dump(p,obj):put(p,json.dumps(obj,indent=2)+'\n')
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def snapshot(p):return {str(f.relative_to(p)):sha(f) for f in p.rglob('*')if f.is_file()}
def one(s,old,new):assert s.count(old)==1,(old,s.count(old));return s.replace(old,new)

def compile_model(label,bits=129,extra=(),dependencies=()):
    library=work/('lib'+label+'.so')
    run(args.cxx,'-std=c++11','-fPIC','-shared','-O2','-I'+str(repo/'native'),
        '-DF09_MODEL_BITS='+str(bits),*(('-D'+x)for x in extra),HERE/'dpi_model_fixture.cpp',
        *dependencies,'-o',library,label=label+'_plugin_build')
    assert library.is_file();return library

def declaration(library,bits=129,dependency=None):
    return {'schema':'svut.dpi-model.v1','abi_version':1,'signature':'independent-accumulator-v1',
        'library':{'path':str(library),'sha256':sha(library),'platform':'linux-x86_64'},
        'dependencies': [] if dependency is None else [{'path':str(dependency),'sha256':sha(dependency)}],
        'inputs':['req_data'],'outputs':['rsp_data']}

def source_rtl(bits):
    # Independent physical arithmetic: synthesizable SV accumulator. Unlike
    # the fixture model, it uses wide SV addition, not C++ word/carry math.
    text=rtl(False).replace('[7:0]',f'[{bits-1}:0]')
    text=one(text,'  int due[0:3];',f'  logic [{bits-1}:0] accumulator;\n  int due[0:3];')
    text=one(text,'cycle<=0; n<=0; offer_wait<=0;','cycle<=0; n<=0; offer_wait<=0; accumulator<=0;')
    text=one(text,'words[count]=req_data;due[count]=cycle+latency;',
             'words[count]=accumulator+req_data; accumulator<=accumulator+req_data; due[count]=cycle+latency;')
    return text

def create(label,bits,decl,ok=True):
    folder=work/label;folder.mkdir();source=folder/'dut.sv';put(source,source_rtl(bits))
    proto=folder/'elastic.json';dump(proto,config(False));model=folder/'dpi.json';dump(model,decl)
    project=folder/'project';marker.unlink(missing_ok=True)
    r=run(cli,'project-ir','create',source,project,'--clk','clk','--rst','rst_n','--edge','posedge',
          '--rst_pol','low','--elastic',proto,'--dpi-model',model,label=label+'_create',ok=ok)
    assert not marker.exists(),('unapproved dynamic library constructor executed during project creation',label)
    if not ok:
        assert not project.exists() or not (project/'svut.project.json').exists();return None
    doc=json.loads(r.stdout);assert doc==json.loads((project/'svut.project.json').read_text())
    assert len(doc['obligations'])==1,doc['obligations']
    assert (project/'sim/svut_dpi_bridge.cpp').is_file()
    assert (project/'sim/svut_dpi_model_abi.h').is_file()
    assert 'svut_dpi_bridge.cpp' in (project/'sim/Makefile').read_text()
    assert 'f09_declared_rm' in (project/'tb/env/dut_rm.sv').read_text()
    assert 'f09_declared_rm' in (project/'tb/tests/tc_sanity.sv').read_text()
    return folder,project,source,model,doc

# Use the exact DPI header from the actual selected simulator, not a made-up
# lookalike header. --getenv is a query and doesn't run DUT or plugin.
root=run(verilator,'--getenv','VERILATOR_ROOT',label='verilator_root').stdout.strip()
svdpi=Path(root)/'include/vltstd';assert (svdpi/'svdpi.h').is_file(),svdpi

def build_host(label,project,probe):
    sim=project/'sim';exe=work/(label+'_host')
    run(args.cxx,'-std=c++17','-O2','-I'+str(svdpi),'-I'+str(sim),sim/'svut_dpi_bridge.cpp',HERE/probe,
        '-ldl','-pthread','-o',exe,label=label+'_host_build')
    return exe

def actual_sv(label,project):
    sim=project/'sim';obj=work/(label+'_obj')
    run(verilator,'--binary','--timing','-Wno-fatal','--timescale','1ns/1ps','-CFLAGS','-std=c++17',
        '-LDFLAGS','-ldl -pthread','-j','1','--top-module','dpi_model_oracle','--Mdir',obj,
        HERE/'dpi_model_oracle.sv',sim/'svut_dpi_bridge.cpp',label=label+'_oracle_build',timeout=400)
    marker.unlink(missing_ok=True);res=run(obj/'Vdpi_model_oracle',label=label+'_oracle_actual',cwd=sim)
    assert 'F09_DPI_SV_ORACLE PASS'in res.stdout and marker.exists()

# Valid model with a real declared dynamic dependency, actually referenced by
# create() and linked with relative $ORIGIN; mutation must not bypass proof.
depsrc=work/'dependency.cpp';put(depsrc,'extern "C" unsigned f09_fixture_dep(unsigned x){return x;}\n')
dep=work/'libf09dep.so';run(args.cxx,'-shared','-fPIC',depsrc,'-Wl,-soname,libf09dep.so','-o',dep,label='dependency_build')
normal=compile_model('normal',extra=['F09_DEPENDENCY'],dependencies=['-L'+str(work),'-lf09dep','-Wl,-rpath,$ORIGIN'])
normal_decl=declaration(normal,dependency=dep)
for name,alter in (
    ('duplicate_input',lambda d:d['inputs'].append('req_data')),
    ('wrong_direction',lambda d:d['outputs'].__setitem__(0,'req_data')),
    ('control_owned',lambda d:d['inputs'].__setitem__(0,'clk')),
    ('invalid_schema',lambda d:d.__setitem__('schema','svut.dpi-model.v77')),
    ('wrong_fingerprint',lambda d:d['library'].__setitem__('sha256','0'*64)),
    ('wrong_platform',lambda d:d['library'].__setitem__('platform','windows-x64')),
    ('undeclared_field',lambda d:d.__setitem__('command','not allowed')),
):
    rejected=copy.deepcopy(normal_decl);alter(rejected);create('reject_'+name,129,rejected,ok=False)
folder,project,source,model,doc=create('normal_case',129,normal_decl)
normal_project=project
# Source-only generation and schema review must preserve project bytes and
# must never execute the plugin, even if the chosen .so constructor has a side effect.
before=snapshot(project);marker.unlink(missing_ok=True)
preview=json.loads(run(cli,'project-ir','dpi-model',project,model,label='review_only').stdout)
assert preview['committed']is False and len(preview['review_digest'])==64
assert snapshot(project)==before and not marker.exists()
# Explicit approval is bound to exact declaration/library/dependency source.
# Mutating the declaration after preview must reject without project edits.
changed=folder/'changed.json';stale=copy.deepcopy(normal_decl);stale['signature']='other';dump(changed,stale)
run(cli,'project-ir','dpi-model',project,changed,'--accept',preview['review_digest'],label='review_stale',ok=False)
assert snapshot(project)==before and not marker.exists()
# Original full formal native TB: genuine static elaboration, not a fixture
# replacing RM. Actual dynamic backend follows below, with scoped syntax fixes.
run(sys.executable,'-B',repo/'benchmarks/lint.py',cwd=project/'sim',label='normal_full_l0')
exe=build_host('normal',project,'dpi_model_bridge_actual.cpp')
marker.unlink(missing_ok=True);run(exe,'normal',label='actual_fourstate_bridge',cwd=project/'sim');assert marker.exists()
actual_sv('normal',project)
# Genuine unmodified generated adapter code exercises each width. The test
# does not reuse output computed by DUT, nor merely assert fixture bits.
for width in (1,3,7,31,32,33,65,257,1024):
    lib=compile_model('width_'+str(width),bits=width)
    _,p,_,_,_=create('width_case_'+str(width),width,declaration(lib,bits=width))
    probe=build_host('width_'+str(width),p,'dpi_model_width_actual.cpp')
    run(probe,width,cwd=p/'sim',label='width_'+str(width)+'_actual')
# Missing/wrong plugin ABI, missing export, and plugin-returned errors are
# tested through real dynamic load and actual bridge status, not static ldd.
for macro in ('F09_BAD_ABI','F09_BAD_SIGNATURE','F09_NO_QUERY','F09_THROW_STEP','F09_STATUS_STEP','F09_BAD_PADDING'):
    stem=macro.lower();lib=compile_model(stem,extra=[macro]);_,p,_,_,_=create(stem+'_case',129,declaration(lib))
    badexe=build_host(stem,p,'dpi_model_bridge_actual.cpp')
    run(badexe,'step-error' if macro in ('F09_THROW_STEP','F09_STATUS_STEP','F09_BAD_PADDING')else'open-error',
        cwd=p/'sim',label=stem+'_actual')
# A valid query from a declared dependency must not impersonate the model's
# own missing exported ABI. This uses a genuine loader symbol collision.
fallback=work/'libf09fallback.so'
run(args.cxx,'-std=c++11','-fPIC','-shared','-I'+str(repo/'native'),HERE/'dpi_model_fixture.cpp',depsrc,'-Wl,-soname,libf09fallback.so','-o',fallback,label='dependency_export_build')
noquery=compile_model('no_query_with_dep',extra=['F09_NO_QUERY','F09_DEPENDENCY'],dependencies=['-L'+str(work),'-lf09fallback','-Wl,-rpath,$ORIGIN'])
dynamic=run('readelf','-d',noquery,label='dependency_export_needed').stdout
assert re.search(r'NEEDED.*\[libf09fallback\.so\]',dynamic),dynamic
_,p,_,_,_=create('no_query_with_dep_case',129,declaration(noquery,dependency=fallback))
collision=build_host('no_query_with_dep',p,'dpi_model_bridge_actual.cpp')
result=run(collision,'open-error',cwd=p/'sim',label='dependency_export_collision_actual')
assert 'ABI_EXPORT_ORIGIN' in result.stdout,result.stdout
# Omitted real user dependency is rejected before any model constructor.
_,p,_,_,_=create('undeclared_dependency_case',129,declaration(normal))
missing_dep=build_host('undeclared_dependency',p,'dpi_model_bridge_actual.cpp');marker.unlink(missing_ok=True)
result=run(missing_dep,'open-error',cwd=p/'sim',label='undeclared_dependency_actual')
assert 'DEPENDENCY_UNDECLARED' in result.stdout and not marker.exists()
# A genuine loaded instance detects later in-place file mutation and cannot
# advance its golden state under stale bytes. Restore only our fixture file.
owned=normal.read_bytes()
try:run(exe,'midlife-change',normal,cwd=normal_project/'sim',label='loaded_model_mutation_actual')
finally:normal.write_bytes(owned)
assert normal_decl['library']['sha256']==sha(normal)
# Runtime library and dependency mutations cannot load unreviewed bytes.
for target in (normal,dep):
    original=target.read_bytes();backup=target.with_suffix('.backup');target.rename(backup)
    try:
        marker.unlink(missing_ok=True);run(exe,'open-error',cwd=normal_project/'sim',label=target.stem+'_missing_actual')
        assert not marker.exists()
        target.write_bytes(original+b'changed')
        run(exe,'open-error',cwd=normal_project/'sim',label=target.stem+'_modified_actual')
        assert not marker.exists()
    finally:
        target.unlink(missing_ok=True);backup.rename(target)
    assert sha(target)==hashlib.sha256(original).hexdigest()
# Dynamic real generated RM path: only documented compatibility edits to the
# old P08 event wait/ref syntax and driver idle scheduling, never the F09
# class, bridge, DUT, observed values, monitor semantics, SCB or verdict.
project=normal_project;env=project/'tb/env';runtime=work/'formal-adapted';shutil.copytree(env,runtime)
replace(runtime/'dut_monitor.sv','-> vif.mon_step_ev;','-> mon_step_ev;',1)
replace(runtime/'dut_rm.sv','@(vif.mon_step_ev)','@(mon_step_ev)',2)
replace(runtime/'dut_rm.sv','const ref dut_txn win','input dut_txn win',1)
replace(runtime/'dut_driver.sv','            #0;','            #1ps;',1)
for name in ('dut_if.sv','dut_scb.sv','dut_protocol.sv','dut_txn.sv'):
    assert (runtime/name).read_bytes()==(env/name).read_bytes()
h=bench(False).replace('logic [7:0] data','logic [128:0] data')
h=one(h,'    dut_rm_comb rm;','    f09_declared_rm rm;')
h=one(h,'        if(!$value$plusargs("CASE=%s",scenario))$fatal(1,"Missing CASE");','        if(!$value$plusargs("CASE=%s",scenario))scenario="normal";')
h=one(h,'            repeat(n) begin\n                item=new();\n                item.req_data=8\'h55; // Equal payloads test ordered-mode honesty.',
    '''            for(int i=0;i<n;i++) begin
                if(scenario=="reset_model"&&i==2)begin
                    repeat(20) @(negedge clk);
                    pins.rst_n=0;mon.on_reset();scb.on_reset();rm.on_reset();
                    @(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
                end
                item=new();
                case(i%3)
                  0:item.req_data=129'h0ffffffffffffffffffffffffffffffff;
                  1:item.req_data=129'd1;
                  2:item.req_data=129'h100000000000000000000000000000003;
                endcase''')
h=one(h,'    always #5 clk=~clk;','''    always #5 clk=~clk;
    always @(posedge clk) if(!pins.is_reset_active()) begin
        if(pins.req_valid===1'b1&&pins.req_ready===1'b1)$display("[F09_WIRE_IN] %b",pins.req_data);
        if(pins.rsp_valid===1'b1&&pins.rsp_ready===1'b1)$display("[F09_WIRE_OUT] %b",pins.rsp_data);
    end''')
h=one(h,'        dut_scb::end_events();','        rm.close_model();\n        dut_scb::end_events();')
harness=work/'generated_rm_harness.sv';put(harness,h);obj=work/'actual_rm_obj';sim=project/'sim'
run(verilator,'--binary','--timing','-Wno-fatal','--timescale','1ns/1ps','-CFLAGS','-std=c++20',
    '-LDFLAGS','-ldl -pthread','-j','1','--top-module','p08_dynamic','--Mdir',obj,'-I'+str(runtime),
    source,harness,sim/'svut_dpi_bridge.cpp',label='generated_rm_actual_build',timeout=420)
actual=obj/'Vp08_dynamic'
inputs=[(1<<128)-1,1,(1<<128)+3];mask=(1<<129)-1
for case,extra,verdict in [('normal',[],'COMPLETE'),('corrupt',['+CORRUPT'],'FAIL'),('reset_model',[],'COMPLETE')]:
    command=[actual,'+CASE='+case,'+N=3','+SVUT_EVENT_RUN=f09run','+SVUT_EVENT_TASK=f09_'+case,*extra]
    marker.unlink(missing_ok=True);r=run(*command,cwd=sim,label='generated_rm_'+case)
    assert marker.exists()
    physical_in=[int(x,2)for x in re.findall(r'\[F09_WIRE_IN\] ([01]+)',r.stdout)]
    physical_out=[int(x,2)for x in re.findall(r'\[F09_WIRE_OUT\] ([01]+)',r.stdout)]
    assert physical_in==inputs and len(physical_out)==3,(case,physical_in,physical_out)
    state=0;expected=[]
    for i,x in enumerate(inputs):
        if case=='reset_model'and i==2:state=0
        state=(state+x)&mask;expected.append(state)
    assert physical_out==([x^1 for x in expected]if case=='corrupt'else expected)
    comparisons=[e for e in rows(r.stdout)if e['event']=='COMPARE'and e['field']=='rsp_data']
    assert len(comparisons)==3 and [int(e['expected'],2)for e in comparisons]==expected
    assert all(e['width']==129 and e['compare_mask']=='1'*129 for e in comparisons)
    assert [e['result']for e in comparisons]==(['DIFF']*3 if case=='corrupt'else['MATCH']*3)
    logfile=evidence/('generated_rm_'+case+'.raw');put(logfile,r.stdout)
    audit=json.loads(run(cli,'audit',logfile,'--json','--event-window',label='generated_rm_'+case+'_audit',ok=verdict=='COMPLETE').stdout)
    assert audit['verdict']==verdict,audit
    assert audit['elastic']['accepted']==audit['elastic']['completed']==3
    assert sum(x['required']for x in audit['obligations'])==3
    assert sum(x['checked']for x in audit['obligations'])==3
    assert audit['f09']['complete'] and not audit['f09']['tool_error'] and audit['f09']['accepted']==3 and audit['f09']['steps']==3
    assert audit['f09']['created']==audit['f09']['closed']==1 and audit['f09']['resets']==(2 if case=='reset_model'else 1)
    if case=='normal':
        normal_log=logfile
        # Negative only: remove actual receipt bytes without modifying the
        # real successful E03/field output. Detached partial receipt must
        # not be accepted. Full suppression is tested with bound Context.
        altered=evidence/'missing_step.raw';removed=False;kept=[]
        for line in r.stdout.splitlines(keepends=True):
            if not removed and line.startswith('[SVUT_DPI_V1] ')and json.loads(line.split(' ',1)[1])['op']=='STEP':removed=True;continue
            kept.append(line)
        assert removed;put(altered,''.join(kept))
        run(cli,'audit',altered,'--json',label='partial_receipt_rejected',ok=False)
# Actual generated SV RM cannot proceed if its reviewed plugin disappears.
backup=normal.with_suffix('.tool_error_backup');normal.rename(backup)
try:
    marker.unlink(missing_ok=True)
    failed=run(actual,'+CASE=normal','+N=3','+SVUT_EVENT_RUN=f09run','+SVUT_EVENT_TASK=f09_missing',cwd=sim,label='generated_rm_missing_tool_error',ok=False)
    assert '[SVUT_DPI_TOOL_ERROR] CODE=' in failed.stdout and not marker.exists()
    missing_log=evidence/'generated_rm_missing.raw';put(missing_log,failed.stdout)
    r=json.loads(run(cli,'audit',missing_log,'--json',label='generated_rm_missing_audit',ok=False).stdout)
    assert r['f09']['tool_error'] and r['verdict']!='COMPLETE'
finally:backup.rename(normal)
if args.ui_fixture:
    dump(args.ui_fixture.resolve(),{'project':str(normal_project),'source':str(source),'protocol':str(folder/'elastic.json'),'config':str(model),'raw':str(normal_log),'tool_error_raw':str(missing_log)})
print('F09 generated DPI/SV oracle, 1..1024 four-state host, strict negatives and actual P08 RM/SCB integration PASS')
