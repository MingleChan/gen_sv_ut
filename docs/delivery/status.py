"""Build and strictly validate the delivery review index from spec.psv."""
import argparse
import csv
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent
DEFAULT_MODE = "docs"  # Explicit branch mode: "docs" on planning branch, "dev" on implementation branch.
EXPECTED_HEADER = ["编号", "包", "优先级", "单项能力", "依赖", "输入与实施规格", "验收用例与判据"]
VALID_PRIORITIES = {"P0", "P1", "P2"}
ID_PATTERN = re.compile(r"^[A-Z]\d{2}$")

# Approval is never inferred from the existence of files or an agent response.
# Keys are delivery package directories (distinct from functional domain in spec.psv col 2).
APPROVED = {
    "BUILD": "B01",
    "FAULT": "T01 T02 T03",
    "STIM": "S01 S02 S03 S04",
    "FIELD": "F01 F02 F03 F04 F05",
    "OBS": "O01 O02 O03 O04",
    "CHECKS": "A01 A02 A03 A04 I01 R01 R02",
    "DEBUG": "D01 D02",
    "TRIAGE": "D06 D07",
    "REPLAY": "R03",
    "VECTOR": "S06 S09",
    "FLOW": "P03 P04 P05 S10",
    "WRITE": "I05",
    "BIND": "I02 I03",
    "IMPACT": "I04",
    "TRIAL": "I06",
    "TIMING": "P01",
    "EDITOR": "S08",
    "OBLIGATION": "F06",
}
IN_PROGRESS = set()
ONSITE = {"V01", "V02"}

# Authoritative execution wave assignment for all pending and onsite items (mirrors ROADMAP.md / DELIVERY_PLAN.md).
WAVES = {
    1: "B02 E01 E06 E03 P08 S13 D08",
    2: "D03 D09 D04 D10 D05 U04 U01 E02 E08 E04 V01 V02",
    3: "F07 F08 F10 P09 P10 F11 S05 S07 P02 U03 S14 U05",
    4: "E07 R04 E05 C01 C02 C03 C04 C05 U02",
    5: "P06 P07 S11 S12 F09 M01 M02 M03 M04",
}

FILES = (("design", "设计"), ("tests", "测试"), ("acceptance", "验收"))
DEV_COMMIT = "1c9f668e2d66e1b932381e432189f4014a4151a2"


def check(condition, error):
    if not condition:
        raise ValueError(error)


def load_spec(spec_path: Path):
    with spec_path.open(encoding="utf8") as data:
        all_rows = list(csv.reader(data, delimiter="|"))
    check(len(all_rows) >= 2, f"{spec_path}:1: missing header or data rows")
    check(all_rows[0] == EXPECTED_HEADER, f"{spec_path}:1: unexpected header {all_rows[0]!r}")
    rows = []
    seen_ids = set()
    for line_no, row in enumerate(all_rows[1:], start=2):
        check(len(row) == 7, f"{spec_path}:{line_no}: expected 7 columns, got {len(row)}")
        item, domain, priority, capability, requires, spec, criteria = row
        check(bool(ID_PATTERN.match(item)), f"{spec_path}:{line_no}: invalid ID {item!r}")
        check(item not in seen_ids, f"{spec_path}:{line_no}: duplicate ID {item}")
        seen_ids.add(item)
        check(domain.strip() == domain and bool(domain.strip()), f"{spec_path}:{line_no}: empty or padded domain for {item}")
        check(priority in VALID_PRIORITIES, f"{spec_path}:{line_no}: invalid priority {priority!r} for {item}")
        check(bool(capability.strip()), f"{spec_path}:{line_no}: empty capability for {item}")
        check(bool(requires.strip()), f"{spec_path}:{line_no}: empty dependency cell for {item} (use '—' for none)")
        check(bool(spec.strip()), f"{spec_path}:{line_no}: empty spec for {item}")
        check(bool(criteria.strip()), f"{spec_path}:{line_no}: empty acceptance criteria for {item}")
        if requires == "—":
            dep_list = []
        else:
            dep_list = requires.split()
            check(len(dep_list) == len(set(dep_list)), f"{spec_path}:{line_no}: duplicate dependency in {item}: {requires!r}")
            check("—" not in dep_list, f"{spec_path}:{line_no}: mixed '—' and IDs in {item}")
            check(item not in dep_list, f"{spec_path}:{line_no}: self-dependency in {item}")
        rows.append((line_no, item, domain, priority, capability, requires, dep_list, spec, criteria))
    return rows


def render(mode: str = DEFAULT_MODE):
    check(mode in {"docs", "dev"}, f"invalid mode {mode!r}; expected 'docs' or 'dev'")
    spec_path = ROOT / "spec.psv"
    rows = load_spec(spec_path)
    ids = {r[1] for r in rows}
    line_of = {r[1]: r[0] for r in rows}
    deps = {r[1]: r[6] for r in rows}

    # Validate approval registry and package evidence (in dev mode).
    owner = {}
    for package, members in APPROVED.items():
        for item in members.split():
            check(item not in owner, f"duplicate approved item {item}")
            owner[item] = package
        if mode == "dev":
            for name, _ in FILES:
                path = ROOT / package / (name + ".md")
                check(path.is_file(), f"missing delivery file {path}")
                text = path.read_text(encoding="utf8")
                for item in members.split():
                    check(re.search(r"^#{1,2}\s+" + item + r"(?!\w)", text, re.M), f"{path}: missing heading for {item}")

    check((set(owner) | IN_PROGRESS | ONSITE) <= ids, f"unknown ID in status sets: {(set(owner) | IN_PROGRESS | ONSITE) - ids}")
    check(not (set(owner) & (IN_PROGRESS | ONSITE) or IN_PROGRESS & ONSITE), "mixed states across APPROVED/IN_PROGRESS/ONSITE")

    # Validate dependency existence, DAG acyclicity, and approved-item freeze.
    visit_state = {}

    def visit(node):
        mark = visit_state.get(node, 0)
        if mark == 1:
            raise ValueError(f"{spec_path}:{line_of[node]}: dependency cycle involving {node}")
        if mark == 2:
            return
        visit_state[node] = 1
        for dep in deps[node]:
            check(dep in ids, f"{spec_path}:{line_of[node]}: {node} has unknown dependency {dep}")
            if node in owner:
                check(dep in owner, f"{spec_path}:{line_of[node]}: approved item {node} depends on non-approved {dep}")
            visit(dep)
        visit_state[node] = 2

    for item in ids:
        visit(item)

    # Validate Wave 1..5 completeness and zero cross-wave dependency inversions.
    wave_of = {}
    for wave_num, members in WAVES.items():
        for item in members.split():
            check(item in ids, f"WAVES[{wave_num}]: unknown ID {item}")
            check(item not in owner, f"WAVES[{wave_num}]: approved item {item} must not be scheduled in pending waves")
            check(item not in wave_of, f"WAVES[{wave_num}]: duplicate item {item}")
            wave_of[item] = wave_num
    non_approved = ids - set(owner)
    check(set(wave_of) == non_approved, f"wave coverage mismatch: missing={sorted(non_approved - set(wave_of))}, extra={sorted(set(wave_of) - non_approved)}")
    for item, wave_num in wave_of.items():
        for dep in deps[item]:
            if dep in wave_of:
                check(
                    wave_of[dep] <= wave_num,
                    f"{spec_path}:{line_of[item]}: wave inversion {item} (Wave {wave_num}) depends on {dep} (Wave {wave_of[dep]})",
                )

    # Validate required planning documents exist in docs mode.
    header_links = []
    for fname, label in (
        ("DELIVERY_PLAN.md", "可执行交付计划"),
        ("ROADMAP.md", "演进规划"),
        ("spec.psv", "逐项规格与判据"),
        ("ROADMAP_REVIEW.md", "审稿意见"),
        ("REVIEW.md", "主审记录"),
        ("MASTER_PLAN.md", "概念规划与对照"),
    ):
        if (ROOT / fname).is_file():
            header_links.append(f"[{label}]({fname})")
        elif mode == "docs":
            raise ValueError(f"missing required planning document: {ROOT / fname}")
    if mode == "dev":
        log_path = ROOT / "evidence" / "batch-regression.log"
        check(log_path.is_file(), f"missing evidence log {log_path}")
        header_links.append("[全量回归](evidence/batch-regression.log)")

    scope_note = (
        "通过范围以单项验收报告为准。FLOW 为独立 SV 组件（待 P08 并入主干），TRIAGE 为 CLI（待 D08 接入 Studio）。商用仿真和设计师试点分别记入 V01、V02。"
        if mode == "dev" else
        f"本分支为纯需求与演进规划定稿维护分支（不直接开发代码）。既有 43 项已验收交付包与回归证据固定保留在开发分支 `implementation/ut-roadmap`（`{DEV_COMMIT[:7]}`）。FLOW 待 P08 并入主干，TRIAGE 待 D08 接入 Studio，商用仿真和设计师试点分别记入 V01、V02。"
    )
    notes = [
        "# 芯片 UT 工具需求与验收进度", "",
        f"共 {len(rows)} 项，主审通过 {len(owner)} 项，实施中 {len(IN_PROGRESS)} 项，待现场 {len(ONSITE)} 项，"
        f"待实施 {len(ids - set(owner) - IN_PROGRESS - ONSITE)} 项。", "",
        " · ".join(header_links), "",
        scope_note, "",
        "|编号|级别|波次|能力|依赖|状态|交付物|", "|---|---|---|---|---|---|---|",
    ]
    for _line, item, _domain, priority, capability, requires, _deps, _spec, _criteria in rows:
        package = owner.get(item)
        status = ("通过" if package else "待现场" if item in ONSITE else
                  "实施中" if item in IN_PROGRESS else "待实施")
        wave_label = "已验收" if package else f"Wave {wave_of[item]}"
        if package:
            links = (
                " · ".join(f"[{label}]({package}/{name}.md)" for name, label in FILES)
                if mode == "dev" else
                f"[开发分支 {package}](https://github.com/MingleChan/gen_sv_ut/tree/{DEV_COMMIT}/docs/delivery/{package})"
            )
        else:
            links = "—"
        notes.append(f"|{item}|{priority}|{wave_label}|{capability}|{requires}|{status}|{links}|")
    return "\n".join(notes) + "\n"


def main():
    parser = argparse.ArgumentParser(description="Validate spec.psv and generate/check docs/delivery/README.md.")
    parser.add_argument("--check", action="store_true", help="Verify README.md matches rendered output without writing.")
    parser.add_argument("--mode", choices=("docs", "dev"), default=DEFAULT_MODE, help="Explicit validation mode (default: docs).")
    args = parser.parse_args()
    path = ROOT / "README.md"
    result = render(mode=args.mode)
    if args.check:
        check(path.read_text(encoding="utf8") == result, f"refresh with python3 docs/delivery/status.py --mode {args.mode}")
    else:
        path.write_text(result, encoding="utf8")
    print(result.splitlines()[2])


if __name__ == "__main__":
    main()
