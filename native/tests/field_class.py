"""Run the standalone class bench and check the exact two-state-safe wire logs."""
from pathlib import Path
import subprocess
import sys


def field(name, checked=1, missed=0, diff=0):
    return (f"[SVUT_FIELD_V1] CH=ADD FIELD={name} REQUIRED={checked + missed} "
            f"CHECKED={checked} MISSED={missed} UNKNOWN=0 DIFF={diff}")


def issue(kind, txn=17, cycle=42, name="-", exp="-", act="-"):
    return (f"[SVUT_ISSUE_V1] KIND={kind} CH=ADD TXN={txn} CYCLE={cycle} "
            f"FIELD={name} EXP={exp} ACT={act}")


def main(exe):
    carry, result = field("carry_o"), field("result_o")
    cases = {
        "legacy": [], "invalid": [], "bypass": [], "bypass_conflict": [],
        "channel": [carry], "reset": [carry],
        "array": [field("lanes"), field("pad")],
        "partial": [issue("MISSING", 19, "-"), field("carry_o", 2, 1)],
        "missing": [issue("MISSING", 17, "-"), field("carry_o", 0, 1)],
        "extra": [issue("EXTRA", "-"), field("carry_o", 0)],
        "complete": [carry, result],
        "skip": [issue("SKIP", 17, 42, "carry_o", 1, 1), field("carry_o", 0, 1), result],
        "mixed": [issue("SKIP", 17, 42, "carry_o", 1, 0), field("carry_o", 9, 1), field("result_o", 10)],
        "zero": [issue("SKIP")],
        "diff": [issue("DIFF", 17, 42, "carry_o", 1, 0), field("carry_o", 2, diff=2)],
    }
    for case, expected in cases.items():
        flags = ["+BYPASS_SCB"] if case.startswith("bypass") else []
        text = subprocess.check_output([exe, "+CASE=" + case, *flags], text=True, timeout=15)
        assert f"FIELD_TEST_OK {case}" in text and "[SCOREBOARD SUMMARY]" in text, text
        count = sum(line.startswith("[SVUT_FIELD_V1]") for line in expected)
        if count:
            expected.append(f"[SVUT_FIELDS_END_V1] COUNT={count}")
        lines = [line for line in text.splitlines() if "[SVUT_" in line]
        assert lines == expected, (case, lines, expected)
        if case == "diff":
            assert text.count("[SCB MISMATCH]") == 2 and "Trigger Input Snapshot" in text
            assert "[DIFF] carry_o" in text and "[DIFF] result_o" in text
        if case == "partial":
            assert "MATCH: 2" in text and "MISSING: 1" in text
        if case == "skip":
            assert "[SKIP] carry_o" in text and "[ OK ] result_o" in text
        print(case, "class PASS")
        for line in lines:
            print(line)


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
