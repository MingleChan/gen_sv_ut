"""Each entry shares the same actual result across 117 frozen evidence fixtures."""
import subprocess
import sys
from pathlib import Path
here=Path(__file__).parent
cli,ledger,contradictions=sys.argv[1:]
subprocess.run([sys.executable,str(here/'entry_parity.py'),cli,'--studio-probe',ledger],check=True,timeout=120)
result=subprocess.run([contradictions],check=True,capture_output=True,text=True,timeout=20)
assert result.stdout.splitlines()==[
 '0 before=INVALID after=INVALID formal=0',
 '1 before=INVALID after=INVALID formal=0',
 '2 before=FAIL after=FAIL formal=0',
 '3 before=COMPLETE after=COMPLETE formal=1'],result.stdout
print(result.stdout)
