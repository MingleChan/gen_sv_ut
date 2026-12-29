#!/usr/bin/env python3
"""Run an INDEPENDENT black-box contract against the product's action checker.

The registry provider supplies a read-only adapter exposing actual descriptors
as JSON: {"actions":[{"id":"...", "primary_path":"...", "target":"...",
"surface":"gui", "requires_gui":true}, ...]}. Fields/mappings belong to the
adapter, not the product. Validator argv must contain {registry}: it consumes
the mutated view using the product checker and independent actual binding
targets (not targets synthesized from these rows). Baseline must be real; this
driver has no built-in passing registry or validator. No shell is used.

On a rejected mutation the checker must have emitted the affected action ID
and the relevant reason (English or Chinese).
Each independent row mutation is submitted in a fresh temporary directory;
baseline and restored registry must both be accepted. This tests structural
diagnostics ONLY; verify actual GUI dispatch/access in the separate Qt run.
"""
import argparse, copy, hashlib, json, re, subprocess, tempfile
from pathlib import Path
from dataclasses import dataclass

@dataclass(frozen=True)
class Case:
    name: str
    id: str
    reason: str

CASES = (
    Case("missing-primary", "check.dpi", "primary|主路径|主归属"),
    Case("duplicate-id", "run.open", "duplicate|重复"),
    Case("missing-target", "run.sweep", "target|handler|binding|目标|处理函数|绑定"),
    Case("gui-cli-only", "case.scene", "cli.only|gui|图形|可见|鼠标"),
)

def change(c, doc):
    rows = doc["actions"]
    matches=[x for x in rows if x["id"] == c.id]
    if len(matches)!=1:
        raise ValueError(f"expected exactly one production descriptor for {c.id}, got {len(matches)}")
    entry = matches[0]
    if not (entry["surface"]=="gui" and entry["requires_gui"] is True
            and entry["target"] and entry["primary_path"]):
        raise ValueError(f"{c.id}: baseline descriptor does not describe a bound primary GUI action")
    if c.name == "missing-primary": entry["primary_path"] = ""
    if c.name == "duplicate-id": rows.append(entry.copy())
    if c.name == "missing-target": entry["target"] = "__svut_qa_unbound_target__"
    if c.name == "gui-cli-only": entry["surface"] = "cli"  # preserve GUI obligation

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("registry", type=Path)
    p.add_argument("--timeout",type=int,default=45)
    p.add_argument("validator",nargs=argparse.REMAINDER,help="external argv ending in {registry}")
    a=p.parse_args()
    cmd=a.validator
    if cmd and cmd[0]=="--":cmd=cmd[1:]
    if not cmd or "{registry}" not in cmd:p.error("supply a validator argv containing a literal {registry}")
    baseline=a.registry.read_bytes()
    original=json.loads(baseline)
    print("registry_sha256",hashlib.sha256(baseline).hexdigest(),flush=True)
    try:
        for phase,c in [("baseline",None),*[(c.name,c) for c in CASES],("restored",None)]:
            with tempfile.TemporaryDirectory() as d:
                f=Path(d)/"registry.json"
                if c:
                    data=copy.deepcopy(original)
                    change(c,data)
                    f.write_text(json.dumps(data,ensure_ascii=False),encoding="utf-8")
                else:f.write_bytes(baseline)
                argv=[str(f) if x=="{registry}" else x for x in cmd]
                r=subprocess.run(argv,capture_output=True,text=True,timeout=a.timeout)
                diag=r.stdout+"\n"+r.stderr
                ok=(r.returncode==0 if not c else r.returncode>0
                    and re.search(r"(?<![\w.-])"+re.escape(c.id)+r"(?![\w.-])",diag)
                    and re.search(c.reason,diag,re.IGNORECASE))
                print(json.dumps(dict(phase=phase,id=c.id if c else None,exit=r.returncode,accepted=bool(ok),
                                      diagnostic=diag.strip().replace(str(f),"{registry}")),ensure_ascii=False))
                if not ok:return 1
        if a.registry.read_bytes()!=baseline:raise ValueError("input registry changed")
        return 0
    except (OSError,ValueError,KeyError,subprocess.TimeoutExpired) as e:
        p.exit(2,f"NOT VERIFIED: {e}\n")

if __name__=="__main__":
    raise SystemExit(main())
