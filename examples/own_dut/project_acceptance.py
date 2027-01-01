#!/usr/bin/env python3
"""Additional Studio journeys. Supply only local RTL/filelists and independent RM inputs."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import statistics
import subprocess

from run import ROOT, load, require, save, sha


def once(text, before, after):
    require(text.count(before) == 1, "fixture drift: " + before)
    return text.replace(before, after)


def launch(ui, folder, src, checker, mode="clean", *extra):
    target = folder / "result"
    p = subprocess.run([ui, src, checker, target, mode, *extra], timeout=600,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    (folder / "studio.log").write_bytes(p.stdout)
    require(p.returncode == 0, f"{folder.name} {mode}\n{p.stdout.decode()[-900:]}")
    return target


def validate(d):
    cfg, r = load(d / "protocol.json"), load(d / "report.json")
    require(r["passed"] and r["strict"] and r["full"] and not r["missing"]
            and r["four_state"] == "PASS" and r["evidence"] == "VERIFIED"
            and not r["formal_signoff"] and not r["unverified_outputs"], str(d))
    require(r["fields"].keys() == cfg["obligations"].keys()
            and all(v["checked"] == v["required"] > 0 for v in r["fields"].values()), "incomplete fields")
    require(all(x == y for x, y in r["coverage"].values()) and all(r["hits"].values()), "coverage drift")
    require(all(sha(d / key) == digest for key, digest in load(d / "studio.json")["artifacts"].items()),
            "raw evidence changed")
    return r


def prepare_case(name, folder):
    projects = ROOT / "projects"
    rtl = (ROOT / "rtl/rv_slice.v").read_text()
    rm = (ROOT / "rm/rv_slice.sv").read_text()
    src, chk = folder / "temporary_dut.v", folder / "temporary_rm.sv"
    mode, extra, signature = "clean", [], None
    compare = "if(m_valid) `CHECK(m_data,pending[0])"
    if name in ("apb", "axi", "csr_error", "leaf_fault", "bus_fault", "reset_fault"):
        bus = "axi" if name in ("axi", "bus_fault") else "apb"
        shutil.copytree(projects, folder / "input")
        src = folder / "input" / (bus + ".f")
        chk = src.with_name(bus + "_checker.sv")
        if name == "csr_error":
            return src, chk, name, [], "CSR access failed"
        if name in ("leaf_fault", "reset_fault"):
            leaf = src.parent / "rtl/masked_stage.v"
            code = leaf.read_text()
            if name == "leaf_fault":
                code = once(code, "s_data ^ mask", "s_data")
                signature = "m_data expected="
            else:
                code = once(code, "m_valid <= 0;", "m_valid <= m_valid;")
                signature = "ap_causality"
            leaf.write_text(code)
        elif name == "bus_fault":
            dut = src.parent / "rtl/axi_stream.v"
            dut.write_text(once(dut.read_text(), "awaddr[3]?2'b11:2'b00", "2'b11"))
            signature = "bresp expected="
        return src, chk, "fault" if signature else "replay", extra, signature
    if name == "partial":
        return ROOT / "rtl/apb_reg.v", ROOT / "rm/apb_reg.sv", "partial", [], None
    if name == "wide":
        rtl, rm = [v.replace("[7:0]", "[15:0]") for v in (rtl, rm)]
        rtl = rtl.replace("s_data", "S_AXIS_TDATA").replace("m_data", "out_data_o")
    elif name in ("side_checked", "side_omitted", "side_fault"):
        rtl = once(rtl, "output s_ready,", "output s_ready, output m_parity,")
        rtl = once(rtl, "    assign s_ready", "    assign m_parity = ^m_data;\n    assign s_ready")
        if name == "side_omitted":
            signature = "SVUT_SKIP m_parity"
        else:
            rm = once(rm, "input s_ready,", "input s_ready, m_parity,")
            rm = once(rm, compare, "`CHECK(m_parity,^m_data)\n            " + compare)
            if name == "side_fault":
                rtl = once(rtl, "= ^m_data;", "= ~^m_data;")
                signature = "m_parity expected="
    elif name in ("first_only", "last_missing", "controls_only", "silent"):
        limit = {"first_only": 1, "last_missing": 257}.get(name, 0)
        rm = once(rm, "integer checks=0;", "integer checks=0, served=0;")
        replacement = (f"if(m_valid && m_ready && served<{limit}) begin\n"
                       "                `CHECK(m_data,pending[0])\n                served++;\n            end")
        rm = once(rm, compare, replacement if limit else "")
        signature = "SVUT_SKIP m_data"
        if name == "first_only":
            rtl = once(rtl, "m_data <= s_data", "m_data <= (s_data==0) ? 8'h00 : ~s_data")
        if name == "silent":
            rm = "\n".join(line for line in rm.splitlines() if "`CHECK" not in line) + "\n"
            signature = "SVUT_SKIP"
    elif name in ("x", "z", "both_x"):
        literal = "8'hzz" if name == "z" else "8'hxx"
        rtl = once(rtl, "m_data <= s_data", f"m_data <= (s_data==0) ? {literal} : s_data")
        if name == "both_x":
            rm = once(rm, "`CHECK(m_data,pending[0])",
                      "`CHECK(m_data,pending[0]==0 ? 8'hxx : pending[0])")
        signature = "UNKNOWN m_data"
    elif name in ("duplicate", "lost"):
        rtl = once(rtl, "m_valid <= s_valid", "m_valid <= " + ("1'b1" if name == "duplicate" else "1'b0"))
        signature = "ap_causality" if name == "duplicate" else "s_ready expected="
    elif name in ("versions", "hot", "cancel", "relocate"):
        mode = name
        if name == "versions":
            fault = folder / "broken.v"
            fault.write_text(once(rtl, "m_data <= s_data", "m_data <= ~s_data"))
            extra = [fault]
    else:
        raise ValueError(name)
    src.write_text(rtl)
    chk.write_text(rm)
    return src, chk, "fault" if signature else mode, extra, signature


def test(ui, out, name):
    folder = out / name
    folder.mkdir()
    src, chk, mode, extra, signature = prepare_case(name, folder)
    d = launch(ui, folder, src, chk, mode, *extra)
    row = {"name": name, "mode": mode}
    if signature:
        failure = load(d / "failure.json")
        first = failure["first_error"]
        require(signature in first and not (d / "report.json").exists(), f"{name}: {first}")
        require(first in "\n".join(f.read_text() for f in (d / "session").glob("*runtime.log")), first)
        row["detected"] = first
    else:
        report = validate(sorted((d / "runs").iterdir())[-1] if mode == "partial" else d)
        row["coverage"] = report["coverage"]
        history = sorted((d / "runs").glob("*")) if (d / "runs").exists() else []
        if mode == "replay":
            require(len(history) == 2 and report["hits"]["bin_reset_inflight"] > 0, "joint journey")
            for run in history:
                require(validate(run)["coverage"] == report["coverage"], "different replay")
            require(load(history[-1] / "protocol.json")["rtl"] == str(src), "not current filelist")
            require(len(load(d / "protocol.json")["inputs"]) == 5, "missing list/header/RTL")
        if mode == "relocate":
            require(len(history) == 4, "missing relocated run")
            for child in history:
                cfg = load(child / "protocol.json")
                require(Path(cfg["rtl"]).parent == Path(cfg["checker"]).parent == folder / "moved"
                        and cfg["rtl_sha256"] == sha(folder / "moved/temporary_dut.v"), "wrong relocated source")
            validate(history[0])
            validate(history[-1])
            for child in history[1:3]:
                require("m_data expected=" in load(child / "failure.json")["first_error"], "wrong RM")
            reduced = load(history[2] / "studio.json")
            require(reduced["same_failure"] and reduced["original_signature"] == reduced["new_signature"] == "RM m_data"
                    and (history[2] / "regression.json").is_file(), "failed reduction")
            require(load(history[2] / "protocol.json")["config"]["count"] == 8, "not reduced")
            samples = load(d / "index_ms.json")
            require(len(samples) == 30 and sorted(samples)[28] <= 200, "slow window")
            row["window_p95_ms"] = sorted(samples)[28]
        if mode == "versions":
            require(len(history) == 5, "wrong chain")
            for i, child in enumerate(history):
                cfg = load(child / "protocol.json")
                require(cfg["config"]["seed"] == 107, "lost seed")
                if i % 2:
                    validate(child)
                else:
                    require(cfg["rtl"] == str(src) and cfg["rtl_sha256"] == sha(src)
                            and cfg["checker"] == str(chk) and "m_data expected=" in
                            load(child / "failure.json")["first_error"], "snapshot substituted for workspace")
        if mode == "partial":
            first, second = history
            receipt = load(first / "studio.json")
            require(len(load(d / "report.json")["missing"]) == 80 and len(receipt["added_hits"]) == 25
                    and len(receipt["added_ids"]) == 25 and len(receipt["remaining_ids"]) == receipt["remaining"] == 55
                    and not receipt["closed"], "incorrect partial progress")
            last = load(second / "studio.json")
            require(len(last["closed"]) == 55 and last["closed_ids"] == receipt["remaining_ids"], "closure lost")
            validate(second)
        if mode == "hot":
            samples = load(d / "hot.json")
            require(len(samples) == len(history) == 10, "hot sample count")
            for run in history:
                validate(run)
            total = [s["result_ms"] + s["save_ms"] for s in samples]
            row.update(samples=samples, min_ms=min(total), median_ms=statistics.median(total), max_ms=max(total))
        if mode == "cancel":
            require(len(history) == 3 and all(load(h / "failure.json")["cancelled"]
                    and not (h / "report.json").exists() for h in history[:2]), "cancel claimed pass")
            require(load(history[-1] / "protocol.json")["rtl"] == str(src), "cancel retest source")
            validate(history[-1])
    save(folder / "summary.json", row)
    print(name, "detected" if signature else "PASS", flush=True)
    return row


CASES = ("apb", "axi", "wide", "side_checked", "side_omitted", "side_fault", "first_only",
         "last_missing", "controls_only", "silent", "x", "z", "both_x", "duplicate", "lost",
         "leaf_fault", "bus_fault", "reset_fault", "csr_error", "versions", "partial", "cancel", "relocate", "hot")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ui", required=True, type=Path)
    parser.add_argument("--out", type=Path, help="new evidence directory (temporary if omitted)")
    parser.add_argument("--jobs", type=int, default=2, choices=range(1, 5))
    parser.add_argument("--only", nargs="+", choices=CASES)
    args = parser.parse_args()
    if args.out:
        dest = args.out.resolve()
    else:
        from tempfile import TemporaryDirectory
        temporary = TemporaryDirectory()
        dest = Path(temporary.name) / "protocol"
    dest.mkdir(parents=True)
    chosen = args.only or CASES
    cases = [k for k in chosen if k != "hot"]
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        rows = list(pool.map(lambda k: test(args.ui.resolve(), dest, k), cases))
    if "hot" in chosen:
        # Measure on an idle host, after all other jobs have finished.
        rows.append(test(args.ui.resolve(), dest, "hot"))
    save(dest / "results.json", rows)


if __name__ == "__main__":
    main()
