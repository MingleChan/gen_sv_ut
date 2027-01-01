#!/usr/bin/env python3
"""Regression driver for the 22 self-contained, trusted SVUT examples."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
# Minimum number of nonvacuous assertions and functional requirements from the
# original 20 designs and two interface variants. These are test oracles only. No per-DUT generator options.
BASELINE = {
    "apb_zero": (4, 2), "rv2": (3, 4),
    "sat_addsub": (2, 6), "mac_pipe": (2, 4), "div_timer": (2, 4),
    "req_timeout": (3, 16), "rv_slice": (3, 4), "sync_fifo": (3, 5),
    "rr_arbiter": (3, 6), "apb_reg": (3, 5), "byte_ram": (2, 5),
    "axis_pack": (3, 5), "priority_enc": (2, 4), "barrel_shift": (3, 4),
    "div_u8": (3, 6), "pwm": (2, 5), "edge_detect": (3, 4),
    "serial_rx": (3, 4), "uart_tx": (3, 4), "spi_master": (3, 4),
    "wb_slave": (3, 6), "bypass_pipe": (3, 5),
}
CASES = list(BASELINE)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def save(path, obj):
    path.write_text(json.dumps(obj, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def load(path):
    return json.loads(path.read_text(encoding="utf-8"))


def audit(work, name):
    """Independently reconcile input hashes, Verilator counters and the report."""
    rtl = ROOT / "rtl" / (name + ".v")
    rm = ROOT / "rm" / (name + ".sv")
    data = load(work / "report.json")
    env = load(work / "protocol.json")
    session = work / "session"
    manifest = load(session / "manifest.json")
    receipt = load(session / "result.json")
    require(not env["issues"] and env["module"] == name == data["dut"], "unexpected detection")
    require(data["full"] and data["passed"] and not data["missing"], str(data["missing"][:12]))
    require(data["strict"] and data["four_state"] == "PASS" and not data["unverified_outputs"]
            and data["fields"].keys() == env["obligations"].keys()
            and all(v["checked"] == v["required"] > 0 and not v["missed"] for v in data["fields"].values()),
            "missing strict field evidence")
    require(sha(rm) == sha(work / "user_rm.sv"), "RM changed")
    files = {"driver.sv", "monitor.sv", "tb.sv", "stimulus.svh",
             "assertions.sv", "coverage.svh", "user_rm.sv"}
    expected = {str(work / key): sha(work / key) for key in files}
    expected[str(rtl)] = sha(rtl)
    require(manifest["native_source_closure"]["files"] == expected, "unexpected compilation inputs")
    argv = manifest["compiler_argv"]
    require({"--assert", "--coverage-user", "--coverage-line", "--coverage-branch",
             "--coverage-toggle", "--coverage-fsm"} <= set(argv)
            and "SVUT_RM_ONLY" not in " ".join(argv), "instrumentation missing")
    require(load(work / "inspect.json")["native_evidence_state"] == data["evidence"] == "VERIFIED",
            "unverified snapshot")
    require(receipt["snapshot_sha256"] == data["snapshot_sha256"], "different snapshot")
    for filename, field in (("manifest.json", "manifest"), ("runtime.log", "runtime"),
                            ("compile.log", "compile"), ("coverage.dat", "raw")):
        require(sha(session / filename) == receipt[field + "_sha256"], filename + " changed")
    log = (session / "runtime.log").read_text()
    matches = re.findall(r"^RM_PASS checks=([1-9]\d*) transfers=([1-9]\d*) cycles=([1-9]\d*)$", log, re.M)
    require(matches == [tuple(str(data[key]) for key in ("comparisons", "transfers", "cycles"))],
            "RM or monitor totals disagree")
    four = (session / "four-runtime.log").read_text()
    for raw_log in (log, four):
        rows = re.findall(r"^SVUT_FIELD (\w+) required=(\d+) checked=(\d+)$", raw_log, re.M)
        require(len(rows) == len(data["fields"]) and
                {name: (int(n), int(k)) for name, n, k in rows} ==
                {key: (v["required"], v["checked"]) for key, v in data["fields"].items()},
                "field totals disagree")
    require(re.findall(r"^RM_PASS checks=([1-9]\d*) transfers=([1-9]\d*) cycles=([1-9]\d*)$", four, re.M)
            == matches, "four-state totals disagree")
    counts, hits = Counter(), {}
    # Independent test oracle. Only these two pins in the zero-wait fixture
    # have unconditional, direct constant drivers. Never infer N/A from hits.
    tied = {"pready", "pslverr"} if name == "apb_zero" else set()
    inactive = {"active_wait_one", "bin_waited", "bin_read_err", "bin_write_err"} if tied else set()
    require(set(env["constants"]) == tied, "incorrect static capabilities")
    raw, covered = Counter(), Counter()
    omitted = set()
    for record in (session / "coverage.dat").read_bytes().split(b"\n"):
        if not record.startswith(b"C '"):
            continue
        fields, number = record[3:].rsplit(b"' ", 1)
        parts = dict(s.split(b"\x02", 1) for s in fields.strip(b"\x01").split(b"\x01"))
        kind = parts[b"t"].decode()
        if parts[b"f"].decode() == str(rtl):
            require(kind in ("line", "branch", "toggle", "fsm_state", "fsm_arc"), kind)
            hit = int(number) >= int(parts.get(b"s", b"1"))
            raw[kind] += 1
            covered[kind] += int(hit)
            label = parts[b"o"].decode()
            if kind == "toggle" and label.partition(":")[0] in tied:
                omitted.add(label)
                continue
            require(hit, f"unhit RTL point {fields}")
            counts[kind] += 1
        elif kind == "user":
            label = parts[b"o"].decode()
            require(label not in hits and ((int(number) == 0) == (label in inactive)), f"unexpected hit count {label}")
            metric = "sva" if label.startswith("active_") else "functional"
            raw[metric] += 1
            covered[metric] += int(int(number) > 0)
            hits[label] = int(number)
    require(hits == data["hits"] and sorted(hits) == sorted(env["expected"]), "cover mismatch")
    labels = re.findall(r"^\s*ap_(\w+): assert property", (work / "assertions.sv").read_text(), re.M)
    require(sorted("active_" + key for key in labels) == sorted(k for k in hits if k.startswith("active_")),
            "assertions differ from activation covers")
    for bucket in [raw, covered]:
        bucket["fsm"] = bucket["fsm_state"] + bucket["fsm_arc"]
    expected_na = omitted | inactive
    observed_na = [item["point"].split()[-1] for item in data["not_applicable"]]
    require(sorted(expected_na) == sorted(observed_na), "unexplained N/A")
    require(data["raw_full"] == (not tied), "unexpected raw coverage")
    require(sha(work / "source" / rtl.name) == sha(rtl) == env["rtl_sha256"], "source snapshot changed")
    counts["sva"] = sum(k.startswith("active_") and k not in inactive for k in hits)
    counts["functional"] = sum(k.startswith("bin_") and k not in inactive for k in hits)
    counts["fsm"] = counts["fsm_state"] + counts["fsm_arc"]
    require(counts["sva"] >= BASELINE[name][0] and counts["functional"] >= BASELINE[name][1],
            "property or bin count regressed")
    for metric in ("line", "branch", "toggle", "fsm", "functional", "sva"):
        require(counts[metric] or metric == "fsm", "no " + metric)
        require(data["raw_coverage"][metric] == [covered[metric], raw[metric]], metric + " raw mismatch")
        require(data["coverage"][metric] == [counts[metric]] * 2, metric + " denominator mismatch")
    data["fsm_detail"] = {k: [counts["fsm_" + k]] * 2 for k in ("state", "arc")}
    if name == "req_timeout":
        require(counts["fsm_state"] == 4 and counts["fsm_arc"] >= 6, "missing FSM counters")
    require(sum(v for k, v in hits.items() if k.startswith("active_")) == data["activations"],
            "activation count mismatch")
    return data


def execute(args, dest, name):
    work = dest / name
    rtl = ROOT / "rtl" / (name + ".v")
    rm = ROOT / "rm" / (name + ".sv")
    try:
        proc = subprocess.run(
            [args.svut, "protocol", "run", rtl, rm, work, "--strict", "--execute",
             "--verilator", args.verilator, "--coverage-tool", args.coverage_tool],
            text=True, cwd=dest, capture_output=True, timeout=450)
        if proc.stderr:
            (dest / (name + ".stderr")).write_text(proc.stderr)
        if not (work / "report.json").is_file():
            raise ValueError(proc.stderr[-500:] or "no report")
        data = audit(work, name)
        require(proc.returncode == 0, f"exit {proc.returncode}")
    except (OSError, ValueError, KeyError, IndexError, subprocess.TimeoutExpired) as error:
        data = dict(dut=name, passed=False, error=str(error))
        save(dest / (name + ".failure.json"), data)
    if data["passed"]:
        print(f"{name} PASS  {data['profile']}  RM={data['comparisons']}  SVA={data['coverage']['sva'][0]}", flush=True)
    else:
        print(name, "FAIL", data["error"], flush=True)
    return data


def write_results(dest, rows):
    passed = sum(r["passed"] for r in rows)
    metrics = ("line", "branch", "toggle", "fsm", "functional", "sva")
    result = dict(passed=passed, total=len(rows), cases=rows)
    if all("coverage" in row for row in rows):
        result["comparisons"] = sum(row["comparisons"] for row in rows)
        result["activations"] = sum(row["activations"] for row in rows)
        result["coverage"] = {
            m: [sum(row["coverage"][m][i] for row in rows) for i in (0, 1)]
            for m in metrics
        }
    save(dest / "results.json", result)

    def table_line(name, row):
        def ratio(m):
            hit, total = row.get("coverage", {}).get(m, (0, 0))
            return f"{hit}/{total}" if total else "—"
        cells = [name, str(row.get("comparisons", "—")), str(row.get("activations", "—"))]
        return "| " + " | ".join(cells + [ratio(m) for m in metrics]) + " |"

    lines = [f"# SVUT 自有 DUT 回归　{passed}/{len(rows)} PASS", "",
             "只输入原始 DUT 和被动 RM，使用自动识别和默认混合策略生成全部环境。各项为命中数 / 适用总数。破折号表示未采集或没有对应计数器，不计入百分比。", "",
             "| DUT | RM 比对 | 断言触发 | 行计数器 | 分支 | 翻转 | FSM | 功能点 | 已触发 SVA |",
             "|---|---:|---:|---:|---:|---:|---:|---:|---:|"]
    for row in rows:
        status = "PASS" if row["passed"] else "FAIL"
        lines.append(table_line(f"`{row['dut']}` · {row.get('profile', '—')} {status}", row))
    if "coverage" in result:
        lines.append(table_line("**合计**", result))
    lines += ["", "## 统计范围", "",
              "- 行、分支、翻转、FSM 取自 SVUT 核验过的 Verilator 原生 RTL 计数器。行计数器按可执行块计数，多个源代码行可能共享一个计数器。测试台与检查器不计入 DUT。",
              "- 每条 SVA 都配有触发覆盖。跨拍属性要求到达下一拍。仿真报错、比对失败、适用覆盖缺失或未命中均导致该例失败。",
              "- 功能点由各用例事先定义。仅反映本次仿真及所列观察点，不作形式签核。"]
    for row in rows:
        if row.get("not_applicable"):
            lines.append(f"- `{row['dut']}` 原始计数 {row['raw_coverage']}。常量输出依据及不适用点见 report.json。")
        if row["dut"] == "req_timeout" and "fsm_detail" in row:
            state = row["fsm_detail"]["state"]
            arc = row["fsm_detail"]["arc"]
            arcs = [v for k, v in row["hits"].items() if k.startswith("bin_arc_")]
            lines.append(f"- `req_timeout` 原生状态 {state[0]}/{state[1]}，跳转 {arc[0]}/{arc[1]}。"
                         f"另外逐条检查协议跳转 {sum(v > 0 for v in arcs)}/{len(arcs)}，计入功能点。")
        if not row["passed"]:
            lines.append(f"- `{row['dut']}` 失败，详见 `{row['dut']}.failure.json` 和 `session/` 日志。")
    (dest / "report.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"{passed}/{len(rows)} passed")
    return int(passed != len(rows))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, type=Path, help="new directory outside the source tree")
    parser.add_argument("--jobs", type=int, choices=range(1, 9), default=2)
    parser.add_argument("--only", nargs="+", choices=CASES)
    for key in ("svut", "verilator", "verilator_coverage"):
        parser.add_argument("--" + ("coverage-tool" if key == "verilator_coverage" else key), default=key)
    parser.add_argument("--run", required=True, action="store_true",
                        help="approve compiling and executing the selected local examples")
    args = parser.parse_args()
    for key in ("svut", "verilator", "coverage_tool"):
        tool = shutil.which(getattr(args, key))
        if not tool:
            parser.error(f"missing tool: {key}")
        setattr(args, key, str(Path(tool).resolve()))
    dest = args.out.resolve()
    if dest.exists() or ROOT in dest.parents:
        parser.error("choose a new output directory outside examples/own_dut")
    dest.mkdir(parents=True)
    cases = list(dict.fromkeys(args.only or CASES))
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        rows = list(pool.map(lambda name: execute(args, dest, name), cases))
    return write_results(dest, rows)


if __name__ == "__main__":
    sys.exit(main())
