"""Validate the immutable requirements and dependency schedule, not acceptance results."""
import csv
import hashlib
from pathlib import Path
import re
ROOT=Path(__file__).resolve().parent
FROZEN_APPROVED = frozenset("""
B01 T01 T02 T03 S01 S02 S03 S04 F01 F02 F03 F04 F05 O01 O02 O03 O04
A01 A02 A03 A04 I01 R01 R02 D01 D02 D06 D07 R03 S06 S09 P03 P04 P05 S10
I05 I02 I03 I04 I06 P01 S08 F06
""".split())

def check(condition, error):
    if not condition:
        raise ValueError(error)


HEADER = ["编号", "包", "优先级", "单项能力", "依赖", "输入与实施规格", "验收用例与判据"]


def read_spec(path):
    with path.open(encoding="utf8", newline="") as data:
        records = list(csv.reader(data, delimiter="|"))
    check(records and records[0] == HEADER, f"{path}: invalid seven-column header")
    rows = {}
    for lineno, row in enumerate(records[1:], 2):
        check(len(row) == 7 and all(value.strip() and value == value.strip() for value in row),
              f"{path}:{lineno}: malformed row")
        item, _, priority, _, requires, _, _ = row
        check(re.fullmatch(r"[A-Z]\d{2}", item), f"{path}:{lineno}: invalid ID")
        check(item not in rows, f"{path}:{lineno}: duplicate ID {item}")
        check(priority in {"P0", "P1", "P2"}, f"{item}: priority")
        deps = requires.split()
        check(deps == ["—"] or ("—" not in deps and len(deps) == len(set(deps))),
              f"{item}: malformed or repeated dependency")
        rows[item] = row
    return rows


def validate_requirements():
    rows = read_spec(ROOT / "spec.psv")
    frozen_path = ROOT / "frozen-v1-spec.psv"
    digest = hashlib.sha256(frozen_path.read_text(encoding="utf8").encode("utf8")).hexdigest()
    check(digest == "982ce75c92fb5fe76d1981b9f1395a9cb7c427fb820cf6859b204d0f28aa9633",
          "frozen v1 baseline differs from 1c9f668")
    old = read_spec(frozen_path)
    check(len(rows) == 92 and len(old) == 76 and set(old) <= set(rows),
          "v2 must preserve all 76 original IDs and declare 92 in total")
    check(len(FROZEN_APPROVED) == 43 and FROZEN_APPROVED <= old.keys(), "invalid frozen ID set")
    for item in FROZEN_APPROVED:
        check(rows[item] == old[item], f"{item}: accepted v1 specification changed")
    deps = {item: set(row[4].split()) - {"—"} for item, row in rows.items()}
    for item, requires in deps.items():
        check(requires <= rows.keys(), f"{item}: unknown dependency {requires - rows.keys()}")
    visiting, visited = set(), set()
    def visit(item):
        check(item not in visiting, f"dependency cycle at {item}")
        if item in visited:
            return
        visiting.add(item)
        for other in deps[item]:
            visit(other)
        visiting.remove(item)
        visited.add(item)
    for item in rows:
        visit(item)
    plan = (ROOT / "DELIVERY_PLAN.md").read_text(encoding="utf8")
    section = plan.split("## 四、49 项未完成需求分解与交付包规划表", 1)
    check(len(section) == 2, "missing v2 delivery matrix")
    section = section[1].split("## 五、", 1)[0]
    windows = {}
    for line in section.splitlines():
        m = re.match(r"^\| `(W[1-5]\.\d(?:/W[1-5]\.\d)?)` \| `([A-Z]\d{2})` \|", line)
        if m:
            batch, item = m.groups()
            check(item not in windows, f"{item}: repeated delivery batch")
            windows[item] = batch
    check(set(windows) == rows.keys() - FROZEN_APPROVED, "delivery matrix must cover exactly 49 outstanding IDs")
    def rank(batch):
        return tuple(map(int, batch.lstrip("W").split(".")))
    for item, batch in windows.items():
        for dependency in deps[item]:
            if dependency in windows:
                check(rank(windows[dependency].split("/")[0]) <= rank(batch.split("/")[0]),
                      f"{item}: later prerequisite {dependency}")
    return rows, windows, deps
