#!/usr/bin/env python3
"""Independent UX00-01 audit. GUI and CLI evidence dirs may be from separate worktrees."""
import argparse
import collections
import csv
import io
import re
import subprocess
from functools import lru_cache
from pathlib import Path

BASE = "c76e597534d13a00383d32b4988d3e9a53d9a8e6"
DEFAULT = Path("docs/delivery/v3/evidence/UX00/UX00-01")

def require(cond, msg):
    if not cond:
        raise ValueError(msg)

def git(*args):
    return subprocess.check_output(["git", *args], text=True)

@lru_cache(None)
def src(path):
    return git("show", f"{BASE}:{path}")

def tsv(folder, file):
    with (folder/file).open(encoding="utf-8", newline="") as f:
        return list(csv.reader(f, delimiter="\t"))[1:]

def psv(path):
    return list(csv.reader(io.StringIO(src(path)), delimiter="|"))[1:]

def unique(rows, i, expected):
    keys=[r[i] for r in rows]
    require(len(keys)==len(set(keys)) and set(keys)==set(expected),
            "missing/duplicated/unexpected inventory IDs: "+str(set(expected)^set(keys)))
    return {r[i]:r for r in rows}

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--gui",type=Path,default=DEFAULT)
    ap.add_argument("--cli",type=Path,default=DEFAULT)
    args=ap.parse_args()
    routes=psv("docs/delivery/v3/routes.psv")
    inv=unique(tsv(args.gui,"gui-inventory.tsv"),0,[r[1] for r in routes])
    trace=psv("docs/delivery/v3/trace92.psv")
    capabilities=unique(tsv(args.cli,"cli-and-trace.tsv"),0,[r[0] for r in trace])
    for r in trace:
        c=capabilities[r[0]]
        require(c[1:3]+c[6:9]==r[1:6],r[0]+": mismatch name/change class/target type/destination/owner")
    added=unique(tsv(args.cli,"added16.tsv"),0,[r[0] for r in trace if r[2]=="新增"])
    require(len(added)==16 and all(added[k]==capabilities[k] for k in added),"added 16 lost evidence")
    for alias,k,path,_,ctx,_,owner in routes:
        r=inv[k]
        require([r[4],r[6],r[2]]==[path,ctx,owner],k+": ownership/main path/context mismatch")
        require(set(r[1].split())<=capabilities.keys(),k+": orphan GUI capability")
    menu=re.findall(r'verifyMenu->addAction\("([^"]+)"',src("native/gui/window.cpp"))
    require(len(menu)==len(set(menu))==14,"unexpected legacy menu")
    bind=collections.Counter()
    for label in menu:
        hits=[k for a,k,*_ in routes if a==label and any(x=="验证/"+label or x.startswith("验证/"+label+"/") for x in inv[k][3].split("；"))]
        require(len(hits)==1, "legacy label maps to %d rows: %s"%(len(hits),label));bind[hits[0]]+=1
    require(len(bind)==14 and max(bind.values())==1,"multiple menu labels mistakenly deduplicated")
    idx=tsv(args.gui,"gui-source-index.tsv")
    for kind,path,num,_,excerpt in idx:
        require(src(path).splitlines()[int(num)-1].replace("\t"," ").strip()==excerpt,
                f"incorrect snippet {path}:{num} ({kind})")
    subs=tsv(args.gui,"gui-subtasks.tsv")
    require(len(subs)==len({r[0] for r in subs}),"duplicate subtask")
    for s in subs:
        require(s[1] in inv and set(s[2].split())<=capabilities.keys(),s[0]+": invalid parent or capability")
        file,line=s[8].split(":");n=int(line)
        require(s[6] in "\n".join(src(file).splitlines()[max(0,n-2):n+2]),s[0]+": unbound source reference")
    cli=tsv(args.cli,"cli-tasks.tsv")
    require(len(cli)==len({r[0] for r in cli}),"duplicate CLI task id")
    for r in cli:
        require(set(r[1].split())<=capabilities.keys() and all(x.strip() for x in r),r[0]+": missing metadata or orphan")
    # Coverage/example statuses remain distinct from true checked behavior.
    limited={k for k,r in inv.items() if r[5]=="-"}
    require(limited=={"run.policy","result.audit","result.verify"},"unaccounted GUI gaps: "+str(limited))
    print("reference",BASE)
    print(f"{len(inv)} route IDs with exact primary path, owner and context; {len(menu)} actual verifyMenu labels bound one-to-one")
    print(f"{len(idx)} exact source excerpts, {len(subs)} source-bound GUI subtasks; {len(cli)} distinct CLI tasks")
    print(f"{len(capabilities)} frozen ability rows match trace92 naming/classification/destination/owner; {len(added)} additions tabulated separately")
    print("three missing baseline GUI bindings explicitly identified:",", ".join(sorted(limited)))
    print("Depth: static source mapping only, not actual GUI/CLI functionality, GP03, or formal qualification.")
if __name__=="__main__":
    main()
