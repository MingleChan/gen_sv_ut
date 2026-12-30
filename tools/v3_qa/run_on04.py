#!/usr/bin/env python3
"""Run the ON04 GUI and affected regression set in a configured Release build."""
import argparse
from pathlib import Path
import subprocess
import sys

from capture_ctest import capture
from check_on04_evidence import REQUIRED

AFFECTED = """
run_history_ui trust_hud run_history triage_studio_sparse triage_studio_tamper
backend_quick_ui backend_quick_studio_parity ux01_action_contract ux02_navigation_contract
on02_negative_ui_contract on02_table_tool_repair hot_reverify hot_diagnostic_cap
task_workspace_ui run_primary_budget on01_import_ui on01_import_readonly_ui
on01_missing_tools_contract action_routes ux03_overview_contract ux04_bulk_contract
table_check_contract blueprint_early_contract backend_quick_contract on01_import_inspector
on01_backend_preflight
""".split()
FOLDERS = ("on03-gui-policy-evidence", "on04-f2-evidence", "on04-example-error-evidence",
           "on04-runtime-evidence", "on04-table-error-evidence", "on04-link-evidence")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    out = args.output.resolve()
    try:
        capture(args.build.resolve(), out, sorted(REQUIRED | set(AFFECTED)), FOLDERS, {
            "SVUT_BLUEPRINT_UI_SHOT": "shots/blueprint.png",
            "SVUT_UX02_SHOTS": "ux02-screens",
            "SVUT_HISTORY_UI_SHOTS": "shots",
        })
        verify = Path(__file__).with_name("check_on04_evidence.py")
        with (out / "verified.log").open("wb") as log:
            subprocess.run([sys.executable, str(verify), str(out), str(out / "on04-f2-evidence")],
                           stdout=log, stderr=subprocess.STDOUT, check=True)
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"ON04: {error}\n")
