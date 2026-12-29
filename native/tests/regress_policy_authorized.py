"""Mapped-site negative F3 regression classification, not commercial qualification.

Only run via private_authority_namespace.py. This is a controlled synthetic
UVS-compatible tool fixture executed via the real stock Make recipe, native
build receipt, CLI regression worker and actual fixed-path protected provider.
Even a root-owned policy in the mapped test namespace MUST NOT authorize
formal product verdicts (production requires independent initial user ns).
The second raw log is from real Icarus12 checking.
No production flag, provider path override, or unprivileged authority issuance.
This establishes algorithm/product integration correctness; never VA02.
"""
import argparse
import hashlib
import html.parser
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import stat
import subprocess
import sys
import tempfile

p=argparse.ArgumentParser()
p.add_argument("cli",type=Path)
p.add_argument("iverilog",type=Path)
p.add_argument("vvp",type=Path)
p.add_argument("--evidence",type=Path)
args=p.parse_args()
cli=args.cli.resolve()
iverilog=args.iverilog.resolve()
vvp=args.vvp.resolve()
# Fail closed even if accidentally launched as host root. The wrapper
# provides both a unique private mount namespace and its test-only nonce.
site=Path("/etc/svut")
nonce=os.environ.get("SVUT_TEST_PRIVATE_SITE_NONCE")
parent_ns=os.environ.get("SVUT_TEST_PRIVATE_SITE_PARENT")
assert sys.platform.startswith("linux") and os.getuid()==0 and nonce and parent_ns
assert os.readlink("/proc/self/ns/mnt")!=parent_ns
assert not site.is_symlink() and (site/".fixture-only").read_text()==nonce
assert all(x.stat().st_uid==0 and not (x.stat().st_mode & 0o022) for x in [Path("/"),Path("/etc"),site])
registry=site/"qualified-runs.v1.json"
assert not registry.exists(), "do not touch a pre-existing site registry"

def sha(data):
    return hashlib.sha256(data).hexdigest()

def issue(rows):
    """Independent, private namespace test issuer. No product writes here."""
    stage=site/"qualified-runs.fixture-new.json"
    with os.fdopen(os.open(stage,os.O_WRONLY|os.O_CREAT|os.O_EXCL|os.O_NOFOLLOW,0o600),"w") as f:
        json.dump({"schema":"svut.qualified-runs.v1","records":rows},f)
        f.flush()
        os.fsync(f.fileno())
    os.replace(stage,registry)
    assert not registry.is_symlink() and registry.stat().st_uid==0
    assert stat.S_IMODE(registry.stat().st_mode)==0o600

class HtmlJudgments(html.parser.HTMLParser):
    def __init__(self,text):
        super().__init__()
        self.rows=[]
        self.feed(text)
    def handle_starttag(self,tag,attrs):
        d=dict(attrs)
        if tag=="tr" and "data-judgment" in d:
            self.rows.append(json.loads(d["data-judgment"]))

with tempfile.TemporaryDirectory(prefix="on03-authorized-f3-") as temporary:
    root=Path(temporary).resolve()
    evidence=root/"evidence";evidence.mkdir()
    fixture=root/"fixture";fixture.mkdir()
    bin_dir=root/"bin";bin_dir.mkdir()
    (bin_dir/"svut").symlink_to(cli)
    env={k:v for k,v in os.environ.items() if not k.startswith("SVUT_") and k not in (
        "MAKEFLAGS","MFLAGS","GNUMAKEFLAGS","MAKEFILES","MAKEOVERRIDES","SKIP_COMP")}
    env["SVUT_QUALIFICATION"]="FULL"
    env["SVUT_SMOKE"]="0"
    env["PATH"]=str(bin_dir)+os.pathsep+env["PATH"]
    make=shutil.which("make",path=env["PATH"])
    assert make
    def run(label,argv,cwd=root,local_env=None,rc=None):
        e={**env,**(local_env or {})}
        proc=subprocess.run([str(x) for x in argv],cwd=cwd,env=e,
            encoding="utf8",capture_output=True,timeout=55)
        (evidence/(label+".stdout")).write_text(proc.stdout)
        (evidence/(label+".stderr")).write_text(proc.stderr)
        (evidence/(label+".argv.json")).write_text(json.dumps([str(x) for x in argv],indent=2))
        print(label,"rc",proc.returncode,flush=True)
        if rc is not None:
            assert proc.returncode==rc,(label,proc.stdout,proc.stderr)
        return proc
    rtl=Path(__file__).resolve().parents[2]/"examples/demo_alu.sv"
    project=root/"canonical"
    run("project-create",[cli,"project-ir","create",rtl,project,"-m","demo_alu","-P","W=13"],rc=0)
    smoke=json.loads(run("actual-icarus-smoke",[cli,"backend","quick",project,"--profile","alu",
        "--iverilog",iverilog,"--vvp",vvp],rc=0).stdout)
    assert smoke["judgment"]["status"]=="SMOKE_PASS" and smoke["judgment"]["qualification"]=="LIMITED"
    assert smoke["judgment"]["formal_pass"] is False
    assert smoke["backend"]["verified_executable"] and smoke["actual_level"]=="L1"
    (fixture/"smoke.log").write_bytes(smoke["log"].encode())
    assert sha((fixture/"smoke.log").read_bytes())==smoke["log_sha256"]
    good=("[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n"
          "[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100\n").encode()
    (fixture/"formal.log").write_bytes(good)
    # This executable is openly a TEST fixture, not an installed commercial
    # simulator. It is scoped by exact sha/path/argv/raw protected binding.
    simulator=fixture/"uvsim-fixture"
    simulator.write_text("#!/bin/sh\nset -eu\nbase="+shlex.quote(str(fixture))+r'''
log= seed= next=
for arg do
    if [ "$next" = log ]; then log="$arg"; next=; continue; fi
    if [ "$next" = seed ]; then seed="$arg"; next=; continue; fi
    case "$arg" in -logfile) next=log;; -fixed_seed) next=seed;; esac
done
[ -n "$log" ] && [ -n "$seed" ]
mkdir -p "$(dirname "$log")"
case "$seed" in
    0009) cp "$base/formal.log" "$log";;
    0010) cp "$base/smoke.log" "$log";;
    *) exit 27;;
esac
printf '%s\n' "$seed $SVUT_SMOKE $SVUT_REGRESS_POLICY" >> "$base/executions.txt"
cat "$log"
''')
    simulator.chmod(0o700)
    compiler=bin_dir/"uvs"
    compiler.write_text("#!/bin/sh\nset -eu\n"+
        "fixture="+shlex.quote(str(simulator))+"\n"+
        '''case "${1-}" in -version|--version|-V|-v)
    printf '%s\\n' 'UVS F3 CONTROLLED FIXTURE 0.0.1 (NOT COMMERCIAL)'
    exit 0;;
esac
cp "$fixture" uvsim
chmod 700 uvsim
''')
    compiler.chmod(0o700)
    sim=project/"sim"
    issue([])  # a real protected enrollment location, but NO grants
    run("actual-stock-comp",[make,"comp","MODE=normal","WAVE=0","COV=0"],sim,rc=0)
    comp=json.loads(run("actual-cache-receipt",[cli,"cache","explain",sim],sim,rc=0).stdout)
    assert comp["inspection_only"] is False and comp["decision"]=="REBUILT",comp["decision"]
    assert comp["observed_compile_argv"][0]=="uvs",comp.keys()
    run_id="d3bf7cf7-5e9b-4bc7-bbb4-0c71f67aa21c"
    keys=("PASS","SMOKE_PASS","UNCHECKED","FAIL","ERROR","TIMEOUT")
    def routine(name,policy,expected,rc,*,rid=run_id,extra=None,env_mode=False):
        directory=sim/"log"/("run-"+rid)
        # Exact same candidate path + identity repeated only in this
        # controlled fixture; preserve original evidence before cleanup.
        if directory.exists():
            shutil.rmtree(directory)
        local={"SVUT_EVENT_RUN":rid,"SVUT_RUN_EVENTS":rid,**(extra or {})}
        argv=[cli,"uvs","regress",make,directory,"demo_alu","2","tc_sanity","0009 0010",
            "0","0","100","TEST_FAIL"]
        if env_mode:local["SVUT_REGRESS_POLICY"]=policy
        else:argv.extend(["--policy",policy])
        trace=fixture/"executions.txt";old_count=len(trace.read_text().splitlines()) if trace.exists() else 0
        proc=run(name+"-regress",argv,sim,local,rc)
        assert (directory/"regress_summary.log").is_file(),(proc.stdout,proc.stderr)
        footer=re.search(r"Total=(\d+), PASS=(\d+), SMOKE_PASS=(\d+), UNCHECKED=(\d+), FAIL=(\d+), ERROR=(\d+), TIMEOUT=(\d+)",
            (directory/"regress_summary.log").read_text())
        assert footer and tuple(map(int,footer.groups()))==expected,proc.stdout
        assert set(trace.read_text().splitlines()[old_count:])=={f"0009 0 {policy}",f"0010 0 {policy}"}
        assert len(trace.read_text().splitlines())==old_count+2, "duplicate actual child task"
        rows={}
        for seed in ("0009","0010"):
            proof=directory/f"judgment_tc_sanity_{seed}.json"
            payload=json.loads(proof.read_text())
            assert payload["seed"]==seed and payload["testcase"]=="tc_sanity"
            raw=directory/f"sim_tc_sanity_{seed}.log"
            assert payload["raw_sha256"]==sha(raw.read_bytes())
            rows[seed]=payload
        assert rows["0010"]["original_result"]["status"]=="SMOKE_PASS"
        assert rows["0010"]["original_result"]["formal_pass"] is False
        assert rows["0010"]["original_result"]["qualification"]=="LIMITED"
        run(name+"-report",[cli,"uvs","report",directory],sim,local,0)
        html_rows=HtmlJudgments((directory/"report.html").read_text()).rows
        want=[v["original_result"] for v in rows.values()]
        assert sorted(j["status"] for j in html_rows)==sorted(j["status"] for j in want),(html_rows,want)
        # Exact original/effective protected values in current matching scope.
        for field in ("status","execution","audit","qualification","formal_pass","smoke_pass"):
            assert sorted(str(j[field]) for j in html_rows)==sorted(str(j[field]) for j in want)
        shutil.copytree(directory,evidence/name)
        return rows,directory

    denied=(2,0,1,1,0,0,0)
    original,_=routine("not-enrolled","strict",denied,1)
    assert original["0009"]["original_result"]["formal_pass"] is False
    # No launch candidate may be advertised from a product-rejected site
    # namespace; the formal_authority_provider test exercises independently
    # exact matching rows in private mechanics and public mapped denial.
    assert "authority_binding" not in original["0009"]
    record={"record_id":"mapped-site-must-not-authorize","grant":"FULL","binding":{
        "project":str(project),"log":str(sim/"log"/("run-"+run_id)/"sim_tc_sanity_0009.log"),
        "run_id":run_id,"testcase":"tc_sanity","seed":"0009","backend":"uvs",
        "version":"UVS F3 CONTROLLED FIXTURE 0.0.1 (NOT COMMERCIAL)","profile":"normal/0/0",
        "tool":str(compiler),"tool_sha256":sha(compiler.read_bytes()),
        "argv_sha256":"a"*64,"inputs_sha256":"b"*64,"raw_sha256":sha(good),"execution":"SUCCESS"}}
    issue([record])
    (evidence/"mapped-test-registry.json").write_bytes(registry.read_bytes())
    for name,policy,extra,env_mode in (
        ("mapped-strict","strict",None,False),
        ("mapped-explicit-allow","allow-smoke",None,False),
        ("mapped-next-strict","strict",None,False),
        ("mapped-inherited-env","strict",{"SVUT_SMOKE":"1","SVUT_REGRESS_POLICY":"allow-smoke"},False),
        ("mapped-gui-env-allow","allow-smoke",None,True)):
        rows,_=routine(name,policy,denied,1,extra=extra,env_mode=env_mode)
        assert rows["0009"]["original_result"]["formal_pass"] is False
        assert rows["0009"]["original_result"]["status"]=="UNCHECKED"
        assert rows["0009"]["original_result"]["qualification"]=="LIMITED"
        assert "authority_binding" not in rows["0009"]
    # No real independently administrator-controlled authority available:
    # report actual protected-site positive as BLOCKED, not fixture PASS.
    (evidence/"SITE_POSITIVE_BLOCKED.txt").write_text("Mapped user namespace correctly denied; administrator-controlled initial namespace/commercial site not available. Pure bucket test covers mixed PASS + SMOKE_PASS. No VA02.\n")
    if args.evidence:
        out=args.evidence.resolve();assert not out.exists()
        shutil.copytree(evidence,out)
        shutil.copytree(fixture,out/"controlled-inputs")
print("Mapped user namespace F3 refused FULL, actual LIMITED smoke preserved; protected positive BLOCKED, no VA02")
