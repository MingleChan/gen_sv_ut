#!/usr/bin/env python3
"""UX00 read-only dispatcher probes and disposable fixture executions; not 92-feature acceptance."""
import os, pathlib, hashlib, subprocess, json, sys, tempfile
from shutil import which
cli=pathlib.Path(sys.argv[1]).resolve()
top=pathlib.Path(subprocess.check_output(['git','rev-parse','--show-toplevel'],text=True).strip())
def h(path):return hashlib.sha256(path.read_bytes()).hexdigest()
print('source',subprocess.check_output(['git','-C',str(top),'rev-parse','HEAD'],text=True).strip(),'CLI sha256',h(cli))
with tempfile.TemporaryDirectory(prefix='svut-ux00-probe-') as tmp:
    root=pathlib.Path(tmp)
    def run(args,allowed=(0,),target=None):
        cmd=[str(cli),*map(str,args)] if target is None else [str(target),*map(str,args)]
        s=subprocess.run(cmd,cwd=tmp,capture_output=True,timeout=120)
        def clean(raw):
            s=raw.decode(errors='backslashreplace').replace(str(top),'<source>').replace(str(cli),'<svut>').replace(tmp,'<scratch>')
            for tool in ('iverilog','vvp'):
                p=which(tool)
                if p:s=s.replace(p,tool)
            return s
        print('$', ('svut' if target is None else 'python3'), ' '.join(clean(str(a).encode()) for a in args),'[exit='+str(s.returncode)+']')
        print(clean(s.stdout+s.stderr))
        if s.returncode not in allowed: raise SystemExit('unexpected exit')
        return s
    run(['--version']); run(['--help']); run(['blueprint','list']); run(['ai','capabilities'])
    run(['code-coverage','capabilities']); run(['vectors','--help']);run(['scenario','--help'])
    run(['bind','--help'])
    run(['backend','matrix']);run(['backend','declare','unrecognized-engine','--version','0.1','--require','L3'],(1,2))
    # Empty receiver input and untrusted/no-record workflows must stay distinct from real receipts.
    (root/'empty').mkdir()
    run(['evidence','verify','empty'],(1,2))
    (root/'orphan.log').write_text('[TB_TOP] SIMULATION PASS\n',encoding='utf-8')
    r=run(['audit','orphan.log','--json'],(0,1))
    j=json.loads(r.stdout)
    assert j['judgment']['formal_pass'] is False
    run(['audit','orphan.log','--junit'],(0,1))
    # Existing typed source, normal and faulty physical signals. No project/template mutations in our checkout.
    iv=which('iverilog');vvp=which('vvp')
    if iv and vvp:
        run([top/'native/tests/table_check.py',cli,iv,vvp],target=sys.executable)
    else:
        print('table_check contract NOT RUN: Icarus or vvp not available')
    print('END; selective baseline probes only. No claim of GUI or formal qualification.')
