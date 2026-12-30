#!/usr/bin/env python3
"""Recompute the ON05 F4 Icarus measurements from one evidence directory.

Standalone, read-only and specific to fixtures/on05. No GUI, simulator, or
project binaries are invoked. The UVS-shaped transport is not a UVS result.
"""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import re
import sys

PARENTS = ("A", "B-none", "B-large")
REPLAYS = {f"replays/{mode}-{kind}": f"B-{mode}"
           for mode in ("none", "large") for kind in ("exact", "fixed")}
EXACT = ("exact", *(name for name in REPLAYS if name.endswith("-exact")))
FAILED = (*PARENTS, *EXACT)
STOPPED = ("watchdog", "cancel")
RUNS = (*PARENTS, "exact", "warm", *(f"run-{i}" for i in range(1, 11)), *STOPPED, *REPLAYS)
# Freeze the original fixture, including the deliberate bug. No golden
# value comes from either the copied DUT output or the E03 expectation.
ORIGINAL = "9bf0e5c4c52348bfb1a75926b6fc2ebcf9bcbfda86e3b5d71cc1355201f157c3"
SMALL = 16 * 1024**2
EVENT = "[SVUT_EVENT_V2] "


def require(ok, what):
    if not ok:
        raise ValueError(what)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def canonical(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":"), sort_keys=True).encode()


def unique(pairs):
    result = dict(pairs)
    require(len(result) == len(pairs), "duplicate JSON key")
    return result


def parse(data):
    return json.loads(data, object_pairs_hook=unique)


def read(path, limit=2**20):
    require(path.is_file() and not path.is_symlink(), f"missing/non-regular {path}")
    opener = gzip.open if path.suffix == ".gz" else open
    with opener(path, "rb") as stream:
        data = stream.read(limit + 1)
    require(len(data) <= limit, f"oversized {path}")
    return data


def source(name, base):
    if name in FAILED:
        return base
    fixed = base.replace(b" + (din == 37)", b"")
    if name.startswith("run-"):
        fixed += f"\n// stable implementation {name[4:]}\n".encode()
    if name in STOPPED:
        fixed += f"\n// negative {name}\n".encode()
    return fixed


def reference(tick, step, faulty):
    active = tick <= 50
    din = tick - 1 if active else 0
    golden = din + step
    actual = golden + int(faulty and din == 37) if active else 0
    return active, din, golden, actual


def samples(data, large):
    """Read this bench's Icarus VCD. Resolve aliases and preserve held levels."""
    header, body = data.decode("ascii").split("$enddefinitions $end")
    require(re.findall(r"\$timescale\s+(\S+)\s+\$end", header) == ["1ps"]
            and "Icarus Verilog" in header, "VCD version or timescale")
    scope, ids, widths = [], {}, {}
    for line in header.splitlines():
        parts = line.split()
        if line.startswith("$scope "):
            scope.append(parts[2])
        elif line.startswith("$upscope "):
            scope.pop()
        elif line.startswith("$var "):
            key = ".".join((*scope, parts[4]))
            require(key not in ids, "duplicate VCD signal")
            ids[key] = parts[3]
            widths[key] = int(parts[2])
    pins = dict(clk=1, rst_n=1, in_valid=1, din=16, dout=16, STEP=32)
    for prefix in ("check.", "check.dut."):
        for pin, width in pins.items():
            require(widths[prefix + pin] == width, f"VCD width {prefix}{pin}")
    require(widths["check.expected"] == 16 and widths["check.switching"] == 16384,
            "VCD bench widths")

    ps, state, edges, toggles = -1, {}, [], 0
    bus = ids["check.switching"]
    clk = ids["check.clk"]
    for line in body.splitlines():
        if not line or line.startswith("$"):
            continue
        if line.startswith("#"):
            # Snapshot after the entire time slot, including counters that
            # are updated in the same slot as the clock transition.
            if ps % 10000 == 5000 and ps >= 15000:
                yield ps, {k: state[v] for k, v in ids.items() if v != bus}
            nxt = int(line[1:])
            require(ps < nxt <= 760000, "nonmonotone VCD time")
            ps = nxt
            continue
        if line.startswith("b"):
            value, wire = line[1:].split()
        else:
            value, wire = line[0], line[1:]
        if wire == bus:
            require(ps == 100 * toggles and value == "1" + str(1 - toggles % 2) * 16383,
                    f"switching bus at {ps} ps")
            toggles += 1
            continue
        if wire == clk:
            edges.append((ps, value))
        state[wire] = None if value in ("x", "z") else int(value, 2)
    require(edges == [(i * 5000, str(i % 2)) for i in range(153)], "wrong clock edges")
    require(toggles == (1401 if large else 1), "wrong switching count")


def verify_vcd(data, step, faulty, large):
    ticks = 0
    for ps, values in samples(data, large):
        ticks += 1
        active, din, golden, actual = reference(ticks, step, faulty)
        require(ps == 10000 * ticks + 5000, "unexpected sample time")
        for prefix in ("check.", "check.dut."):
            for pin, value in dict(clk=1, rst_n=1, in_valid=int(active), din=din,
                                   dout=actual, STEP=step).items():
                require(values[prefix + pin] == value, f"{prefix}{pin} at {ps} ps")
        for field, value in dict(expected=golden, delta=step, tick=ticks,
                                 count=min(50, ticks), seq=2*ticks + min(50, ticks),
                                 errors=int(faulty and ticks >= 38)).items():
            require(values["check." + field] == value, f"check.{field} at {ps} ps")
    require(ticks == 75, "missing VCD samples")


def verify_log(raw, run, task, step, faulty, wave, cancel):
    lines = iter(raw.splitlines())

    def expect(line):
        require(next(lines, None) == line, f"missing or unexpected log entry near {line}")

    if wave:
        expect(f"VCD info: dumpfile wave/{wave} opened for output.")
    expect("[SVUT_EVENTS_BEGIN_V2]")
    seq = 0
    for tick in range(1, 76):
        active, din, golden, actual = reference(tick, step, faulty)
        for event, field in (("SAMPLE", "din"), ("SAMPLE", "dout"), ("COMPARE", "dout")):
            compare = event == "COMPARE"
            if compare and not active:
                continue
            seq += 1
            linked = active and (compare or field == "din")
            result = ("MATCH" if actual == golden else "DIFF") if compare else "OK"
            expected = dict(schema="svut.event.v2", run_id=run, task_id=task, event_seq=seq,
                            domain="clk", epoch=1, tick=tick, sim_time_fs=str((tick*10+5)*10**6),
                            sample_region="posedge", channel="ADD", input_seq=tick-1 if linked else None,
                            beat=0 if linked else None, event=event, field=field, width=16,
                            expected=f"{golden:016b}" if compare else None,
                            compare_mask="1"*16 if compare else None,
                            actual=f"{din if field == 'din' else actual:016b}", result=result)
            line = next(lines, "")
            require(line.startswith(EVENT) and canonical(parse(line[len(EVENT):])) == canonical(expected),
                    f"event {seq} (tick {tick}, {event} {field})")
            if result == "DIFF":
                expect("[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=38 CYCLE=38 FIELD=dout "
                       f"EXP=0x{golden:04x} ACT=0x{actual:04x}")
        if cancel:
            require(next(lines, None) is None, "cancel: additional events or terminal result")
            return seq
    expect("[SVUT_EVENTS_END_V2] COUNT=200")
    expect("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=50 CHECKED=50 MISSED=0 "
           f"UNKNOWN=0 DIFF={int(faulty)}")
    expect("[SVUT_FIELDS_END_V1] COUNT=1")
    expect("[TB_TOP] SIMULATION " + ("FAIL" if faulty else "PASS"))
    finish(lines, 760000)
    return seq


def finish(lines, ps):
    extra = list(lines)
    # Icarus releases differ in whether they print this footer.
    require(not extra or (len(extra) == 1 and re.fullmatch(
        rf".*/check\.sv:\d+: \$finish called at {ps} \(1ps\)", extra[0])), "unexpected log footer")


def identity(h, project, step, name, dut):
    trust = h["trustIdentity"]
    origin = trust["origin"]
    for obj, key in ((origin, "version"), (trust, "proof_sha256")):
        require(obj[key] == sha(canonical({k: v for k, v in obj.items() if k != key})), key)
    require(trust["schema"] == "svut.trust.run.v1" and trust["run_id"] == h["runId"]
            and trust["finish_version"] == origin["version"] and trust["finish_reasons"] == [],
            "trust/run mismatch")
    require(origin["schema"] == "svut.trust.v1" and origin["cases"] == ["tc_sanity"]
            and origin["project_key"] == h["projectKey"] and origin["backend"] == "UVS"
            and origin["categories"]["ir"] == sha(canonical({"document": sha(project)})), "IR proof")
    ir = parse(project)
    params, = ir["parameter_sets"]
    rtl, = (s for s in ir["sources"] if s["kind"] == "rtl")
    require(origin["project_id"] == ir["project_id"] and params["values"] == {"STEP": str(step)}
            and origin["parameter_id"] == params["id"] == ir["dut"]["parameter_set_id"]
            and rtl["sha256"] == ORIGINAL and rtl["kind"] == "rtl", "frozen IR or parameters")
    # Rebuild the RTL category from copied bytes and frozen file-list
    # digests. The source path is a proof key only. Never open that path.
    project_key = Path(rtl["path"]).parent / "project"
    material = {rtl["path"]: sha(dut)}
    for item in ir["sources"]:
        if item["path"] in ("rtl/rtl.f", "tb/tb.f"):
            material["filelist:" + str(project_key / item["path"])] = item["sha256"]
    require(len(material) == 3 and sha(canonical(material)) == origin["categories"]["rtl"],
            "actual DUT and file lists do not match run RTL proof")
    if name in FAILED:
        require(trust["verified"] is True and trust["build"]["verified"] is True
                and origin["problems"] == [], "unverified initial/exact build")
    else:
        # The edited RTL has deliberately diverged from the frozen IR.
        require(trust["verified"] is False and trust["build"] is None
                and origin["problems"] == ["IR 外部源清单与实际输入不一致"], "changed RTL trusted")


def outcome(h, name, seed):
    cancel = name == "cancel"
    pair, = h["pairs"]
    j = h["judgment"]
    require(pair["started"] is True, "an observed simulation was recorded as not started")
    require(pair["judgment"] == j and pair["seed"] == seed and pair["testcase"] == "tc_sanity"
            and j["qualification"] == "LIMITED" and j["formal_pass"] is False
            and j["smoke_pass"] is False and h["passed"] == 0, "pair, qualification or pass")
    require(h["total"] == 1 and h["completed"] == h["unpassed"] == int(not cancel)
            and h["processDisposition"] == (5 if cancel else 1)
            and h["exitCode"] == (-1 if cancel else 0), "process or counts")
    if cancel:
        require(h["state"] == "已停止" and pair["started"] is True and pair["status"] == "STOPPED"
                and h["stopped"] == 1 and h["unknown"] == 0, "task did not stop after starting")
        expected = ("INVALID", "CANCELLED", "ERROR")
    elif name == "watchdog":
        expected = ("FAIL", "TIMEOUT", "TIMEOUT")
    elif name in FAILED:
        expected = ("FAIL", "SUCCESS", "FAIL")
    else:
        expected = ("COMPLETE", "SUCCESS", "UNCHECKED")
    require((j["audit"], j["execution"], j["status"]) == expected
            and (cancel or pair["status"] == j["status"]), "audit/execution/status")


def check_run(root, name, h, scenario, project, base):
    folder = root / name
    run = h["runId"]
    step = 3 if scenario != "A" else 1
    seed = "00057" if scenario == "B-none" else "00041"
    task = "tc_sanity_" + seed
    directory = "run-" + run
    log = f"{directory}/sim_{task}.log"
    wave = f"{directory}/wave_{task}.vcd"
    require(re.fullmatch(r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}", run), "run UUID")
    require(h["version"] == 2 and h["testcase"] == "tc_sanity" and h["seed"] == seed
            and h["transactions"] == "50" and h["logSubdirectory"] == directory
            and h["kind"] == "single" and h["target"] == "all", "request identity")
    if name in PARENTS:
        require(h["parentRun"] == h["retryMode"] == h["retryDifference"] == "", "unexpected parent")
    elif name in EXACT:
        require(h["retryMode"] == "原样复现" and h["retryDifference"] == "输入已核对", "exact diff")
    else:
        require(h["retryMode"] == "热复测" and h["retryDifference"] == "源码、文件列表或仿真工具", "hot diff")
    command = ("make all MODE=normal " + ("" if name in PARENTS else "WAVE=0 COV=0 ")
               + f"TC=tc_sanity SEED={seed} TXN_NUM=50 LOG_DIR=log/{directory} WAVE_DIR=wave/{directory}")
    require(h["command"] == command and h["tail"].startswith("$ " + command + "\n")
            and f"./uvsim -logfile log/{log} " in h["tail"]
            and f"+SVUT_EVENT_TASK={task} +TXN_NUM=50 -fixed_seed {seed}\n" in h["tail"], "launch")
    dut = read(folder / "dut.sv")
    require(dut == source(name, base), "DUT source bytes")
    identity(h, project, step, name, dut)
    outcome(h, name, seed)
    has_wave = name not in STOPPED and scenario != "B-none"
    candidates = list(folder.glob("wave.vcd*"))
    require(len(candidates) == int(has_wave) and not h["waveFingerprints"], "unexpected/missing VCD")
    full = h.get("fullVcdFingerprints", {})
    jumps = h.get("waveJumpSources", {})
    if not has_wave:
        require(not jumps and not full, "spurious wave linkage")
    data = read(folder / "raw.log")
    raw = data.decode()
    require(h["logFingerprints"] == {log: sha(data)}, "raw log identity")
    if name == "cancel":
        require(raw in h["tail"] and "[TB_TOP] SIMULATION" not in h["tail"] and "[SVUT_EVENTS_END" not in h["tail"], "cancel terminal")
    else:
        require(h["tail"].endswith(raw), "log differs from recorded process output")
    if name == "watchdog":
        lines = iter(raw.splitlines())
        require(next(lines) == "[TB_TOP] SIMULATION FAIL (WATCHDOG TIMEOUT)", "watchdog")
        finish(lines, 1000000)
        return 0, 0
    count = verify_log(raw, run, task, step, name in FAILED, wave if has_wave else "", name == "cancel")
    if has_wave:
        large = scenario == "B-large"
        path, = candidates
        require(path.name in ("wave.vcd", "wave.vcd.gz"), "unknown VCD encoding")
        vcd = read(path, 2*SMALL)
        digest = sha(vcd)
        require((len(vcd) > SMALL) == large and full == ({} if large else {wave: digest}),
                "embedded VCD threshold or hash")
        # For small VCDs the jump proof stores zeroes for the size fields.
        require(jumps == {log: dict(schema="svut.wave-jump.v1", directory=directory,
                                    event_sha256=sha(data), run=run, task=task,
                                    wave=dict(kind="file", path="sim/wave/" + wave, sha256=digest,
                                              bytes=str(len(vcd) if large else 0), entries=int(large)))},
                "jump proof")
        verify_vcd(vcd, step, name in FAILED, large)
    return count, int(has_wave)


def check(root):
    folders = {p.parent.relative_to(root).as_posix() for p in root.rglob("history.json")}
    require(folders == set(RUNS), "expected exactly 21 F4 histories including both B replay pairs")
    histories = {name: parse(read(root / name / "history.json")) for name in RUNS}
    require(len({h["runId"] for h in histories.values()}) == len(RUNS), "duplicate run")
    base = read(root / "A/dut.sv")
    require(sha(base) == ORIGINAL, "changed faulty source")
    projects = {name: read(root / name / "project.json") for name in PARENTS}
    require(projects["B-large"] == projects["B-none"]
            and histories["A"]["projectKey"] != histories["B-none"]["projectKey"], "project split")
    counts = waves = 0
    sources = {}
    for name, h in histories.items():
        try:
            scenario = REPLAYS.get(name, name if name in PARENTS else "A")
            count, wave = check_run(root, name, h, scenario, projects[scenario], base)
            counts += count
            waves += wave
            parent = histories[scenario]
            if name not in PARENTS:
                require(h["parentRun"] == parent["runId"], "wrong parent")
            before = parent["trustIdentity"]["origin"]
            after = h["trustIdentity"]["origin"]
            require(parent["projectKey"] == h["projectKey"] and parent["revision"] == h["revision"]
                    and parent["sourceRevision"] == h["sourceRevision"], "cross-project revision")
            fingerprint = h["sourceFingerprint"]
            require(re.fullmatch("[a-f0-9]{64}", fingerprint), "source fingerprint")
            rtl = after["categories"]["rtl"]
            if name in FAILED:
                require(fingerprint == parent["sourceFingerprint"] and before == after, "changed original")
            else:
                require({key for key in before["categories"]
                         if before["categories"][key] != after["categories"][key]} == {"rtl"},
                        "wrong source differences")
            # The two B seeds share a project. Their faulty versions must
            # agree with each other, as must their two independently fixed
            # versions. Different projects/saves must not reuse either ID.
            key = h["projectKey"], sha(source(name, base))
            if key in sources:
                require(sources[key] == (fingerprint, after), "same source has different identity")
            else:
                require(all(fingerprint != fp and rtl != origin["categories"]["rtl"]
                            for fp, origin in sources.values()), "reused changed source")
                sources[key] = fingerprint, after
        except (ValueError, KeyError, TypeError, StopIteration, IndexError) as error:
            raise ValueError(f"{name}: {error}") from error
    require((counts, waves) == (3803, 16), "incomplete F4 set")
    print(f"ON05 F4: {len(histories)} unique runs, {counts} E03 events (3800 complete-run + 3 before cancel), "
          f"{waves} Icarus VCDs (1200 sampled ticks, three oversized), three B-none runs with events only, "
          "watchdog FAIL/TIMEOUT, cancel STOPPED/INVALID/CANCELLED. LIMITED only.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    try:
        check(parser.parse_args().directory)
    except (ValueError, TypeError, OSError, KeyError, EOFError, IndexError) as exc:
        sys.exit(f"ON05 F4 validation failed: {exc}")
