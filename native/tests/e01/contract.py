"""Regression guard for the E01 core, native CLI, CI and HTML entry points."""
import subprocess
import sys
import json
import tempfile
from extra_fixtures import GOOD
from pathlib import Path
here=Path(__file__).parent
cli,stream=sys.argv[1:3]
with tempfile.TemporaryDirectory() as tmp:
    log=Path(tmp)/"sim_all_9.log"
    log.write_text("\n".join(GOOD)+"\n")
    result=subprocess.run([cli,"audit",str(log),"--json"],capture_output=True,text=True,check=False)
    assert result.returncode==1 and json.loads(result.stdout)["judgment"]["formal_pass"] is False, result
for script,target in [('probe_w11.py',cli),('context_cases.py',cli),('proof_cases.py',cli),('qualification_cases.py',cli),('stream_cases.py',stream)]:
    subprocess.run([sys.executable, str(here/script),target],check=True,timeout=120)
