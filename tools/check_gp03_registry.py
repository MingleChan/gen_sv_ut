#!/usr/bin/env python3
"""GP03 Delivery Registry & Negative-Mutation Gate.

Reconciles docs/delivery/v3/gp03_registry.json against:
  - docs/delivery/v3/trace92.psv (92/92 v2 capabilities, 16/16 added IDs)
  - docs/delivery/v3/routes.psv (28/28 frozen designer routes)
  - native/gui/action_routes.hpp (33/33 action routes = 28 frozen + 5 subviews)
  - native/cli/main.cpp (all top-level CLI subcommands)
  - CMakeLists.txt + cmake/TestLayers.cmake (real CTest names only)
  - docs/delivery/v3/ (existing non-empty evidence files)
  - optional live Qt Window inventory JSON (--live-inventory)

Also provides --self-test-mutations for GP03-02: injects
  1) a new CLI-only user task & unregistered CLI subcommand,
  2) a deleted explicit navigation / GUI mouse entry,
  3) a duplicate task ID & duplicate primary path owner,
verifying every fault is rejected and localized by exact ID, and that
restoring the clean state passes.
"""

from __future__ import annotations

import argparse
import copy
import csv
import json
import re
import sys
import tempfile
from pathlib import Path
from typing import Any


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_REGISTRY = ROOT / "docs/delivery/v3/gp03_registry.json"

ADDED_16 = frozenset(
    "B02 P08 P09 P10 S13 S14 F10 F11 D08 D09 D10 C05 U05 E06 E07 E08".split()
)
CORE_INTERNAL_IDS = frozenset("B01 B02 T01 T02 T03 S04 E01 E03".split())
SITE_ONLY_IDS = frozenset("V01 V02".split())

CLI_ONLY_MARKERS = (
    "cli-only",
    "cli:",
    "svut ",
    "terminal",
    "仅 cli",
    "仅cli",
    "仅命令行",
    "ctrl+k",
    "palette:",
    "command-palette",
    "search:",
    "search-only",
    "shortcut-only",
    "context-menu",
    "right-click",
    "右键",
    "仅命令面板",
    "仅搜索",
    "仅快捷键",
)


def norm(text: str) -> str:
    s = text.strip().casefold().replace("…", "...")
    while s.endswith("..."):
        s = s[:-3]
    return " ".join(s.split())


def is_cli_or_search_only(raw: str) -> bool:
    s = raw.strip().casefold()
    if not s:
        return True
    return any(
        s.startswith(m) or (m in ("仅 cli", "仅cli", "仅命令行") and m in s)
        for m in CLI_ONLY_MARKERS
    )


def read_psv(path: Path, expected_cols: int) -> list[list[str]]:
    with path.open(encoding="utf-8-sig", newline="") as f:
        rows = list(csv.reader(f, delimiter="|", quoting=csv.QUOTE_NONE))
    if len(rows) <= 1:
        raise ValueError(f"{path}: empty table")
    for idx, row in enumerate(rows, start=1):
        if len(row) != expected_cols:
            raise ValueError(f"{path}:{idx}: expected {expected_cols} columns, got {len(row)}")
    return rows[1:]


def parse_action_routes_hpp(path: Path) -> dict[str, dict[str, Any]]:
    text = path.read_text(encoding="utf-8")
    pattern = re.compile(
        r'add\(\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,'
        r'\s*\{[^}]*\}\s*,\s*\{[^}]*\}(?:\s*,\s*(true|false))?\s*\);',
        re.DOTALL,
    )
    out: dict[str, dict[str, Any]] = {}
    for m in pattern.finditer(text):
        tid, label, primary, owner, risk, context, planned_raw = m.groups()
        out[tid] = {
            "task_id": tid,
            "label": label,
            "primary_path": primary,
            "owner": owner,
            "risk": risk,
            "precondition": context,
            "planned": planned_raw != "false",
        }
    return out


def parse_cmake_tests(root: Path) -> set[str]:
    text = (root / "CMakeLists.txt").read_text(encoding="utf-8") + "\n"
    text += (root / "cmake/TestLayers.cmake").read_text(encoding="utf-8")
    found: set[str] = set()
    for m in re.finditer(r"add_test\s*\(\s*NAME\s+([A-Za-z0-9_${}-]+)", text):
        name = m.group(1)
        if name == "stimulus_layout_${stim_rows}":
            found.update({"stimulus_layout_2", "stimulus_layout_50"})
        elif name == "triage_studio_${scene}":
            found.update({"triage_studio_sparse", "triage_studio_large", "triage_studio_tamper"})
        elif name == "legacy_${name}_parity":
            found.update({"legacy_field_parity", "legacy_observer_parity", "legacy_obligation_parity"})
        else:
            found.add(name)
    return found


def parse_cli_commands(cli_main_cpp: Path) -> set[str]:
    src = cli_main_cpp.read_text(encoding="utf-8")
    body = src.split("int run(const std::vector<string>& args) {", 1)[1]
    body = body.split("\n#ifdef _WIN32", 1)[0]
    return set(re.findall(r'args(?:\[0\]|\.front\(\))\s*==\s*"([^"]+)"', body))


def validate_registry(
    registry: dict[str, Any],
    root: Path = ROOT,
    cli_main_cpp: Path | None = None,
    live_inventory: dict[str, Any] | None = None,
) -> list[str]:
    errors: list[str] = []

    def err(item_id: str, detail: str) -> None:
        errors.append(f"{item_id}: {detail}")

    v3_dir = root / "docs/delivery/v3"
    trace_rows = read_psv(v3_dir / "trace92.psv", 7)
    route_rows = read_psv(v3_dir / "routes.psv", 7)
    hpp_routes = parse_action_routes_hpp(root / "native/gui/action_routes.hpp")
    cmake_tests = parse_cmake_tests(root)
    cli_src = cli_main_cpp if cli_main_cpp is not None else (root / "native/cli/main.cpp")
    actual_cli_cmds = parse_cli_commands(cli_src)

    # 1. Validate GUI tasks table (28 frozen + 5 subviews = 33, zero omission/dup/CLI-only)
    tasks = registry.get("tasks")
    if not isinstance(tasks, list):
        err("tasks", "must be a list")
        return errors

    seen_task_ids: set[str] = set()
    primary_owners: dict[str, str] = {}
    delivered_tasks: dict[str, dict[str, Any]] = {}

    for idx, row in enumerate(tasks):
        if not isinstance(row, dict):
            err(f"<task:{idx}>", "expected object")
            continue
        tid = str(row.get("task_id", "")).strip()
        if not tid:
            err(f"<task:{idx}>", "missing task_id")
            continue
        if tid in seen_task_ids:
            err(tid, "duplicate task_id")
            continue
        seen_task_ids.add(tid)

        requires_gui = row.get("requires_gui")
        delivered = row.get("delivered")
        if not isinstance(requires_gui, bool) or not isinstance(delivered, bool):
            err(tid, "requires_gui and delivered must be booleans")
            continue

        primary_path = str(row.get("primary_path", "")).strip()
        surface = str(row.get("surface", "")).strip()
        precondition = str(row.get("precondition", "")).strip()
        risk = str(row.get("risk", "")).strip()
        excl = str(row.get("exclusion_reason", "")).strip()

        if requires_gui:
            if not primary_path or is_cli_or_search_only(primary_path):
                err(tid, f"missing or CLI/search-only primary_path ({primary_path!r})")
            else:
                key = norm(primary_path)
                if key in primary_owners:
                    err(tid, f"duplicate primary_path with {primary_owners[key]}")
                else:
                    primary_owners[key] = tid
            if delivered:
                if not surface or is_cli_or_search_only(surface):
                    err(tid, f"delivered GUI task lacks explicit mouse surface ({surface!r})")
                if not precondition:
                    err(tid, "missing precondition")
                if not risk:
                    err(tid, "missing risk classification")
                pos_tests = row.get("positive_tests", [])
                res_tests = row.get("restricted_tests", [])
                if not isinstance(pos_tests, list) or not pos_tests:
                    err(tid, "missing positive_tests")
                else:
                    for tname in pos_tests:
                        if tname not in cmake_tests:
                            err(tid, f"unknown positive_test not registered in CMake: {tname}")
                if not isinstance(res_tests, list) or not res_tests:
                    err(tid, "missing restricted_tests")
                else:
                    for tname in res_tests:
                        if tname not in cmake_tests:
                            err(tid, f"unknown restricted_test not registered in CMake: {tname}")
                ev = str(row.get("evidence", "")).strip()
                if not ev:
                    err(tid, "missing evidence path")
                else:
                    ev_path = (v3_dir / ev).resolve()
                    if not ev_path.is_file() or ev_path.stat().st_size == 0:
                        err(tid, f"evidence file missing or empty: {ev}")
                delivered_tasks[tid] = row
        else:
            if not excl:
                err(tid, "non-GUI task missing exclusion_reason")

        if tid in hpp_routes:
            if not requires_gui:
                err(tid, "cannot reclassify frozen GUI route as non-GUI")
            if primary_path != hpp_routes[tid]["primary_path"]:
                err(
                    tid,
                    f"primary_path mismatch with action_routes.hpp: {primary_path!r} != {hpp_routes[tid]['primary_path']!r}",
                )

    # Check frozen 28 routes + 33 action_routes.hpp completeness
    for r in route_rows:
        rid, rpath, rowner = r[1], r[2], r[6]
        if rid not in seen_task_ids:
            err(rid, "frozen routes.psv task omitted from registry")
        elif rid not in delivered_tasks:
            err(rid, "frozen routes.psv task not delivered in GUI")
        else:
            if delivered_tasks[rid].get("primary_path") != rpath:
                err(rid, f"routes.psv primary_path mismatch: {delivered_tasks[rid].get('primary_path')!r} != {rpath!r}")
            if delivered_tasks[rid].get("owner") != rowner:
                err(rid, f"routes.psv owner mismatch: {delivered_tasks[rid].get('owner')!r} != {rowner!r}")

    for hid in sorted(hpp_routes):
        if hid not in seen_task_ids:
            err(hid, "action_routes.hpp task omitted from registry")
        elif hid not in delivered_tasks:
            err(hid, "action_routes.hpp task not delivered in GUI")

    # 2. Validate 92/92 trace92.psv + 16/16 added IDs + core engine non-button invariant
    trace_entries = registry.get("trace92")
    if not isinstance(trace_entries, list):
        err("trace92", "must be a list")
        return errors

    trace_map: dict[str, dict[str, Any]] = {}
    for idx, entry in enumerate(trace_entries):
        if not isinstance(entry, dict):
            err(f"<trace92:{idx}>", "expected object")
            continue
        vid = str(entry.get("v2_id", "")).strip()
        if not vid:
            err(f"<trace92:{idx}>", "missing v2_id")
            continue
        if vid in trace_map:
            err(vid, "duplicate v2_id in trace92")
            continue
        trace_map[vid] = entry

    expected_trace = {r[0]: r for r in trace_rows}
    for vid in sorted(expected_trace):
        if vid not in trace_map:
            err(vid, "missing from GP03 trace92 registry")
            continue
        trow = expected_trace[vid]
        entry = trace_map[vid]
        if entry.get("delta") != trow[2]:
            err(vid, f"delta mismatch: {entry.get('delta')!r} != {trow[2]!r}")
        if entry.get("target_type") != trow[3]:
            err(vid, f"target_type mismatch: {entry.get('target_type')!r} != {trow[3]!r}")
        if entry.get("owner") != trow[5]:
            err(vid, f"owner mismatch: {entry.get('owner')!r} != {trow[5]!r}")

        mapped = entry.get("mapped_task_ids", [])
        if not isinstance(mapped, list):
            err(vid, "mapped_task_ids must be a list")
            mapped = []

        status = str(entry.get("review_status", "")).strip()
        if status not in {"verified", "pending_w4", "pending_site"}:
            err(vid, f"invalid review_status: {status!r}")

        excl = str(entry.get("exclusion_reason", "")).strip()
        if vid in CORE_INTERNAL_IDS:
            if trow[3] != "内部":
                err(vid, "expected internal target_type")
            if mapped:
                err(vid, f"core engine item must not create artificial standalone GUI buttons: {mapped}")
            if not excl:
                err(vid, "core internal item missing exclusion_reason")
        elif vid in SITE_ONLY_IDS:
            if status != "pending_site":
                err(vid, "site-only V01/V02 must remain pending_site without commercial/designer site evidence")
            if not excl:
                err(vid, "site-only item missing exclusion_reason")
        else:
            if not mapped:
                err(vid, "designer-facing v2 capability has no mapped GUI task_id")
            for tid in mapped:
                if tid not in delivered_tasks:
                    err(vid, f"mapped_task_id {tid!r} is not a delivered GUI task")

        if status == "verified":
            tests = entry.get("tests", [])
            if not isinstance(tests, list) or not tests:
                err(vid, "verified trace92 item missing tests")
            else:
                for tname in tests:
                    if tname not in cmake_tests:
                        err(vid, f"unknown CMake test in trace92: {tname}")
            ev = str(entry.get("evidence", "")).strip()
            if not ev:
                err(vid, "verified trace92 item missing evidence")
            else:
                ev_path = (v3_dir / ev).resolve()
                if not ev_path.is_file() or ev_path.stat().st_size == 0:
                    err(vid, f"trace92 evidence file missing or empty: {ev}")

        if vid in ADDED_16 and not str(entry.get("review_conclusion", "")).strip():
            err(vid, "added-16 item missing explicit review_conclusion")

    for extra_vid in sorted(set(trace_map) - set(expected_trace)):
        err(extra_vid, "unexpected v2_id not in trace92.psv")

    # 3. Validate CLI command reconciliation against native/cli/main.cpp
    cli_entries = registry.get("cli_commands")
    if not isinstance(cli_entries, list):
        err("cli_commands", "must be a list")
        return errors

    cli_map: dict[str, dict[str, Any]] = {}
    for idx, entry in enumerate(cli_entries):
        if not isinstance(entry, dict):
            err(f"<cli:{idx}>", "expected object")
            continue
        cmd = str(entry.get("command", "")).strip()
        if not cmd:
            err(f"<cli:{idx}>", "missing command")
            continue
        if cmd in cli_map:
            err(cmd, "duplicate CLI command entry")
            continue
        cli_map[cmd] = entry
        req_gui = entry.get("requires_gui")
        if not isinstance(req_gui, bool):
            err(cmd, "cli_commands requires_gui must be boolean")
            continue
        gui_ids = entry.get("gui_task_ids", [])
        if req_gui:
            if not isinstance(gui_ids, list) or not gui_ids:
                err(cmd, "CLI user command has requires_gui=true but no GUI task_id (CLI-only violation)")
            else:
                for gid in gui_ids:
                    if gid not in delivered_tasks:
                        err(cmd, f"CLI command maps to undelivered/unknown GUI task_id {gid!r}")
        else:
            if not str(entry.get("exclusion_reason", "")).strip():
                err(cmd, "non-GUI CLI command missing exclusion_reason")

    for actual_cmd in sorted(actual_cli_cmds):
        if actual_cmd not in cli_map:
            err(actual_cmd, "unregistered CLI subcommand in native/cli/main.cpp (potential CLI-only drift)")

    # 4. Optional live Qt Window inventory cross-check
    if live_inventory is not None:
        live_rows = live_inventory.get("inventory", [])
        live_targets = set(live_inventory.get("targets", []))
        invalid_bindings = live_inventory.get("invalid_bindings", [])
        if invalid_bindings:
            err("live_window", f"svutInvalidActionBindings non-empty: {invalid_bindings}")
        live_by_id: dict[str, dict[str, Any]] = {}
        for row in live_rows:
            tid = str(row.get("task_id", "")).strip()
            if tid in live_by_id:
                err(tid, "duplicate task_id in live Window::actionInventory()")
            live_by_id[tid] = row
        for tid in sorted(delivered_tasks):
            if tid not in live_by_id:
                err(tid, "missing from live Window::actionInventory()")
                continue
            lrow = live_by_id[tid]
            if not lrow.get("delivered"):
                err(tid, f"live Window reports delivered=false (status={lrow.get('status')!r})")
            if tid not in live_targets:
                err(tid, "missing from live Window::actionTargets()")
            obj = str(lrow.get("objectName", "")).strip()
            surf = str(lrow.get("surface", "")).strip()
            if not obj or is_cli_or_search_only(obj):
                err(tid, f"live Window missing valid mounted objectName ({obj!r})")
            if not surf or is_cli_or_search_only(surf):
                err(tid, f"live Window missing valid mounted mouse surface ({surf!r})")
            if lrow.get("primary_path") != delivered_tasks[tid].get("primary_path"):
                err(tid, "live Window primary_path drifted from GP03 registry")

    return errors


def run_negative_mutations(
    registry: dict[str, Any],
    root: Path,
    live_inventory: dict[str, Any] | None = None,
) -> tuple[bool, list[dict[str, Any]]]:
    """GP03-02 mandatory negative mutation checks."""
    report: list[dict[str, Any]] = []
    ok_all = True

    def check_case(name: str, expected_id: str, errs: list[str], expect_pass: bool = False) -> None:
        nonlocal ok_all
        if expect_pass:
            passed = len(errs) == 0
        else:
            passed = any(e.startswith(expected_id + ":") for e in errs)
        if not passed:
            ok_all = False
        report.append(
            {
                "case": name,
                "expected_id": expected_id,
                "expect_pass": expect_pass,
                "caught": passed,
                "error_count": len(errs),
                "sample_errors": errs[:4],
            }
        )

    # Baseline clean check
    base_errs = validate_registry(registry, root=root, live_inventory=live_inventory)
    check_case("baseline_clean", "", base_errs, expect_pass=True)

    # Mutation 1a: Add a new CLI-only user task in registry
    m1a = copy.deepcopy(registry)
    m1a["tasks"].append(
        {
            "task_id": "cli.new_user_feature",
            "v2_ids": ["E04"],
            "owner": "GP03",
            "primary_path": "svut new-user-feature",
            "surface": "cli-only",
            "precondition": "any",
            "risk": "local-execution",
            "requires_gui": True,
            "delivered": True,
            "positive_tests": ["cli_help"],
            "restricted_tests": ["cli_reject"],
            "evidence": "evidence/GP02/GP02-01/acceptance.md",
            "exclusion_reason": "",
        }
    )
    check_case(
        "mutation_1a_cli_only_user_task",
        "cli.new_user_feature",
        validate_registry(m1a, root=root, live_inventory=live_inventory),
    )

    # Mutation 1b: Add a new unregistered CLI subcommand directly in native/cli/main.cpp
    with tempfile.TemporaryDirectory() as tmp:
        mutated_cli = Path(tmp) / "main.cpp"
        orig_cli = (root / "native/cli/main.cpp").read_text(encoding="utf-8")
        needle = 'if (!args.empty() && args.front()=="audit")'
        assert needle in orig_cli, "expected audit dispatch anchor in native/cli/main.cpp"
        injected = 'if (!args.empty() && args.front()=="new-cli-only-feature") return 0;\n        ' + needle
        mutated_cli.write_text(orig_cli.replace(needle, injected, 1), encoding="utf-8")
        check_case(
            "mutation_1b_unregistered_cli_subcommand",
            "new-cli-only-feature",
            validate_registry(registry, root=root, cli_main_cpp=mutated_cli, live_inventory=live_inventory),
        )

    # Mutation 2a: Delete explicit GUI navigation / mouse surface in registry
    m2a = copy.deepcopy(registry)
    for row in m2a["tasks"]:
        if row["task_id"] == "check.table":
            row["surface"] = "search-only"
            break
    check_case(
        "mutation_2a_deleted_explicit_nav_search_only",
        "check.table",
        validate_registry(m2a, root=root, live_inventory=live_inventory),
    )

    # Mutation 2b: Delete explicit primary_path on run.open (and remove live target if present)
    m2b = copy.deepcopy(registry)
    for row in m2b["tasks"]:
        if row["task_id"] == "run.open":
            row["primary_path"] = ""
            break
    m2b_live = copy.deepcopy(live_inventory) if live_inventory is not None else None
    if m2b_live is not None:
        m2b_live["targets"] = [t for t in m2b_live.get("targets", []) if t != "run.open"]
    check_case(
        "mutation_2b_deleted_explicit_primary_and_target",
        "run.open",
        validate_registry(m2b, root=root, live_inventory=m2b_live),
    )

    # Mutation 3a: Duplicate task_id
    m3a = copy.deepcopy(registry)
    dup_row = copy.deepcopy(next(r for r in m3a["tasks"] if r["task_id"] == "result.verify"))
    m3a["tasks"].append(dup_row)
    check_case(
        "mutation_3a_duplicate_task_id",
        "result.verify",
        validate_registry(m3a, root=root, live_inventory=live_inventory),
    )

    # Mutation 3b: Duplicate primary_path owner
    m3b = copy.deepcopy(registry)
    dup_primary = copy.deepcopy(next(r for r in m3b["tasks"] if r["task_id"] == "result.verify"))
    dup_primary["task_id"] = "result.verify_dup"
    m3b["tasks"].append(dup_primary)
    check_case(
        "mutation_3b_duplicate_primary_owner",
        "result.verify_dup",
        validate_registry(m3b, root=root, live_inventory=live_inventory),
    )

    # Restored clean check
    restored_errs = validate_registry(registry, root=root, live_inventory=live_inventory)
    check_case("restored_clean", "", restored_errs, expect_pass=True)

    return ok_all, report


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--registry", type=Path, default=DEFAULT_REGISTRY)
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--live-inventory", type=Path, default=None)
    parser.add_argument("--self-test-mutations", action="store_true")
    parser.add_argument("--json-out", type=Path, default=None)
    args = parser.parse_args()

    registry = json.loads(args.registry.read_text(encoding="utf-8"))
    live_inv = (
        json.loads(args.live_inventory.read_text(encoding="utf-8"))
        if args.live_inventory is not None
        else None
    )

    if args.self_test_mutations:
        ok, report = run_negative_mutations(registry, root=args.root, live_inventory=live_inv)
        summary = {
            "mode": "self_test_mutations",
            "ok": ok,
            "tasks_total": len(registry.get("tasks", [])),
            "trace92_total": len(registry.get("trace92", [])),
            "added16_total": sum(1 for x in registry.get("trace92", []) if x.get("delta") == "新增"),
            "cli_commands_total": len(registry.get("cli_commands", [])),
            "live_inventory_checked": live_inv is not None,
            "mutations": report,
        }
        if args.json_out is not None:
            args.json_out.parent.mkdir(parents=True, exist_ok=True)
            args.json_out.write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(summary, ensure_ascii=False, indent=2))
        return 0 if ok else 1

    errs = validate_registry(registry, root=args.root, live_inventory=live_inv)
    summary = {
        "mode": "validate",
        "ok": len(errs) == 0,
        "tasks_total": len(registry.get("tasks", [])),
        "trace92_total": len(registry.get("trace92", [])),
        "added16_total": sum(1 for x in registry.get("trace92", []) if x.get("delta") == "新增"),
        "cli_commands_total": len(registry.get("cli_commands", [])),
        "live_inventory_checked": live_inv is not None,
        "errors": errs,
    }
    if args.json_out is not None:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    if errs:
        print("GP03 registry validation FAILED:", file=sys.stderr)
        for e in errs:
            print("  -", e, file=sys.stderr)
        return 1
    print(
        f"GP03 registry OK: {summary['tasks_total']} GUI tasks, "
        f"{summary['trace92_total']}/92 trace items ({summary['added16_total']}/16 added), "
        f"{summary['cli_commands_total']} CLI commands"
        + (" + live Window inventory verified" if live_inv is not None else "")
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
