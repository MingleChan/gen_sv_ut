"""No SDK or EDA required. Exercise rejection gates and archive metadata only."""
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "tools"
sys.path.insert(0, str(TOOLS))
from build_native import qt_source
from package_native import WINDOWS_SYSTEM
from package_smoke import isolated_environment


def invoke(script, *args, rejection=None):
    result = subprocess.run([sys.executable, "-B", TOOLS / script, *args], capture_output=True, timeout=30)
    if rejection:
        assert result.returncode and rejection in result.stderr, result
    else:
        assert result.returncode == 0 and result.stdout.count(b"OK ") == 2, result


def digest(data):
    return hashlib.sha256(data).hexdigest()


def sums(files):
    return "".join(f"{digest(data)}  {name}\n" for name, data in files.items()).encode()


def fixture(work, target, edition, marker=None):
    # Deliberately non-executable metadata fixtures. No claim of ABI compatibility.
    win = target != "el7"
    suffix = f"windows-x64-{target}" if win else "linux-x86_64-el7"
    base = "gen_sv_ut-preview-" + ("uvs-" if edition == "UVS" else "") + suffix
    archive = work / (base + (".zip" if win else ".tar.gz"))
    data = dict(target=target, qt="6.8.3" if win else "6.5.3", edition=edition)
    keys = (["bin/svut.exe", "bin/svut-studio.exe", "plugins/platforms/qwindows.dll"] if win else
            ["bin/svut", "bin/svut-studio", "plugins/platforms/libqxcb.so", "verify-el7.sh"])
    files = {name: b"metadata test" for name in keys}
    files["dependencies.json"] = json.dumps(data).encode()
    files["share/svut/edition.txt"] = ((marker or edition) + "\n").encode()
    files["SHA256SUMS"] = sums(files)
    if win:
        with zipfile.ZipFile(archive, "w") as handle:
            for name, content in files.items():
                handle.writestr(base + "/" + name, content)
    else:
        with tarfile.open(archive, "w:gz") as handle:
            for name, content in files.items():
                item = tarfile.TarInfo(base + "/" + name)
                item.size = len(content)
                handle.addfile(item, io.BytesIO(content))
    return archive


def main(work):
    for key in ("SYSTEMROOT", "SystemRoot"):
        env = isolated_environment({key: r"C:\Windows", "Path": "sdk", "Qt_Plugin_Path": "qt",
                                    "PYTHONHOME": "py", "LD_LIBRARY_PATH": "libs"}, True)
        assert env == {"SYSTEMROOT": r"C:\Windows", "PATH": r"C:\Windows\System32"}
    assert isolated_environment({"PATH": "sdk", "HOME": "/tmp", "QT_DIR": "qt"}, False) == {
        "PATH": "/usr/bin:/bin", "HOME": "/tmp"}

    # Qt 6.8's qwindows.dll uses Windows UI Automation. The platform
    # plugin itself and the VC runtime still have to be shipped.
    assert "UIAutomationCore.DLL".lower() in WINDOWS_SYSTEM
    assert not WINDOWS_SYSTEM.intersection({"qwindows.dll", "qt6core.dll", "vcruntime140.dll", "uvs.dll"})
    for problem in ("Offline build", "Unexpected SHA256"):
        try:
            qt_source("6.5.3", None, work)
        except ValueError as exc:
            assert problem in str(exc), exc
        else:
            raise AssertionError("missing or incorrect local SDK accepted")
        (work / "qtbase-everywhere-src-6.5.3.tar.xz").write_bytes(b"incorrect")
    marker = work / "share/svut/edition.txt"
    marker.parent.mkdir(parents=True)
    marker.write_bytes(b"OPEN\n")
    invoke("package_native.py", "--target", "el7", "--edition", "uvs", "--install", work,
           "--qt", work, "--qt-source", work, "--runtime", work, "--output", work / "output",
           rejection=b"Installed edition differs")
    assert not (work / "output").exists()

    def verify(*pair, rejection=None):
        (work / "SHA256SUMS").write_bytes(sums({f.name: f.read_bytes() for f in pair}))
        invoke("verify_native_archives.py", work, rejection=rejection)

    for edition in ("OPEN", "UVS"):
        linux = fixture(work, "el7", edition)
        for target in ("msvc", "mingw"):
            verify(linux, fixture(work, target, edition))
    verify(linux, fixture(work, "msvc", "OPEN"), rejection=b"mixed backend editions")
    verify(linux, fixture(work, "msvc", "UVS", "OPEN"), rejection=b"edition marker")
    verify(fixture(work, "mingw", "UVS"), fixture(work, "msvc", "UVS"), rejection=b"duplicate platform")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        main(Path(directory))
    print("Offline source, packaging edition and paired archive checks passed")
