"""Run the independent demo_alu four-state oracle. Print one JSON report."""
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

EXAMPLES = Path(__file__).resolve().parents[2] / "examples"
RTL = EXAMPLES / "demo_alu.sv"
TB = EXAMPLES / "fault_lab" / "fault_tb.sv"
WIDTHS = (1, 16, 33)

VALID = "valid_o <= valid_q;"
DATA = "{carry_o, result_o} <= value_q;"
TAIL = (("logic valid_q;", "logic valid_q, tail_valid;"),
        ("valid_q <= 0;", "valid_q <= 0; tail_valid <= 0;"))
PATCHES = {
    "clean": (),
    "carry_loss": ((DATA, "{carry_o, result_o} <= {1'b0, value_q[W-1:0]};"),),
    "flip_result": ((DATA, "{carry_o, result_o} <= value_q ^ 1'b1;"),),
    "drop_valid": ((VALID, "valid_o <= 0;"),),
    "extra_valid": TAIL + ((VALID, "tail_valid <= valid_q; valid_o <= valid_q | tail_valid;"),),
    "late": TAIL + (
        ("logic [W:0] value_q;", "logic [W:0] value_q, tail_value;"),
        ("value_q <= '0;", "value_q <= '0; tail_value <= '0;"),
        (VALID, "tail_valid <= valid_q; valid_o <= tail_valid;"),
        (DATA, "tail_value <= value_q; {carry_o, result_o} <= tail_value;")),
    "x_valid": ((VALID, "valid_o <= valid_q ? 1'bx : 1'b0;"),),
    "x_carry": ((DATA, "{carry_o, result_o} <= {1'bx, value_q[W-1:0]};"),),
    "x_result": ((DATA, "carry_o <= value_q[W]; result_o <= 'x;"),),
    "z_result": ((DATA, "carry_o <= value_q[W]; result_o <= 'z;"),),
    "idle_x": ((DATA, "carry_o <= value_q[W]; result_o <= valid_q ? value_q[W-1:0] : 'x;"),),
    "sync_only": (("posedge clk or negedge rst_n", "posedge clk"),),
}


def mutate(source, mutation):
    for anchor, replacement in PATCHES[mutation]:
        if source.count(anchor) != 1:
            raise ValueError(f"{mutation}: expected one RTL anchor {anchor!r}")
        source = source.replace(anchor, replacement)
    return source


# Independent transaction budgets. Each tuple is (cycles, sent, flushed).
BUDGET = {"carry": (4, 1, 0), "xor": (4, 1, 0), "zero": (4, 1, 0),
          "burst": (9, 5, 0), "reset": (7, 3, 1), "empty": (4, 0, 0)}
COUNTERS = ("cycles", "sent", "flushed", "due", "seen", "fields")


@dataclass(frozen=True)
class Case:
    name: str
    scenario: str
    mutation: str = "clean"
    events: tuple = ()
    option: str = ""
    seen: int = None
    fields: int = None

    def expected(self):
        cycles, sent, flushed = BUDGET[self.scenario]
        due = sent - flushed
        return dict(cycles=cycles, sent=sent, flushed=flushed, due=due,
                    seen=due if self.seen is None else self.seen,
                    fields=2 * due if self.fields is None else self.fields,
                    events=list(self.events), rc=int(bool(self.events)))


CASES = (
    Case("baseline", "burst"),
    Case("overflow", "carry"),
    Case("zero_operands", "zero"),
    Case("xor", "xor"),
    Case("reset", "reset"),
    Case("xor_control", "xor", "carry_loss"),
    Case("idle_control", "burst", "idle_x"),
    Case("carry_loss", "carry", "carry_loss", ("2:CARRY",)),
    Case("burst_loss", "burst", "carry_loss", ("2:CARRY", "5:CARRY")),
    Case("zero_corrupt", "zero", "flip_result", ("2:RESULT",)),
    Case("drop_valid", "carry", "drop_valid", ("2:MISSING_VALID",), seen=0, fields=0),
    Case("extra_valid", "carry", "extra_valid", ("3:EXTRA_VALID",), seen=2),
    Case("late", "carry", "late", ("2:MISSING_VALID", "3:EXTRA_VALID"), fields=0),
    Case("x_valid", "carry", "x_valid", ("2:UNKNOWN_VALID",), seen=0, fields=0),
    Case("x_carry", "carry", "x_carry", ("2:UNKNOWN_CARRY",)),
    Case("x_result", "carry", "x_result", ("2:UNKNOWN_RESULT",)),
    Case("z_result", "carry", "z_result", ("2:UNKNOWN_RESULT",)),
    Case("sync_only", "reset", "sync_only", ("2:ASYNC_RESET",)),
    Case("no_checks", "carry", "clean", ("4:UNCHECKED",), "+NO_CHECKS", fields=0),
    Case("masked_loss", "carry", "carry_loss", ("4:UNCHECKED",), "+NO_CARRY", fields=1),
    Case("no_input", "empty", "clean", ("4:NO_INPUT",)),
)


def parse_run(output, rc, scenario, width):
    """Only the oracle's own complete rejection can qualify as a detection."""
    events, samples = [], []
    summary = None
    rejected = False
    for line in output.splitlines():
        if not line.strip():
            continue
        parts = line.split()
        if parts[0] == "FAULT_EVENT" and summary is None:
            _, cycle, reason, expected, actual = parts
            if not (re.fullmatch(r"[01]+", expected) and re.fullmatch(r"[01xz]+", actual)
                    and len(expected) == len(actual) == width + 2):
                raise ValueError("invalid four-state snapshot")
            events.append(f"{int(cycle)}:{reason}")
            samples.append(dict(expected=expected, actual=actual))
        elif parts[0] == "FAULT_SUMMARY" and summary is None:
            _, case_id, w, *counts, errors = parts
            if (case_id != scenario or int(w) != width or len(counts) != len(COUNTERS)
                    or int(errors) != len(events)):
                raise ValueError("inconsistent summary")
            summary = dict(zip(COUNTERS, map(int, counts)))
        elif (line.startswith("FATAL: fault_tb.sv:") and line.endswith(": FAULT_ORACLE_REJECT")
              and summary is not None and not rejected):
            rejected = True
        elif rejected and line.strip().startswith("Time:"):
            continue
        elif line.startswith("fault_tb.sv:") and "$finish called" in line and summary is not None:
            continue
        else:
            raise ValueError(f"unexpected simulator output: {line}")
    if summary is None or rejected != bool(events) or rc != int(rejected):
        raise ValueError("incomplete simulation or unexpected exit")
    return dict(summary, events=events, rc=rc), samples


def simulate(folder, source, case, width):
    (folder / RTL.name).write_bytes(mutate(source, case.mutation).encode("utf8"))
    shutil.copyfile(TB, folder / TB.name)
    command = ["iverilog", "-g2012", "-s", "fault_tb", f"-Pfault_tb.W={width}",
               "-o", "test.vvp", RTL.name, TB.name]
    compile_run = subprocess.run(command, cwd=folder, capture_output=True, text=True, timeout=15)
    if compile_run.returncode:
        raise ValueError(f"iverilog rc={compile_run.returncode}: {compile_run.stdout}{compile_run.stderr}")
    args = ["vvp", "test.vvp", f"+CASE={case.scenario}"]
    if case.option:
        args.append(case.option)
    run = subprocess.run(args, cwd=folder, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, timeout=15)
    try:
        return parse_run(run.stdout, run.returncode, case.scenario, width)
    except ValueError as exc:
        raise ValueError(f"{exc}; vvp rc={run.returncode}: {run.stdout}") from exc


def check(source, case, width):
    row = dict(name=case.name, width=width, scenario=case.scenario, mutation=case.mutation,
               option=case.option, expected=case.expected())
    try:
        with tempfile.TemporaryDirectory(prefix="fault-lab-") as tmp:
            observed, samples = simulate(Path(tmp), source, case, width)
        row.update(observed=observed, samples=samples)
        if observed == row["expected"]:
            row["status"] = "DETECTED" if case.events else "PASS"
        elif case.events and not observed["events"]:
            row["status"] = "MISSED"
        else:
            row["status"] = "FAIL"
    except (OSError, ValueError, subprocess.TimeoutExpired) as exc:
        row.update(status="ERROR", error=str(exc))
    return row


def main():
    report = dict(schema="fault_lab.v1", scope="standalone_demo_alu_oracle", cases=[])
    try:
        original = RTL.read_bytes()
        report["rtl_sha256"] = hashlib.sha256(original).hexdigest()
        source = original.decode("utf8")
        for width in WIDTHS:
            for case in CASES:
                report["cases"].append(check(source, case, width))
        if RTL.read_bytes() != original:
            raise ValueError("demo_alu.sv changed during run")
    except (OSError, ValueError) as exc:
        report["error"] = str(exc)
    statuses = [row["status"] for row in report["cases"]]
    report["counts"] = {key: statuses.count(key) for key in ("PASS", "DETECTED", "MISSED", "FAIL", "ERROR")}
    if "error" in report or "ERROR" in statuses or not statuses:
        rc = 2
    else:
        rc = int("FAIL" in statuses or "MISSED" in statuses)
    report.update(ok=rc == 0, exit_code=rc)
    print(json.dumps(report, indent=2))
    return rc


if __name__ == "__main__":
    sys.exit(main())
