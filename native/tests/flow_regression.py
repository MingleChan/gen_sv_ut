"""Real Icarus tests for the independent ready/valid examples. No product build."""
import argparse
from collections import deque
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
EX = HERE.parents[1] / "examples/ready_valid"
PROTOCOL = [EX / "rv_driver.sv", EX / "rv_checker.sv"]
FIFO = EX / "rv_fifo.sv"
BENCH = HERE / "flow_protocol_tb.sv"


def compile_tb(folder, top, files, **params):
    options = [f"-P{top}.{k}={v}" for k, v in params.items()]
    subprocess.run(["iverilog", "-g2012", "-s", top, "-o", "run.vvp", *options, *files],
                   check=True, cwd=folder, timeout=20)


def simulate(folder, *args, reject=None):
    run = subprocess.run(["vvp", "run.vvp", *args], cwd=folder, text=True, timeout=10,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    lines = run.stdout.splitlines()
    assert run.returncode == int(bool(reject)), run
    if reject:
        fatal = [line for line in lines if line.startswith("FATAL:")]
        assert len(fatal) == 1 and fatal[0].endswith(": " + reject), run
    assert not any(line.startswith(("ERROR:", "WARNING:")) for line in lines), run
    return lines


def events(lines, name):
    result = []
    for line in lines:
        if line.startswith("[" + name + "] "):
            row = {}
            for pair in line.split(" ")[1:]:
                key, value = pair.split("=")
                assert key not in row, line
                row[key] = int(value) if value.isdecimal() and key != "LEVELS" else value
            result.append(row)
    return result


def validate(lines, counts, completions, issue=None):
    """Check independent totals, ordered (epoch, seq, accept, available, complete) and first cause."""
    accepted, checked, cancelled, pending = counts
    assert events(lines, "FLOW_SUMMARY") == [dict(ACCEPTED=accepted, CHECKED=checked,
        CANCELLED=cancelled, PENDING=pending, FAILED=int(bool(issue)))], lines
    actual = events(lines, "FLOW_ISSUE")
    if issue:
        kind, cycle, epoch, seq = issue
        assert actual == [dict(KIND=kind, CYCLE=cycle, EPOCH=epoch, SEQ=seq)], actual
    else:
        assert not actual, actual
    assert accepted == checked + cancelled + pending
    inputs = events(lines, "FLOW_ACCEPT")
    assert len(inputs) == accepted
    for name in ("FLOW_ACCEPT", "FLOW_AVAILABLE", "FLOW_COMPLETE"):
        records = events(lines, name)
        assert len({(row["EPOCH"], row["SEQ"]) for row in records}) == len(records), records
    assert len(completions) == checked
    assert events(lines, "FLOW_COMPLETE") == [
        dict(EPOCH=e, SEQ=s, ACCEPT=a, AVAILABLE=v, COMPLETE=c) for e, s, a, v, c in completions]
    for e, s, a, v, c in completions:
        assert a <= v <= c
        assert dict(EPOCH=e, SEQ=s, CYCLE=a) in events(lines, "FLOW_ACCEPT")
        assert dict(EPOCH=e, SEQ=s, CYCLE=v) in events(lines, "FLOW_AVAILABLE")
    cancels = events(lines, "FLOW_CANCEL")
    assert sum(row["REMOVED"] for row in cancels) == cancelled
    assert all(row["BEFORE"] - row["AFTER"] == row["REMOVED"] for row in cancels)


def protocol(folder):
    compile_tb(folder, "flow_protocol_tb", PROTOCOL + [BENCH])

    def case(req, name, times, issue=None, counts=(1, 1, 0, 0), cancels=()):
        lines = simulate(folder, "+CASE=" + name, reject="FLOW_REJECT" if issue else None)
        validate(lines, counts, times, issue)
        records = events(lines, "FLOW_CANCEL")
        assert records[0] == dict(REASON="RESET", CYCLE=0, EPOCH=0, SEQ="-", BEFORE=0, REMOVED=0, AFTER=0)
        assert records[1:] == [dict(REASON=r, CYCLE=t, EPOCH=e, SEQ=s, BEFORE=b, REMOVED=n, AFTER=b-n)
                               for r, t, e, s, b, n in cancels], records
        print(req, name, "OK", issue or "clean", counts, times)

    for name, n in (("stall0", 0), ("stall1", 1), ("stall8", 8), ("ready_x", 2), ("ready_z", 2)):
        case("P03", name, [(1, 0, n, n+1, n+1)])
    case("P03", "change", [(1, 0, 1, 2, 2)], ("REQ_UNSTABLE", 1, 1, 0))
    case("P03", "mid_change", [(1, 0, 3, 4, 4)], ("REQ_UNSTABLE", 1, 1, 0))
    case("P03", "withdraw", [(1, 0, 2, 3, 3)], ("REQ_UNSTABLE", 1, 1, 0))
    case("P03", "abort", [(2, 0, 1, 2, 2)], cancels=[("RESET", 1, 1, "-", 0, 0)])

    case("P04", "comb", [(1, 0, 0, 0, 0)])
    case("P04", "bounded", [(1, 0, 0, 4, 4)])
    case("P04", "held", [(1, 0, 0, 1, 9)])
    case("P04", "rsp_change", [(1, 0, 0, 1, 2)], ("RSP_UNSTABLE", 2, 1, 0))
    case("P04", "drop", [], ("GAP", 2, 1, 0), (2, 0, 0, 2))
    case("P04", "replay", [(1, 0, 0, 1, 1)], ("REPLAY", 2, 1, 0))
    case("P04", "late", [(1, 0, 0, 5, 5)], ("LATE", 5, 1, 0))
    case("P04", "timeout", [], ("TIMEOUT", 5, 1, 0), (1, 0, 0, 1))
    case("P04", "missing", [], ("MISSING", 1, 1, 0), (1, 0, 0, 1))
    case("P04", "extra", [], ("EXTRA", 0, 1, 0), (0, 0, 0, 0))
    case("P04", "data", [(1, 0, 0, 1, 1)], ("DATA", 1, 1, 0))
    case("P04", "unknown", [(1, 0, 0, 1, 1)], ("UNKNOWN_DATA", 1, 1, 0))
    case("P04", "tag_x", [], ("UNKNOWN_TAG", 1, 1, "x"), (1, 0, 0, 1))

    reset = [("RESET", 2, 1, "-", 2, 2)]
    flush = [("FLUSH", 2, 1, "-", 2, 2)]
    case("P05", "reset", [(2, 0, 2, 3, 3)], counts=(3, 1, 2, 0), cancels=reset)
    case("P05", "stale", [(2, 0, 2, 4, 4)], ("STALE", 3, 2, 0), (3, 1, 2, 0), reset)
    case("P05", "flush", [(1, 2, 2, 3, 3)], counts=(3, 1, 2, 0), cancels=flush)
    case("P05", "kill", [(1, 0, 0, 4, 4), (1, 2, 2, 5, 5)], counts=(3, 2, 1, 0),
         cancels=[("KILL", 3, 1, 1, 3, 1)])
    case("P05", "kill_miss", [(1, 0, 0, 3, 3)], cancels=[("KILL", 1, 0, 0, 1, 0),
                                                         ("KILL", 2, 1, 77, 1, 0)])
    case("P05", "kill_held", [(1, 1, 3, 4, 4)], counts=(2, 1, 1, 0),
         cancels=[("KILL", 2, 1, 0, 1, 1)])
    case("P05", "kill_x", [(1, 0, 0, 2, 2)], ("UNKNOWN_KILL", 1, 1, "x"),
         cancels=[("KILL", 1, 1, "x", 1, 0)])
    case("P05", "reset_only", [], ("UNCHECKED", 2, 2, 0), (2, 0, 2, 0), reset)
    case("P05", "sticky", [(1, 0, 0, 1, 1), (2, 0, 2, 3, 3)], ("DATA", 1, 1, 0),
         (2, 2, 0, 0), [("RESET", 2, 1, "-", 0, 0)])
    case("P05", "only_cancel", [], ("UNCHECKED", 3, 1, 2), (2, 0, 2, 0), flush)
    case("P05", "cancel_replay", [(1, 1, 2, 4, 4)], ("REPLAY", 3, 1, 0), (2, 1, 1, 0),
         [("KILL", 1, 1, 0, 1, 1)])


def echo_trace(depth, bypass, seed):
    # Independent FIFO and ready stream, including the two reset falling edges.
    q, completed = deque(), []
    sent = 0
    for tick in range(-1, 3000):
        feedback = (seed ^ (seed >> 1) ^ (seed >> 21) ^ (seed >> 31)) & 1
        seed = ((seed << 1) & 0xffffffff) | feedback
        if tick < 0:
            continue
        pop = bool(q and feedback)
        push = sent < 64 and (len(q) < depth or (bypass and pop))
        if q and q[0][3] is None:
            q[0][3] = tick
        if pop:
            completed.append((*q.popleft(), tick))
        if push:
            q.append([1, sent, tick, None])
            sent += 1
        if len(completed) == 64:
            return completed
    raise AssertionError("echo trace exceeded bound")


def echo(folder, depth, bypass):
    compile_tb(folder, "rv_demo", PROTOCOL + [FIFO, EX / "rv_demo.sv"],
               DEPTH=depth, FULL_BYPASS=bypass)
    for seed in (1, 42, 102):
        lines = simulate(folder, f"+SEED={seed}")
        expected = echo_trace(depth, bypass, seed)
        validate(lines, (64, 64, 0, 0), expected)
        assert len(events(lines, "FLOW_AVAILABLE")) == 64
        assert any(v < c for _, _, _, v, c in expected)
        print("P04 echo OK", depth, bypass, seed, "last", expected[-1][4],
              "max_hold", max(c-v for _, _, _, v, c in expected))


def boundary(folder, depth, bypass, custom=False):
    low, high = (1, depth-1) if depth > 1 else (0, 1)
    if custom:
        low, high = 3, 12
    params = dict(DEPTH=depth, FULL_BYPASS=bypass)
    if custom:
        params.update(LOW_WATER=low, HIGH_WATER=high)
    compile_tb(folder, "fifo_demo", [FIFO, EX / "fifo_boundary.sv"], **params)
    lines = simulate(folder)
    count = writes = reads = both = blocked = empty_reads = 0
    levels = set()
    for tick, step in enumerate(events(lines, "FIFO_STEP")):
        wr, rd = step["WRITE"], step["READ"]
        pop = int(rd and count > 0)
        push = int(wr and (count < depth or (bypass and pop)))
        writes += push
        reads += pop
        count += push - pop
        levels.add(count)
        both += push * pop
        blocked += wr - push
        empty_reads += rd - pop
        assert step == dict(CYCLE=tick, WRITE=wr, READ=rd, PUSH=push, POP=pop, LEVEL=count,
                            LOW=int(count <= low), HIGH=int(count >= high)), step
    assert levels == set(range(depth+1)) and count == 0
    assert writes == reads == 3*depth + 1 + int(depth > 1)
    assert both == int(depth > 1) + bypass*(2*depth+1)
    assert blocked == 1 + (1-bypass)*(2*depth+1) and empty_reads == 3
    summary = dict(DEPTH=depth, BYPASS=bypass, WRITES=writes, READS=reads, BOTH=both,
                   BLOCKED=blocked, EMPTY_READS=empty_reads, LEVELS=f"{(2 << depth)-1:x}")
    assert events(lines, "FIFO_SUMMARY") == [summary]
    print("S10 FIFO OK", low, high, summary)
    if custom:
        return

    # Each RTL mutation is isolated. A missing write at first pointer wrap
    # exposes stale known data, not just uninitialised memory.
    data_cycle = {(1, 0): 4, (1, 1): 3, (3, 0): 8, (3, 1): 7, (16, 0): 47, (16, 1): 33}
    mutations = [
        ("FULL", 0 if depth == 1 else depth, "full = occupancy == DEPTH;",
         "full = occupancy == DEPTH-1;"),
        ("DATA", data_cycle[depth, bypass], "mem[wr_ptr] <= in_data;",
         "if (in_data != DEPTH+1) mem[wr_ptr] <= in_data;"),
        ("HIGH", 1 if depth == 1 else depth, "high = occupancy >= HIGH_WATER;",
         "high = occupancy > HIGH_WATER;"),
        ("READY", 3 if depth == 1 else depth+3, "FULL_BYPASS && out_ready", "!FULL_BYPASS && out_ready"),
    ]
    source = FIFO.read_text(encoding="utf8")
    for kind, cycle, anchor, replacement in mutations:
        assert source.count(anchor) == 1
        path = folder / "mutant.sv"
        path.write_text(source.replace(anchor, replacement), encoding="utf8")
        compile_tb(folder, "fifo_demo", [path, EX / "fifo_boundary.sv"], **params)
        lines = simulate(folder, reject="FIFO_REJECT")
        issue, = events(lines, "FIFO_ISSUE")
        assert (issue["KIND"], issue["CYCLE"]) == (kind, cycle), issue
        assert not events(lines, "FIFO_SUMMARY")
        print("S10 caught", depth, bypass, kind, cycle)


def lint():
    import pyslang as sv
    driver = sv.driver.Driver()
    driver.addStandardArgs()
    sources = " ".join(f'"{p}"' for p in [*sorted(EX.glob("*.sv")), BENCH])
    args = "slang --top rv_demo --top fifo_demo --top flow_protocol_tb " + sources
    assert driver.parseCommandLine(args) and driver.processOptions() and driver.parseAllSources()
    assert driver.runFullCompilation()


def main():
    if not __debug__:
        raise RuntimeError("Run without -O to enable regression assertions")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lint", action="store_true", help="also compile all tops with pyslang")
    args = parser.parse_args()
    if args.lint:
        lint()
    original = FIFO.read_bytes()
    with tempfile.TemporaryDirectory(prefix="flow-") as tmp:
        folder = Path(tmp)
        protocol(folder)
        for depth in (1, 3, 16):
            for bypass in (0, 1):
                echo(folder, depth, bypass)
                boundary(folder, depth, bypass)
        boundary(folder, 16, 1, custom=True)
    assert FIFO.read_bytes() == original
    print("P03 P04 P05 S10 independent SV regression PASS")


if __name__ == "__main__":
    main()
