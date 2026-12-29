"""Actual fixed-path protection checks in a private tmpfs chroot.

The positive fixture is synthetic and tests the provider mechanism only.
No commercial simulator qualification, production registry creation, or
alternate provider path is performed. Host /etc is never mutated.
"""
import copy
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

def require(ok,why):
    if not ok:
        raise AssertionError(why)

def run(args,**kwargs):
    return subprocess.run(args,check=True,text=True,timeout=10,**kwargs)

def encode(doc):
    return json.dumps(doc,sort_keys=True,separators=(",",":"))

def private_worker(exe,root,parent_namespace):
    # This guard is repeated in the worker itself, before a mount or write.
    require(os.geteuid()==0 and os.readlink("/proc/self/ns/mnt")!=parent_namespace,
            "private namespace required")
    run(["mount","--make-rprivate","/"])
    run(["mount","-t","tmpfs","-o","mode=0755,size=64m","tmpfs",str(root)])
    require(root.stat().st_uid==0,"private root ownership")
    for dirname in ("etc","etc/svut"):
        (root/dirname).mkdir(mode=0o755)
    # Actual procfs is required to distinguish the mapped namespace from
    # a missing procfs. Its mount is private/read-only and only self
    # namespace state is read by the probe.
    procfs=root/"proc";procfs.mkdir()
    run(["mount","--bind","/proc",str(procfs)])
    run(["mount","-o","remount,bind,ro",str(procfs)])
    private=root/"etc/svut"
    registry=private/"qualified-runs.v1.json"
    probe=root/"probe"
    shutil.copy2(exe,probe)
    # Copy only the actual linked dynamic loader and library dependencies;
    # no site files or credentials. Dereference the observed lib symlinks.
    deps=run(["ldd",str(exe)],capture_output=True).stdout
    for line in deps.splitlines():
        words=line.split()
        if "=>" in words:
            candidate=words[words.index("=>")+1]
        elif words:
            candidate=words[0]
        else:
            continue
        if not candidate.startswith("/"):
            continue
        dst=root/candidate.lstrip("/")
        dst.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(candidate,dst)
        dst.chmod(0o755)
    fixture=json.loads(run(["chroot",str(root),"/probe","--fixture"],capture_output=True).stdout)
    record={"record_id":"controlled-provider-record","grant":"FULL","binding":fixture}
    good={"schema":"svut.qualified-runs.v1","records":[record]}

    def store(doc):
        if registry.is_symlink() or registry.exists():
            registry.unlink()
        registry.write_text(encode(doc),encoding="utf-8")
        registry.chmod(0o644)
    def inspect(binding=None,env=None):
        args=["chroot",str(root),"/probe","--probe"]
        if binding is not None:
            args.append(encode(binding))
        observed=json.loads(run(args,capture_output=True,env=env).stdout)
        product=observed["product"]
        require(not product["available"] and not product["current"] and
                not product["cached"]["approved"] and not product["fresh"]["approved"],
                "product must fail closed in user-mapped namespace: "+str(product))
        return observed
    def denied(label,binding=None,expected_available=None,env=None):
        observed=inspect(binding,env)
        require(not observed["cached"]["approved"] and not observed["fresh"]["approved"],label+":"+str(observed))
        if expected_available is not None:
            require(observed["available"]==expected_available,label+": wrong availability "+str(observed))
        print("DENIED",label,observed["fresh"]["reason"],flush=True)
    denied("missing fixed registry",expected_available=False)
    alternate=private/"alternate.json";alternate.write_text(encode(good),encoding="utf-8")
    env=dict(os.environ,SVUT_QUALIFICATION="FULL",SVUT_AUTHORITY_PATH="/etc/svut/alternate.json",
             SVUT_QUALIFIED_RUNS="/etc/svut/alternate.json")
    denied("explicit FULL and environment alternate provider path do not grant",expected_available=False,env=env)
    alternate.unlink()
    store({"schema":good["schema"],"records":[]})
    denied("valid empty registry no grant",expected_available=True)
    store(good)
    observed=inspect()
    require(observed["available"] and observed["current"] and observed["cached"]["approved"] and observed["fresh"]["approved"],
            "controlled protected provider exact match "+str(observed))
    require(observed["cached"]["record_id"]==record["record_id"] and len(observed["cached"]["registry_sha256"])==64,
            "provider proof identity")
    require("mapped namespace" in observed["product"]["fresh"]["reason"],
            "actual mapped user namespace rejection not observed: "+str(observed["product"]))
    print("MATCH controlled file/matching mechanism ONLY; PRODUCT DENIED mapped user namespace",flush=True)
    # A different genuine procfs file can retain the same filesystem
    # magic even after a process-controlled bind overlay. The actual child
    # remains alive while we mount/unmount only inside the private chroot.
    # Current host does not provide an initial namespace parent to spoof;
    # this real negative exercises the kernel mount-ID guard itself.
    for leaf in ("uid_map","ns"):
        proc=subprocess.Popen(["chroot",str(root),"/probe","--overlay-probe"],
                              stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        target=None;mounted=False
        try:
            pid=json.loads(proc.stdout.readline())["pid"]
            require(isinstance(pid,int) and pid>0,"overlay probe pid")
            source=root/"proc"/str(os.getpid())/leaf
            target=root/"proc"/str(pid)/leaf
            require(source.exists() and target.exists(),"genuine private proc entries")
            mount=subprocess.run(["mount","--bind",str(source),str(target)],
                                 capture_output=True,text=True,timeout=10)
            mounted=mount.returncode==0
            proc.stdin.write("probe\n");proc.stdin.flush()
            result=json.loads(proc.stdout.readline())
            require(not result["available"] and not result["decision"]["approved"],
                    "overlay/mapped namespace must fail closed "+str(result))
            if mounted:
                require("mount identity differs" in result["decision"]["reason"],
                        "actual proc bind overlay not rejected by mount identity "+str(result))
                print("DENIED actual genuine procfs bind overlay",leaf,flush=True)
                run(["umount",str(target)]);mounted=False
            else:
                print("BLOCKED actual proc bind-overlay construction",leaf,mount.stderr.strip(),
                      "; ordinary mapped namespace still denied",flush=True)
            stdout,stderr=proc.communicate("cleanup\n",timeout=10);require(proc.returncode==0,stderr)
        finally:
            if mounted:
                run(["umount",str(target)])
            if proc.poll() is None:proc.kill();proc.wait()
    for key,value in {
        "project":"/fixture/another_project","log":"/fixture/project/sim/log/run/another.log",
        "run_id":"different","testcase":"tc_other","seed":"42","backend":"vcs",
        "version":"different","profile":"normal/0/2","tool":"/fixture/bin/other",
        "tool_sha256":"e"*64,"argv_sha256":"e"*64,"inputs_sha256":"e"*64,
        "raw_sha256":"e"*64,"execution":"FAILED",
    }.items():
        different=dict(fixture,**{key:value})
        denied("one changed binding "+key,different,expected_available=True)
    for l1 in ("icarus","verilator","unknown"):
        modified=copy.deepcopy(good)
        modified["records"][0]["binding"]["backend"]=l1
        store(modified)
        denied("protected registry cannot elevate "+l1,modified["records"][0]["binding"])
    # Restore the same exact good contents for permission and path checks.
    store(good)
    registry.chmod(0o664);denied("group-writable registry",expected_available=False)
    registry.chmod(0o646);denied("world-writable registry",expected_available=False)
    registry.chmod(0o644)
    # The namespace maps only the invoking UID. A read-only bind of an
    # actual host-owned public executable remains foreign-owned here. No
    # host file is edited; the mount and target exist only in this chroot.
    nonowner=Path("/bin/true").resolve()
    if nonowner.stat().st_uid!=0:
        run(["mount","--bind",str(nonowner),str(registry)])
        run(["mount","-o","remount,bind,ro",str(registry)])
        try:
            observed=inspect()
            require(not observed["available"] and not observed["fresh"]["approved"] and
                    "root-owned" in observed["fresh"]["reason"],"foreign owner check "+str(observed))
            print("DENIED foreign-owned registry inode",flush=True)
        finally:
            run(["umount",str(registry)])
    else:
        print("SKIP foreign-owner inode case: no unmapped owner in this namespace",flush=True)
    private.chmod(0o775);denied("group-writable site directory",expected_available=False);private.chmod(0o755)
    (root/"etc").chmod(0o777);denied("world-writable etc",expected_available=False);(root/"etc").chmod(0o755)
    root.chmod(0o777);denied("world-writable root",expected_available=False);root.chmod(0o755)
    store(good)
    backup=private/"real.json";registry.rename(backup);registry.symlink_to("real.json")
    denied("registry symlink to otherwise valid protected file",expected_available=False)
    registry.unlink();backup.rename(registry)
    moved=root/"etc/real-svut";private.rename(moved);private.symlink_to("real-svut",target_is_directory=True)
    denied("site directory symlink",expected_available=False)
    private.unlink();moved.rename(private)
    etc=root/"etc";actual=root/"real-etc";etc.rename(actual);etc.symlink_to("real-etc",target_is_directory=True)
    denied("etc directory symlink",expected_available=False)
    etc.unlink();actual.rename(etc)
    registry.unlink();registry.mkdir()
    denied("directory registry",expected_available=False);registry.rmdir()
    os.mkfifo(registry,0o644);denied("FIFO registry (must not block)",expected_available=False);registry.unlink()
    with registry.open("wb") as out:
        out.truncate(33*1024*1024)
    denied("oversized registry",expected_available=False)
    # Strict records: do not accept a parser's last-key-wins ambiguity.
    store(good);registry.write_text('{"schema":"svut.qualified-runs.v1","schema":"svut.qualified-runs.v1","records":[]}')
    denied("duplicate JSON object key",expected_available=False)
    registry.write_text('{"schema":"svut.qualified-runs.v1","records":'+'['*200+'0'+']'*200+'}')
    denied("excessive JSON nesting",expected_available=False)
    for label,mutate in [
        ("unknown schema",lambda d:d.update(schema="svut.qualified-runs.v2")),
        ("unknown registry key",lambda d:d.update(extra=True)),
        ("unknown grant",lambda d:d["records"][0].update(grant="LIMITED")),
        ("unknown record key",lambda d:d["records"][0].update(extra=True)),
        ("duplicate record id",lambda d:d["records"].append(dict(record,binding=dict(fixture,seed="42")))),
        ("duplicate exact binding",lambda d:d["records"].append(dict(record,record_id="other-record"))),
        ("bad raw digest",lambda d:d["records"][0]["binding"].update(raw_sha256="oops")),
    ]:
        modified=copy.deepcopy(good);mutate(modified);store(modified);denied(label,expected_available=False)
    # Real snapshot replacement, even with same bytes and timestamp, must
    # invalidate the previously loaded group authority through inode checks.
    store(good)
    proc=subprocess.Popen(["chroot",str(root),"/probe","--snapshot-change"],
                          stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    try:
        ready=json.loads(proc.stdout.readline())
        require(ready["ready"],"snapshot ready")
        old=registry.stat()
        replacement=private/"replacement"
        replacement.write_bytes(registry.read_bytes());replacement.chmod(0o644)
        os.utime(replacement,ns=(old.st_atime_ns,old.st_mtime_ns))
        replacement.replace(registry)
        stdout,stderr=proc.communicate("mutated\n",timeout=10)
        require(proc.returncode==0,stderr)
        result=json.loads(stdout)
        require(not result["old_current"] and result["fresh"]["approved"] and not result["product"]["approved"],
                "same bytes replacement or namespace product rejection failed "+str(result))
    finally:
        if proc.poll() is None:
            proc.kill();proc.wait()
    print("DENIED stale group snapshot after same-bytes same-mtime inode replacement",flush=True)
    # Same inode and restored mtime, but a withdrawn grant must also
    # invalidate the previous snapshot before publishing a group result.
    proc=subprocess.Popen(["chroot",str(root),"/probe","--snapshot-change"],
                          stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    try:
        require(json.loads(proc.stdout.readline())["ready"],"snapshot ready for withdrawal")
        old=registry.stat()
        registry.write_text(encode({"schema":good["schema"],"records":[]}),encoding="utf-8")
        os.utime(registry,ns=(old.st_atime_ns,old.st_mtime_ns))
        stdout,stderr=proc.communicate("withdrawn\n",timeout=10);require(proc.returncode==0,stderr)
        result=json.loads(stdout)
        require(not result["old_current"] and not result["fresh"]["approved"] and not result["product"]["approved"],
                "withdrawal or namespace product rejection failed "+str(result))
    finally:
        if proc.poll() is None:proc.kill();proc.wait()
    print("DENIED stale group snapshot after grant withdrawn",flush=True)
    print("protected file/matching mechanism + mapped-namespace production denial PASS; trusted-site positive and commercial qualification/VA02 BLOCKED",flush=True)

def main():
    if len(sys.argv)>=2 and sys.argv[1]=="--worker":
        private_worker(Path(sys.argv[2]),Path(sys.argv[3]),sys.argv[4]);return 0
    require(len(sys.argv)==2,"path to provider test binary required")
    if not sys.platform.startswith("linux") or not shutil.which("unshare") or not shutil.which("chroot"):
        print("private Linux user/mount namespace unavailable",file=sys.stderr);return 77
    exe=Path(sys.argv[1]).resolve(strict=True)
    parent=os.readlink("/proc/self/ns/mnt")
    probe=subprocess.run(["unshare","--user","--map-root-user","--mount","--propagation","private",
                          "sh","-c",'test "$(id -u)" = 0 && test "$(readlink /proc/self/ns/mnt)" != "$1" && mount --make-rprivate /',
                          "svut-provider-probe",parent],capture_output=True,text=True,timeout=10)
    if probe.returncode:
        print("private Linux user/mount namespace BLOCKED:",probe.stderr.strip(),file=sys.stderr);return 77
    with tempfile.TemporaryDirectory(prefix="svut-protected-provider-") as tmp:
        child=subprocess.run(["unshare","--user","--map-root-user","--mount","--propagation","private",
                               sys.executable,str(Path(__file__).resolve()),"--worker",str(exe),tmp,parent],
                              timeout=120)
        return child.returncode if child.returncode>=0 else 128-child.returncode

if __name__=="__main__":
    sys.exit(main())
