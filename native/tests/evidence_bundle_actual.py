"""E05 actual scenario failure -> local three-grade evidence -> relocated verification.
Uses real generated P08/S05 simulator classes with narrow known Verilator adaptation.
Never treats an external harness as FULL/formal. No Studio used for actual replay.
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path
import zipfile
from p08_protocol import config, invoke
from p08_class import replace
from scenario_events_test import source, wrapper, plan

SECRET="sk-e05synthetic-secret-abcdef123456789"
PRIVATE="/home/private-designer/company/internal/config"
def run(argv,cwd,ok=True):
    p=subprocess.run([str(x) for x in argv],cwd=cwd,encoding="utf8",errors="replace",capture_output=True,timeout=120)
    assert (p.returncode==0)==ok,(argv,p.returncode,p.stdout[-3000:],p.stderr[-3000:])
    return p
def build_sim(work,project,dut,verilator):
    work.mkdir()
    copied=work/"env";shutil.copytree(project/"tb/env",copied)
    replace(copied/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
    replace(copied/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
    replace(copied/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
    replace(copied/"dut_driver.sv","            #0;","            #1ps;",1)
    h=wrapper(False)
    old='    always #5 clk=~clk;'
    assert h.count(old)==1
    # This text really enters the original simulator transcript. Not a
    # fabricated post-capture file modification or re-minted log hash.
    h=h.replace(old,old+f'\n    initial $display("E05 PRIVATE TOKEN={SECRET} PATH={PRIVATE}");')
    bench=work/"bench.sv";bench.write_text(h)
    obj=work/"obj"
    b=invoke([verilator,"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20","-j","1",
        "--top-module","p08_dynamic","--Mdir",obj,"-I"+str(copied),dut,bench],work,timeout=420)
    (work/"build.log").write_text(b.stdout+b.stderr)
    return obj/"Vp08_dynamic"

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("cli",type=Path);p.add_argument("verilator",type=Path,nargs="?")
    p.add_argument("--evidence",type=Path);p.add_argument("--baseline",nargs=3,type=Path,metavar=("PROJECT","RECEIPT","SCENE"));a=p.parse_args()
    cli=a.cli.resolve()
    if a.baseline:
        pr,receipt,scene=(x.resolve() for x in a.baseline)
        original=json.loads(receipt.read_text());assert original["judgment"]["audit"]=="FAIL"
        run([cli,"evidence","plan",pr,"--receipt",receipt,"--scene",scene,"--grade","diagnostic"],pr.parent)
        return
    assert a.verilator and a.evidence
    home=a.evidence.resolve();home.mkdir(parents=True,exist_ok=True);w=Path(tempfile.mkdtemp(prefix="e05-",dir=home));print("E05 evidence",w,flush=True)
    rtl=w/"dut.sv";rtl.write_text(source(False));decl=w/"protocol.json";decl.write_text(json.dumps(config(False)))
    pr=w/"project";invoke([cli,"project-ir","create",rtl,pr,"--clk","clk","--rst","rst_n","--elastic",decl],w)
    # Author the actual independent RM in the source project, then accept
    # through the existing official review, not by editing hash metadata.
    rm=pr/"tb/env/dut_rm.sv";raw=rm.read_text();start=raw.index("// USER_CODE_BEGIN: rm0");end=raw.index("// USER_CODE_END: rm0",start)
    rm.write_text(raw[:start]+"// USER_CODE_BEGIN: rm0\n        exp_txn.rsp_data = in_txn.req_data;\n        exp_txn.check_rsp_data = 1'b1;\n        "+raw[end:])
    invoke([cli,"sync",pr,"--save","--accept-disk"],w)
    stim=w/"actual.stim";stim.write_text(plan());scene=w/"scene"
    invoke([cli,"scenario",stim,"--project",pr,"--seed","00042","-o",scene],w)
    sim=build_sim(w/"original-build",pr,rtl,a.verilator.resolve())
    receipt=w/"actual.json"
    invoke([cli,"scenario","run",pr,scene,"--sim",sim,"--case","tc_bad","--audit",receipt],w,False,timeout=100)
    original=json.loads(receipt.read_text());assert original["judgment"]["audit"]=="FAIL",original
    log=w/original["capture_file"];assert SECRET in log.read_text() and PRIVATE in log.read_text()
    first=original["raw_audit"]["event_evidence"]["first_error"];assert first and first["field"]=="rsp_data"
    common=[pr,"--receipt",receipt,"--scene",scene,"--sim",sim]
    start=time.monotonic()
    def planned(grade,extra=(),ok=True):
        proc=run([cli,"evidence","plan",*common,"--grade",grade,*extra],w,ok);return json.loads(proc.stdout)
    def export(grade,out,extra=(),ok=True):
        proc=run([cli,"evidence","export",*common,"--grade",grade,*extra,"--out",out],w,ok);return json.loads(proc.stdout)
    def extracted(archive,name):
        unpack=w/name;unpack.mkdir()
        with zipfile.ZipFile(archive)as z:
            paths=z.namelist();assert len(paths)==len(set(paths)) and z.testzip() is None
            assert all(not n.startswith(("/", "\\")) and ".." not in Path(n).parts for n in paths)
            z.extractall(unpack)
        for f in unpack.rglob("*"):
            if f.is_file():
                raw=f.read_bytes()
                for needle in (SECRET,PRIVATE,str(w),str(Path.home())):
                    assert needle.encode() not in raw,(f,needle)
        return unpack
    diag=w/"diagnostic.zip";repro=w/"reproduction.zip";full=w/"full.zip"
    d=export("diagnostic",diag);r=export("reproduction",repro)
    assert d["historical"]["judgment"]["audit"]==r["historical"]["judgment"]["audit"]=="FAIL"
    dp=extracted(diag,"诊断 移交");rp=extracted(repro,"复现 移交")
    vd=json.loads(run([cli,"evidence","verify",dp],w).stdout);vr=json.loads(run([cli,"evidence","verify",rp],w).stdout)
    assert vd["integrity"]==vr["integrity"]=="VERIFIED"
    assert vd["self_containment"]=="DIAGNOSTIC_ONLY" and vr["self_containment"]=="NEEDS_EXTERNAL"
    # Same exact evidence exports deterministically, no timestamp or path leaks.
    diag_again=w/"diagnostic-again.zip";export("diagnostic",diag_again)
    assert diag_again.read_bytes()==diag.read_bytes()
    export("diagnostic",diag,ok=False) # no overwrite
    assert diag_again.read_bytes()==diag.read_bytes()
    assert not any(f.suffix in (".sv",".svh") for f in dp.rglob("*")) and not any(f.suffix in (".sv",".svh") for f in rp.rglob("*"))
    assert (rp/"scene/scenario.memh").read_bytes()==(scene/"scenario.memh").read_bytes()
    p0=planned("full");selected=[]
    for c in p0["candidates"]:
        if c["available"] and c["group"] in ("rtl","model","testbench","config"):
            selected+=["--include",c["id"]]
    assert selected and not full.exists()
    p1=planned("full",selected)
    assert p1["plan_sha256"]!=p0["plan_sha256"]
    export("full",full,selected,False);assert not full.exists()
    export("full",full,[*selected,"--approve",p0["plan_sha256"]],False);assert not full.exists()
    # A same-size same-mtime source edit changes the exact approval snapshot.
    old_rtl=rtl.read_bytes();mtime=rtl.stat();rtl.write_bytes(old_rtl.replace(b"cycle=0",b"cycle=1",1));assert rtl.read_bytes()!=old_rtl
    os.utime(rtl,ns=(mtime.st_atime_ns,mtime.st_mtime_ns))
    export("full",full,[*selected,"--approve",p1["plan_sha256"]],False);assert not full.exists()
    rtl.write_bytes(old_rtl);os.utime(rtl,ns=(mtime.st_atime_ns,mtime.st_mtime_ns))
    p1=planned("full",selected)
    manifest=export("full",full,[*selected,"--approve",p1["plan_sha256"]])
    fp=extracted(full,"完整 移交")
    vf=json.loads(run([cli,"evidence","verify",fp],w).stdout)
    assert vf["integrity"]=="VERIFIED" and vf["self_containment"]=="SELF_CONTAINED_INPUTS"
    assert vf["historical"]["judgment"]==vd["historical"]["judgment"]
    assert (fp/"project/tb/env/dut_rm.sv").read_bytes()==rm.read_bytes()
    pj=json.loads((fp/"project/svut.project.json").read_text())
    assert pj["project_id"]==original["project_id"]
    # Real CLI replay from the extracted portable project. Recompile newly
    # from the relocated RTL/TB in an ASCII build staging directory (the
    # external compiler's generated Makefile has unrelated space limitations).
    # Copy only portable inputs, never read originals or archived executables.
    staging=w/"portable-build-input";shutil.copytree(fp/"project",staging)
    portable_rtl=staging/pj["sources"][0]["path"]
    assert portable_rtl.is_file() and portable_rtl.read_bytes()==rtl.read_bytes()
    fresh=build_sim(w/"relocated-build",staging,portable_rtl,a.verilator.resolve())
    rerun=w/"relocated-result.json"
    invoke([cli,"scenario","run",fp/"project",fp/"scene","--sim",fresh,"--case","tc_bad","--audit",rerun],w,False,timeout=100)
    new=json.loads(rerun.read_text());nfirst=new["raw_audit"]["event_evidence"]["first_error"]
    assert new["judgment"]["audit"]=="FAIL" and not new["judgment"]["formal_pass"]
    for key in ("kind","channel","field","expected","actual","compare_mask","result"):
        assert nfirst.get(key)==first.get(key),(key,nfirst,first)
    assert new["run_id"]!=original["run_id"] and new["scenario_seed"]==original["scenario_seed"]=="00042"
    # Tamper and missing attachments cannot change historical FAIL.
    p=fp/"scene/scenario.memh";src=p.read_bytes();stamp=p.stat();p.write_bytes((b"f" if src[:1]!=b"f" else b"0")+src[1:]);os.utime(p,ns=(stamp.st_atime_ns,stamp.st_mtime_ns))
    bad=json.loads(run([cli,"evidence","verify",fp],w,False).stdout)
    assert bad["integrity"]=="INVALID" and bad["historical"]["judgment"]["audit"]=="FAIL" and bad["replay_qualification"]=="BLOCKED"
    p.write_bytes(src);p.unlink()
    missing=json.loads(run([cli,"evidence","verify",fp],w,False).stdout)
    assert missing["integrity"]=="INCOMPLETE" and missing["historical"]["judgment"]["audit"]=="FAIL" and missing["replay_qualification"]=="BLOCKED"
    p.write_bytes(src)
    original_manifest=(fp/"manifest.json").read_bytes()
    def forge(change):
        mf=json.loads(original_manifest);change(mf);mf.pop("manifest_sha256")
        mf["manifest_sha256"]=hashlib.sha256(json.dumps(mf,sort_keys=True,separators=(",",":"),ensure_ascii=False).encode()).hexdigest()
        (fp/"manifest.json").write_text(json.dumps(mf))
        x=json.loads(run([cli,"evidence","verify",fp],w,False).stdout)
        assert x["integrity"]=="INVALID"
        (fp/"manifest.json").write_bytes(original_manifest)
    forge(lambda m:m["files"][0].update(path="../outside"))
    forge(lambda m:m["files"].append(dict(m["files"][0])))
    forge(lambda m:m["files"].append(dict(m["files"][0],path=m["files"][0]["path"].upper())))
    forge(lambda m:m["files"].append(dict(m["files"][0],path=m["files"][0]["path"]+"/nested")))
    # Duplicated JSON keys rejected even if last occurrence would match.
    (fp/"manifest.json").write_bytes(original_manifest.replace(b'{',b'{"schema":"svut.evidence.bundle.v1",',1))
    assert json.loads(run([cli,"evidence","verify",fp],w,False).stdout)["integrity"]=="INVALID"
    (fp/"manifest.json").write_bytes(original_manifest)
    if os.name=="posix":
        p.unlink();p.symlink_to(scene/"scenario.memh")
        assert json.loads(run([cli,"evidence","verify",fp],w,False).stdout)["integrity"]=="INVALID"
        p.unlink();p.write_bytes(src)
        extra=fp/"unapproved-dir";extra.symlink_to(w,target_is_directory=True)
        assert json.loads(run([cli,"evidence","verify",fp],w,False).stdout)["integrity"]=="INVALID"
        extra.unlink()
    # Original reviewed source can itself contain a secret; make a genuine
    # new failure receipt on the same physical logic with a comment-only
    # model change, accepted by production sync. Model SHA now matches IR;
    # the privacy scanner, not stale-content rejection, must omit it.
    original_rm=rm.read_bytes()
    marker=b"// USER_CODE_BEGIN: rm0"
    rm.write_bytes(original_rm.replace(marker,marker+(f"\n        // api_key={SECRET} {PRIVATE}").encode(),1))
    invoke([cli,"sync",pr,"--save","--accept-disk"],w)
    secret_scene=w/"secret_scene";invoke([cli,"scenario",stim,"--project",pr,"--seed","00042","-o",secret_scene],w)
    secret_receipt=w/"secret_model.json"
    invoke([cli,"scenario","run",pr,secret_scene,"--sim",sim,"--case","tc_bad","--audit",secret_receipt],w,False,timeout=100)
    assert json.loads(secret_receipt.read_text())["judgment"]["audit"]=="FAIL"
    private_common=[pr,"--receipt",secret_receipt,"--scene",secret_scene,"--sim",sim]
    prview=json.loads(run([cli,"evidence","plan",*private_common,"--grade","full"],w).stdout)
    model=[c for c in prview["candidates"] if c["destination"]=="project/tb/env/dut_rm.sv"]
    assert len(model)==1 and not model[0]["available"],model
    safe_selection=["--include",next(c["id"]for c in prview["candidates"]if c["available"] and c["group"]=="rtl")]
    partial=json.loads(run([cli,"evidence","plan",*private_common,"--grade","full",*safe_selection],w).stdout)
    private_zip=w/"private-omitted.zip"
    private_result=json.loads(run([cli,"evidence","export",*private_common,"--grade","full",*safe_selection,"--approve",partial["plan_sha256"],"--out",private_zip],w).stdout)
    assert private_result["self_containment"]=="NEEDS_EXTERNAL"
    pp=extracted(private_zip,"隐私 部分");assert not (pp/"project/tb/env/dut_rm.sv").exists()
    # A macro with value that looks innocuous is still sensitive by name.
    # Source graph is intentionally not current after this change; lower
    # grade may carry a sanitized diagnostic/config but never raw macro.
    ir=pr/"svut.project.json";old=ir.read_text();macro=json.loads(old);macro["dut"]["defines"]=["API_KEY="+SECRET]
    ir.write_text(json.dumps(macro));macro_zip=w/"macro-omitted.zip"
    macro_result=json.loads(run([cli,"evidence","export",*private_common,"--grade","reproduction","--out",macro_zip],w).stdout)
    assert macro_result["replay_qualification"]=="BLOCKED"
    extracted(macro_zip,"宏 脱敏");ir.write_text(old)
    assert time.monotonic()-start<120 # small local handoff incl actual replay
    print("E05 actual source failure, typed redaction, 3 grades, exact approval, archive relocation, genuine CLI failure replay, missing/tampered downgrade PASS",flush=True)
if __name__=="__main__":main()
