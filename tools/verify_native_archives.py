"""Read-only verification of the two R3 archives on the transfer machine."""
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


def verify(path, checksum, target, qt):
    with path.open("rb") as stream:
        if sha256(stream) != checksum:
            raise ValueError(f"{path.name} SHA256 mismatch")
    windows = target == "mingw"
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
    if (deps["target"], deps["qt"]) != (target, qt):
        raise ValueError(f"{path.name} target or Qt version mismatch")
    required = {"bin/gen_sv_ut", "bin/gen_sv_ut_gui"}
    if windows:
        required = {name + ".exe" for name in required} | {"plugins/platforms/qwindows.dll"}
    else:
        required.update({"verify-el7.sh", "plugins/platforms/libqxcb.so"})
    if required - hashes.keys():
        raise ValueError(f"missing files {sorted(required - hashes.keys())}")
    print(f"OK {path.name}  Qt {qt}  {len(hashes)} files verified")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="directory with SHA256SUMS and both archives")
    directory = parser.parse_args().directory
    sums = manifest((directory / "SHA256SUMS").read_bytes())
    if sums.keys() != PACKAGES.keys():
        raise ValueError("expected exactly the R3 CentOS 7 and Windows MinGW archives")
    for name, (target, qt) in PACKAGES.items():
        verify(directory / name, sums[name], target, qt)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, tarfile.TarError, zipfile.BadZipFile) as exc:
        raise SystemExit(f"FAIL: {exc}")
