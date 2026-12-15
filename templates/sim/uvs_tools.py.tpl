"""Optional fast builds and regression reports. Run from sim/."""
import hashlib
import html
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


def fingerprint(command):
    """Cache only the simple file lists and literal includes we can resolve."""
    tool = Path(shutil.which(command[0]) or command[0]).resolve()
    h = hashlib.sha256(repr((command,tool,tool.stat().st_mtime_ns,tool.stat().st_size)).encode())
    inc = [Path.cwd()]
    queue = []
    for i, arg in enumerate(command):
        if arg == '-include':
            inc.append(Path(command[i+1]))
        if arg != '-filelist':
            continue
        listing = Path(command[i+1]).read_bytes()
        h.update(listing)
        for raw in listing.decode().splitlines():
            line = raw.strip()
            if not line or line.startswith(('//','+define+')):
                continue
            if line.startswith('+incdir+'):
                inc.extend(map(Path,line[8:].split('+')))
            elif line.startswith(('+','-')) or '$' in line:
                return None
            else:
                queue.append(Path(line.strip('"')))
    if not queue:
        return None
    seen = set()
    while queue:
        path = queue.pop().absolute()
        if path in seen:
            continue
        seen.add(path)
        data = path.read_bytes()
        h.update(str(path).encode()+b'\0'+hashlib.sha256(data).digest())
        for operand in re.findall(r'(?m)^[ \t]*`include[ \t]+([^\n]+)',data.decode()):
            match = re.match(r'"([^"]+)"',operand)
            if not match:
                return None
            sources = {p.resolve() for d in [path.parent,*inc] if (p:=d/match[1]).is_file()}
            if len(sources) != 1:
                return None
            queue.extend(sources)
    return h.hexdigest()


def compile_fast(command):
    stamp = Path('.uvs-key')
    exe = Path('uvsim')
    try:
        key = fingerprint(command)
    except (OSError,ValueError):
        key = None
    if key and os.access(exe,os.X_OK) and stamp.exists() and stamp.read_text()==key:
        print('UVS inputs unchanged, reusing uvsim')
        return
    stamp.unlink(missing_ok=True)
    subprocess.run(command,check=True)
    if key and exe.is_file():
        stamp.write_text(key)


def report(folder):
    summary = (folder/'regress_summary.log').read_text(errors='replace')
    rows = []
    for tc,seed,result in re.findall(r'^\s*(\w+)\s+SEED=(\w+)\s*:\s*(\w+)',summary,re.M):
        path = folder/f'sim_{tc}_{seed}.log'
        reason, coverage = '', []
        if path.exists():
            with path.open(errors='replace') as stream:
                for line in stream:
                    if not reason and re.search(r'\[ERROR\]|MISMATCH\]|TIMEOUT|\[FATAL\]|SIMULATION FAIL',line):
                        reason = html.escape(line.strip()[:250])
                    if '[COVERAGE SUMMARY]' in line:
                        coverage += re.findall(r'([0-9.]+)%',line)
        bars = ' '.join(f'<meter max="100" value="{v}"></meter> {v}%' for v in coverage)
        rows.append(f'<tr><td><a href="{path.name}">{tc}</a><td>{seed}<td>{result}<td>{bars}<td>{reason}')
    page = ('<!doctype html><meta charset="utf-8"><title>UVS regression</title>'
            '<style>body{font:16px system-ui;margin:3em}td,th{padding:.6em;text-align:left}'
            'tr:nth-child(even){background:#eef4fa}</style><h1>UVS regression</h1>'
            '<table><tr><th>Case<th>Seed<th>Verdict<th>Functional coverage (IN / OUT)<th>First error')
    (folder/'report.html').write_text(page+''.join(rows)+'</table>',encoding='utf8')


if __name__ == '__main__':
    if sys.argv[1]=='report':
        report(Path(sys.argv[2]))
    else:
        compile_fast(sys.argv[1:])
