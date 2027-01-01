"""The local diagnosis, draft and coverage tools must not route to a sender."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()
examples = Path(__file__).resolve().parents[2] / "examples" / "own_dut"
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)

    def run(*args):
        return subprocess.run([cli, *args], cwd=root, env={**os.environ, "PATH": ""},
                              capture_output=True, timeout=30)

    for action in ("plan", "send", "cancel", "verify", "capabilities"):
        rejected = run("ai", action)
        assert rejected.returncode == 2 and b"Only local commands" in rejected.stderr
    assert not list(root.iterdir())
    invalid = json.loads(run("ai", "diagnose").stdout)
    assert invalid["state"] == "invalid" and not invalid["formal_signoff"]
    for action in ("draft", "coverage-suggestions"):
        assert f"svut ai {action}".encode() in run("ai", action).stderr
    env = run("protocol", "generate", examples / "rtl/rv_slice.v", examples / "rm/rv_slice.sv", root / "run")
    assert env.returncode == 0, env.stderr
    assert json.loads(env.stdout)["profile"] == "ready_valid"
    assert (root / "run/user_rm.sv").read_bytes() == (examples / "rm/rv_slice.sv").read_bytes()
    assert not (root / "run/report.json").exists()
print("Local tools and standalone protocol generation PASS")
