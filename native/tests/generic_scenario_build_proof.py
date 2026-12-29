"""S13 stale-artifact acceptance tests using a fake compiler/backend ONLY.
The compiler stub verifies that the real native build-provenance gate executes
before the backend; this is not evidence of real SV or formal F06 results.
"""
import json, os, pathlib, shutil, subprocess, sys, tempfile, time
cli=pathlib.Path(sys.argv[1]).resolve()

def run(*args,cwd=None,ok=True,env=None):
    r=subprocess.run(list(map(str,args)),cwd=cwd,env=env,text=True,capture_output=True,timeout=45)
    assert (r.returncode==0)==ok,(args,r.returncode,r.stdout,r.stderr)
    return r

def put(p,text):p.write_text(text,encoding='utf-8')
def exe(p,text):put(p,text);p.chmod(0o755)
with tempfile.TemporaryDirectory(prefix='s13-build-proof-')as td:
    root=pathlib.Path(td);source=root/'test.sv';header=root/'outer.svh';leaf=root/'value.svh';project=root/'project'
    # Literal compilation data is an E02-only dependency not present in the
    # older S13 `include graph; changing its bytes must still fail replay.
    literal=root/'literal.memh';put(literal,'01\n')
    put(source,'`include "outer.svh"\nmodule prov(input logic clk,rst_n,input logic [7:0] a, output logic [7:0] y); logic [7:0] words[0:0]; initial $readmemh("'+str(literal)+'",words); assign y=a+`VALUE; endmodule\n')
    put(header,'`include "value.svh"\n');put(leaf,'`define VALUE 1\n')
    def create():run(cli,'project-ir','create',source,project,'-m','prov','--clk','clk','--rst','rst_n','--rst_pol','low')
    create();sim=project/'sim';stim=root/'stim.stim';put(stim,'pin.a=7\nidle=1\n')
    def bundle(name):
        out=root/(name+'-bundle');run(cli,'scenario',stim,'--project',project,'-o',out,'--seed','00042');return out
    b=bundle('initial');receipt=sim/'.svut-scenario-build.json';cache=sim/'.uvs-key';native=sim/'.svut-cache-manifest.json';backend=sim/'uvsim'
    # The fake compiler really publishes a different executable each time; the
    # gate must distinguish compile attempts and preflight backend invocations.
    stub=root/'stub.py';exe(stub,'#!'+sys.executable+'\n'+'''import json, pathlib, sys
with open("ran", "a") as out: out.write("ran\\n")
a=dict(x.split("=",1) for x in sys.argv if x.startswith("+SVUT_SCENARIO_") and "=" in x)
def val(k):return a["+SVUT_SCENARIO_"+k]
with open(val("AUDIT"),"w")as f:json.dump(dict(schema="svut.scenario.run.v1",layout_sha256=val("LAYOUT"),runtime_fnv64=val("HASH"),rows=int(val("ROWS")),ticks=int(val("ROWS")),accepted=0),f)
''')
    compiler=root/'compiler';exe(compiler,'#!'+sys.executable+'\n'+f'''import pathlib,sys,time
with open("builds","a") as f:f.write("built\\n")
if pathlib.Path("fail").exists():sys.exit(9)
if pathlib.Path("noop").exists():sys.exit(0)
p=pathlib.Path("uvsim");p.write_bytes(pathlib.Path({str(stub)!r}).read_bytes()+b"# "+str(time.time_ns()).encode()+b"\\n");p.chmod(0o755)
''')
    def comp(*extra,ok=True):return run('make','comp',f'UVS={compiler}',f'SVUT={cli}',*extra,cwd=sim,ok=ok)
    def count(name):
        p=sim/name;return len(p.read_text().splitlines())if p.exists()else 0
    def launch(name,bundle,ok=True,explicit=False,env=None):
        audit=root/(name+'.json');previous=count('ran');args=['--sim',backend]if explicit else []
        r=run(cli,'scenario','run',project,bundle,'--audit',audit,*args,ok=ok,env=env)
        if ok:
            assert count('ran')==previous+1
            d=json.loads(audit.read_text());assert d['qualification']=='stimulus_only' and d['scenario_seed']=='00042' and d['backend_seed_observed']is None
            assert d['build_profile']==('explicit_external_harness'if explicit else'canonical_stamped_uvs')
            assert (d['build_graph_sha256']is None)==explicit
            assert d['backend_seed_requested']==(None if explicit else'00042')
            trust=d['trustIdentity'];origin=trust['origin']
            assert trust['schema']=='svut.trust.run.v1' and origin['schema']=='svut.trust.v1'
            assert origin['source']=='scenario' and len(origin['categories']['scenario'])==64
            assert len(trust['proof_sha256'])==64
            if explicit:assert not trust['verified'],trust
            else:assert trust['build']['verified'] and trust['build']['input_key']==json.loads(receipt.read_text())['cache_key'],trust
        else:assert not audit.exists() and count('ran')==previous,(name,r.stdout,r.stderr)
        return r
    comp();assert receipt.is_file() and cache.is_file() and native.is_file() and count('builds')==1
    launch('fresh',b)
    # Compile happened inside generated Make with its exported LD_LIBRARY_PATH.
    # Standalone scenario execution has a distinct runtime environment; it
    # must retain the original compile proof, not re-key it as a new compile.
    runtime=root/'runtime-only-lib';runtime.mkdir()
    env={**os.environ,'LD_LIBRARY_PATH':str(runtime)+os.pathsep+os.environ.get('LD_LIBRARY_PATH','')}
    launch('different_runtime_env',b,env=env)
    fresh_trust=json.loads((root/'fresh.json').read_text())['trustIdentity']
    runtime_trust=json.loads((root/'different_runtime_env.json').read_text())['trustIdentity']
    assert fresh_trust['build']==runtime_trust['build']
    assert fresh_trust['origin']['categories']['defines']!=runtime_trust['origin']['categories']['defines']
    # Missing/corrupt native manifest cannot be replaced by old S13 proof and
    # legacy stamp. Restore only the actual unchanged proof, not a synthetic one.
    saved_native=native.read_bytes();native.unlink()
    launch('missing_e02_manifest',b,False);native.write_bytes(saved_native)
    changed=json.loads(saved_native);changed['manifest']['inputs']['tool']['sha256']='0'*64
    put(native,json.dumps(changed));launch('damaged_e02_manifest',b,False);native.write_bytes(saved_native)
    # Source and old strict scenario snapshot unchanged, but literal memory
    # input changed under the same size/mtime. Actual backend must not start.
    original_literal=literal.read_bytes();stat=literal.stat()
    literal.write_bytes(b'02\n');os.utime(literal,ns=(stat.st_atime_ns,stat.st_mtime_ns))
    launch('literal_memory_changed',b,False)
    literal.write_bytes(original_literal);os.utime(literal,ns=(stat.st_atime_ns,stat.st_mtime_ns))
    launch('literal_memory_restored',b)
    assert count('builds')==1
    # Same compiled executable, different actual bound source/layout/MEMH.
    # Only the scenario category need change; never upgrade stimulus replay.
    original=(root/'fresh.json').read_bytes()
    put(stim,'pin.a=8\nidle=1\n');b_changed=bundle('changed_scene')
    launch('changed_scene',b_changed)
    first=json.loads(original)['trustIdentity']['origin']
    next_=json.loads((root/'changed_scene.json').read_bytes())['trustIdentity']['origin']
    assert first['version']!=next_['version'] and first['categories']['scenario']!=next_['categories']['scenario']
    assert all(first['categories'][k]==next_['categories'][k] for k in first['categories'] if k!='scenario')
    assert (root/'fresh.json').read_bytes()==original
    put(stim,'pin.a=7\nidle=1\n')
    comp();comp('LOG_DIR=log/run-1');comp('LOG_DIR=log/run-2');assert count('builds')==1
    receipt.unlink();launch('stamp_only',b,False)
    (sim/'noop').touch();comp(ok=False);assert not receipt.exists() and not cache.exists();(sim/'noop').unlink()
    comp();assert count('builds')==3;launch('rebuild',b)
    old=backend.read_bytes();stat=backend.stat();backend.write_bytes(old.replace(b'# ',b'#X',1));os.utime(backend,ns=(stat.st_atime_ns,stat.st_mtime_ns))
    launch('binary_replaced',b,False);comp();launch('new_binary',b)
    # Even an accepted edit/new layout cannot certify the stale compiled model.
    rm=project/'tb/env/dut_rm.sv';put(rm,rm.read_text()+'\n// actual RM source revision S13\n');run(cli,'sync',project,'--accept-disk','--save');b2=bundle('rm_new')
    launch('stale_rm_new_layout',b2,False);comp();launch('new_rm',b2)
    # Recreate actual canonical reviewed IR at the same path with a new nested
    # header and actual *same* port widths. Carry forward the old compiler stamp
    # and executable deliberately, then check a newly compiled vector layout.
    def new_project_with_stale_artifact(name,mutate):
        oldfolder=root/(name+'-old');project.rename(oldfolder);mutate();create()
        for file in ('uvsim','.uvs-key','.svut-scenario-build.json','.svut-cache-manifest.json'):
            shutil.copy2(oldfolder/'sim'/file,sim/file)
        return bundle(name)
    b3=new_project_with_stale_artifact('header_new',lambda:put(leaf,'`define VALUE 2\n'))
    launch('stale_header_new_layout',b3,False);comp();launch('new_header',b3)
    # Real Make compile define configuration changes. Review the changed
    # Makefile using the same canonical editor sync transaction.
    make=sim/'Makefile';put(make,make.read_text().replace('DEFINES        ?=','DEFINES        ?= EXTRA=1'))
    run(cli,'sync',project,'--accept-disk','--save');b4=bundle('define_new')
    launch('stale_define_new_layout',b4,False);comp();launch('new_define',b4)
    # A same-name header in a second include directory has real ambiguity;
    # the historical first-match cache may still hit, but cannot confer a
    # canonical S13 proof. Exercise both parent-vs-dir and dir-vs-dir.
    alt=root/'headers';alt.mkdir();includes='INC_DIRS='+str(alt)
    comp(includes);assert receipt.exists();launch('unique_header',b4)
    alternate=alt/'value.svh';put(alternate,'`define VALUE 99\n')
    launch('ambiguous_parent_header',b4,False)
    receipt.unlink();comp(includes);assert not receipt.exists()
    launch('ambiguous_parent_no_promotion',b4,False)
    alternate.unlink();comp(includes);assert receipt.exists();launch('unambiguous_again',b4)
    duplicate=alt/'tc_sanity.sv';put(duplicate,'// different same-name class include in another search directory\n')
    launch('ambiguous_search_dir',b4,False)
    receipt.unlink();comp(includes);assert not receipt.exists()
    launch('ambiguous_search_no_promotion',b4,False)
    duplicate.unlink();comp();assert receipt.exists();launch('unique_dirs_again',b4)

    # Old executable reused through an explicit --sim remains deliberately
    # lower qualification, never stamped proof or a fabricated backend seed.
    receipt.unlink();launch('explicit_harness',b4,explicit=True)
    comp();assert receipt.exists();(sim/'fail').touch();comp('DEFINES=EXTRA=2',ok=False)
    assert not receipt.exists();(sim/'fail').unlink()
    # Unproven C/DPI header closure never gets a formal S13 build stamp.
    c=root/'foreign.c';put(c,'int foo(void){return 1;}\n');comp('DPI_SRCS='+str(c));assert not receipt.exists()
    launch('unproved_dpi',b4,False)
print('S13 canonical build identity mock-gate proof: fresh/cache/rebuild/header/RM/define/binary/ambiguous include/legacy/DPI and explicit qualification PASS (not real simulator proof)')
