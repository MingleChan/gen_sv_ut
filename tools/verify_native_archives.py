"""Read-only verification of paired legacy preview or revisioned V2 archives."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import tarfile
import zipfile


PACKAGES = {
    "gen_sv_ut-preview-linux-x86_64-el7.tar.gz": ("el7", "6.5.3"),
    "gen_sv_ut-preview-windows-x64-mingw.zip": ("mingw", "6.8.3"),
}
CANDIDATE = re.compile(r"gen_sv_ut-v2-candidate-([0-9a-f]{12})-(linux-x86_64-el7\.tar\.gz|windows-x64-mingw\.zip)")
XCB_PRIVATE = {
    "libxcb-cursor.so.0", "libxcb-icccm.so.4", "libxcb-image.so.0", "libxcb-keysyms.so.1",
    "libxcb-render-util.so.0", "libxcb-util.so.1",
}


def manifest(data):
    entries = {}
    for line in data.decode("utf-8").splitlines():
        match = re.fullmatch(r"([0-9a-f]{64})  (.+)", line)
        if not match or match[2] in entries:
            raise ValueError("invalid SHA256SUMS line or duplicate name")
        entries[match[2]] = match[1]
    return entries


def sha256(stream):
    digest = hashlib.sha256()
    for chunk in iter(lambda: stream.read(1024 * 1024), b""):
        digest.update(chunk)
    return digest.hexdigest()


def verify(path, checksum, target, qt, candidate=None):
    with path.open("rb") as stream:
        if sha256(stream) != checksum:
            raise ValueError(f"{path.name} SHA256 mismatch")
    windows = target in ("mingw","msvc")
    root = path.name.removesuffix(".zip" if windows else ".tar.gz")
    hashes = {}
    metadata = {}
    archive = zipfile.ZipFile(path) if windows else tarfile.open(path, "r:gz")
    with archive:
        items = archive.infolist() if windows else archive
        for item in items:
            name = item.filename if windows else item.name
            member = PurePosixPath(name)
            if (not member.parts or member.parts[0] != root or ".." in member.parts
                    or "\\" in name or ":" in name):
                raise ValueError(f"unexpected path {name}")
            if windows and (item.external_attr >> 16) & 0o170000 == 0o120000:
                raise ValueError(f"unexpected link {name}")
            is_dir = item.is_dir() if windows else item.isdir()
            if is_dir:
                continue
            if not windows and not item.isfile():
                raise ValueError(f"unexpected entry {name}")
            key = member.relative_to(root).as_posix()
            if key in hashes or key in metadata:
                raise ValueError(f"duplicate entry {key}")
            with (archive.open(item) if windows else archive.extractfile(item)) as f:
                if key in ("SHA256SUMS", "dependencies.json"):
                    metadata[key] = f.read()
                else:
                    hashes[key] = sha256(f)
    hashes["dependencies.json"] = hashlib.sha256(metadata["dependencies.json"]).hexdigest()
    if hashes != manifest(metadata["SHA256SUMS"]):
        raise ValueError(f"{path.name} internal file list or SHA256 mismatch")
    deps = json.loads(metadata["dependencies.json"])
    edition = "UVS" if "-uvs-" in path.name else "OPEN"
    if deps.get("edition", "OPEN") != edition:
        raise ValueError("edition mismatch")
    if "edition" in deps and hashes.get("share/svut/edition.txt") != hashlib.sha256((edition+"\n").encode()).hexdigest():
        raise ValueError("missing or invalid edition marker")
    if (deps["target"], deps["qt"]) != (target, qt):
        raise ValueError(f"{path.name} target or Qt version mismatch")
    source = deps.get("source_commit")
    if candidate and (not isinstance(source, str) or not re.fullmatch(r"[0-9a-f]{40}", source)
                      or source[:12] != candidate or not deps.get("compiler_id")
                      or not re.fullmatch(r"[0-9a-f]{64}", deps.get("qt_source_sha256", ""))):
        raise ValueError(f"{path.name} missing or inconsistent candidate provenance")
    required = {"bin/svut", "bin/svut-studio"}
    if windows:
        required = {name + ".exe" for name in required} | {"plugins/platforms/qwindows.dll"}
    else:
        required.update({"verify-el7.sh", "plugins/platforms/libqxcb.so"})
        if candidate:
            if set(deps.get("xcb_private", [])) != XCB_PRIVATE:
                raise ValueError("missing private XCB metadata")
            required.update(f"lib/{lib}" for lib in XCB_PRIVATE)
    if required - hashes.keys():
        raise ValueError(f"missing files {sorted(required - hashes.keys())}")
    print(f"OK {path.name}  Qt {qt}  {len(hashes)} files verified"
          + (f"  Git {source}" if source else ""))
    return source


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="directory with SHA256SUMS and both archives")
    parser.add_argument("--source-commit", help="reject packages not built from this full Git SHA")
    args = parser.parse_args()
    directory = args.directory
    sums = manifest((directory / "SHA256SUMS").read_bytes())
    labels = {"-uvs-" in name for name in sums}
    if len(labels) > 1:
        raise ValueError("mixed backend editions")
    physical = {name.replace("-uvs-", "-").replace("x64-msvc", "x64-mingw"): name for name in sums}
    if len(physical) != len(sums):
        raise ValueError("duplicate platform")
    sums = {label: sums[file] for label, file in physical.items()}

    def check(name, target, qt, rev=None):
        file = physical[name]
        if "x64-msvc" in file:
            target = "msvc"
        return verify(directory / file, sums[name], target, qt, rev)
    if sums.keys() == PACKAGES.keys() and not args.source_commit:
        for name, (target, qt) in PACKAGES.items():
            check(name, target, qt)
        return
    matches = {name: CANDIDATE.fullmatch(name) for name in sums}
    if len(matches) != 2 or not all(matches.values()):
        raise ValueError("expected exactly the paired CentOS 7 and Windows x64 archives")
    if {m[2] for m in matches.values()} != {"linux-x86_64-el7.tar.gz", "windows-x64-mingw.zip"}:
        raise ValueError("expected one candidate per platform")
    revisions = set()
    for name, match in matches.items():
        target, qt = PACKAGES["gen_sv_ut-preview-" + match[2]]
        revisions.add(check(name, target, qt, match[1]))
    if len(revisions) != 1 or (args.source_commit and revisions != {args.source_commit}):
        raise ValueError("candidate pair source revisions differ")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, tarfile.TarError, zipfile.BadZipFile) as exc:
        raise SystemExit(f"FAIL: {exc}")
