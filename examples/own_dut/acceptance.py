#!/usr/bin/env python3
"""Run the Studio DUT matrix, then time two independent hot retest series."""
import argparse
from pathlib import Path
import statistics
import subprocess
import sys

import ip_acceptance as ip
import project_acceptance as project
from run import CASES, ROOT, audit, load, require, save, sha


def run_suites(ui, out, jobs):
    out.mkdir(parents=True)
    # Leave the machine idle for the timed series. Every run gets fresh
    # inputs and a new result directory, including retries.
    def suite(script, folder, cases=(), workers=jobs):
        select = ["--only", *cases] if cases else []
        subprocess.run([sys.executable, "-B", ROOT / script, "--ui", ui, "--out", out / folder,
                        "--jobs", str(workers), *select], check=True)

    suite("gui_acceptance.py", "gui22")
    suite("project_acceptance.py", "project", [c for c in project.CASES if c != "hot"])
    suite("ip_acceptance.py", "ip", [c for c in ip.CASES if c != "hot_axi"])
    suite("project_acceptance.py", "perf", ["hot"], 1)
    suite("ip_acceptance.py", "axiperf", ["hot_axi"], 1)


def check_records(base):
    records = artifacts = 0
    for file in base.rglob("studio.json"):
        record = load(file)
        records += 1
        for name, digest in record["artifacts"].items():
            require(sha(file.parent / name) == digest, f"artifact changed in {file}: {name}")
            artifacts += 1
        if record.get("parent"):
            runs = file.parent.parent
            parent = runs.parent if record["parent"] == "初次运行" else runs / record["parent"]
            require(sha(parent / "studio.json") == record["parent_record"], f"parent changed: {file}")
    return {"records": records, "artifacts": artifacts}


def timing(first):
    samples = load(first / "hot.json")
    require([s["trial"] for s in samples] == list(range(1, 11)), "hot series missing trials")
    versions, models = set(), set()
    for sample in samples:
        d = first / "runs" / sample["run"]
        ip.passed(d)
        cfg = load(d / "protocol.json")
        versions.add(cfg["input_sha256"])
        models.add(cfg["files"]["user_rm.sv"])
    totals = [row["save_ms"] + row["result_ms"] for row in samples]
    require(len(versions) == len(models) == 10, "hot series reused a source version")
    require(all(0 <= s["save_ms"] <= 1000 and s["result_ms"] > 0 for s in samples)
            and max(totals) <= 10000, "hot retest deadline")
    return {"samples": samples, "total_ms": totals, "median_ms": statistics.median(totals),
            "max_ms": max(totals)}


def verify(root):
    gui, projects, ips = root / "gui22", root / "project", root / "ip"
    designs = {name: gui / "normal" / name for name in CASES}
    designs.update({n: projects / n / "result" for n in ("apb", "axi", "wide", "side_checked")})
    designs.update({n: ips / n / "result" for n in (*ip.DESIGNS, "control_dual")})
    normal, totals = {}, {"coverage": {}, "raw_coverage": {}}
    for name, folder in designs.items():
        report = audit(folder, name) if name in CASES else project.validate(folder)
        require(report["strict_pass"] and report["qualification"] == "STRICT_LIMITED"
                and report["sva_execution"] == "VERILATOR" and report["evidence"] == "VERIFIED"
                and not report["formal_signoff"], f"{name}: qualification")
        require(len(report["not_applicable"]) == (8 if name == "apb_zero" else 0), f"{name}: exemptions")
        for view, categories in totals.items():
            for key, (hit, count) in report[view].items():
                if view == "coverage":
                    require(hit == count, f"{name}: {key}")
                row = categories.setdefault(key, [0, 0])
                row[0] += hit
                row[1] += count
        normal[name] = {k: report[k] for k in ("profile", "comparisons", "activations", "coverage",
                        "raw_coverage", "not_applicable", "fields", "flows", "qualification")}
    faults = {r["dut"]: r["failure"] for r in load(gui / "faults.json")["cases"]}
    more = {r["name"]: r["detected"] for r in load(projects / "results.json") if "detected" in r}
    scenarios = load(ips / "results.json")
    require(set(scenarios) == set(ip.CASES) - {"hot_axi"}, "missing IP scenarios")
    extra = {k: r["detected"] for k, r in scenarios.items() if "detected" in r}
    require(set(faults) == set(CASES) and len(more) == 15 and len(extra) == 23, "negative matrix")
    for folder, failures in ((gui / "faults", faults), (projects, more), (ips, extra)):
        for name, first in failures.items():
            d = folder / name
            if (d / "cli.log").exists() and not (d / "result").exists():
                require("compares a signal with itself" in first and first in (d / "cli.log").read_text(),
                        f"{name}: wrong checker refusal")
                continue
            if folder != gui / "faults":
                d /= "result"
            if name in ip.VERSIONS:
                d = sorted((d / "runs").iterdir())[-1]
            failure = load(d / "failure.json")
            require(not failure["passed"] and failure["first_error"] == first
                    and not (d / "report.json").exists(), f"{name}: inconsistent failure")
    supplement = {}
    for name in ("slice", "side_conditional", "side_slice", "compose", "csr_plan", "config_fill"):
        d = ips / name / "result"
        if name == "config_fill":
            d, = (d / "runs").iterdir()
        supplement[name] = ip.passed(d)["comparisons"]
    series = {"rv_slice": timing(root / "perf/hot/result"), "axi": timing(root / "axiperf/hot_axi/result")}
    require(len(designs) == 33 and len(faults | more | extra) == 60, "incomplete or duplicate cases")
    return dict(normal=normal, totals=totals, negative=faults | more | extra,
                supplement=supplement, hot=series, **check_records(root))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--ui", type=Path, help="path to protocol_workflow_ui_test")
    mode.add_argument("--verify", action="store_true", help="recheck an existing local run in its original location")
    parser.add_argument("--jobs", type=int, default=2, choices=range(1, 5))
    args = parser.parse_args()
    root = args.out.resolve()
    if args.ui:
        run_suites(args.ui.resolve(), root, args.jobs)
    result = verify(root)
    save(root / "verification.json", result)
    print(f'{len(result["normal"])} strict, {len(result["negative"])} detected, '
          f'{result["records"]} Studio records, {result["artifacts"]} artifacts verified')
    for name, data in result["hot"].items():
        print(name, "10/10, max", data["max_ms"], "ms")


if __name__ == "__main__":
    main()
