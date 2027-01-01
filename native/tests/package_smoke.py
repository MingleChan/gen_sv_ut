"""Exercise an extracted archive outside the build tree (Python is test-only)."""
import hashlib
import json
import ntpath
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def isolated_environment(source, windows):
    # os.environ is case-insensitive on Windows. A plain dict copy isn't.
    env = {(k.upper() if windows else k): v for k, v in source.items()
           if not k.upper().startswith(("QT_", "LD_", "PYTHON"))}
    env["PATH"] = ntpath.join(env["SYSTEMROOT"], "System32") if windows else "/usr/bin:/bin"
    return env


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

        env = isolated_environment(os.environ, windows)
        exe = root / "bin" / ("svut.exe" if windows else "svut")
        project = work / "项目 & demo"
        args = ["-f", root / "examples/increment.sv", "-o", project]

        def run(*cmd, success=True):
            p = subprocess.run([exe, *cmd], cwd=work, env=env, capture_output=True, timeout=45)
            if (p.returncode == 0) != success:
                raise RuntimeError((cmd, p.returncode, p.stdout[-500:], p.stderr[-2000:]))
            return p.stdout

        run("--version")
        info = json.loads(run("edition"))
        deps = json.loads((root / "dependencies.json").read_text(encoding="utf-8"))
        assert info["edition"] == deps["edition"] == (root / "share/svut/edition.txt").read_text().strip()
        assert info["protocol_tools"] == deps["protocol_tools"]
        assert not info["network_required"] and not info["protocol_python_required"]
        example = root / "examples"
        dest = work / "protocol"
        profile = json.loads(run("protocol", "generate", example / "rtl/rv_slice.v",
                                 example / "rm/rv_slice.sv", dest))
        assert profile["profile"] == "ready_valid" and profile["edition"] == info["edition"]
        assert (dest / "uvs.json").is_file() == (info["edition"] == "UVS")
        assert not (dest / "report.json").exists()
        run(*args, "--gui", "--check-gui")
        if b"Written: 0 files" not in run(*args, "--update"):
            raise ValueError("No-op update rewrote files")
        run("--gui", "--check-gui", "-o", project)
        run("--gui", "--check-gui", "-o", work / "missing", success=False)
        # Windows deployments may disallow long paths. Enable on machines
        # where that configuration is supported, and always exercise on Linux.
        if not windows or os.environ.get("SVUT_TEST_LONG_PATH") == "1":
            deep = work
            while len(str(deep)) < 280:
                deep /= "验证 & nested project"
            run(*args[:-1], deep, "--gui", "--check-gui")
            if b"Written: 0 files" not in run(*args[:-1], deep, "--update"):
                raise ValueError("Long-path update rewrote files")
            extra = "tb/tests/nested/extra.svh"
            (deep / extra).parent.mkdir()
            (deep / extra).write_text("// extra source", encoding="utf8")
            hashes = json.loads(run("sync", deep))["file_hashes"]
            if not {"tb/env/dut_protocol.sv", extra} <= hashes.keys():
                raise ValueError("Incomplete long-path source inventory")
            run("--gui", "--check-gui", "-o", deep)
            print("Long-path generation, update, nested source scan and GUI reload passed")
        # Move the workbench away. CLI generation must still work, and --gui
        # must fail before creating a new project, even with a GUI on PATH.
        gui = root / "bin" / ("svut-studio.exe" if windows else "svut-studio")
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
