"""Fast builds, regression scheduling and reports. Run from sim/."""
import hashlib
import html
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


def fingerprint(command):
    """Cache verified file lists, compiler flags, and literal includes."""
    import shlex
    tool = Path(shutil.which(command[0]) or command[0]).resolve()
    key_cmd = []
    i = 0
    while i < len(command):
        if command[i] in ('-logfile', '-l'):
            if i + 1 >= len(command):
                return None
            i += 2
            continue
        key_cmd.append(command[i])
        i += 1
    h = hashlib.sha256(repr((key_cmd, tool, tool.stat().st_mtime_ns, tool.stat().st_size)).encode())
    makefile = Path('Makefile')
    if makefile.is_file():
        h.update(hashlib.sha256(makefile.read_bytes()).digest())
    inc = [Path.cwd()]
    queue = []
    lib_dirs = []
    lib_exts = set()
    seen_lists = set()

    def expand_env(text):
        if '$' not in text:
            return text
        def repl(m):
            name = m.group(1) or m.group(2) or m.group(3)
            if name not in os.environ:
                raise KeyError(name)
            return os.environ[name]
        try:
            out = re.sub(r'\$\{([A-Za-z_]\w*)\}|\$\(([A-Za-z_]\w*)\)|\$([A-Za-z_]\w*)', repl, text)
        except KeyError:
            return None
        return None if '$' in out else out

    def parse_filelist(raw_path, relative_to_list):
        path = Path(raw_path).resolve()
        base = path.parent if relative_to_list else Path.cwd()
        key = (path, base)
        if key in seen_lists:
            return True
        seen_lists.add(key)
        listing = path.read_bytes()
        h.update(str(path).encode() + b'\0' + hashlib.sha256(listing).digest())
        text = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), listing.decode(), flags=re.S)
        for raw in text.splitlines():
            line = re.sub(r'(^|\s)//.*$', '', raw).strip()
            if not line or line.startswith('#'):
                continue
            if not line.startswith(('-', '+')):
                whole_exp = expand_env(line)
                if whole_exp is None:
                    return False
                whole_path = base / whole_exp.strip('"')
                if whole_path.is_file():
                    if whole_exp != line:
                        h.update(whole_exp.encode() + b'\0')
                    queue.append(whole_path)
                    continue
            raw_tokens = shlex.split(line, comments=False)
            tokens = []
            for rt in raw_tokens:
                exp = expand_env(rt)
                if exp is None:
                    return False
                if exp != rt:
                    h.update(exp.encode() + b'\0')
                tokens.append(exp)
            k = 0
            while k < len(tokens):
                tok = tokens[k]
                if tok.startswith('#') or tok.startswith('//'):
                    break
                if tok.startswith('+define+'):
                    k += 1
                    continue
                if tok.startswith('+incdir+'):
                    inc.extend(base / p for p in tok[8:].split('+') if p)
                    k += 1
                    continue
                if tok.startswith('+libext+'):
                    lib_exts.update(p for p in tok[8:].split('+') if p)
                    k += 1
                    continue
                if tok in ('-f', '-F', '-filelist'):
                    if k + 1 >= len(tokens) or not parse_filelist(base / tokens[k + 1], tok == '-F'):
                        return False
                    k += 2
                    continue
                if tok in ('-include', '-incdir'):
                    if k + 1 >= len(tokens):
                        return False
                    inc.append(base / tokens[k + 1])
                    k += 2
                    continue
                if tok == '-v':
                    if k + 1 >= len(tokens):
                        return False
                    queue.append(base / tokens[k + 1])
                    k += 2
                    continue
                if tok == '-y':
                    if k + 1 >= len(tokens):
                        return False
                    lib_dirs.append(base / tokens[k + 1])
                    k += 2
                    continue
                if tok in ('-sv', '-sverilog', '-v2005', '+v2k', '-ddb', '-usdbon', '-kdb', '-full64',
                           '-debug_pp', '-debug_all', '-q', '-quiet', '+notimingchecks', '+nospecify') or \
                   tok.startswith(('-debug_access+', '-timescale=', '+systemverilogext+', '+verilog2001ext+', '+lint=')):
                    k += 1
                    continue
                if tok in ('-top', '-define', '-timescale', '-cov', '-covdir', '-work', '-CFLAGS', '-LDFLAGS'):
                    if k + 1 >= len(tokens):
                        return False
                    k += 2
                    continue
                if tok.startswith(('+', '-')):
                    return False
                queue.append(base / tok)
                k += 1
        return True

    i = 1
    while i < len(key_cmd):
        arg = key_cmd[i]
        if arg in ('-include', '-incdir'):
            if i + 1 >= len(key_cmd):
                return None
            exp = expand_env(key_cmd[i + 1])
            if exp is None:
                return None
            inc.append(Path(exp))
            i += 2
        elif arg in ('-filelist', '-f', '-F'):
            if i + 1 >= len(key_cmd):
                return None
            exp = expand_env(key_cmd[i + 1])
            if exp is None or not parse_filelist(exp, arg == '-F'):
                return None
            i += 2
        elif arg == '-v':
            if i + 1 >= len(key_cmd):
                return None
            exp = expand_env(key_cmd[i + 1])
            if exp is None:
                return None
            queue.append(Path(exp))
            i += 2
        elif arg == '-y':
            if i + 1 >= len(key_cmd):
                return None
            exp = expand_env(key_cmd[i + 1])
            if exp is None:
                return None
            lib_dirs.append(Path(exp))
            i += 2
        elif arg.startswith('+incdir+'):
            exp = expand_env(arg)
            if exp is None:
                return None
            inc.extend(Path(p) for p in exp[8:].split('+') if p)
            i += 1
        elif arg.startswith('+libext+'):
            exp = expand_env(arg)
            if exp is None:
                return None
            lib_exts.update(p for p in exp[8:].split('+') if p)
            i += 1
        elif arg.startswith('+define+'):
            if expand_env(arg) is None:
                return None
            i += 1
        elif arg in ('-top', '-define', '-timescale', '-cov', '-covdir', '-work', '-CFLAGS', '-LDFLAGS'):
            if i + 1 >= len(key_cmd):
                return None
            i += 2
        elif arg in ('-sv', '-sverilog', '-v2005', '+v2k', '-ddb', '-usdbon', '-kdb', '-full64',
                     '-debug_pp', '-debug_all', '-q', '-quiet', '+notimingchecks', '+nospecify') or \
             arg.startswith(('-debug_access+', '-timescale=', '+systemverilogext+', '+verilog2001ext+', '+lint=')):
            i += 1
        elif not arg.startswith(('+', '-')):
            exp = expand_env(arg)
            if exp is None or not Path(exp).is_file():
                return None
            queue.append(Path(exp))
            i += 1
        else:
            return None
    for d in lib_dirs:
        rd = d.resolve()
        if not rd.is_dir():
            return None
        exts = lib_exts or {'.v', '.sv', '.vh', '.svh'}
        for entry in sorted(rd.iterdir()):
            if entry.is_file() and entry.suffix in exts:
                queue.append(entry)
    if not queue:
        return None
    seen = set()
    while queue:
        path = queue.pop().resolve()
        if path in seen:
            continue
        seen.add(path)
        data = path.read_bytes()
        h.update(str(path).encode() + b'\0' + hashlib.sha256(data).digest())
        if path.suffix in ('.c', '.cc', '.cpp', '.cxx', '.so', '.a', '.o'):
            continue
        for operand in re.findall(r'(?m)^[ \t]*`include[ \t]+([^\n]+)', data.decode()):
            if operand.startswith('<'):
                continue
            match = re.match(r'"([^"]+)"', operand)
            if not match:
                return None
            resolved = None
            for d in [path.parent, *inc]:
                cand = d / match[1]
                if cand.is_file():
                    resolved = cand.resolve()
                    break
            if resolved is None:
                return None
            queue.append(resolved)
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


def verdict(path, rc, pattern):
    if not path.is_file() or not path.stat().st_size:
        return "ERROR"
    # Preserve the Makefile's extended grep expression syntax.
    failed = subprocess.run(["grep", "-Eq", pattern + "|SIMULATION FAIL", str(path)]).returncode
    passes = 0
    unchecked = False
    with path.open(errors="replace") as stream:
        for line in stream:
            if "WATCHDOG TIMEOUT" in line or "DRAIN TIMEOUT" in line:
                return "TIMEOUT"
            unchecked |= "BYPASS_SCB UNCHECKED" in line
            if re.search(r"\[TB_TOP\] SIMULATION PASS +[|]", line):
                passes += 1
    if failed == 0:
        return "FAIL"
    if rc or failed != 1:
        return "ERROR"
    if unchecked:
        return "UNCHECKED"
    return "PASS" if passes == 1 else "ERROR"


def regress(make, folder, top, jobs, cases, seeds, wave, cov, count, pattern):
    from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
    from itertools import product
    from tempfile import TemporaryFile

    if not jobs.isdecimal() or not 1 <= int(jobs) <= 64:
        sys.exit("REGRESS_JOBS 必须是 1 到 64 的整数")
    cases, seeds = cases.split(), seeds.split()
    if (not cases or not seeds or any(not re.fullmatch(r"[a-zA-Z_]\w*", c) for c in cases)
            or any(not s.isdecimal() for s in seeds)):
        sys.exit("请指定有效的回归用例和整数种子")
    # Repeated pairs would write the same artifacts.
    cases, seeds = dict.fromkeys(cases), dict.fromkeys(seeds)
    total = len(cases) * len(seeds)
    jobs = int(jobs)
    folder = Path(folder)
    summary = folder / "regress_summary.log"
    header = f"  DUT: {top} | UVS 回归开始 (WAVE={wave}, COV={cov}, JOBS={jobs}, TASKS={total})"
    print(header)
    summary.write_text(header + "\n", encoding="utf8")

    def simulate(tc, seed):
        tag = f"{tc}_{seed}"
        log = folder / f"sim_{tag}.log"
        try:
            log.unlink(missing_ok=True)
            (folder / f"regress_{tag}.bins").unlink(missing_ok=True)
            cmd = [make, "--no-print-directory", "sim", f"TC={tc}", f"SEED={seed}",
                   "REGRESS_BINS=1", f"TXN_NUM={count}", f"WAVE={wave}", f"COV={cov}"]
            wave_dir = os.environ.get("SVUT_WAVE_DIR", "").strip()
            if wave_dir:
                cmd.append(f"WAVE_DIR={wave_dir}")
            if jobs == 1:
                return verdict(log, subprocess.run(cmd).returncode, pattern)
            # Avoid interleaving unrelated scoreboard snapshots in the GUI.
            # The simulator writes the full log via -logfile for every run.
            with TemporaryFile() as output:
                rc = subprocess.run(cmd, stdout=output, stderr=subprocess.STDOUT).returncode
                status = verdict(log, rc, pattern)
                if status == "ERROR":
                    output.seek(max(0, output.tell() - 4096))
                    print(f"[{tag}] {output.read().decode('utf8', 'replace')}", file=sys.stderr)
                return status
        except OSError as exc:
            print(f"{tag}: {exc}", file=sys.stderr)
            return "ERROR"

    results = {}
    # Retain completed results if the process group is stopped mid-run.
    pairs = product(cases, seeds)
    with summary.open("a", encoding="utf8", buffering=1) as progress, ThreadPoolExecutor(max_workers=jobs) as pool:
        pending = {}
        while len(results) < total:
            # Only queue active slots, even for large seed sweeps.
            while len(pending) < jobs and (pair := next(pairs, None)):
                pending[pool.submit(simulate, *pair)] = pair
            done, _ = wait(pending, return_when=FIRST_COMPLETED)
            for task in done:
                pair = pending.pop(task)
                tc, seed = pair
                results[pair] = task.result()
                line = f"  {tc:<24} SEED={seed:<10} : {results[pair]}"
                print(line, file=progress)
                print(line)

    passed = sum(status == "PASS" for status in results.values())
    footer = f"  回归汇总: Total={total}, PASS={passed}, FAIL={total-passed}"
    ordered = summary.with_suffix(".tmp")
    with ordered.open("w", encoding="utf8") as stream:
        print(header, file=stream)
        for tc, seed in product(cases, seeds):
            print(f"  {tc:<24} SEED={seed:<10} : {results[tc, seed]}", file=stream)
        print(footer, file=stream)
    ordered.replace(summary)
    print(footer, "  报告路径: " + str(summary), sep="\n")
    return int(passed != total)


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
    planned = re.search(r"JOBS=\d+, TASKS=(\d+)\)", summary)
    runs = int(planned[1]) if planned else len(rows)
    page = ('<!doctype html><meta charset="utf-8"><title>UVS regression</title>'
            '<style>body{font:16px system-ui;margin:3em}td,th{padding:.6em;text-align:left}'
            'tr:nth-child(even){background:#eef4fa}</style><h1>UVS regression</h1>'
            + coverage_summary(merged, valid, runs)
            + '<table><tr><th>Case<th>Seed<th>Verdict<th>Functional coverage (IN / OUT)<th>First error')
    (folder/'report.html').write_text(page+''.join(rows)+'</table>',encoding='utf8')


if __name__ == '__main__':
    if sys.argv[1]=='regress':
        sys.exit(regress(*sys.argv[2:]))
    elif sys.argv[1]=='report':
        report(Path(sys.argv[2]))
    else:
        compile_fast(sys.argv[1:])
