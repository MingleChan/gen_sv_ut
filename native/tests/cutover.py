"""Exercise upgrade and out-of-place rollback using both shipping default template sets."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from generation import ROOT, native_reference, run
from update import RM, STATE, edit, snapshot
from gui import config

MAKE = "sim/Makefile"
HELPER = "sim/uvs_tools.py"


def legacy(tmp, rtl, dest, *options):
    result = subprocess.run([sys.executable, ROOT / "gen_sv_ut.py", "-f", rtl, "-o", dest, *options],
                            cwd=tmp, env=dict(os.environ, PYTHONIOENCODING="utf-8"),
                            encoding="utf-8", capture_output=True, timeout=30)
    if result.returncode:
        raise AssertionError(result.stderr)
    return result.stdout


def current_cutover(tmp, rtl, original):
    # Current default templates may intentionally diverge from Python.  Keep
    # the strict historical two-file proof below, plus this independent upgrade
    # against the actual native default and its preservation contract.
    candidate = shutil.copytree(original, tmp / "current-native")
    before = snapshot(candidate)
    args = ["-f", rtl, "-o", candidate, "--update"]
    preview = run(tmp, *args, "--dry-run").stdout
    assert "+++ new/sim/Makefile" in preview and snapshot(candidate) == before
    run(tmp, *args)
    after = snapshot(candidate)
    for path in (HELPER, "ut_gui_config.json", "tb/tests/local.sv", "sim/log/history.log"):
        assert after[path] == before[path], path
    assert "// 手写模型" in (candidate / RM).read_text(encoding="utf8")
    assert HELPER not in json.loads((candidate / STATE).read_bytes())["files"]
    assert b'"$(SVUT)" uvs compile' in (candidate / MAKE).read_bytes()
    backup, = candidate.glob(".ut-backup-*")
    for key, saved in snapshot(backup).items():
        if saved[0] is not None:
            assert saved == before[key], key
    assert "Written: 0 files" in run(tmp, *args).stdout
    assert snapshot(candidate) == after
    print("Current native template upgrade preserved hand edits, configuration, custom files and logs.")


def exercise(tmp):
    rtl = tmp / "increment.sv"
    shutil.copy2(ROOT / "examples" / rtl.name, rtl)
    original = tmp / "旧工程 snapshot"
    legacy(tmp, rtl, original)
    assert HELPER in json.loads((original / STATE).read_bytes())["files"]
    marker = "// USER_CODE_BEGIN: rm0"
    edit(original / RM, marker, marker + "\n        // 手写模型")
    cfg = config.load(original)
    cfg["gui"]["draft"] = True
    cfg["gui"]["in_cond"] = "valid && ready"
    config.save(original, cfg)
    (original / "tb/tests/local.sv").write_bytes(b"// custom\r\n")
    (original / "sim/log").mkdir(exist_ok=True)
    (original / "sim/log/history.log").write_bytes(b"\xff\x00")
    frozen = snapshot(original)
    current_cutover(tmp, rtl, original)
    historical = native_reference(tmp)

    candidate = shutil.copytree(original, tmp / "候选 native")
    before = snapshot(candidate)
    args = ["-f", rtl, "-o", candidate, "--update", *historical]
    preview = run(tmp, *args, "--dry-run").stdout
    assert "+++ new/sim/Makefile" in preview and "Preview: 2 files" in preview
    assert snapshot(candidate) == before
    assert "Written: 2 files" in run(tmp, *args).stdout
    backup, = candidate.glob(".ut-backup-*")
    changed = {MAKE, STATE}
    saved = {k: v for k, v in snapshot(backup).items() if v[0] is not None}
    assert saved == {k: before[k] for k in changed}
    after = snapshot(candidate)
    files = {k for k, v in after.items() if v[0] is not None and not k.startswith(backup.name + "/")}
    assert files == {k for k, v in before.items() if v[0] is not None}
    assert {k for k in files if after[k] != before[k]} == changed
    assert HELPER not in json.loads((candidate / STATE).read_bytes())["files"]
    assert b'"$(SVUT)" uvs compile' in (candidate / MAKE).read_bytes()
    assert "Written: 0 files" in run(tmp, *args).stdout
    assert snapshot(candidate) == after
    print("Upgrade changed only Makefile and state. Originals backed up, legacy script, model, draft and logs intact.")

    conflict = shutil.copytree(original, tmp / "conflict")
    with (conflict / MAKE).open("ab") as out:
        out.write(b"\nLOCAL = custom\n")
    modified = snapshot(conflict)
    for opts in (("--dry-run",), ()):
        error = run(tmp, "-f", rtl, "-o", conflict, "--update", *historical, *opts, success=False).stderr
        assert MAKE in error and "conflict" in error
        assert snapshot(conflict) == modified
    print("An edited legacy Makefile blocked preview and upgrade without writes.")

    restored = shutil.copytree(original, tmp / "恢复 restored")
    assert snapshot(restored) == frozen
    assert "Written: 0 files" in legacy(tmp, rtl, restored, "--update")
    assert snapshot(restored) == snapshot(original) == frozen
    assert snapshot(candidate) == after
    print("Separate snapshot restored bytes and mtimes, Python update wrote zero files, candidate untouched.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        exercise(Path(folder))
