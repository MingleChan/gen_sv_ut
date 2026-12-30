#!/usr/bin/env python3
"""Run the ON05, GP01 and GP02 real-control tests and their affected contracts."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from zipfile import ZipFile

from capture_ctest import capture, command
from run_on04 import AFFECTED, FOLDERS, REQUIRED

CASES = {"gp01_verify_ui": "gp01-evidence", "gp02_audit_ui": "gp02-evidence",
         "on05_f4_ui": "on05-f4-evidence", "on05_table_ui": "on05-table-evidence"}
ADDITIONAL = """
audit_contract auxiliary_audit run_summary simulation_gui simulation_launch simulation_replay
simulation_reuse simulation_parity evidence_bundle_panel events_contract events_identity
event_timeline_contract event_timeline_paths event_timeline_ui event_values_contract event_values_ui
mini_wave_contract mini_wave_ui mini_wave_actual_vcd wave_jump_contract wave_jump_ui wave_jump_tcl
ux04_keyboard_matrix triage_history triage_contract triage_studio_large triage_diagnostic_physical
parameter_sweep_ui regress_bound_smoke
""".split()


def xcb(build, out):
    """Repeat the same four binaries in visible Qt windows on an X server."""
    if not os.environ.get("DISPLAY"):
        raise ValueError("Start with an X server, for example xvfb-run -a -s '-screen 0 1920x1080x24 -dpi 96'")
    out.mkdir(parents=True, exist_ok=False)
    command(["git", "rev-parse", "HEAD"], out / "subject")
    command(["git", "status", "--porcelain=v1"], out / "status")
    command(["ctest", "--test-dir", str(build), "--show-only=json-v1"], out / "discovery.json")
    tests = json.loads((out / "discovery.json").read_bytes())["tests"]
    results = {}
    for name, leaf in CASES.items():
        test, = [t for t in tests if t["name"] == name]
        argv = list(test["command"])
        if Path(argv[0]) != build / (name + "_test") or argv[1] != str(build / "svut"):
            raise ValueError("unexpected test command " + name)
        with tempfile.TemporaryDirectory(prefix="svut-qt-") as tmp:
            env = dict(os.environ, QT_QPA_PLATFORM="xcb")
            for key in ("HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
                path = Path(tmp) / key
                path.mkdir(mode=0o700)
                env[key] = str(path)
            if name == "gp02_audit_ui":
                if argv[-1] != str(build / leaf):
                    raise ValueError("expected a build-local GP02 output")
                argv[-1] = str(out / leaf)
            else:
                key = {"gp01_verify_ui": "SVUT_GP01_EVIDENCE", "on05_f4_ui": "SVUT_ON05_F4_EVIDENCE",
                       "on05_table_ui": "SVUT_ON05_TABLE_EVIDENCE"}[name]
                env[key] = str(out / leaf)
            with (out / (name + ".log")).open("wb") as f:
                try:
                    code = subprocess.run(argv, cwd=build, env=env, timeout=300, stdout=f,
                                          stderr=subprocess.STDOUT).returncode
                except subprocess.TimeoutExpired:
                    code = 124
            results[name] = code
            (out / "exit.json").write_text(json.dumps(results, indent=2) + "\n")
            print("xcb", name, code, flush=True)
    if any(results.values()):
        raise ValueError("X11 failures: " + str(results))
    compact_xcb(build, out / "gp01-evidence")


def compact_xcb(build, report):
    """Repeat receipt of our just-exported public F4 fixture on a small X display."""
    with tempfile.TemporaryDirectory(prefix="svut-gp01-") as tmp:
        folder = Path(tmp) / ("read only " + "d" * 114) / ("rtl evidence " + "b" * 120)
        with ZipFile(report / "full.zip") as bundle:
            for name in bundle.namelist():
                if not name or Path(name).is_absolute() or ".." in Path(name).parts or "\\" in name:
                    raise ValueError("unsafe fixture member")
            bundle.extractall(folder)
        env = dict(os.environ, QT_QPA_PLATFORM="xcb", SVUT_GP01_EVIDENCE=str(report / "compact-xcb"))
        argv = ["xvfb-run", "-a", "-s", "-screen 0 800x560x24 -dpi 96",
                str(build / "gp01_verify_ui_test"), "--compact-receiver", str(folder), str(report / "full-cli.json")]
        with (report / "compact-xcb.log").open("wb") as log:
            code = subprocess.run(argv, cwd=build, env=env, timeout=60,
                                  stdout=log, stderr=subprocess.STDOUT).returncode
        (report / "compact-xcb.exit").write_text(str(code) + "\n")
        if code:
            raise ValueError(f"X11 compact receiver exit {code}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--xcb", action="store_true", help="Repeat only the four paths on an active X server")
    args = parser.parse_args()
    out = args.output.resolve()
    build = args.build.resolve()
    if args.xcb:
        xcb(build, out)
    else:
        tests = sorted(set(AFFECTED) | REQUIRED | set(CASES) | set(ADDITIONAL))
        artifacts = (*FOLDERS, *CASES.values(), "ux04-keyboard-evidence", "regress-bound-smoke-evidence")
        capture(build, out, tests, artifacts, {
            "SVUT_BLUEPRINT_UI_SHOT": "shots/blueprint.png", "SVUT_UX02_SHOTS": "ux02-screens",
            "SVUT_HISTORY_UI_SHOTS": "shots", "SVUT_E08_SHOTS": "shots",
            "SVUT_U01_SCREENSHOT_DIR": "shots"})
        with (out / "previous-contracts.log").open("wb") as log:
            subprocess.run([sys.executable, str(Path(__file__).with_name("check_on04_evidence.py")), str(out),
                            str(out / "on04-f2-evidence")], stdout=log, stderr=subprocess.STDOUT, check=True)
        # Read all 216 window captures and cross-check each selected parent
        # and retry against their separate simulator logs, including the
        # compact and 4K end-of-line paths affected by the history layout.
        from check_ux04_results import verify_matrix
        if not __debug__ or verify_matrix(out / "ux04-keyboard-evidence") != 36:
            raise ValueError("the complete UX04 check requires Python assertions and 36 profiles")
        (out / "keyboard-check.log").write_text("17 QPA configurations, 36 profiles, 216 window captures\n")
    command([sys.executable, "-B", str(Path(__file__).with_name("check_wave4.py")), str(out)],
            out / "verified.json")


if __name__ == "__main__":
    main()
