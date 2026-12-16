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


def merge_points(total, points):
    if total and total.keys() != points.keys():
        raise ValueError("incompatible coverage points")
    for key, mask in points.items():
        total[key] = total.get(key, 0) | mask


def read_bins(path, expected):
    """A separate block per collector, including multiple tests under +TC=all."""
    merged = {}
    blocks = 0
    with path.open(encoding="utf8") as stream:
        for header in stream:
            tag, count = header.split()
            if tag != "BEGIN":
                raise ValueError("invalid coverage block")
            points = {}
            for _ in range(int(count)):
                group, label, width, raw = stream.readline().split()
                width, mask = int(width), int(raw, 16)
                if group not in ("IN", "OUT") or not 1 <= width <= 8 or not 0 <= mask < 1 << width:
                    raise ValueError("invalid coverage mask")
                points[group, label, width] = mask
            if (stream.readline().strip() != "END" or len(points) != int(count)
                    or {key[0] for key in points} != {"IN", "OUT"}):
                raise ValueError("incomplete coverage block")
            merge_points(merged, points)
            blocks += 1
    if not merged or blocks != expected:
        raise ValueError("incomplete coverage data")
    return merged


def coverage_summary(points, valid, runs):
    title = "<h2>Regression functional coverage · 自动生成的覆盖点</h2>"
    if not valid or valid != runs:
        return (title + f"<p>总覆盖率 N/A · 有效数据 {valid}/{runs}。"
                "缺少完整或一致的命中数据，请更新工程并重新回归。</p>")
    def score(group):
        rates = [mask.bit_count()/width for (side, _, width), mask in points.items()
                 if not group or side == group]
        return f"{100 * sum(rates)/len(rates):.2f}%"
    return (title + f'<p><strong>总覆盖率 {score(None)}</strong> · IN {score("IN")} · OUT {score("OUT")}</p>'
            f'<p>合并 {runs} 次运行，按覆盖点对命中 bin 取并集，再对覆盖点等权平均。'
            '不含手写覆盖点、cross 或代码覆盖率。</p>')


def report(folder):
    summary = (folder/'regress_summary.log').read_text(errors='replace')
    rows = []
    merged = {}
    valid = 0
    for tc,seed,result in re.findall(r'^\s*(\w+)\s+SEED=(\w+)\s*:\s*(\w+)',summary,re.M):
        path = folder/f'sim_{tc}_{seed}.log'
        reason, coverage = '', []
        expected = 1
        if path.exists():
            with path.open(errors='replace') as stream:
                for line in stream:
                    if not reason and re.search(r'\[ERROR\]|MISMATCH\]|TIMEOUT|\[FATAL\]|SIMULATION FAIL',line):
                        reason = html.escape(line.strip()[:250])
                    if m := re.search(r'\[TEST_MGR\] Running ALL (\d+) registered testcases', line):
                        expected = int(m[1])
                    if '[COVERAGE SUMMARY]' in line:
                        coverage += re.findall(r'([0-9.]+)%',line)
        bin_note = ''
        try:
            points = read_bins(folder/f'regress_{tc}_{seed}.bins', expected)
            merge_points(merged, points)
            valid += 1
        except (OSError, ValueError):
            bin_note = ' · 无合并数据'

        bars = ' '.join(f'<meter max="100" value="{v}"></meter> {v}%' for v in coverage)
        rows.append(f'<tr><td><a href="{path.name}">{tc}</a><td>{seed}<td>{result}<td>{bars}{bin_note}<td>{reason}')
    page = ('<!doctype html><meta charset="utf-8"><title>UVS regression</title>'
            '<style>body{font:16px system-ui;margin:3em}td,th{padding:.6em;text-align:left}'
            'tr:nth-child(even){background:#eef4fa}</style><h1>UVS regression</h1>'
            + coverage_summary(merged, valid, len(rows))
            + '<table><tr><th>Case<th>Seed<th>Verdict<th>Functional coverage (IN / OUT)<th>First error')
    (folder/'report.html').write_text(page+''.join(rows)+'</table>',encoding='utf8')


if __name__ == '__main__':
    if sys.argv[1]=='report':
        report(Path(sys.argv[2]))
    else:
        compile_fast(sys.argv[1:])
