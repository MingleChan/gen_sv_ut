#!/usr/bin/env python3
"""Run exact CTest names and retain JUnit plus an inventory reconciliation.

A clean output path is required. Unselected, omitted or skipped tests are
never counted as passes. A separate build directory is needed per runner.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from reconcile_ctest import reconcile


def command(args, destination, *, env=None, check=True):
    with destination.open("wb") as out:
        return subprocess.run(args, stdout=out, stderr=subprocess.STDOUT, env=env,
                              check=check).returncode


def capture(build, output, names, folders=(), extra_env=None):
    if len(set(names)) != len(names) or any(not re.fullmatch(r"[A-Za-z0-9_.-]+", n) for n in names):
        raise ValueError("invalid or duplicate test name")
    output.mkdir(parents=True, exist_ok=False)
    command(["git", "rev-parse", "HEAD"], output / "subject")
    command(["git", "status", "--porcelain=v1"], output / "status")
    prefix = ["ctest", "--test-dir", str(build)]
    command(prefix + ["-N"], output / "registration.log")
    discovery = output / "discovery.json"
    command(prefix + ["--show-only=json-v1"], discovery)
    inventory = output / "svut-test-inventory.txt"
    shutil.copyfile(build / inventory.name, inventory)
    expected = reconcile(inventory, discovery, None)
    needed = set(names) if names else set(expected["execution"])
    missing = needed - expected["execution"].keys()
    if missing:
        raise ValueError(f"unregistered cases: {sorted(missing)}")
    versions = {}
    for exe in ("svut", "svut-studio"):
        if (build / exe).is_file():
            versions[exe] = hashlib.sha256((build / exe).read_bytes()).hexdigest()
    (output / "sha256.json").write_text(json.dumps(versions, indent=2) + "\n")
    # Keep previous artifacts for diagnosis, outside the current sample.
    # Accept only a build-local output declared by an actual selected test.
    declared = {v.split("=", 1)[1] for test in json.loads(discovery.read_bytes())["tests"]
                if test["name"] in needed for prop in test.get("properties", []) if prop["name"] == "ENVIRONMENT"
                for v in prop["value"] if v.startswith("SVUT_") and "=" in v}
    # Some standalone tests take their output directory as a positional
    # argument. Still require an exact build-local path on a selected test.
    declared.update(arg for test in json.loads(discovery.read_bytes())["tests"] if test["name"] in needed
                    for arg in test.get("command", [])[1:] if arg.endswith("-evidence"))
    for leaf in folders:
        path = build / leaf
        if not re.fullmatch(r"[A-Za-z0-9_-]+-evidence", leaf) or str(path) not in declared:
            raise ValueError("not a declared test evidence directory: " + leaf)
        if path.is_symlink() or path.exists() and not path.is_dir():
            raise ValueError("unexpected artifact type: " + leaf)
        if path.exists():
            (output / "previous").mkdir(exist_ok=True)
            shutil.move(str(path), output / "previous" / leaf)
    junit = output / "results.xml"
    args = prefix + ["--no-tests=error", "--output-on-failure", "--test-output-size-passed", "10485760",
                     "--test-output-size-failed", "10485760", "--output-junit", str(junit)]
    if names:
        args.extend(["-R", "^(" + "|".join(map(re.escape, names)) + ")$"])
    (output / "requested.txt").write_text("".join(n + "\n" for n in sorted(needed)))
    with tempfile.TemporaryDirectory(prefix="svut-ctest-") as root:
        env = dict(os.environ)
        for key in ("HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"):
            path = Path(root) / key
            path.mkdir(mode=0o700)
            env[key] = str(path)
        for key, leaf in (extra_env or {}).items():
            if not re.fullmatch("SVUT_[A-Z0-9_]+", key) or ".." in Path(leaf).parts or Path(leaf).is_absolute():
                raise ValueError("invalid artifact environment")
            env[key] = str(output / leaf)
            (output / leaf).parent.mkdir(exist_ok=True, parents=True)
        code = command(args, output / "ctest.log", env=env, check=False)
    (output / "ctest.exit").write_text(str(code) + "\n")
    for leaf in folders:
        path = build / leaf
        if path.is_dir() and not path.is_symlink():
            shutil.copytree(path, output / leaf, symlinks=True)
    results = reconcile(inventory, discovery, junit)
    (output / "counts.json").write_text(json.dumps(results, indent=2, ensure_ascii=False) + "\n")
    passed = {name for name, state in results["execution"].items() if state == "PASS"}
    print(f"requested={len(needed)} passed={len(passed)} ctest={code} omitted={len(results['omitted'])}")
    if code or passed != needed:
        raise ValueError(f"not passed: {sorted(needed-passed)}, unexpected: {sorted(passed-needed)}")
    for leaf in folders:
        if not (output / leaf).is_dir() or not any((output / leaf).iterdir()):
            raise ValueError("missing output: " + leaf)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("tests", nargs="*", help="exact names, default all registered")
    parser.add_argument("--evidence-dir", action="append", default=[])
    parser.add_argument("--artifact", action="append", default=[], metavar="SVUT_ENV=relative/path")
    opts = parser.parse_args()
    try:
        capture(opts.build.resolve(), opts.output.resolve(), opts.tests, opts.evidence_dir,
                dict(s.split("=", 1) for s in opts.artifact))
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        parser.exit(1, f"capture failed: {err}\n")
