"""Read the actual UX04 focus, viewport geometry, screenshots and keyboard reruns."""
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET

from check_policy_guest import hashes
from check_wave4 import ROOT, data, require, sha
from reconcile_ctest import reconcile


def check_tail_frame(path, profile, end):
    """Cross-check the first-error band at the reported suffix, allowing fractional DPI rounding."""
    from PIL import Image

    scale = profile["dpr"]
    left, top, right, bottom = (round(n * scale) for n in (
        end["x"], end["y"], end["x"] + end["width"], end["y"] + end["height"]))
    background = (254, 226, 226) if end["profile"].endswith("-light") else (76, 29, 36)
    with Image.open(path) as image:
        require(image.mode == "RGB" and abs(image.width - profile["logical-width"] * scale) <= 1 and
                abs(image.height - profile["logical-height"] * scale) <= 1, f"wrong frame size {path}")
        # Sample the end of this line, not a matching color elsewhere in the window.
        # Only the ink within the suffix (excluding the caret) counts as text.
        region = image.crop((left, top, right, bottom))
        cells = region.load()
        count = 0
        for y in range(1, region.height - 1):
            row = [cells[x, y] for x in range(region.width - round(2 * scale))]
            require(background in row, f"clipped first-error band {path}")
            count += sum(color != background for color in row)
        require(count > region.width, f"missing first-error text {path}")


def check_tails(directory, screens):
    profiles = {s["name"] + "-" + theme: s for s in screens for theme in ("light", "dark")}
    records = [json.loads(line) for line in (directory / "studio.log").read_bytes().splitlines()
               if line.startswith(b'{"')]
    tails = [e for e in records if e.get("phase") == "wide-first-error-tail"]
    require(len(tails) == 2 * len(profiles), f"incomplete tail observations {directory}")
    for name, screen in profiles.items():
        window, = [e for e in records if e.get("phase") == "physical-qt-profile" and e["profile"] == name]
        scale, w, h = window["dpr"], window["logical-width"], window["logical-height"]
        require(scale == screen["scale"] and 0 < w <= round(screen["width"] / scale) and
                0 < h <= round(screen["height"] / scale), f"wrong logical screen {name}")
        points = [e for e in tails if e["profile"] == name]
        require([e["stage"] for e in points] == ["end", "settled"], f"missing second tail check {name}")
        filename = name + "-129bit-tail-visible"
        photo, = [e for e in records if e.get("phase") == "actual-screenshot" and e["id"] == filename]
        require(records.index(points[0]) < records.index(photo) < records.index(points[1]),
                f"tail order {name}")
        require(photo["dpr"] == scale and abs(photo["width"] - w * scale) <= 1 and
                abs(photo["height"] - h * scale) <= 1, f"tail pixel dimensions {name}")
        for e in points:
            require(e["readable"] is True and 0 <= e["x"] < e["x"] + e["width"] <= w and
                    0 <= e["y"] < e["y"] + e["height"] <= h and e["visible-height"] >= e["height"] and
                    e["width"] >= 3 and e["height"] >= 3, f"first-error suffix outside viewport {name}")
        require(points[0]["height"] == points[1]["height"] and points[0]["width"] == points[1]["width"],
                f"inconsistent suffix size {name}")
        check_tail_frame(directory / (filename + ".png"), window, points[1])
    return len(profiles)


def check_focus(log, backend, count):
    names = [s for s in log.splitlines() if s.startswith("palette-ready ")]
    require(len(names) == count, "palette focus record count")
    for line in names:
        value = re.fullmatch(rf'palette-ready "{backend}" (\d+) "commandPaletteInput"', line)
        require(value and int(value[1]) < 2500, "palette did not own keyboard focus before deadline")


def keyboard_path(folder, screens, backend):
    count = check_tails(folder, screens)
    log = (folder / "studio.log").read_text()
    check_focus(log, backend, count)
    rows = [json.loads(s) for s in log.splitlines() if s.startswith('{"')]
    complete, = [e for e in rows if e.get("phase") == "matrix-keyboard-complete"]
    require(complete["theme-screen-combinations"] == count, "partial keyboard path")
    for screen in screens:
        for theme in ("light", "dark"):
            name = screen["name"] + "-" + theme
            def event(phase):
                record, = [r for r in rows if r.get("profile") == name and r.get("phase") == phase]
                return record

            context = event("esc-return-context")
            require(context["same-project"] and context["focus"] not in ("", "<none>"), "palette Esc lost focus")
            first, child, stop = (event(tag) for tag in ("wide-first-error-keyboard", "keyboard-retry", "keyboard-stop"))
            require(first["width"] == 129 and first["selected-raw-copy"] and first["actual-line-tail-visible"] and
                    first["expected"] == "0x100000000000000000000000000000029" and
                    first["actual"] == "0x10000000000000000000000000000002a" and
                    first["run"] == child["parent"] != child["child"] and child["same-seed"] and
                    child["physical-compare"] and child["nonformal"], "wrong keyboard retry")
            require(stop["actual-held-process-stopped"] and stop["archived-process"] == "stopped" and
                    stop["original-log-preserved"] and stop["zero-postcancel-dut-execution"], "invalid stop")
            for role, row in (("parent", first), ("child", child)):
                raw = (folder / (name + "-" + role + "-physical.log")).read_bytes()
                require(row["raw-sha256"] == sha(raw) and first["expected"].encode() in raw and
                        first["actual"].encode() in raw and b"SIMULATION FAIL" in raw, "mismatched keyboard log")
    return count


def verify_followup(home):
    secondary = home / "review/palette"
    ct = secondary / "ctest"
    primary = home / "regression"
    product = data(primary / "sha256.json")
    followup = (secondary / "subject").read_bytes()
    require(followup == b"7d74a92f078f5c604b49c2b9b0d6c720fe49b936\n" and
            (secondary / "base").read_bytes() == (primary / "subject").read_bytes() and
            not (secondary / "status").read_text().strip() and (secondary / "exit").read_text().strip() == "0",
            "test-only followup subject")
    assets = hashes(secondary / "assets.sha256")
    require(product == data(ct / "sha256.json") and all(assets[k] == v for k, v in product.items()),
            "different application for palette reruns")
    tests = {"ux04_keyboard_matrix", "ux04_bulk_contract", "on03_gui_policy_contract"}
    result = reconcile(ct / "svut-test-inventory.txt", ct / "discovery.json", ct / "results.xml")
    require(result == data(ct / "counts.json") and result["totals"] == {"PASS": 3, "NOT_RUN": 193} and
            {k for k, v in result["execution"].items() if v == "PASS"} == tests and
            (ct / "ctest.exit").read_text().strip() == "0", "missing affected palette test")
    for case in ET.parse(ct / "results.xml").findall("testcase"):
        if case.get("name") != "ux04_keyboard_matrix":
            check_focus(case.findtext("system-out", ""), "offscreen", 1)
    matrix = ct / "ux04-keyboard-evidence"
    specs = data(matrix / "summary.json")
    require(specs == data(primary / "keyboard/summary.json"), "different screen configuration")
    virtual = sum(keyboard_path(matrix / row["case"], row["requested"], "offscreen") for row in specs)
    frames = hashes(secondary / "all-frames.sha256")
    images = list(matrix.glob("*/*.png"))
    require(virtual == 36 and len(images) == len(frames) == 216 and all(
        frames[p.relative_to(matrix).as_posix()] == sha(p.read_bytes()) for p in images), "followup frames")
    keyboard = hashes(secondary / "tests.sha256")["ux04_keyboard_contract_test"]
    x11 = 0
    for job in (ct, secondary / "xcb", secondary / "managed"):
        require((job / "subject").read_bytes() == followup and not (job / "status").read_text().strip(),
                "different palette subject")
        if job == ct:
            continue
        files = {Path(n).name: v for n, v in hashes(job / "versions.sha256").items()}
        require(files["svut"] == product["svut"] and files["ux04_keyboard_contract_test"] == keyboard and
                files["wide_increment.sv"] == sha((ROOT / "native/tests/fixtures/ux04/wide_increment.sv").read_bytes()),
                "different X11 inputs")
        for w, h in ((800, 560), (1280, 760)):
            path = job / f"{w}x{h}"
            require((path / "exit").read_text().strip() == "0", "incomplete X11 keyboard run")
            x11 += keyboard_path(path, [dict(width=w, height=h, scale=1, name="screen")], "xcb")
    require(x11 == 8, "wrong X11 palette count")
    return {"ctest": len(tests), "offscreen": virtual, "xcb": x11}
