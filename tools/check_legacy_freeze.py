"""Check the immutable B02 Python generator and template inventory."""
import argparse
import hashlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "tools/legacy-freeze.sha256"


def sources(root):
    paths = [root / "gen_sv_ut.py"]
    for folder, suffix in (("core", ".py"), ("gui", ".py"), ("templates", ".tpl")):
        paths.extend((root / folder).rglob("*" + suffix))
    # Ignore checkout line-ending conversion, not changes in source text.
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes().replace(b"\r\n", b"\n")).hexdigest()
            for p in paths if p.is_file() and not p.is_symlink()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT, help="compare a separate checkout")
    expected = {}
    for line in MANIFEST.read_text(encoding="utf8").splitlines():
        digest, relative = line.split("  ", 1)
        if relative in expected:
            raise SystemExit(f"Duplicate frozen path in manifest: {relative}")
        expected[relative] = digest
    actual = sources(parser.parse_args().root)
    difference = []
    for key in sorted(set(actual) | set(expected)):
        if actual.get(key) != expected.get(key):
            reason = "new source" if key not in expected else "missing source" if key not in actual else "content changed"
            difference.append(f"{reason}: {key}")
    if difference:
        raise SystemExit("Frozen Python baseline differs; use the C++ native path for new features.\n"
                         + "\n".join(difference))
    print(f"Frozen Python generator and template snapshot: {len(expected)} sources match")


if __name__ == "__main__":
    main()
