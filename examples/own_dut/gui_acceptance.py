#!/usr/bin/env python3
"""Drive Studio from the normal import UI. Use only trusted local fixtures."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess

from crosscheck import FAULTS
from run import CASES, ROOT, audit, load, require, save, sha, write_results


def launch(exe, rtl, dest, mode, name, *args):
    dest.parent.mkdir(parents=True, exist_ok=True)
    proc = subprocess.run([exe, rtl, ROOT / "rm" / (name + ".sv"), dest, mode, *args],
                          env={**os.environ, "QT_QPA_PLATFORM": os.getenv("QT_QPA_PLATFORM", "offscreen")},
                          capture_output=True, timeout=630)
    (dest.parent / (dest.name + ".log")).write_bytes(proc.stdout + proc.stderr)
    require(proc.returncode == 0, f"{name} {mode}: {proc.stderr[-600:]!r}")


def case(exe, dest, name):
    rtl = ROOT / "rtl" / (name + ".v")
    clean = dest / "normal" / name
    launch(exe, rtl, clean, "clean", name)
    row = audit(clean, name)
    require(row["strict"] and row["passed"], "clean run did not pass strict gate")
    faulty = dest / "faults" / name
    faulty.parent.mkdir(parents=True, exist_ok=True)
    mutant = faulty.with_suffix(".v")
    before, after = FAULTS[name]
    source = rtl.read_text()
    require(source.count(before) == 1, "injection site moved")
    mutant.write_text(source.replace(before, after))
    launch(exe, mutant, faulty, "fault", name)
    err = load(faulty / "failure.json")
    message = err["first_error"]
    log = (faulty / "session" / "runtime.log").read_text()
    require(not err["passed"] and not (faulty / "report.json").exists() and "RM_PASS" not in log
            and message in log and "SVUT_SAMPLE " in log and sha(mutant) == err["rtl_sha256"]
            and re.search(r"expected=\S+ got=\S+|ap_\w+", message), "not a functional failure")
    require(load(clean / "protocol.json")["files"] == load(faulty / "protocol.json")["files"],
            "the mutant used different verification HDL")
    print(name, "PASS / detected", message, flush=True)
    return row, {"dut": name, "before": before, "replacement": after, "failure": message}


def journeys(exe, dest):
    rtl = ROOT / "rtl" / "rv_slice.v"
    fill = dest / "journeys" / "fill"
    launch(exe, rtl, fill, "fill", "rv_slice")
    parent = load(fill / "report.json")
    require(not parent["passed"] and "bin_stall" in parent["missing"], "missing baseline gap")
    child, = (fill / "runs").iterdir()
    audit(child, "rv_slice")
    fill_record = load(child / "studio.json")
    require(fill_record["kind"] == "覆盖补测" and fill_record["same_scope"] and
            fill_record["closed"] == fill_record["targets"] == parent["missing"] and
            fill_record["parent_record"] == sha(fill / "studio.json"), "missing child provenance")
    rtl = ROOT / "rtl" / "rv2.v"
    temp = dest / "journeys" / "rv2.v"
    temp.write_text(rtl.read_text().replace(*FAULTS["rv2"]))
    repair = temp.with_name("repair")
    launch(exe, temp, repair, "repair", "rv2", rtl)
    fixed, replay, current = sorted((repair / "runs").iterdir())
    require(load(current / "report.json")["passed"] and
            load(current / "protocol.json")["rtl"] == str(temp), "replay lost workspace")
    require(load(fixed / "report.json")["full"] and load(fixed / "report.json")["passed"], "repair failed")
    require(load(repair / "protocol.json")["files"] == load(replay / "protocol.json")["files"]
            and sha(repair / "source/rv2.v") == sha(replay / "source/rv2.v")
            and load(repair / "failure.json")["first_error"].split("expected=")[-1]
            == load(replay / "failure.json")["first_error"].split("expected=")[-1], "replay mismatch")
    print("gap -> strict pass, saved failure -> repair -> original failure replay PASS", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ui", required=True, type=Path, help="protocol_workflow_ui_test next to svut")
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--jobs", type=int, default=2, choices=range(1, 9))
    parser.add_argument("--only", nargs="+", choices=CASES)
    parser.add_argument("--journeys-only", action="store_true")
    args = parser.parse_args()
    dest = args.out.resolve()
    dest.mkdir(parents=True)
    exe = args.ui.resolve()
    if not args.journeys_only:
        names = list(dict.fromkeys(args.only or CASES))
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            pairs = list(pool.map(lambda name: case(exe, dest, name), names))
        rows, faults = zip(*pairs)
        write_results(dest, rows)
        save(dest / "faults.json", dict(detected=len(faults), cases=faults))
    if args.journeys_only or not args.only:
        journeys(exe, dest)


if __name__ == "__main__":
    main()
