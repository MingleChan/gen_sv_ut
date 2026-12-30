"""Build an in-memory, networkless Debian appliance for unchanged CTest fixtures."""
import base64,os,pathlib,subprocess,sys,shutil,re,hashlib,json,stat
from pathlib import Path
d=Path(__file__).resolve().parent
bin=d/'local/usr/bin'
repo=Path('/workspace/gen_sv_ut')
b=Path(sys.argv[1]).resolve()
proof=Path(sys.argv[2]).resolve()
proof.mkdir(parents=True,exist_ok=False)
root=proof/'stage'
tc=Path('/workspace/toolchain')
prefix=tc/'local/usr'
test_python=tc/'py/bin/python3'
def guest(raw):
    path=Path(raw)
    assert path.is_absolute() and '..' not in path.parts
    return root / str(path).lstrip('/')
def put(src,target=None):
    src=Path(src)
    if target is None: target=src
    dest=guest(target)
    if dest.exists(): return
    dest.parent.mkdir(exist_ok=True,parents=True)
    shutil.copyfile(src,dest)
    dest.chmod(0o755 if os.access(src,os.X_OK) else 0o644)
def elf(path, target=None):
    put(path,target)
    with open(path,'rb') as f:
        if f.read(4)!=b'\x7fELF':return
    output=subprocess.check_output(['ldd',path],text=True)
    assert 'not found' not in output,output
    for lib in re.findall(r"(?:^|\s)(/\S+)\s+\(0x",output,re.M):
        put(lib)
for folder in ['/bin','/sbin','/etc','/var','/dev','/sys','/proc','/tmp','/run','/root','/tools']:
    guest(folder).mkdir(exist_ok=True,parents=True)
guest('/tmp').chmod(0o1777)
guest('/etc/os-release').write_bytes(Path('/etc/os-release').read_bytes())
guest('/etc/passwd').write_text("root:x:0:0:root:/root:/bin/sh\n")
guest('/etc/group').write_text("root:x:0:\n")
put(bin/'busybox','/bin/busybox')
for applet in ['sh','cat','ls','touch','env','grep','ln','ls','pwd','which','head','tail','sed','sync','base64','poweroff','sleep','uname','date','dd','sort','tr','true','false','wc','xargs','expr','sha256sum']:
    p=guest('/bin/'+applet)
    if not p.is_symlink():p.symlink_to('busybox')
for app in ['bash','ldd','unshare','mount','umount','make','stat','readlink','chroot','setpriv','cp','id','chmod','rm','mkdir','mv','mktemp','dirname','basename','realpath','find','awk','cut','sha256sum','timeout','tee','cat','grep','sed','date','env','sort','tr','wc','touch','printf','ln','ls','xargs','expr']:
    source=Path(shutil.which(app,path='/usr/bin:/usr/sbin:/bin:/sbin'))
    elf(source,'/usr/bin/'+app)
guest('/bin/bash').symlink_to('/usr/bin/bash')
guest('/bin/mount').symlink_to('/usr/bin/mount')
guest('/bin/umount').symlink_to('/usr/bin/umount')
guest('/usr/bin/sh').symlink_to('/bin/sh')
elf('/usr/bin/python3.13')
guest('/usr/bin/python3').symlink_to('python3.13')
guest(test_python).parent.mkdir(exist_ok=True,parents=True)
guest(test_python).symlink_to('/usr/bin/python3.13')
for path in Path('/usr/lib/python3.13').rglob('*'):
    if not path.is_file() or '__pycache__' in path.parts or path.is_symlink():continue
    if path.suffix=='.so':elf(path)
    else:put(path)
cmake=next((tc/'py/lib').glob('python*/site-packages/cmake/data'))
elf(cmake/'bin/ctest','/usr/bin/ctest')
for item in [cmake/'share/cmake-3.31/Modules/CMake.cmake',cmake/'share/cmake-3.31/Modules/CMakeDetermineSystem.cmake']:
    put(item,Path('/usr')/item.relative_to(cmake))
for name in ['svut','formal_authority_provider_test']:elf(b/name)
put(b/'CTestTestfile.cmake')
for name in ['formal_authority_provider.py','regress_policy_authorized.py','private_authority_namespace.py']:put(repo/'native/tests'/name)
put(repo/'examples/demo_alu.sv')
for app in ['iverilog','vvp']:elf(prefix/'bin'/app)
ivl=prefix/'lib/x86_64-linux-gnu/ivl'
for f in ivl.rglob('*'):
    if f.is_file():elf(f)
guest('/usr/lib/x86_64-linux-gnu').mkdir(exist_ok=True,parents=True)
guest('/usr/lib/x86_64-linux-gnu/ivl').symlink_to(str(ivl))
init="""#!/bin/sh
export HOME=/root PATH=/usr/bin:/bin:/sbin LANG=C.UTF-8 LC_ALL=C.UTF-8 TMPDIR=/tmp
/bin/busybox mount -t proc proc /proc
/bin/busybox mount -t sysfs sysfs /sys
/bin/busybox mount -t devtmpfs devtmpfs /dev
exec </dev/console >/dev/console 2>&1
echo SVUT_BEGIN
uname -a
cat /etc/os-release
python3 --version
ctest --version
cd BUILD
sha256sum CTestTestfile.cmake svut formal_authority_provider_test /workspace/gen_sv_ut/native/tests/*.py
/bin/busybox mkdir -p /tmp/user /tmp/user-home Testing
/bin/busybox chown -R 1000:1000 /tmp/user /tmp/user-home Testing
stat -c "%u %g %a %n" / /tmp /tmp/user Testing /bin/true
/usr/bin/setpriv --reuid=1000 --regid=1000 --clear-groups env HOME=/tmp/user-home TMPDIR=/tmp/user ctest --verbose --output-junit /tmp/user/nonroot.xml --no-tests=error -R '^formal_authority_provider_namespace$'
first=$?
echo CTEST_UID1000_EXIT=$first
echo SVUT_UID1000_START
base64 /tmp/user/nonroot.xml
echo SVUT_UID1000_END
ctest --verbose --output-junit /tmp/tests.xml --no-tests=error -R '^regress_policy_mapped_authority$'
rc=$?
echo CTEST_GUEST_EXIT=$rc
echo SVUT_JUNIT_START
base64 /tmp/tests.xml
echo SVUT_JUNIT_END
echo SVUT_FINISHED
sync
poweroff -f
""".replace("BUILD",str(b))
root.chmod(0o755)
for directory in root.rglob('*'):
    if not directory.is_symlink() and directory.is_dir() and directory.name not in ("tmp","root"):
        directory.chmod(0o755)
guest('/init').write_text(init)
guest('/init').chmod(0o755)
(proof/'init.sh').write_text(init)
with (proof/'inputs.sha256').open('w') as log:
    for entry in sorted(root.rglob('*')):
        if not entry.is_symlink() and entry.is_file():
            print(hashlib.sha256(entry.read_bytes()).hexdigest()+'  /'+str(entry.relative_to(root)),file=log)
with (proof/'image.cpio.gz').open('wb') as f:
    subprocess.run(['bash','-euo','pipefail','-c','find . -print0 | sort -z | "$1" -o --null --format=newc --owner=0:0 --quiet | gzip -n -1','pack',bin/'cpio'],cwd=root,stdout=f,check=True)
print("packed",(proof/'image.cpio.gz').stat().st_size)
