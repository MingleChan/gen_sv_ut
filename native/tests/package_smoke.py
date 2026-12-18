"""Exercise an extracted archive outside the build tree (Python is test-only)."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def smoke(archive):
    windows = os.name == "nt"
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        shutil.unpack_archive(archive, work)
        folder, = work.iterdir()
        root = folder.rename(work / "安装 目录")
        files = {p.relative_to(root).as_posix(): p for p in root.rglob("*") if p.is_file()}
        for line in files.pop("SHA256SUMS").read_text(encoding="utf8").splitlines():
            expected, key = line.split("  ", 1)
            with files.pop(key).open("rb") as f:
                if hashlib.file_digest(f, "sha256").hexdigest() != expected:
                    raise ValueError(key)
        if files or list(root.rglob("*.py")):
            raise ValueError("Unlisted files or Python scripts in package")

        env = {k: v for k, v in os.environ.items() if not k.startswith(("QT_", "LD_", "PYTHON"))}
        env["PATH"] = os.path.join(env["SystemRoot"], "System32") if windows else "/usr/bin:/bin"
        exe = root / "bin" / ("gen_sv_ut.exe" if windows else "gen_sv_ut")
        project = work / "项目 & demo"
        args = ["-f", root / "examples/increment.sv", "-o", project]

        def run(*cmd, success=True):
            p = subprocess.run([exe, *cmd], cwd=work, env=env, capture_output=True, timeout=45)
            if (p.returncode == 0) != success:
                raise RuntimeError((cmd, p.returncode, p.stdout[-500:], p.stderr[-2000:]))
            return p.stdout

        run("--version")
        run(*args, "--gui", "--check-gui")
        if b"Written: 0 files" not in run(*args, "--update"):
            raise ValueError("No-op update rewrote files")
        run("--gui", "--check-gui", "-o", project)
        run("--gui", "--check-gui", "-o", work / "missing", success=False)
        # Move the workbench away. CLI generation must still work, and --gui
        # must fail before creating a new project, even with a GUI on PATH.
        gui = root / "bin" / ("gen_sv_ut_gui.exe" if windows else "gen_sv_ut_gui")
        gui.rename(work / gui.name)
        run("sync", project)
        other = work / "second"
        run(*args[:-1], other, "--gui", "--check-gui", success=False)
        if other.exists():
            raise ValueError("Unexpected generation with missing GUI")
        run(*args[:-1], other)
        print("Archive hashes, relocated CLI and GUI, project access and missing-GUI handling passed")


if __name__ == "__main__":
    smoke(Path(sys.argv[1]).resolve())
