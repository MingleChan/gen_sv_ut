#!/usr/bin/env python3
"""Strictly compare SVUT Studio fixture PNGs at their original logical raster size.

Example:
  python visual_pixel_diff.py DESIGN_PNG_DIR ACTUAL_PNG_DIR OUT_DIR \
    --pair 01-overview:overview --pair 02-ports:ports
  python visual_pixel_diff.py DESIGN_PNG_DIR ALIGNED_PNG_DIR OUT_DIR --mask-json masks.json

With --pair omitted, use PNG stems present in both directories. Refuses to resize
or crop mismatched images. Masks are named in reference coordinates and exclude
content only (e.g. exact timestamp glyph rectangles), never layout or backgrounds.
"""
import argparse
import json
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageStat


def parse_pair(pair):
    first, sep, second = pair.partition(":")
    if not first or (sep and not second):
        raise argparse.ArgumentTypeError("use REFERENCE_STEM[:ACTUAL_STEM]")
    return first, second or first


def compare(ref, act, threshold, included):
    diff = ImageChops.difference(ref, act)
    r, g, b = diff.split()
    maximum = ImageChops.lighter(ImageChops.lighter(r, g), b)
    hist = maximum.histogram(mask=included)
    pixels = sum(hist)
    if not pixels:
        raise ValueError("mask excludes the entire measured area")
    return {
        "pixels": pixels,
        "exact_pct": round(100 * hist[0] / pixels, 3),
        "delta_gt_threshold_pct": round(100 * sum(hist[threshold + 1:]) / pixels, 3),
        "channel_mean_abs": [round(v, 3) for v in ImageStat.Stat(diff, included).mean],
    }, maximum


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("reference_dir", type=Path)
    ap.add_argument("actual_dir", type=Path)
    ap.add_argument("output_dir", type=Path)
    ap.add_argument("--pair", action="append", type=parse_pair)
    ap.add_argument("--mask-json", type=Path, help='{"01-overview": [{"label": "timestamp", "rect": [x0,y0,x1,y1]}]}')
    ap.add_argument("--regions-json", type=Path, help="Report geometry-aligned region metrics alongside the full raster.")
    ap.add_argument("--threshold", type=int, default=16)
    args = ap.parse_args()
    if not 0 <= args.threshold <= 254:
        ap.error("threshold must be between 0 and 254")
    masks = json.loads(args.mask_json.read_text()) if args.mask_json else {}
    region_data = json.loads(args.regions_json.read_text()) if args.regions_json else {}
    by_ref = {p.stem: p for p in args.reference_dir.glob("*.png")}
    by_act = {p.stem: p for p in args.actual_dir.glob("*.png")}
    pairs = args.pair or [(n, n) for n in sorted(set(by_ref) & set(by_act))]
    if not pairs:
        ap.error("no pairs matched")
    args.output_dir.mkdir(parents=True, exist_ok=True)
    report = {"threshold": args.threshold, "pairs": []}
    invalid = False
    for ref_name, act_name in pairs:
        if ref_name not in by_ref or act_name not in by_act:
            report["pairs"].append({"reference": ref_name, "actual": act_name, "error": "missing"})
            invalid = True
            continue
        with Image.open(by_ref[ref_name]) as f:
            ref = f.convert("RGB")
        with Image.open(by_act[act_name]) as f:
            act = f.convert("RGB")
        item = {"reference": ref_name, "actual": act_name, "reference_size": ref.size, "actual_size": act.size}
        report["pairs"].append(item)
        if ref.size != act.size:
            item["error"] = "size mismatch; not compared"
            invalid = True
            continue
        w, h = ref.size
        inclusion = Image.new("L", ref.size, 255)
        item["full"], maximum = compare(ref, act, args.threshold, inclusion)
        item_masks = masks.get(ref_name, [])
        for area in item_masks:
            x0, y0, x1, y1 = area["rect"]
            if not area["label"] or not 0 <= x0 < x1 <= w or not 0 <= y0 < y1 <= h:
                ap.error(f"invalid content mask for {ref_name}: {area}")
            ImageDraw.Draw(inclusion).rectangle((x0, y0, x1 - 1, y1 - 1), fill=0)
        if item_masks:
            item["masked"], maximum = compare(ref, act, args.threshold, inclusion)
            item["excluded_rects"] = item_masks
        wide_or_narrow = { (1320, 780): "wide", (800, 560): "narrow" }.get(ref.size)
        areas = region_data.get(wide_or_narrow, []) + region_data.get(ref_name, [])
        if areas:
            item["regions"] = {}
            for area in areas:
                x0, y0, x1, y1 = area["rect"]
                if not area["label"] or not 0 <= x0 < x1 <= w or not 0 <= y0 < y1 <= h:
                    ap.error(f"invalid region for {ref_name}: {area}")
                box = (x0, y0, x1, y1)
                result, _ = compare(ref.crop(box), act.crop(box), args.threshold, inclusion.crop(box))
                item["regions"][area["label"]] = {"rect": area["rect"], **result}
        # Heatmap red overlays a 30% luminance thumbnail only at differing pixels.
        muted = ref.convert("L").point(lambda x: int(x * 0.3)).convert("RGB")
        changed = ImageChops.multiply(maximum.point(lambda x: 220 if x > args.threshold else 0), inclusion)
        heat = Image.composite(Image.new("RGB", ref.size, (240, 44, 42)), muted, changed)
        side = Image.new("RGB", (3 * w, h))
        for i, panel in enumerate((ref, act, heat)):
            side.paste(panel, (i * w, 0))
        side.save(args.output_dir / f"{ref_name}--{act_name}.png")
    (args.output_dir / "metrics.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    for item in report["pairs"]:
        print(f"{item['reference']:22s} {item['actual']:20s} {item.get('error', item.get('full'))}")
    raise SystemExit(2 if invalid else 0)


if __name__ == "__main__":
    main()
