"""E07 actual native Icarus compiler cache graph, not a mock or formal UVS stamp."""
import json,pathlib,shutil,subprocess,sys,tempfile
cli,compiler,base,vvp=map(lambda p:pathlib.Path(p).resolve(),sys.argv[1:])
def run(args,cwd):
    r=subprocess.run(list(map(str,args)),cwd=cwd,capture_output=True,text=True,timeout=90)
    assert r.returncode==0,(args,r.returncode,r.stdout,r.stderr)
    return r.stdout
with tempfile.TemporaryDirectory(prefix='e07-physical-cache-') as tmp:
    root=pathlib.Path(tmp); aux=root/'ivl';shutil.copytree(base,aux);work=root/'sim';work.mkdir()
    src=work/'actual.sv';src.write_text('module svut_e07_light; initial begin $display("E07_VALUE=8"); $finish; end endmodule\n')
    cmd=[cli,'uvs','compile',compiler,'-B',aux,'-g2012','-s','svut_e07_light','-o','uvsim',src]
    def decision(extra=()):
        run(cmd+list(extra),work)
        return json.loads(run([cli,'cache','explain',work],work))
    a=decision();assert a['decision']=='REBUILT' and a['current']['complete'],a
    assert 'E07_VALUE=8' in run([vvp,'-M',aux,work/'uvsim'],work)
    b=decision();assert b['decision']=='HIT' and a['current']['key']==b['current']['key'],b
    assert not (work/'.svut-scenario-build.json').exists(),'light compiler must not create formal proof'
    src.write_text(src.read_text().replace('VALUE=8','VALUE=33'))
    c=decision();assert c['decision']=='REBUILT' and c['current']['key']!=a['current']['key'],c
    assert 'E07_VALUE=33' in run([vvp,'-M',aux,work/'uvsim'],work)
    # A real toolchain asset identity mutation must invalidate the graph,
    # even though this unused target is not chosen by the current compiler.
    f=aux/'null.conf';f.write_bytes(f.read_bytes()+b'\n')
    d=decision();assert d['decision']=='REBUILT' and d['current']['key']!=c['current']['key'],d
    # Unsupported compile options are never assigned a reusable cache key.
    bad=decision(['-Wall']);assert bad['decision']=='REBUILT_UNPROVEN' and not bad['current']['complete'] and not bad['current']['key'],bad
    e=decision();assert e['decision']=='REBUILT' and e['current']['key']==d['current']['key'],e
    # No script with the same basename is mistaken for the direct physical compiler.
    import os,shlex
    if os.name=='posix':
        fake=root/'iverilog';fake.write_text('#!/bin/sh\nexec '+shlex.quote(str(compiler))+' "$@"\n');fake.chmod(0o755)
        wrapped=list(cmd);wrapped[3]=fake;run(wrapped,work)
        w=json.loads(run([cli,'cache','explain',work],work));assert w['decision']=='REBUILT_UNPROVEN' and not w['current']['complete'],w
        # An unreviewed symlink among the toolchain components also refuses proof.
        (aux/'extra-link.conf').symlink_to(aux/'null.conf');unproven=decision();assert unproven['decision']=='REBUILT_UNPROVEN',unproven
        (aux/'extra-link.conf').unlink();assert decision()['decision']=='REBUILT'
    print('E07 physical Icarus compile cold/warm/source/ivl asset/unknown flag actual cache PASS')
