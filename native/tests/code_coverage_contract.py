"""C05 test-first: verified text/LCOV, true native Verilator coverage and
separate instance/version scope. No fabricated commercial coverage.
Expected coverage is not computed from the tool's own reported percentage.
"""
import hashlib
import json
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
from urllib.parse import unquote_to_bytes

CLI, VERILATOR, COV_TOOL = map(lambda x:str(pathlib.Path(x).resolve()),sys.argv[1:4])
FIX=pathlib.Path(__file__).resolve().parent/"fixtures"/"code_cov"
def call(*args,ok=True,timeout=180,cwd=None):
    p=subprocess.run(list(map(str,args)),capture_output=True,text=True,timeout=timeout,cwd=cwd)
    print("C05",*args,"rc",p.returncode,flush=True)
    assert p.returncode>=0 and (p.returncode==0)==ok,(p.stdout[-8000:],p.stderr[-8000:])
    return json.loads(p.stdout) if p.stdout.startswith("{") else p
def cov(*args,**kwargs):return call(CLI,"code-coverage",*args,**kwargs)
def put(path,obj):path.write_text(json.dumps(obj,indent=2)+"\n")
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def state(lines,metric,line):
    matched=[r for r in lines if r["metric"]==metric and r["line"]==line]
    assert len(matched)==1,matched
    return matched[0]["state"]
def points(s,metric):return [r for r in s["points"] if r["metric"]==metric]
with tempfile.TemporaryDirectory(prefix="c05-source-中文 ")as td:
    work=pathlib.Path(td);rtl=work/"unit.sv";bench=work/"bench.sv";project=work/"project"
    shutil.copyfile(FIX/"unit.sv",rtl);shutil.copyfile(FIX/"bench.sv",bench)
    text=rtl.read_text();branch=next(i for i,s in enumerate(text.splitlines(),1)if "C05_BRANCH"in s)
    covered=branch+3;uncovered=branch-10
    call(CLI,"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--rst_pol","low")
    ir=json.loads((project/"svut.project.json").read_text());source=next(r for r in ir["sources"] if r["kind"]=="rtl")
    sid=source["id"];original=sha(rtl)
    # Snapshot binds original source identity before imported text is produced.
    # Imported reports are explicitly imported, not falsely represented as
    # a real simulator launch performed by Studio.
    manifest=work/"old-source.json"
    m=cov("snapshot",project,"--run","text_1","--backend","lcov","--tool-version","external text fixture","--cwd",work,"--out",manifest)
    assert m["schema"]=="svut.code.coverage.capture.v1" and m["project_id"]==ir["project_id"]
    assert any(s["source_id"]==sid and s["sha256"]==original for s in m["sources"])
    report=work/"input.info"
    report.write_text(f"TN:text_1\nSF:{rtl}\nDA:{covered},5\nDA:{uncovered},0\nBRDA:{branch},0,0,3\nBRDA:{branch},0,1,-\nLF:2\nLH:1\nBRF:2\nBRH:1\nend_of_record\n")
    snapshot=work/"text.json"
    s=cov("import",project,report,"--format","lcov","--manifest",manifest,"--out",snapshot)
    assert s["schema"]=="svut.code.coverage.v1" and s["report_sha256"]==sha(report)
    assert s["provenance"]=="imported" and s["formal_signoff"] is False
    assert {p["instance"]for p in s["points"]}=={"<combined>"} # LCOV cannot invent hierarchy
    assert s["availability"]["toggle"]=="UNAVAILABLE" and s["availability"]["fsm"]=="UNAVAILABLE"
    observed=cov("inspect",project,snapshot)["snapshots"][0]
    assert observed["summary"]["line"]["covered"]==1 and observed["summary"]["line"]["total"]==2
    assert observed["summary"]["branch"]["covered"]==1 and observed["summary"]["branch"]["total"]==2
    assert state(observed["lines"],"branch",branch)=="PARTIAL"
    assert state(observed["lines"],"line",covered)=="COVERED"
    assert state(observed["lines"],"line",uncovered)=="UNCOVERED"
    assert observed["summary"]["toggle"]["total"]==observed["summary"]["fsm"]["total"]==0
    view=cov("source",project,snapshot,"--source",sid,"--line",str(branch))
    assert view["source_sha256"]==original and view["line"]==branch and "C05_BRANCH"in view["text"].splitlines()[branch-1]
    # Without any historical source manifest, do not substitute current hash.
    unbound=cov("import",project,report,"--format","lcov","--out",work/"unbound.json")
    assert unbound["source_binding"]=="UNBOUND"
    uv=cov("inspect",project,work/"unbound.json")["snapshots"][0]
    assert uv["summary"]["line"]["total"]==0 and uv["summary"]["branch"]["total"]==0
    # Explicit typed text format can preserve per-instance, excluded, no-data.
    # This is a controlled text fixture, never a fake UVS report.
    typed=work/"explicit.json"
    def point(instance,line,pid,count,avail="MEASURED",why=None):
        return {"source_id":sid,"source_sha256":original,"instance":instance,"metric":"branch","line":line,
                "column":1,"point_id":pid,"count":count,"threshold":"1","availability":avail,"reason":why}
    put(typed,{"schema":"svut.code.coverage.text.v1","run_id":"text_1","points":[
        point("top.u0",branch,"T","3"),point("top.u0",branch,"F","0"),
        point("top.u1",branch,"T","0"),point("top.u1",branch,"F","4"),
        point("top.u0",branch+1,"manual_exclude",None,"EXCLUDED","unreachable by design"),
        point("top.u0",branch+2,"no_capture",None,"NO_DATA","tool did not instrument"),
        {**point("top.u0",branch,"t0","2"),"metric":"toggle","transition":{"signal":"y","from":"0","to":"1"}},
        {**point("top.u0",branch,"s0","3"),"metric":"fsm","transition":{"signal":"state","from":"IDLE","to":"WORK"}},
        {**point("top.u0",branch,"s1","0"),"metric":"fsm","transition":{"signal":"state","from":"WORK","to":"DONE"}},
        {**point("top.u0",branch,"self","2"),"metric":"fsm","transition":{"signal":"state","from":"DONE","to":"DONE","kind":"arc"}},
        {**point("top.u0",branch,"state","3"),"metric":"fsm","transition":{"signal":"state","to":"IDLE","kind":"state"}}]})
    ts=work/"typed-snapshot.json"
    cov("import",project,typed,"--format","text","--manifest",manifest,"--out",ts)
    tv=cov("inspect",project,ts)["snapshots"][0]
    assert tv["summary"]["branch"]["total"]==4 and tv["summary"]["branch"]["covered"]==2
    assert tv["summary"]["branch"]["excluded"]==1 and tv["summary"]["branch"]["unavailable"]==1
    # These are controlled typed text adapter records, not actual simulator
    # output: explicit typed transition identity, never inferred from a line hit.
    assert tv["summary"]["toggle"]["total"]==1 and tv["summary"]["toggle"]["covered"]==1
    assert tv["summary"]["fsm"]["total"]==4 and tv["summary"]["fsm"]["covered"]==3
    assert tv["summary"]["fsm"]["submetrics"]["arc"]["total"]==3
    assert tv["summary"]["fsm"]["submetrics"]["state"]["total"]==1
    assert all(state([r for r in tv["lines"]if r["instance"]==inst],"branch",branch)=="PARTIAL"for inst in ("top.u0","top.u1"))
    # No basename guessing: the other file is deliberately same name,
    # same content and line numbers, but not part of the captured source map.
    foreign=work/"foreign";foreign.mkdir();shutil.copyfile(rtl,foreign/rtl.name)
    unknown=work/"unknown.info";unknown.write_text(report.read_text().replace(str(rtl),str(foreign/rtl.name)))
    unmap=work/"unmapped.json";cov("import",project,unknown,"--format","lcov","--manifest",manifest,"--out",unmap)
    us=cov("inspect",project,unmap)["snapshots"][0]
    assert us["summary"]["line"]["total"]==0 and us["summary"]["branch"]["total"]==0 and us["diagnostics"]
    # Sharp malformed/duplicate/unknown source/path/count/metric rejection.
    bad=work/"bad.info";bad.write_text(report.read_text().replace("DA:"+str(covered)+",5","DA:"+str(covered)+",5\nDA:"+str(covered)+",6"))
    cov("import",project,bad,"--format","lcov","--manifest",manifest,"--out",work/"bad.json",ok=False)
    assert not (work/"bad.json").exists()
    # A canonical source section is unique even when SF aliases use two
    # lexical spellings. A duplicate source cannot mint another denominator.
    alias=str(rtl.parent)+"/./"+rtl.name
    aliased=work/"alias.info"
    aliased.write_text(f"SF:{rtl}\nDA:{covered},1\nLF:1\nLH:1\nend_of_record\n"
                       f"SF:{alias}\nDA:{covered},0\nLF:1\nLH:0\nend_of_record\n")
    cov("import",project,aliased,"--format","lcov","--manifest",manifest,"--out",work/"alias-out.json",ok=False)
    assert not (work/"alias-out.json").exists()
    # Even disjoint points cannot silently combine two distinct imported
    # sections for the same source; runs/records must be imported separately.
    aliased.write_text(aliased.read_text().replace(f"DA:{covered},0",f"DA:{uncovered},0"))
    cov("import",project,aliased,"--format","lcov","--manifest",manifest,"--out",work/"alias-disjoint-out.json",ok=False)
    # With no captured source identity the same two spellings remain raw,
    # explicitly unbound data: no guessed alias equivalence or denominator.
    ab=cov("import",project,aliased,"--format","lcov","--out",work/"alias-unbound.json")
    assert ab["source_binding"]=="UNBOUND" and len(ab["points"])==2
    assert cov("inspect",project,work/"alias-unbound.json")["snapshots"][0]["summary"]["line"]["total"]==0
    # Old normalized snapshots with a duplicate raw alias must also fail the
    # reader's identity check, not just new imports.
    legacy=json.loads(snapshot.read_text());duplicate=dict(legacy["points"][0],reported_path=alias,count="0")
    legacy["points"].append(duplicate);legacy.pop("snapshot_sha256")
    canonical=json.dumps(legacy,sort_keys=True,separators=(",",":"),ensure_ascii=False).encode()
    legacy["snapshot_sha256"]=hashlib.sha256(canonical).hexdigest()
    put(work/"legacy-alias-snapshot.json",legacy)
    cov("inspect",project,work/"legacy-alias-snapshot.json",ok=False)
    malformed=json.loads(typed.read_text());malformed["points"].append(malformed["points"][0])
    put(work/"duplicate.json",malformed)
    cov("import",project,work/"duplicate.json","--format","text","--manifest",manifest,"--out",work/"dup-output.json",ok=False)
    malformed["points"]=malformed["points"][:1];malformed["points"][0]["source_sha256"]="0"*64;put(work/"forged.json",malformed)
    cov("import",project,work/"forged.json","--format","text","--manifest",manifest,"--out",work/"forged-out.json",ok=False)
    # Neither a .cdb path nor synthetically created TSV is a licensed UVS
    # result. Runtime capability must explicitly mark proprietary data unavailable.
    caps=cov("capabilities");assert caps["uvs"]["native_database"]=="UNAVAILABLE" and caps["uvs"]["formal_signoff"] is False
    # Actual supported native Verilator producer, real independent RTL/TB and
    # output assertions. The product must run tools, not fabricate .dat or
    # report "coverage complete" merely from compiler success.
    session=work/"native-session"
    p=cov("verilator-plan",project,bench,"--top","c05_bench","--verilator",VERILATOR,"--coverage-tool",COV_TOOL,"--session",session)
    assert p["status"]=="WAIT_APPROVAL" and not(session/"coverage.dat").exists()
    for t in (p["verilator"],p["coverage_tool"]):
        for tool in (t,t["companion"]):
            if tool is not None:
                assert tool["sha256"]==sha(pathlib.Path(tool["path"]))
                assert tool["executable_identity"].endswith("\n"+tool["sha256"])
    cov("verilator-run",session,"--approve","0"*64,ok=False)
    assert not(session/"coverage.dat").exists()
    actual=cov("verilator-run",session,"--approve",p["plan_sha256"],timeout=300)
    assert actual["schema"]=="svut.code.coverage.native-run.v1" and actual["formal_signoff"] is False
    assert re.fullmatch("[0-9a-f]{64}",actual["binary_sha256"])
    assert actual["binary_identity"].endswith("\n"+actual["binary_sha256"])
    assert actual["runtime_sha256"]==sha(session/actual["runtime_log"]) and actual["compile_sha256"]==sha(session/"compile.log")
    raw=session/actual["raw_report"];log=session/actual["runtime_log"]
    assert raw.is_file() and log.is_file() and raw.read_bytes().startswith(b"# SystemC::Coverage-3\n")
    assert "[C05_REAL_DUT] u0_y=1 u1_y=0 u0_state=0 u1_state=0"in log.read_text()
    native=session/actual["snapshot"];nd=json.loads(native.read_text())
    assert nd["provenance"]=="captured_native" and nd["report_sha256"]==sha(raw)
    # Actual Verilator data remains the producer fixture; duplicate one
    # actual source record using a lexical path alias as a negative import.
    source_points=[r for r in nd["points"]if r["source_id"]==sid]
    reported=source_points[0]["reported_path"].encode()
    def actual_source_field(line):
        match=re.search(b"\x01f\x02([^\x01]*)\x01",line)
        return match if match and unquote_to_bytes(match.group(1))==reported else None
    native_record=next(line for line in raw.read_bytes().split(b"\n")if actual_source_field(line))
    marker=actual_source_field(native_record).group(0)
    alias_marker=b"\x01f\x02"+alias.encode()+b"\x01"
    native_alias=work/"native-alias.dat"
    native_alias.write_bytes(raw.read_bytes()+native_record.replace(marker,alias_marker,1)+b"\n")
    cov("import",project,native_alias,"--format","verilator","--manifest",session/actual["manifest"],
        "--out",work/"native-alias-out.json",ok=False)
    assert not (work/"native-alias-out.json").exists()
    per_instance={r["instance"]for r in source_points}
    u0=next(i for i in per_instance if i.endswith(".u0"));u1=next(i for i in per_instance if i.endswith(".u1"))
    assert u0!=u1 and not any("*"in i for i in (u0,u1))
    assert {r["metric"]for r in source_points}>={"line","branch","toggle"}
    # Native suite --coverage-fsm may legitimately emit no FSM points for
    # this coding style. Absence is UNAVAILABLE, not guessed from ordinary
    # branch or state register toggle records. If emitted, verify real count.
    if not points(nd,"fsm"):assert nd["availability"]["fsm"]=="UNAVAILABLE"
    else:assert nd["availability"]["fsm"]=="AVAILABLE"
    b0=[r for r in source_points if r["instance"]==u0 and r["metric"]=="branch" and r["line"]==branch]
    b1=[r for r in source_points if r["instance"]==u1 and r["metric"]=="branch" and r["line"]==branch]
    assert len(b0)>=2 and len(b1)>=2,b0+b1
    assert {int(r["count"])>0 for r in b0}=={True,False} and {int(r["count"])>0 for r in b1}=={True,False}
    # Native point identity distinguishes the same branch in opposite instances.
    assert {r["point_id"]for r in b0 if int(r["count"])>0}!={r["point_id"]for r in b1 if int(r["count"])>0}
    q=[r for r in source_points if r["metric"]=="toggle"]
    assert any(int(r["count"])>0 for r in q) and any(int(r["count"])==0 for r in q),q
    nv=cov("inspect",project,native)["snapshots"][0]
    assert nv["native_evidence_state"]=="VERIFIED",nv["diagnostics"]
    measured_line_points=[p for p in source_points if p["metric"]=="line" and p["availability"]=="MEASURED"]
    assert nv["summary"]["line"]["total"]==len(measured_line_points)
    span=next(p for p in measured_line_points if len(p["annotation_lines"])>1)
    expanded=next(x for x in span["annotation_lines"]if x!=span["line"])
    row=next(r for r in nv["lines"]if r["source_id"]==sid and r["instance"]==span["instance"]and r["metric"]=="line"and r["line"]==expanded)
    assert span["point_id"]in {p["point_id"]for p in row["points"]}
    assert cov("source",project,native,"--source",sid,"--line",str(expanded))["line"]==expanded
    assert state([r for r in nv["lines"]if r["instance"]==u0],"branch",branch)=="PARTIAL"
    assert state([r for r in nv["lines"]if r["instance"]==u1],"branch",branch)=="PARTIAL"
    assert nv["native_evidence_state"]=="VERIFIED"
    # The immutable normalized digest alone cannot preserve native identity
    # if the actual raw file or producer receipt is missing/changed.
    original_raw=raw.read_bytes()
    raw.write_bytes(original_raw+b"\n# altered native data\n")
    invalid_native=cov("inspect",project,native)["snapshots"][0]
    assert invalid_native["native_evidence_state"]=="UNVERIFIED"
    assert invalid_native["summary"]["branch"]["total"]==0
    assert invalid_native["summary"]["branch"]["historical_total"]>0
    cov("source",project,native,"--source",sid,"--line",str(branch),ok=False)
    raw.unlink()
    missing_native=cov("inspect",project,native)["snapshots"][0]
    assert missing_native["native_evidence_state"]=="UNVERIFIED" and missing_native["summary"]["line"]["total"]==0
    raw.write_bytes(original_raw)
    # Exact original evidence restoration makes the same snapshot verifiable
    # again; no point or independent denominator changed and no tool reran.
    restored=cov("inspect",project,native)["snapshots"][0]
    assert restored["native_evidence_state"]=="VERIFIED" and restored["summary"]==nv["summary"]
    original_log=log.read_bytes()
    log.write_bytes(original_log+b"\n# altered runtime receipt\n")
    altered_log=cov("inspect",project,native)["snapshots"][0]
    assert altered_log["native_evidence_state"]=="UNVERIFIED" and altered_log["summary"]["branch"]["total"]==0
    log.unlink()
    assert cov("inspect",project,native)["snapshots"][0]["native_evidence_state"]=="UNVERIFIED"
    log.write_bytes(original_log)
    assert cov("inspect",project,native)["snapshots"][0]["summary"]==nv["summary"]
    # If the actual Verilator_coverage binary exists, import its real
    # emitted LCOV. Our PyPI SDK currently has a wrapper but no companion
    # executable. That concrete failure is explicit UNAVAILABLE and cannot
    # invalidate already verified native raw coverage or invent an .info file.
    if actual["lcov_status"]=="AVAILABLE":
        info=session/actual["lcov_report"];assert info.is_file()
        ci=work/"from-native-lcov.json"
        converted=cov("import",project,info,"--format","lcov","--manifest",session/actual["manifest"],"--out",ci)
        assert converted["availability"]["toggle"]=="UNAVAILABLE"and converted["availability"]["fsm"]=="UNAVAILABLE"
        assert {r["instance"]for r in converted["points"]}=={"<combined>"}
    else:
        assert actual["lcov_status"]=="UNAVAILABLE" and actual["lcov_report"]is None
        assert (session/actual["lcov_log"]).is_file()
    # Opt-in assertion mode preserves both hit and unhit property counts.
    # A failure must stop capture before a usable snapshot is published.
    assert "--coverage-user" not in p["flags"] and "user_covers" not in nd
    sva=work/"checked.sv"
    sva.write_text(bench.read_text().replace("endmodule", """
    ap_split: assert property (@(posedge clk) disable iff (!rst_n) sel0 != sel1);
    active_split: cover property (@(posedge clk) disable iff (!rst_n) sel0 != sel1);
    missing: cover property (@(posedge clk) disable iff (!rst_n) sel0 == sel1);
endmodule"""))
    def plan_checks(directory,checks="sva",ok=True):
        return cov("verilator-plan",project,sva,"--top","c05_bench","--verilator",VERILATOR,
                   "--coverage-tool",COV_TOOL,"--checks",checks,"--session",directory,ok=ok)
    plan_checks(work/"invalid-profile","typo",False)
    checked=work/"checked"
    checked_plan=plan_checks(checked)
    assert {"--assert","--coverage-user"}<=set(checked_plan["flags"])
    cov("verilator-run",checked,"--approve",checked_plan["plan_sha256"],timeout=300)
    check_view=cov("inspect",project,checked/"snapshot.json")["snapshots"][0]
    assert check_view["native_evidence_state"]=="VERIFIED"
    hits={r["name"]:r["count"] for r in check_view["user_covers"]}
    assert hits["active_split"]>0 and hits["missing"]==0
    assert "user" not in check_view["summary"]
    with (checked/"runtime.log").open("a") as changed_log:
        changed_log.write("changed\n")
    bad_view=cov("inspect",project,checked/"snapshot.json")["snapshots"][0]
    assert bad_view["native_evidence_state"]=="UNVERIFIED" and "user_covers" not in bad_view
    failing=work/"failing"
    sva.write_text(sva.read_text().replace("sel0 != sel1","sel0 == sel1",1))
    fail_plan=plan_checks(failing)
    cov("verilator-run",failing,"--approve",fail_plan["plan_sha256"],timeout=300,ok=False)
    assert "ap_split" in (failing/"runtime.log").read_text()
    assert not (failing/"snapshot.json").exists() and not (failing/"result.json").exists()
    # Source changed but line numbers/path unchanged: show historical numbers
    # separately and stale current annotation. A new manifest/actual source
    # can be inspected alongside it; mixed revisions are never merged.
    rtl.write_text(text.replace("if (sel) y<=1'b1; else y<=1'b0;","if (sel) y<=1'b0; else y<=1'b1;"))
    assert sha(rtl)!=original and len(rtl.read_text().splitlines())==len(text.splitlines())
    stale=cov("inspect",project,native)["snapshots"][0]
    assert stale["summary"]["branch"]["total"]==0 and stale["summary"]["branch"]["stale"]>0
    assert all(r["state"]=="STALE"for r in stale["lines"]if r["source_id"]==sid)
    cov("source",project,native,"--source",sid,"--line",str(branch),ok=False)
    updated=work/"new_project"
    call(CLI,"project-ir","create",rtl,updated,"--clk","clk","--rst","rst_n","--rst_pol","low")
    fresh_manifest=work/"fresh_source.json"
    cov("snapshot",updated,"--run","text_2","--backend","lcov","--tool-version","external text fixture","--cwd",work,"--out",fresh_manifest)
    fresh_info=work/"fresh.info";fresh_info.write_text(report.read_text().replace("TN:text_1","TN:text_2"))
    fresh=work/"fresh.json";cov("import",updated,fresh_info,"--format","lcov","--manifest",fresh_manifest,"--out",fresh)
    mix=cov("inspect",updated,native,fresh)
    assert mix["mixed_versions"]is True and len(mix["snapshots"])==2
    assert mix["snapshots"][0]["summary"]["branch"]["total"]==0
    assert mix["snapshots"][1]["summary"]["branch"]["total"]==2
    print("C05 actual typed text partial/exclusion/no-data/toggle/FSM adapter; real native two-instance line/branch/toggle; explicit absent metrics/exporter; stale and mixed-version nonmerging",flush=True)
