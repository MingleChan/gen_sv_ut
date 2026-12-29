#!/usr/bin/env python3
"""Actual backend preflight must not certify a DUT or change the project."""
import hashlib, json, pathlib, subprocess, sys, tempfile

exe, cc, vvp = (str(pathlib.Path(x).resolve()) for x in sys.argv[1:4])
with tempfile.TemporaryDirectory(prefix='svut-on01-backend-') as td:
    root=pathlib.Path(td)
    rtl=root/'retained-input.sv'
    rtl.write_text('module retained(input logic clk); endmodule\n', encoding='utf-8')
    def snapshot():
        return {str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest()
                for p in root.rglob('*') if p.is_file()}
    before=snapshot()
    def probe(compiler=cc,runtime=vvp,level='L1'):
        cmd=[exe,'backend','probe','--iverilog',compiler,'--vvp',runtime,'--require',level]
        result=subprocess.run(cmd,cwd=root,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,timeout=30)
        print(json.dumps({'argv':cmd,'exit':result.returncode,'stdout':result.stdout,'stderr':result.stderr},ensure_ascii=False))
        assert snapshot()==before, 'read-only tool probe wrote to the working project'
        doc=json.loads(result.stdout)
        assert doc['schema']=='svut.backend.probe.v1' and doc['formal_signoff'] is False
        assert doc['execution']=='NOT_STARTED', 'preflight is not a DUT execution'
        return result.returncode, doc
    rc, live=probe()
    assert rc==0 and live['ready'] and live['backend']['qualification']=='LIMITED'
    for kind,path in [('compiler',cc),('runtime',vvp)]:
        data=live['backend'][kind]
        assert pathlib.Path(data['path']).samefile(path)
        assert data['version']=='12.0'
        assert data['sha256']==hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()
    rc, missing=probe(str(root/'no-compiler'),vvp)
    assert rc!=0 and not missing['ready'] and 'compiler' in missing['reason'].lower()
    rc, missing=probe(cc,str(root/'no-runtime'))
    assert rc!=0 and not missing['ready'] and 'runtime' in missing['reason'].lower()
    rc, unsupported=probe(level='L3')
    assert rc!=0 and not unsupported['ready']
    rc, again=probe()
    assert rc==0 and again['ready'] and live['backend']==again['backend'] and snapshot()==before
