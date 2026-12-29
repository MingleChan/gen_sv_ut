#!/usr/bin/env python3
"""Actual Qt QPA screen/DPR plus Studio input workflow matrix.

Virtual Qt screens, not physical Windows/EL7 monitor certification. Logical
client sizes and actual physical pixel extents are separately recorded.
The retained Verilator binary is reused; never rebuild it per matrix row.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys


def one(name, width, height, scale):
    return dict(name=name, x=0, y=0, width=width, height=height,
                logicalDpi=96, logicalBaseDpi=96, dpr=1.0, scale=scale)


def cases():
    out = {}
    # Logical usable desktop profiles at each actual fractional UI scale.
    # Physical backing sizes increase with DPR; 800 physical pixels at 200%
    # is only 400 logical pixels, deliberately not confused with 800 logical.
    for w, h in [(800, 560), (1280, 760), (1920, 1080)]:
        for scale in (1, 1.25, 1.5, 2):
            name = f"logical-{w}x{h}-scale{scale}"
            out[name] = [one(name, round(w * scale), round(h * scale), scale)]
    # Actual fixed 4K physical screen at all four scales; report logical
    # viewport separately rather than attempting an accidental 8K test.
    for scale in (1, 1.25, 1.5, 2):
        name = f"physical-3840x2160-scale{scale}"
        out[name] = [one(name, 3840, 2160, scale)]
    # Actual Qt QScreen changes on one live QWidget/Window. Platform DPR=2
    # does NOT update the offscreen window here; the verified Qt per-screen
    # high-DPI scale factors do. Probe refuses same-DPR fake mixed screens.
    left = one("left-100", 1280, 760, 1)
    right = one("right-200", 3840, 2160, 2)
    right["x"] = 1280
    out["mixed-left100-right200"] = [left, right]
    return out


def launch(argv, env, outfile, timeout):
    run = subprocess.run(list(map(str, argv)), env=env, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, timeout=timeout)
    outfile.write_bytes(run.stdout)
    return run


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--probe", type=Path, required=True)
    p.add_argument("--studio-test", type=Path)
    p.add_argument("--cli", type=Path)
    p.add_argument("--fixture", type=Path)
    p.add_argument("--probe-only", action="store_true")
    p.add_argument("--case", action="append", choices=list(cases()))
    p.add_argument("--evidence", type=Path, required=True)
    a = p.parse_args()
    if not a.probe_only and not (a.studio_test and a.cli and a.fixture):
        p.error("--studio-test/--cli/--fixture required for actual Studio acceptance")
    a.evidence = a.evidence.resolve()
    a.evidence.mkdir(parents=True, exist_ok=True)
    summary = []
    for case in a.case or cases():
        specs = cases()[case]
        dest = a.evidence / case
        dest.mkdir(exist_ok=True)
        cfg = dest / "qpa-screens.json"
        cfg.write_text(json.dumps(dict(synchronousWindowSystemEvents=True,
            windowFrameMargins=False, screens=[{k:v for k,v in s.items() if k != "scale"} for s in specs]), indent=2))
        env = dict(os.environ)
        for k in ("QT_SCALE_FACTOR", "QT_AUTO_SCREEN_SCALE_FACTOR", "QT_FONT_DPI",
                  "QT_SCREEN_SCALE_FACTORS", "QT_ENABLE_HIGHDPI_SCALING"):
            env.pop(k, None)
        env["QT_QPA_PLATFORM"] = "offscreen:configfile=" + str(cfg)
        env["QT_SCREEN_SCALE_FACTORS"] = ";".join(f"{s['name']}={s['scale']}" for s in specs)
        env["SVUT_U02_SCREENSHOT_DIR"] = str(dest)
        row = dict(case=case, requested=specs, native_physical_monitors=False, probe="NOT_RUN", studio="NOT_RUN")
        summary.append(row)
        try:
            probe = launch([a.probe.resolve()] + (["--mixed"] if len(specs) > 1 else []), env,
                           dest / "screen-probe.log", 20)
            assert probe.returncode == 0, f"probe rc={probe.returncode}"
            report = next(json.loads(l) for l in reversed(probe.stdout.decode("utf-8", errors="replace").splitlines()) if l.startswith('{'))
            measured = report["matrix"]
            assert len(measured) == len(specs)
            for m, s in zip(measured, specs):
                assert m["screen"] == s["name"] and m["screenDpr"] == m["windowDpr"] == s["scale"], (m, s)
                assert m["geometry"]["width"] == round(s["width"] / s["scale"])
                assert m["geometry"]["height"] == round(s["height"] / s["scale"])
                assert m["actualMouseClick"] is True
            row.update(probe="PASS", measured=report)
            if not a.probe_only:
                studio = launch([a.studio_test.resolve(), a.cli.resolve(), a.fixture.resolve()], env,
                                dest / "studio.log", 180)
                assert studio.returncode == 0, f"actual Studio rc={studio.returncode}"
                row["studio"] = "PASS"
        except (AssertionError, StopIteration, ValueError, OSError, subprocess.TimeoutExpired) as e:
            row["failure"] = str(e)
            if row["probe"] != "PASS": row["probe"] = "FAIL"
            else: row["studio"] = "FAIL"
        print(case, row["probe"], row["studio"], row.get("failure", ""), flush=True)
        (a.evidence / "summary.json").write_text(json.dumps(summary, indent=2, ensure_ascii=False))
    assert len(summary) == len(a.case or cases())
    assert all(r["probe"] == "PASS" and (a.probe_only or r["studio"] == "PASS") for r in summary), summary


if __name__ == "__main__":
    try:
        main()
    except AssertionError as e:
        print("U02 matrix failed:", str(e)[:1000], file=sys.stderr)
        sys.exit(1)
