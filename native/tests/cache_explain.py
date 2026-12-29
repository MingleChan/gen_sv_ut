"""E02 production compile cache / actual compiler artifact / evidence tests."""
import hashlib
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import time

CLI=Path(sys.argv[1]).resolve()
ROOT=Path(__file__).resolve().parents[2]

def run(args,cwd,ok=True,env=None):
    p=subprocess.run(list(map(str,args)),cwd=cwd,env=env,text=True,capture_output=True,timeout=45)
    assert (p.returncode==0)==ok,(args,p.returncode,p.stdout,p.stderr)
    return p

def write(p,text,mode=None):
    p.parent.mkdir(parents=True,exist_ok=True)
    p.write_text(text)
    if mode:p.chmod(mode)
def change_same_time(p,old,new):
    assert len(old)==len(new)
    st=p.stat(); data=p.read_bytes()
    assert old in data and len(data.replace(old,new))==len(data)
    p.write_bytes(data.replace(old,new));os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))

with tempfile.TemporaryDirectory(prefix="e02-中文 空格 ") as td:
    root=Path(td)
    rtl=root/"alu design.sv";rtl.write_bytes((ROOT/"examples/demo_alu.sv").read_bytes())
    project=root/"generated project"
    run([CLI,"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low","-P","W=13"],root)
    sim=project/"sim"
    # Actual nested filelist, RTL/header dependency and C/DPI nested header.
    extra=project/"rtl/extra includes"
    write(extra/"helper.sv",'`include "h1.svh"\nmodule e02_helper; reg [7:0] words[0:0]; initial $readmemh("../rtl/fixed.memh",words); endmodule\n')
    literal=project/"rtl/fixed.memh";write(literal,"01\n")
    write(extra/"h1.svh",'`include "h2.svh"\n')
    svh=extra/"h2.svh";write(svh,'`define E02_V 1\n')
    nested=project/"rtl/nested file.f";write(nested,'"extra includes/helper.sv"\n')
    rtl_list=project/"rtl/rtl.f"
    rtl_list.write_text(rtl_list.read_text()+'\n-F "../rtl/nested file.f"\n')
    model=project/"model"
    write(model/"model.c",'''#include "model.h"
extern long write(int,const void*,unsigned long);
extern int open(const char*,int,...);
extern long read(int,void*,unsigned long);
extern int close(int);
int main(int argc,char** argv) {
 char line[]="model=0 vector=0\\n"; line[6]='0'+MODEL_VALUE;
 if(argc>1){int fd=open(argv[1],0);if(fd<0)return 2;
 if(read(fd,&line[15],1)!=1)return 3;close(fd);}
 write(1,line,sizeof(line)-1);return 0;
}
''')
    write(model/"include/model.h",'#include <nested/detail.h>\n')
    h=model/"include/nested/detail.h";write(h,"#define MODEL_VALUE 1\n")
    tool=sim/"compiler";write(tool,'''#!/bin/sh
echo attempt >> attempts
if test -f slow; then
  : > entered
  sleep 1
fi
test ! -f noop || exit 0
test ! -f fail || exit 7
cc -I../model/include ../model/model.c -o uvsim
# tool A
''',0o700)
    args=["./compiler","-sv","-top","tb_top","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f",
          "-CFLAGS","-I../model/include", "../model/model.c","-logfile","log/one.log"]
    attempts=lambda: len((sim/"attempts").read_text().splitlines()) if (sim/"attempts").exists() else 0
    def receipt(expected):
        r=json.loads(run([CLI,"cache","explain",sim],sim).stdout)
        assert r["schema"]=="svut.cache.decision.v1",r
        assert r["decision"]==expected,r
        assert r["decision_id"] and r["first_change"]==(r["differences"][0] if r["differences"] else None),r
        assert json.loads(run([CLI,"cache","explain",sim,"--decision",r["decision_id"]],sim).stdout)==r
        run([CLI,"cache","explain",sim,"--decision","wrong"],sim,False)
        return r
    def compile(expects,expect_attempts,cmd=None,ok=True,env=None):
        p=run([CLI,"uvs","compile",*(cmd or args)],sim,ok,env)
        assert attempts()==expect_attempts,(p.stdout,p.stderr,attempts(),expect_attempts)
        result=receipt(expects)
        markers=[json.loads(line.split(" ",1)[1]) for line in p.stdout.splitlines() if line.startswith("[SVUT_CACHE_V1] ")]
        assert len(markers)==1 and markers[0]["decision_id"]==result["decision_id"]and markers[0]["decision"]==expects,(p.stdout,result)
        return result
    a=compile("REBUILT",1)
    assert a["current"]["schema"]=="svut.cache.inputs.v1" and a["current"]["complete"],a
    material=a["current"]["inputs"]
    assert material["tool"]["sha256"]==hashlib.sha256(tool.read_bytes()).hexdigest(),material
    assert str(nested.resolve()) in material["filelists"]
    assert str(svh.resolve()) in material["sources"] and str(h.resolve()) in material["sources"]
    assert material["sources"][str(h.resolve())]["kind"]=="dpi_header"
    assert material["sources"][str(literal.resolve())]["kind"]=="compile_data"
    assert material["parameters"]["active_values"]=={"W":"13"},material
    vector=root/"runtime vector.memh";write(vector,"1")
    assert "model=1 vector=1" in run([sim/"uvsim",vector,"+SEED=011"],sim).stdout
    write(vector,"2")
    hit=compile("HIT",1,[*args[:-1],"log/two.log"])
    assert hit["current"]["key"]==a["current"]["key"] and hit["differences"]==[],hit
    # Later decisions cannot change the exact historical receipt.
    assert json.loads(run([CLI,"cache","explain",sim,"--decision",a["decision_id"]],sim).stdout)==a
    assert "model=1 vector=2" in run([sim/"uvsim",vector,"+SEED=099"],sim).stdout
    # Actual C/DPI source includes transitive header. Same size + restored
    # mtime must force compilation and new executable behavior.
    change_same_time(h,b"VALUE 1",b"VALUE 2")
    out=compile("REBUILT",2)
    assert str(h.resolve()).replace("~","~0").replace("/","~1") in out["first_change"]["field"],out
    assert "model=2 vector=2" in run([sim/"uvsim",vector],sim).stdout
    change_same_time(svh,b"V 1",b"V 2")
    changed_args=[*args,"-define","E02_OPT=7"]
    out=compile("REBUILT",3,changed_args)
    paths=[change["field"] for change in out["differences"]]
    assert any("compile_args" in p for p in paths) and any("macros" in p for p in paths) and any("h2.svh" in p for p in paths),out
    assert all("before" in x and "after" in x for x in out["differences"]),out
    assert compile("HIT",3,changed_args)["differences"]==[]
    change_same_time(tool,b"tool A",b"tool B")
    out=compile("REBUILT",4,changed_args)
    assert "tool" in out["first_change"]["field"],out
    # Old binary replaced while restoring timestamps; no warm hit.
    old=(sim/"uvsim").stat()
    with (sim/"uvsim").open("ab") as f:f.write(b"tamper")
    os.utime(sim/"uvsim",ns=(old.st_atime_ns,old.st_mtime_ns))
    out=compile("REBUILT",5,changed_args)
    assert out["reason"]=="BINARY_CHANGED",out
    # Corrupted manifest cannot manufacture a hit even with existing stamp.
    m=sim/".svut-cache-manifest.json";d=json.loads(m.read_text());d["manifest"]["inputs"]["tool"]["sha256"]="0"*64;m.write_text(json.dumps(d))
    out=compile("REBUILT",6,changed_args)
    assert out["reason"]=="INVALID_PREVIOUS_MANIFEST",out
    # Ambiguous dependency and unknown compiler option may execute, but no
    # reusable proof. Even this unproven path must reject a no-op compiler.
    unknown=[*changed_args,"-unknown-option"]
    out=compile("REBUILT_UNPROVEN",7,unknown)
    assert not out["current"]["complete"] and out["current"]["unproven"],out
    compile("REBUILT_UNPROVEN",8,unknown)
    (sim/"noop").touch()
    out=compile("ERROR",9,unknown,False)
    assert "fresh executable" in out["error"] and not (sim/".uvs-key").exists(),out
    (sim/"noop").unlink()
    compile("REBUILT",10,changed_args)
    # Lock attempts while actual compiler is producing new output must not
    # overlap or overwrite another build's evidence.
    (sim/"slow").touch();change_same_time(h,b"VALUE 2",b"VALUE 3")
    first=subprocess.Popen(list(map(str,[CLI,"uvs","compile",*changed_args])),cwd=sim,text=True,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    limit=time.monotonic()+10
    while not (sim/"entered").exists() and time.monotonic()<limit: time.sleep(.015)
    assert (sim/"entered").exists()
    run([CLI,"uvs","compile",*changed_args],sim,False)
    p,e=first.communicate(timeout=30);assert first.returncode==0,(p,e)
    assert attempts()==11
    (sim/"slow").unlink()
    compile("HIT",11,changed_args)
    assert "model=3 vector=2" in run([sim/"uvsim",vector],sim).stdout
    change_same_time(literal,b"01",b"02")
    literal_result=compile("REBUILT",12,changed_args)
    assert "fixed.memh" in literal_result["first_change"]["field"],literal_result
    # A malformed receipt is rejected, not read as another run/current proof.
    path=sim/".svut-cache-decisions"/(literal_result["decision_id"]+".json")
    altered=json.loads(path.read_text());altered["decision"]="HIT";path.write_text(json.dumps(altered))
    run([CLI,"cache","explain",sim,"--decision",literal_result["decision_id"]],sim,False)
    compile("HIT",12,changed_args)
    # No arbitrary external directory deletion via a compiler output flag.
    guard=root/"external coverage";write(guard/"keep","do not touch")
    refused=compile("ERROR",12,[*changed_args,"-covdir",str(guard)],False)
    assert (guard/"keep").read_text()=="do not touch" and "within the physical sim directory" in refused["error"],refused
    # Recursive Make repeatedly prepends the same library search paths.
    # Canonical aliases and first-occurrence duplicates are equivalent; a
    # different actual search order, empty cwd element or new path is not.
    l1=root/"lib one";l2=root/"lib two";l1.mkdir();l2.mkdir()
    base=os.environ.get("LD_LIBRARY_PATH","")
    prefix=[str(l1),str(l2)]
    env={**os.environ,"LD_LIBRARY_PATH":os.pathsep.join(prefix+[base])}
    compile("REBUILT",13,changed_args,env=env)
    same={**env,"LD_LIBRARY_PATH":os.pathsep.join([str(l1)+"/.",str(l1),str(l2),str(l2)+"/../lib two",base])}
    compile("HIT",13,changed_args,env=same)
    reordered={**env,"LD_LIBRARY_PATH":os.pathsep.join([str(l2),str(l1),base])}
    assert "LD_LIBRARY_PATH" in compile("REBUILT",14,changed_args,env=reordered)["first_change"]["field"]
    # A missing intermediate path cannot be lexically collapsed to a real
    # library directory: the loader cannot traverse the missing component.
    missing=str(root/"absent"/".."/"lib one")
    unavailable={**env,"LD_LIBRARY_PATH":os.pathsep.join([str(l2),missing,base])}
    missing_result=compile("REBUILT",15,changed_args,env=unavailable)
    assert "LD_LIBRARY_PATH" in missing_result["first_change"]["field"],missing_result
    compile("HIT",15,changed_args,env=unavailable)
print("E02 actual compiler/DPI, runtime vector, stable diff, tool/binary/manifest/unknown/concurrency tests passed")
