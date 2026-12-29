"""Verify v2 status checker refuses corrupted specs or schedules, without modifying checkout."""
import importlib.util
from pathlib import Path
import shutil
import tempfile


def test():
    root = Path(__file__).resolve().parent
    spec = importlib.util.spec_from_file_location("delivery_status", root / "status.py")
    checker = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(checker)
    checker.validate_requirements()
    cases = [
        ("modified frozen v1 baseline", "frozen-v1-spec.psv",
         lambda s: s.replace("原生构建修复", "伪造的基线", 1), "frozen v1 baseline"),
        ("bad header", "spec.psv",
         lambda s: s.replace("编号|包|", "ID|包|", 1), "header"),
        ("duplicate ID", "spec.psv", lambda s: s + next(l + "\n" for l in s.splitlines() if l.startswith("B02|")), "duplicate ID"),
        ("changed accepted spec", "spec.psv",
         lambda s: s.replace("原生构建修复", "未批准的修改", 1), "accepted v1 specification"),
        ("unknown dependency", "spec.psv", lambda s: s.replace("|B01|冻结旧 Python", "|Z99|冻结旧 Python",1), "unknown dependency"),
        ("duplicate dependency", "spec.psv", lambda s: s.replace("|B01|冻结旧 Python", "|B01 B01|冻结旧 Python",1), "repeated dependency"),
        ("cycle", "spec.psv", lambda s: s.replace("|B01|冻结旧 Python", "|E06|冻结旧 Python",1), "cycle"),
        ("later dependency", "spec.psv", lambda s: s.replace("|B01|冻结旧 Python", "|U02|冻结旧 Python",1), "later prerequisite"),
        ("missing batch", "DELIVERY_PLAN.md", lambda s: s.replace("| `W1.1` | `B02` | P0", "| `W1.1` | `Z99` | P0", 1), "delivery matrix"),
    ]
    for name, filename, mutate, expected in cases:
        with tempfile.TemporaryDirectory() as temp:
            checker.ROOT = Path(temp)
            for fn in ("spec.psv", "frozen-v1-spec.psv", "DELIVERY_PLAN.md"):
                shutil.copy(root / fn, checker.ROOT / fn)
            path = checker.ROOT / filename
            original = path.read_text(encoding="utf8")
            changed = mutate(original)
            assert changed != original, name
            path.write_text(changed, encoding="utf8")
            try:
                checker.validate_requirements()
            except ValueError as exc:
                assert expected in str(exc), (name, str(exc), expected)
                print(f"PASS {name}: {exc}")
            else:
                raise AssertionError(f"FAIL accepted {name}")
    checker.ROOT = root
    print(f"PASS {len(cases)} invalid inputs rejected; original check intact")


if __name__ == "__main__":
    test()
