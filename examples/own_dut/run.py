#!/usr/bin/env python3
"""Regression driver for the 20 self-contained, trusted SVUT examples."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
CASES = """sat_addsub mac_pipe div_timer req_timeout rv_slice
sync_fifo rr_arbiter apb_reg byte_ram axis_pack
priority_enc barrel_shift div_u8 pwm edge_detect
serial_rx uart_tx spi_master wb_slave bypass_pipe""".split()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def save(path, obj):
    path.write_text(json.dumps(obj, indent=2, ensure_ascii=False) + "\n")


def execute(args, dest, name):
    work = dest / name
    work.mkdir()
    rtl = ROOT / "rtl" / (name + ".v")
    tb = ROOT / "tb" / (name + ".sv")
    project = work / "project"
    run = work / "session"

    def call(log, *command):
        result = subprocess.run([args.svut, *command], text=True, cwd=work,
                                capture_output=True, timeout=450)
        (work / (log + ".json")).write_text(result.stdout)
        if result.stderr:
            (work / (log + ".stderr")).write_text(result.stderr)
        require(result.returncode == 0, f"{log}: {result.stderr[-500:]}")
        return json.loads(result.stdout)

    try:
        # Fix the denominator from the checker source before invoking SVUT.
        expected = []
        for kind, label in re.findall(r"^\s*`(SAME|NEXT|BIN)\((\w+),", tb.read_text(), re.M):
            expected.append(("bin_" if kind == "BIN" else "active_") + label)
        require(len(set(expected)) == len(expected), "duplicate property")
        for prefix in ("bin_", "active_"):
            require(any(x.startswith(prefix) for x in expected), f"missing {prefix}")
        save(work / "expected.json", expected)
        call("create", "project-ir", "create", rtl, project)
        plan = call("plan", "code-coverage", "verilator-plan", project, tb,
                    "--top", "tb", "--checks", "sva", "--session", run,
                    "--verilator", args.verilator, "--coverage-tool", args.coverage_tool)
        files = {Path(x) for x in plan["native_source_closure"]["files"]}
        require(files == {rtl, tb, tb.parent / "common.svh"}, f"unexpected sources: {files}")
        for path in files:
            require(hashlib.sha256(path.read_bytes()).hexdigest() ==
                    plan["native_source_closure"]["files"][str(path)], f"unexpected input: {path}")
        require(plan["status"] == "WAIT_APPROVAL" and plan["top"] == "tb", "invalid plan")
        receipt = call("run", "code-coverage", "verilator-run", run,
                       "--approve", plan["plan_sha256"])
        require({"--assert", "--coverage-user"} <= set(receipt["compiler_argv"]),
                "missing assertion instrumentation")
        view = call("inspect", "code-coverage", "inspect", project,
                    run / "snapshot.json")["snapshots"][0]
        require(view["native_evidence_state"] == "VERIFIED", "unverified capture")
        snap = json.loads((run / "snapshot.json").read_text())
        require(receipt["snapshot_sha256"] == snap["snapshot_sha256"], "snapshot mismatch")
        log = (run / "runtime.log").read_text()
        matches = re.findall(r"^RM_PASS checks=(\d+)$", log, re.M)
        require(len(matches) == 1 and int(matches[0]) > 0, "missing checker result")
        require(not re.search(r"%Error|Assertion failed|%Fatal", log), "runtime error")
        covers = view.get("user_covers", [])
        require(covers == snap.get("user_covers"), "unverified activation data")
        hits = {c["name"]: c["count"] for c in covers}
        require(len(covers) == len(expected) and set(hits) == set(expected),
                f"cover mismatch: {set(hits) ^ set(expected)}")
        missing = [key for key in hits if not hits[key]]
        metrics = {}
        for metric, counts in view["summary"].items():
            require(not any(counts[k] for k in ("stale", "excluded")), "stale/excluded points")
            metrics[metric] = [counts["covered"], counts["total"]]
        for metric in ("line", "branch", "toggle"):
            require(metrics[metric][1] > 0, f"missing {metric} data")
        fsm = view["summary"]["fsm"]["submetrics"]
        fsm_detail = {k: [v["covered"], v["total"]] for k, v in fsm.items()}
        if name == "req_timeout":
            require(fsm_detail["state"][1] == 4 and fsm_detail["arc"][1] >= 6,
                    "missing request FSM instrumentation")
        points = [p for p in snap["points"] if p["reported_path"] == str(rtl)]
        require(points and all(p["availability"] == "MEASURED" for p in points),
                "unmeasured RTL points")
        require(len(points) == sum(t for _, t in metrics.values()), "RTL denominator mismatch")
        for p in points:
            if int(p["count"]) < int(p["threshold"]):
                missing.append(f'{p["metric"]} L{p["line"]} {p["native_fields"].get("o","")}')
        for key, prefix in (("functional", "bin_"), ("sva", "active_")):
            group = [v for k, v in hits.items() if k.startswith(prefix)]
            metrics[key] = [sum(v > 0 for v in group), len(group)]
        complete = all(covered == total for covered, total in metrics.values())
        data = dict(dut=name, passed=complete and not missing, comparisons=int(matches[0]),
                    coverage=metrics, hits=hits, missing=missing, fsm_detail=fsm_detail,
                    activations=sum(v for k, v in hits.items() if k.startswith("active_")),
                    lcov_status=receipt["lcov_status"],
                    version=snap["manifest"]["tool_version"],
                    snapshot_sha256=receipt["snapshot_sha256"], formal_signoff=False)
    except (OSError, ValueError, KeyError, IndexError, subprocess.TimeoutExpired) as error:
        data = dict(dut=name, passed=False, error=str(error))
    save(work / "report.json", data)
    if data["passed"]:
        print(f"{name} PASS  RM={data['comparisons']}  SVA={metrics['sva'][0]}", flush=True)
    else:
        print(name, "FAIL", data.get("error", data.get("missing", [])[:15]), flush=True)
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
             "各项为命中数 / 总数。破折号表示未采集或没有对应计数器，不计入百分比。", "",
             "| DUT | RM 比对 | 断言触发 | 行计数器 | 分支 | 翻转 | FSM | 功能点 | 已触发 SVA |",
             "|---|---:|---:|---:|---:|---:|---:|---:|---:|"]
    for row in rows:
        status = "PASS" if row["passed"] else "FAIL"
        lines.append(table_line(f"`{row['dut']}` {status}", row))
    if "coverage" in result:
        lines.append(table_line("**合计**", result))
    lines += ["", "## 统计范围", "",
              "- 行、分支、翻转、FSM 取自 SVUT 核验过的 Verilator 原生 RTL 计数器。行计数器按可执行块计数，多个源代码行可能共享一个计数器。测试台与检查器不计入 DUT。",
              "- 每条 SVA 都配有触发覆盖。跨拍属性要求到达下一拍。仿真报错、比对失败、覆盖缺失或未命中均导致该例失败。",
              "- 功能点由各用例事先定义。仅反映本次仿真及所列观察点，不作形式签核。"]
    for row in rows:
        if row["dut"] == "req_timeout" and "fsm_detail" in row:
            state = row["fsm_detail"]["state"]
            arc = row["fsm_detail"]["arc"]
            arcs = [v for k, v in row["hits"].items() if k.startswith("bin_arc_")]
            lines.append(f"- `req_timeout` 原生状态 {state[0]}/{state[1]}，跳转 {arc[0]}/{arc[1]}。"
                         f"另外逐条检查协议跳转 {sum(v > 0 for v in arcs)}/{len(arcs)}，计入功能点。")
        if not row["passed"]:
            lines.append(f"- `{row['dut']}` 失败，详见 `{row['dut']}/report.json` 和 `session/` 日志。")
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
