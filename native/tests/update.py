"""Exercise the native updater against the unmodified Python generator and migrator."""
import contextlib
import difflib
import io
import json
from pathlib import Path
import random
import re
import shutil
import tempfile

from generation import ROOT, generate, run, native_reference
from core.migrate import migrate
from gui import config

STATE = ".ut-state.json"
RM = "tb/env/dut_rm.sv"
PROTO = "tb/env/dut_protocol.sv"


def snapshot(root, stamps=True):
    result = {}
    for path in root.rglob("*"):
        key = path.relative_to(root).as_posix()
        if path.is_symlink():
            result[key] = path.readlink()
        else:
            result[key] = (path.read_bytes() if path.is_file() else None,
                           path.stat().st_mtime_ns if stamps else None)
    return result


def project(root):
    return {k: v for k, v in snapshot(root, False).items() if not k.startswith(".ut-backup-")}


def edit(path, before, after):
    text = path.read_text(encoding="utf8")
    assert before in text, before
    path.write_text(text.replace(before, after), encoding="utf8", newline="\n")


def same(expected, actual):
    if actual != expected:
        raise AssertionError("".join(difflib.unified_diff(expected.splitlines(True),
            actual.splitlines(True), "reference", "native"))[:1600])


def normalized(text, root):
    return re.sub(r"(?m)^\[INFO\] Backup: .*?$", "<backup>", text.replace(str(root.resolve()), "<root>"))


def updates(tmp, rtl):
    out, ref = tmp / "工程 space", tmp / "ref"
    args = ["-f", str(rtl), "-o"]
    initial = tmp / "absent" / "project"
    assert "Preview: 22" in run(tmp, *args, initial, "--dry-run").stdout
    assert not initial.parent.exists()
    with contextlib.redirect_stdout(io.StringIO()):
        assert generate([*native_reference(tmp), *args, str(ref)]) == 0
    cfg = config.load(ref)
    cfg["gui"]["in_cond"] = "保留手工设置"
    config.save(ref, cfg)
    (ref / "handmade").write_text("preserve")
    for key, region in [(RM, "rm0"), (RM, "rm1"), (PROTO, "protocol0"),
                        ("tb/env/dut_txn.sv", "constraints"), ("tb/env/dut_txn.sv", "randomize"),
                        ("tb/sva/dut_sva.sv", "assertions")]:
        marker = "// USER_CODE_BEGIN: " + region
        edit(ref/key, marker, marker + f"\n        // custom {region}")
    (ref/RM).write_bytes((ref/RM).read_bytes().replace(b"\n", b"\r\n"))
    shutil.copytree(ref, out)

    def compare(*opts, fail=False):
        before = snapshot(out)
        backups = set(out.glob(".ut-backup-*"))
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = generate([*native_reference(tmp), *args, str(ref), *opts])
        native = run(tmp, *args, out, *opts, success=not fail)
        assert code == native.returncode
        if not fail:
            same(normalized(stdout.getvalue(), ref), normalized(native.stdout, out))
            same(stderr.getvalue(), native.stderr)
        else:
            assert "conflict" in native.stderr
        if fail or "--dry-run" in opts or "Written: 0" in native.stdout:
            assert snapshot(out) == before
        else:
            saves = set(out.glob(".ut-backup-*")) - backups
            assert len(saves) == 1
            original = next(iter(saves))
            for path in original.rglob("*"):
                if path.is_file():
                    assert before[path.relative_to(original).as_posix()] == (path.read_bytes(), path.stat().st_mtime_ns)
        assert project(out) == project(ref)
        return native.stdout

    assert "Written: 0" in compare("--update")
    edit(rtl, "] dout", "] extra, dout")
    assert "[PORT] extra: None ->" in compare("--update", "--dry-run")
    compare("--update")
    assert all(f"custom {k}" in (out/RM).read_text(encoding="utf8") for k in ["rm0", "rm1"])
    assert config.load(out)["gui"]["in_cond"] == "保留手工设置"
    assert "Written: 0" in compare("--update")
    for base in [out, ref]:
        with (base/RM).open("ab") as f:
            f.write(b"// outside block")
    assert "Written: 0" in compare("--update")
    edit(rtl, "extra, dout", "other, dout")
    compare("--update", fail=True)
    compare("--dry-run", fail=True)
    report = compare("--force", "--dry-run")
    assert "[PORT] extra:" in report and "[PORT] other:" in report
    compare("--force")
    assert any(b"outside block" in p.read_bytes() for p in out.glob(".ut-backup-*/" + RM))
    # State equality is semantic, including when the user reformatted JSON.
    (out/STATE).write_text(json.dumps(json.loads((out/STATE).read_bytes()), sort_keys=True), encoding="utf8")
    before = snapshot(out)
    assert "Written: 0" in run(tmp, *args, out, "--update").stdout
    assert before == snapshot(out)
    print("Python/native update, baseline hashes, previews, conflicts, backups and no-op timestamps matched")


def migrations(tmp, rtl):
    target, ref, old = (tmp / name for name in ("new", "mref", "legacy"))
    run(tmp, "-f", rtl, "-o", target)
    for folder in [old, ref]:
        shutil.copytree(target, folder)
    (old/STATE).unlink()
    edit(old/RM, "// USER_CODE_BEGIN: rm0", "exp_txn.check_dout = 1;")
    edit(old/RM, "// USER_CODE_END: rm0", "")
    edit(old/PROTO, "return auto_out_fire;", "return !auto_out_fire;")
    edit(old/PROTO, 'return kind == "default" && beat.beat_valid;', "return 1'b0;")
    legacy = snapshot(old)
    before = snapshot(target)
    for apply in (False, True):
        log = io.StringIO()
        with contextlib.redirect_stdout(log):
            migrate(old, ref, apply)
        actual = run(tmp, "migrate", old, target, *(["--apply"] if apply else []))
        same(normalized(log.getvalue(), ref), normalized(actual.stdout, target))
        assert project(target) == project(ref) and snapshot(old) == legacy
        if not apply:
            assert snapshot(target) == before
    assert b"exp_txn.check_dout = 1;" in (target/RM).read_bytes()
    assert b"return !auto_out_fire;" in (target/PROTO).read_bytes()
    assert b'kind == "default"' in (target/PROTO).read_bytes()
    assert len(list(target.glob(".ut-backup-*"))) == 1
    before = snapshot(target)
    run(tmp, "migrate", target, target, "--apply", success=False)
    edit(old/RM, "exp_txn = init_exp_from_in(in_txn);", "custom_init();")
    run(tmp, "migrate", old, target, "--apply", success=False)
    edit(old/RM, "custom_init();", "exp_txn = init_exp_from_in(in_txn);")
    with (old/RM).open("ab") as f:
        f.write(b"\nvirtual function void calc_expected();\nendfunction\n")
    run(tmp, "migrate", old, target, "--apply", success=False)
    assert snapshot(target) == before
    print("Migration previews and writes matched, source intact, ambiguous hooks and custom initialization refused")


def protections(tmp, rtl):
    root = tmp / "unsafe"
    args = ["-f", rtl, "-o", root]
    run(tmp, *args)
    edit(rtl, "other, dout", "replaced, dout")

    def refuse(*flags):
        before = snapshot(root)
        run(tmp, *args, *flags, success=False)
        assert snapshot(root) == before

    data = (root/STATE).read_bytes()
    for corrupt in [b"{", b"null", b"[]", b'{"created":1,"files":{}}',
                    b'{"created":"t","files":{},"files":{}}', b'{"created":"t","files":{"x":"bad"}}']:
        (root/STATE).write_bytes(corrupt)
        refuse("--force")
    (root/STATE).write_bytes(data)
    original = (root/RM).read_bytes()
    for mark in [b"// USER_CODE_END: mismatched", b"// USER_CODE_BEGIN: nested",
                 b"// USER_CODE_END: rm0\n// USER_CODE_BEGIN: rm0\n// USER_CODE_END: rm0"]:
        (root/RM).write_bytes(original.replace(b"// USER_CODE_END: rm0", mark))
        refuse("--update")
    (root/RM).write_bytes(original + b"\xff")
    refuse("--force")
    (root/RM).write_bytes(original)
    (root/STATE).unlink()
    refuse("--update")
    (root/STATE).write_bytes(data)
    custom = tmp / "reserved"
    custom.mkdir()
    for reserved in (".ut-state.json", "ut_gui_config.json", ".ut-write-lock/file", ".ut-backup-foo/file"):
        tpl = custom / (reserved + ".tpl")
        tpl.parent.mkdir(exist_ok=True)
        tpl.write_text("overwrite")
        refuse("--force", "-t", custom)
        tpl.unlink()
    external = tmp / "external"
    (root/RM).rename(external)
    (root/RM).mkdir()
    refuse("--force")
    (root/RM).rmdir()
    external.rename(root/RM)
    link = tmp / "link"
    try:
        link.symlink_to(root, target_is_directory=True)
    except OSError:
        print("Symlinks unavailable on this host")
        return
    run(tmp, "-f", rtl, "-o", link, "--force", success=False)
    for name in [STATE, RM, "tb"]:
        dest = root/name
        dest.rename(external)
        before = snapshot(external) if external.is_dir() else external.read_bytes()
        dest.symlink_to(external, target_is_directory=external.is_dir())
        refuse("--force")
        refuse("--update", "--dry-run")
        assert before == (snapshot(external) if external.is_dir() else external.read_bytes())
        dest.unlink()
        external.rename(dest)
    print("Invalid metadata, malformed regions, missing baseline, reserved paths, directories and links refused")


def diffs(tmp, rtl):
    rng = random.Random(7)
    root, templates = tmp / "diff", tmp / "diff_tpl"
    templates.mkdir()
    args = ["-f", rtl, "-o", root, "-t", templates]
    expected = []
    pairs = [("", "line\n"), ("line\n", ""), ("x", "y"), ("hello\n", "hello\nworld"),
             ("same\n" * 300, "same\n" * 250 + "change\n" + "same\n" * 50)]
    for count in (12, 80, 199, 201, 350):
        for _ in range(5):
            old = [str(rng.randrange(count // 4)) + "\n" for _ in range(count)]
            new = old[:]
            for _ in range(10):
                i = rng.randrange(len(new))
                new[i:i+rng.randrange(4)] = ["custom\n"] * rng.randrange(4)
            pairs.append(("".join(old), "".join(new)))
    for i, (old, new) in enumerate(pairs):
        name = f"case{i:02}.sv"
        (templates/(name+".tpl")).write_bytes(old.encode())
        expected.append("".join(difflib.unified_diff(old.splitlines(True), new.splitlines(True),
                                                       "old/"+name, "new/"+name)) + "\n")
    run(tmp, *args)
    for i, (old, new) in enumerate(pairs):
        (templates/f"case{i:02}.sv.tpl").write_bytes(new.encode())
    before = snapshot(root)
    actual = run(tmp, *args, "--dry-run")
    same("".join(expected) + f"[INFO] Preview: {len(pairs)+1} files\n", actual.stdout)
    assert snapshot(root) == before
    print(f"{len(pairs)} unified diffs matched difflib")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        tmp = Path(directory)
        rtl = tmp / "increment.sv"
        shutil.copyfile(ROOT/"examples/increment.sv", rtl)
        updates(tmp, rtl)
        migrations(tmp, rtl)
        protections(tmp, rtl)
        diffs(tmp, rtl)
