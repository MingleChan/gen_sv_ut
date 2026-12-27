"""Build the review index from explicit parent decisions and the requirements table."""
import csv
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent
# Approval is never inferred from the existence of files or an agent response.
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
FILES = (("design", "设计"), ("tests", "测试"), ("acceptance", "验收"))


def check(condition, error):
    if not condition:
        raise ValueError(error)


def render():
    with (ROOT / "spec.psv").open(encoding="utf8") as data:
        rows = list(csv.reader(data, delimiter="|"))[1:]
    ids = {r[0] for r in rows}
    check(len(ids) == len(rows), "duplicate ID")
    owner = {}
    has_package_docs = any((ROOT / pkg).is_dir() for pkg in APPROVED)
    for package, members in APPROVED.items():
        for item in members.split():
            check(item not in owner, item)
            owner[item] = package
        if has_package_docs:
            for name, _ in FILES:
                path = ROOT / package / (name + ".md")
                text = path.read_text(encoding="utf8")
                for item in members.split():
                    check(re.search(r"^#{1,2}\s+" + item + r"(?!\w)", text, re.M), f"{path}: {item}")
    check((set(owner) | IN_PROGRESS | ONSITE) <= ids, "unknown ID")
    check(not (set(owner) & (IN_PROGRESS | ONSITE) or IN_PROGRESS & ONSITE), "mixed states")
    deps = {
        r[0]: ([] if r[4] == "—" else r[4].split())
        for r in rows
    }
    state = {}

    def visit(node):
        mark = state.get(node, 0)
        if mark == 1:
            raise ValueError(f"dependency cycle involving {node}")
        if mark == 2:
            return
        state[node] = 1
        for dep in deps[node]:
            check(dep in ids, f"{node}: unknown dependency {dep}")
            visit(dep)
        state[node] = 2

    for item in ids:
        visit(item)
    header_links = []
    if (ROOT / "MASTER_PLAN.md").is_file():
        header_links.append("[全量规划与对照](MASTER_PLAN.md)")
    if (ROOT / "ROADMAP.md").is_file():
        header_links.append("[演进规划](ROADMAP.md)")
    header_links.append("[逐项输入规格和验收判据](spec.psv)")
    header_links.append("[主审记录](REVIEW.md)")
    if (ROOT / "evidence" / "batch-regression.log").is_file():
        header_links.append("[全量回归](evidence/batch-regression.log)")
    scope_note = (
        "通过范围以单项验收报告为准。FLOW 为独立 SV 组件（待 P08 并入主干），TRIAGE 为 CLI（待 D08 接入 Studio）。商用仿真和设计师试点分别记入 V01、V02。"
        if has_package_docs else
        "本分支为纯需求与演进规划维护分支（不直接开发代码）。既有 43 项已验收交付物与回归证据保留于开发分支 `implementation/ut-roadmap`。FLOW 待 P08 并入主干，TRIAGE 待 D08 接入 Studio，商用仿真和设计师试点分别记入 V01、V02。"
    )
    notes = [
        "# 芯片 UT 工具需求与验收进度", "",
        f"共 {len(rows)} 项，主审通过 {len(owner)} 项，实施中 {len(IN_PROGRESS)} 项，待现场 {len(ONSITE)} 项，"
        f"待实施 {len(ids - set(owner) - IN_PROGRESS - ONSITE)} 项。", "",
        " · ".join(header_links), "",
        scope_note, "",
        "|编号|级别|能力|依赖|状态|交付物|", "|---|---|---|---|---|---|",
    ]
    for item, group, priority, capability, requires, spec, criteria in rows:
        check(set(requires.split()) <= ids | {"—"} and spec and criteria, item)
        package = owner.get(item)
        status = ("通过" if package else "待现场" if item in ONSITE else
                  "实施中" if item in IN_PROGRESS else "待实施")
        if package:
            links = (
                " · ".join(f"[{label}]({package}/{name}.md)" for name, label in FILES)
                if has_package_docs else f"见开发分支（{package}）"
            )
        else:
            links = "—"
        notes.append(f"|{item}|{priority}|{capability}|{requires}|{status}|{links}|")
    return "\n".join(notes) + "\n"


if __name__ == "__main__":
    path = ROOT / "README.md"
    result = render()
    if "--check" in sys.argv:
        check(path.read_text(encoding="utf8") == result, "refresh with python3 docs/delivery/status.py")
    else:
        path.write_text(result, encoding="utf8")
    print(result.splitlines()[2])
