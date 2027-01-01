#!/usr/bin/env python3
"""Exercise Studio with only DUTs, source dependencies and independent passive checkers."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import statistics
import subprocess

from project_acceptance import ROOT, launch, load, once, require, save, sha, validate

IP = ROOT / "ip"
STREAM = ROOT / "rtl/rv_slice.v"
CHECKER = ROOT / "rm/rv_slice.sv"
DESIGNS = ("dual_rv", "dual_axis", "rv_flush", "csr_stream", "async_fifo", "byte_csr")
FAULTS = {
    "dual_rv": ("m_data_b <= s_data_b;", "m_data_b <= s_data;", "m_data_b expected="),
    "dual_axis": ("meta_m_data <= meta_s_data;", "meta_m_data <= video_s_data;", "meta_m_data} expected="),
    "rv_flush": ("!rst_n || flush", "!rst_n", "ap_causality"),
    "csr_stream": ("pending & ~pwdata", "pending | pwdata", "irq expected="),
    "byte_csr": ("(mask & ~lanes) | (pwdata & lanes)", "pwdata", "prdata expected="),
    "async_fifo": ("mem[wptr[1:0]] <= din", "mem[wptr[1:0]] <= ~din", "dout expected="),
}
CONTROL = ("apb_swap", "apb_fixed", "axi_swap", "axi_fixed")
CHECKS = ("direct", "paren", "alias", "masked", "after_stall", "slice", "side_conditional", "side_slice", "side_narrow", "x_diagnostic")
VERSIONS = ("switchrtl", "switchrm", "switchleaf")
SCENES = ("control_dual", "control_dual_fault", "compose", "csr_plan", "config_fill", "axis_reset", "readonly_fault")
CASES = (*DESIGNS, *(k + "_fault" for k in DESIGNS), *CONTROL, *CHECKS, *VERSIONS, *SCENES, "hot_axi")


def mutate(path, old, new):
    path.write_text(once(path.read_text(), old, new))


def passed(d):
    report = validate(d)
    require(report["strict_pass"] and report["qualification"] == "STRICT_LIMITED", "unqualified result")
    return dict(coverage=report["coverage"], raw=report["raw_coverage"], hits=report["hits"],
                comparisons=report["comparisons"], fields=report["fields"])


def detected(d, signature):
    failure = load(d / "failure.json")
    first = failure["first_error"]
    require(signature in first and not failure["passed"] and not (d / "report.json").exists(), first)
    require(any(first in f.read_text() for f in (d / "session").glob("*runtime.log")), "missing raw error")
    return {"detected": first}


def switch(ui, folder, name):
    base = folder / "input"
    if name == "switchleaf":
        shutil.copytree(ROOT / "projects", base)
        src, rm = base / "apb.f", base / "apb_checker.sv"
        base = base / "rtl"
        mutate(base / "apb.f", "masked_stage.v", "current.v")
        good = base / "masked_stage.v"
    else:
        base.mkdir()
        src, rm = base / "good.v", base / "good.sv"
        shutil.copyfile(STREAM, src)
        shutil.copyfile(CHECKER, rm)
        good = rm if name == "switchrm" else src
    entry = good.with_name("current" + good.suffix)
    bad = good.with_name("bad" + good.suffix)
    entry.symlink_to(good.name)
    shutil.copyfile(good, bad)
    if name == "switchrm":
        mutate(bad, "push_back(s_data)", "push_back(~s_data)")
        rm = entry
    else:
        mutate(bad, "m_data <= s_data", "m_data <= ~s_data")
        if name == "switchrtl":
            src = entry
    first = launch(ui, folder, src, rm, name, bad)
    current, replay, latest = sorted((first / "runs").iterdir())
    passed(first)
    passed(replay)
    for run in (current, latest):
        detected(run, "m_data expected=")
        env = load(run / "protocol.json")
        require(env["links"][str(entry)] == str(bad), "wrong target")
        key = "user_rm.sv" if name == "switchrm" else env["inputs"][str(bad)]["snapshot"]
        require(sha(run / key) == sha(bad), "stale snapshot")
    notice, = [int(x.split()[1]) for x in (folder / "studio.log").read_text().splitlines()
               if x.startswith("LINK_NOTICE ")]
    return dict(notice_ms=notice, **detected(latest, "m_data expected="))


def hot(ui, folder):
    for part in ("rtl", "include"):
        shutil.copytree(ROOT / "projects" / part, folder / part)
    src, rm = folder / "axi.f", folder / "temporary_checker.sv"
    shutil.copyfile(ROOT / "projects/axi.f", src)
    shutil.copyfile(ROOT / "projects/axi_checker.sv", rm)
    shutil.copyfile(folder / "rtl/masked_stage.v", folder / "rtl/temporary_stage.v")
    mutate(folder / "rtl/axi.f", "masked_stage.v", "temporary_stage.v")
    first = launch(ui, folder, src, rm, "hot_axi")
    samples = load(first / "hot.json")
    require(len(samples) == 10, "hot sample count")
    for row in samples:
        run = first / "runs" / row["run"]
        passed(run)
        for path in ("source/tree/rtl/temporary_stage.v", "user_rm.sv"):
            require(f"^ 8'd{row['trial']}" in (run / path).read_text(), "wrong version")
    times = [r["save_ms"] + r["result_ms"] for r in samples]
    require(max(times) <= 10000, "ten second budget")
    return dict(samples=samples, median_ms=statistics.median(times), max_ms=max(times))


def check_model(ui, folder, name):
    src, rm = folder / "dut.v", folder / "rm.sv"
    shutil.copyfile(STREAM, src)
    shutil.copyfile(CHECKER, rm)
    if name == "after_stall":
        mutate(src, "    assign s_ready", "    reg was_stalled;\n"
               "    always @(posedge clk) was_stalled <= rst_n && m_valid && !m_ready;\n    assign s_ready")
        mutate(src, "m_data <= s_data;", "m_data <= was_stalled ? ~s_data : s_data;")
        return detected(launch(ui, folder, src, rm, "fault"), "m_data expected=")
    if name == "slice":
        mutate(rm, "CHECK(m_data,", "CHECK(m_data[7:0],")
        return passed(launch(ui, folder, src, rm))
    if name in ("side_slice", "side_narrow"):
        mutate(src, "output s_ready,", "output s_ready, output [7:0] m_flags,")
        mutate(src, "assign s_ready", "assign m_flags={m_data[3:0],m_data[7:4]};\n    assign s_ready")
        mutate(rm, "input s_ready,", "input s_ready, input [7:0] m_flags,")
        mutate(rm, "if(m_valid) `CHECK(m_data,pending[0])",
               "if(m_valid) begin\n                `CHECK(m_data,pending[0])\n"
               "                `CHECK(m_flags[3:0],pending[0] >> 4)\n            end")
        if name == "side_narrow":
            return detected(launch(ui, folder, src, rm, "fault"), "SVUT_SKIP m_flags")
        result = launch(ui, folder, src, rm, "mask")
        require(load(result / "protocol.json")["slices"]["m_flags"] == "m_flags[3:0]", "scope not saved")
        return passed(result)
    if name == "side_conditional":
        for f in (src, rm):
            mutate(f, " s_ready,", " s_ready, m_parity,")
        mutate(src, "    assign s_ready", "    assign m_parity=^m_data;\n    assign s_ready")
        mutate(rm, "if(m_valid) `CHECK(m_data,pending[0])",
               "if(m_valid) begin\n                `CHECK(m_data,pending[0])\n"
               "                `CHECK(m_parity,^pending[0])\n            end")
        return passed(launch(ui, folder, src, rm))
    out = folder / "result"
    args = [ui.with_name("svut"), "protocol"]
    if name == "x_diagnostic":
        mutate(src, "m_data <= s_data;", "m_data <= (s_data==0)?8'hxx:s_data;")
        args.extend(["run", src, rm, out, "--execute", "--verilator", shutil.which("verilator"),
                     "--coverage-tool", shutil.which("verilator_coverage")])
    else:
        mutate(src, "m_data <= s_data;", "m_data <= ~s_data;")
        if name == "alias":
            mutate(rm, "integer checks=0;", "integer checks=0;\n    wire [7:0] data_ref=m_data;")
        value = dict(alias="data_ref", paren="(m_data)", direct="m_data", masked="m_data & 8'hff")[name]
        mutate(rm, "CHECK(m_data,pending[0])", f"CHECK(m_data,{value})")
        args.extend(["generate", src, rm, out])
    proc = subprocess.run(args, capture_output=True, timeout=300)
    (folder / "cli.log").write_bytes(proc.stdout + proc.stderr)
    require(proc.returncode != 0, "invalid model/unknown data accepted")
    if name == "x_diagnostic":
        return detected(out, "UNKNOWN m_data")
    require(b"compares a signal with itself" in proc.stderr and not out.exists(), "wrong refusal")
    return {"detected": proc.stderr.decode().strip()}


def run(ui, folder, name):
    if name in VERSIONS:
        return switch(ui, folder, name)
    if name in CHECKS:
        return check_model(ui, folder, name)
    if name == "hot_axi":
        return hot(ui, folder)
    mode, signature = "clean", None
    if name.startswith("control_dual"):
        src, rm = IP / "control_dual.f", IP / "control_dual.sv"
        if name.endswith("_fault"):
            src = folder / "ip/control_dual.f"
            shutil.copytree(IP, src.parent)
            (folder / "rtl").mkdir()
            shutil.copyfile(STREAM, folder / "rtl/rv_slice.v")
            mutate(src.with_name("control_dual.v"), "m_ready_b,s_data_b,", "m_ready_b,s_data,")
            return detected(launch(ui, folder, src, rm, "fault"), "m_data_b expected=")
        d = launch(ui, folder, src, rm)
        cfg = load(d / "protocol.json")
        require(len(cfg["interfaces"]) == 3 and len(cfg["inputs"]) == 4, "incorrect interface grouping")
        report = load(d / "report.json")
        require(set(report["flows"]) == {"m_data", "m_data_b"} and
                all(r["delivered"] == r["accepted"] > 0 for r in report["flows"].values()), "missing stream")
        return passed(d)
    if name in CONTROL:
        base = folder / "input"
        shutil.copytree(ROOT / "projects", base)
        bus = name.split("_")[0]
        src, rm = base / (bus + ".f"), base / (bus + "_checker.sv")
        value = "{mask[5:0],mask[7:6]}" if name.endswith("swap") else "8'haa"
        mutate(base / "rtl/masked_stage.v", "s_data ^ mask", "s_data ^ " + value)
        signature = "m_data expected="
    elif name == "axis_reset":
        src, rm = folder / "axis_pack.v", ROOT / "rm/axis_pack.sv"
        src.write_text((ROOT / "rtl/axis_pack.v").read_text().replace("m_valid", "valid_q"))
        mutate(src, "output reg valid_q, m_last,", "output m_valid, output reg m_last,")
        mutate(src, "reg half;", "reg valid_q, half;\n    assign m_valid=valid_q | ~rst_n;")
        signature = "ap_reset_valid"
    else:
        key = name.removesuffix("_fault")
        if name in SCENES:
            key = "dual_rv" if name == "compose" else "csr_stream"
            mode = name
        src, rm = IP / (key + ".v"), IP / (key + ".sv")
        if name.endswith("_fault"):
            bad = folder / src.name
            shutil.copyfile(src, bad)
            src = bad
            if name == "readonly_fault":
                mutate(src, "8'hc6", "mask")
                signature = "prdata expected="
            else:
                old, new, signature = FAULTS[key]
                mutate(src, old, new)
    d = launch(ui, folder, src, rm, "fault" if signature else mode)
    if signature:
        return detected(d, signature)
    if name == "config_fill":
        child, = (d / "runs").iterdir()
        record = load(child / "studio.json")
        require("bin_config_96" in load(d / "report.json")["missing"] and record["same_scope"]
                and record["priority_id"] == "bin_config_96" and "bin_config_96" in record["closed"],
                "selected gap not actually closed")
        require(record["comparison_delta"] > 0 and record["checked_delta"]["m_data"] > 0,
                "no additional functional comparisons")
        d = child
        steps = load(d / "protocol.json")["steps"]
        require(steps[2]["op"] == "program" and steps[2]["value"] == 0x96, "wrong CSR recipe")
    if name in ("compose", "config_fill", "csr_plan"):
        steps = load(d / "protocol.json")["steps"]
        trace = (d / "session/runtime.log").read_text()
        require(len(steps) >= 2 and all(f"SVUT_STEP {r['index']} {r['op']} " in trace for r in steps),
                "missing transaction trace")
        if name == "compose":
            require(steps[0]["op"] == "stall" and int(steps[0]["index"]) == 1, "move lost channel")
    return passed(d)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ui", type=Path, required=True)
    parser.add_argument("--out", type=Path, help="new directory for evidence, temporary by default")
    parser.add_argument("--jobs", type=int, default=2, choices=range(1, 5))
    parser.add_argument("--only", nargs="+", choices=CASES)
    args = parser.parse_args()
    if args.out:
        dest = args.out.resolve()
    else:
        from tempfile import TemporaryDirectory
        temp = TemporaryDirectory()
        dest = Path(temp.name) / "ip"
    dest.mkdir(parents=True)
    cases = args.only or CASES

    def exercise(case):
        folder = dest / case
        folder.mkdir()
        result = run(args.ui.resolve(), folder, case)
        save(folder / "summary.json", result)
        print(case, "detected" if "detected" in result else "PASS", flush=True)
        return case, result

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = [pool.submit(exercise, k) for k in cases if k != "hot_axi"]
        results = dict(f.result() for f in futures)
    if "hot_axi" in cases:
        results.update([exercise("hot_axi")])
    save(dest / "results.json", results)


if __name__ == "__main__":
    main()
