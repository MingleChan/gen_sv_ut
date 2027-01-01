"""Stage only runtime files. Audit every binary before creating a preview archive."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
# Unmodified upstream qtbase-everywhere-src archives from download.qt.io.
SOURCES = {
    "6.5.3": "df2f4a230be4ea04f9798f2c19ab1413a3b8ec6a80bef359f50284235307b546",
    "6.8.3": "56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80",
}
EL7_SYSTEM = set("""
    ld-linux-x86-64.so.2 libc.so.6 libm.so.6 libdl.so.2 libgcc_s.so.1 libstdc++.so.6
    libpthread.so.0 librt.so.1 libz.so.1 libfontconfig.so.1 libfreetype.so.6 libpng15.so.15
    libxcb.so.1
    libxcb-randr.so.0 libxcb-render.so.0 libxcb-shape.so.0 libxcb-shm.so.0 libxcb-sync.so.1
    libxcb-xfixes.so.0 libxcb-xkb.so.1 libxkbcommon-x11.so.0 libxkbcommon.so.0
""".split())
# None of these extras is part of the approved offline system baseline. In
# particular a build host with the GUI -devel RPMs installed masks their absence.
EL7_XCB = {
    "libxcb-cursor.so.0": "share/licenses/xcb-util-cursor-0.1.2/COPYING",
    "libxcb-icccm.so.4": "share/doc/xcb-util-wm-0.4.1/COPYING",
    "libxcb-image.so.0": "share/doc/xcb-util-image-0.4.0/COPYING",
    "libxcb-keysyms.so.1": "share/doc/xcb-util-keysyms-0.4.0/COPYING",
    "libxcb-render-util.so.0": "share/doc/xcb-util-renderutil-0.3.9/COPYING",
    "libxcb-util.so.1": "share/doc/xcb-util-0.4.0/COPYING",
}
WINDOWS_SYSTEM = {name + ".dll" for name in """
    advapi32 authz bcrypt cfgmgr32 comctl32 comdlg32 crypt32 d3d9 d3d11 d3d12 dcomp
    dnsapi dwmapi dwrite dxgi gdi32 imm32 iphlpapi kernel32 mpr msvcrt netapi32 ntdll
    ole32 oleaut32 opengl32 powrprof rpcrt4 secur32 setupapi shcore shell32 shlwapi
    uiautomationcore user32 userenv uxtheme version winmm ws2_32 wtsapi32
""".split()}


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def copy(src, dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dst)
    dst.chmod(0o755 if os.access(src, os.X_OK) else 0o644)


def qt_notices(args, licenses):
    source = args.qt_source
    digest_value = digest(source)
    version = next((k for k, v in SOURCES.items() if v == digest_value), None)
    if not version:
        raise ValueError("Unexpected Qt source SHA256")
    header = (args.qt / "include/QtCore/qtcoreversion.h").read_text()
    if f'QTCORE_VERSION_STR "{version}"' not in header:
        raise ValueError("Qt headers and source version differ")
    base = licenses / "Qt"
    # Keep upstream attributions with their relative license file locations.
    with tarfile.open(source, "r|xz") as tar:
        for item in tar:
            if not item.isfile():
                continue
            rel = Path(item.name).relative_to(f"qtbase-everywhere-src-{version}")
            if ".." in rel.parts or "\\" in item.name or ":" in item.name:
                raise ValueError("Invalid Qt archive path")
            if rel.parts[0] == "LICENSES" or (rel.parts[0] == "src" and
                    re.search(r"licen[cs]e|copying|copyright|qt_attribution\.json", rel.name, re.I)):
                out = base / rel
                out.parent.mkdir(parents=True, exist_ok=True)
                out.write_bytes(tar.extractfile(item).read())
    for file in ["LICENSES/LGPL-3.0-only.txt", "LICENSES/GPL-3.0-only.txt",
                 "src/3rdparty/pcre2/qt_attribution.json"]:
        if not (base / file).is_file():
            raise ValueError(f"Missing Qt license or attribution: {file}")
    filename = f"qtbase-everywhere-src-{version}.tar.xz"
    (licenses / "Qt.txt").write_text(
        f"Uses Qt {version} (The Qt Company and contributors), dynamically linked under LGPLv3.\n"
        "See Qt/LICENSES and Qt/src for terms and third-party notices. You may replace the\n"
        "shared Qt libraries and plugins with ABI-compatible modified builds and reverse engineer\n"
        "the application to debug modifications to those libraries as provided by LGPLv3.\n"
        f"Unmodified source companion: {filename}\nSHA256 {digest_value}\n"
        f"https://download.qt.io/archive/qt/{version.rsplit('.',1)[0]}/{version}/submodules/{filename}\n",
        encoding="utf8")
    companion = args.output / filename
    if not companion.exists():
        copy(source, companion)
    if digest(companion) != digest_value:
        raise ValueError("Wrong source companion in output directory")
    return version


def linux(args, stage):
    lib = stage / "lib"
    platform = "plugins/platforms/libqxcb.so"
    copy(args.qt / platform, stage / platform)
    for soname, notice in EL7_XCB.items():
        copy(args.runtime / "lib64" / soname, lib / soname)
        copy(args.runtime / notice, stage / "licenses" / f"{Path(notice).parent.name}.txt")
    names = ["Core", "Gui", "Widgets", "XcbQpa"]
    gui = subprocess.check_output(["readelf", "-Wd", stage / "bin/svut-studio"])
    if b"libQt6Concurrent.so.6" in gui:
        names.append("Concurrent")
    for name in names:
        file = f"libQt6{name}.so.6"
        copy(args.qt / "lib" / file, lib / file)

    imports = {}
    files = [p for folder in ["bin", "lib", "plugins"] for p in (stage / folder).rglob("*")
             if p.is_file()]
    for path in sorted(files):
        rel = path.relative_to(stage).as_posix()
        subprocess.run(["strip", "--strip-unneeded", path], check=True)
        if path.name != "svut":
            rpath = {"bin": "$ORIGIN/../lib", "lib": "$ORIGIN", "plugins": "$ORIGIN/../../lib"}
            # DT_RPATH gives this executable priority over EDA's LD_LIBRARY_PATH.
            subprocess.run(["patchelf", "--force-rpath", "--set-rpath", rpath[rel.split("/")[0]], path],
                           check=True)
        info = subprocess.check_output(["readelf", "-Wd", path], text=True, env={**os.environ, "LC_ALL": "C"})
        imports[rel] = sorted(re.findall(r"\(NEEDED\).*?\[(.*?)\]", info))
        if path.name == "svut" and ("libQt" in info or "RPATH" in info or "RUNPATH" in info):
            raise ValueError("CLI must run without Qt and private search paths")
        for dep in imports[rel]:
            if dep not in EL7_SYSTEM and (Path(dep).name != dep or not (lib / dep).is_file()):
                raise ValueError(f"{rel}: unresolved dependency {dep}")
        if path.name in EL7_XCB and f"[{path.name}]" not in next(
                (line for line in info.splitlines() if "(SONAME)" in line), ""):
            raise ValueError(f"{rel}: incorrect or missing SONAME")
    subprocess.run(["bash", ROOT / "tools/check-el7-abi.sh", *sorted(files)], check=True)
    return imports


def windows(args, stage):
    import pefile
    platform = "plugins/platforms/qwindows.dll"
    copy(args.qt / platform, stage / platform)
    if args.target == "mingw":
        for name in ["gcc-mingw-w64-base", "mingw-w64-common"]:
            copy(args.runtime / "share/doc" / name / "copyright", stage / f"licenses/{name}.txt")
    else:
        (stage / "licenses/MSVC.txt").write_text(
            "Includes Microsoft Visual C++ redistributable runtime components, copyright Microsoft.\n"
            "Distribution is subject to the Microsoft Visual Studio license and REDIST list.\n",
            encoding="utf8")

    todo = [stage / platform, *sorted((stage / "bin").glob("*.exe"))]
    imports, exports, required = {}, {}, []
    while todo:
        path = todo.pop()
        rel = path.relative_to(stage).as_posix()
        # Qt6Widgets exports more than pefile's default limit of 8192.
        with pefile.PE(str(path), fast_load=True, max_symbol_exports=65536) as pe:
            if pe.FILE_HEADER.Machine != 0x8664 or pe.OPTIONAL_HEADER.Magic != 0x20B:
                raise ValueError(f"{rel} is not a PE32+ x64 binary")
            if path.suffix == ".exe" and pe.OPTIONAL_HEADER.Subsystem != (2 if path.name == "svut-studio.exe" else 3):
                raise ValueError(f"Incorrect Windows subsystem for {rel}")
            pe.parse_data_directories(directories=[0, 1, 13])  # exports, imports, delay imports
            if hasattr(pe, "DIRECTORY_ENTRY_EXPORT"):
                table = pe.DIRECTORY_ENTRY_EXPORT
                names = {s.name for s in table.symbols if s.name is not None}
                if len(names) != table.struct.NumberOfNames:
                    raise ValueError(f"Incomplete export table in {rel}")
                exports[path.name.lower()] = names | {s.ordinal for s in table.symbols}
            imports[rel] = []
            for table in ["DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT"]:
                for entry in getattr(pe, table, []):
                    dep = entry.dll.decode("ascii")
                    key = dep.lower()
                    imports[rel].append(dep)
                    if key in WINDOWS_SYSTEM or key.startswith(("api-ms-win-", "ext-ms-win-")):
                        continue
                    if not re.fullmatch(r"[\w+.-]+\.dll", dep, re.ASCII | re.I):
                        raise ValueError(f"{rel}: invalid DLL name {dep}")
                    if key.startswith("qt6"):
                        if path.name == "svut.exe":
                            raise ValueError("CLI must run without Qt")
                        src = args.qt / "bin" / dep
                    elif args.target == "msvc" and re.fullmatch(r"(msvcp|vcruntime|concrt)140(_\w+)?\.dll", key):
                        src = args.runtime / dep
                    elif args.target == "mingw" and key in {
                            "libstdc++-6.dll", "libgcc_s_seh-1.dll", "libwinpthread-1.dll", "libatomic-1.dll"}:
                        src, = args.runtime.rglob(key)
                    else:
                        raise ValueError(f"{rel}: unexpected DLL {dep}")
                    required.append((rel, key, {s.name or s.ordinal for s in entry.imports}))
                    dest = stage / "bin" / dep
                    if not dest.exists():
                        copy(src, dest)
                        if args.target == "mingw" and not key.startswith("qt6"):
                            subprocess.run(["x86_64-w64-mingw32-strip", "--strip-debug", dest], check=True)
                        todo.append(dest)
    for rel, dep, symbols in required:
        missing = symbols - exports[dep]
        if missing:
            raise ValueError(f"{rel}: {dep} missing export {next(iter(missing))}")
    return imports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--edition", choices=("open","uvs"), default="open")
    parser.add_argument("--target", required=True, choices=("el7", "mingw", "msvc"))
    for opt in ["install", "qt", "qt-source", "runtime", "output"]:
        parser.add_argument("--" + opt, required=True, type=Path)
    parser.add_argument("--source-commit", help="40-digit Git revision of the build snapshot")
    parser.add_argument("--candidate", action="store_true",
                        help="emit a revision-specific candidate, not an unversioned preview")
    parser.add_argument("--compiler-id", help="compiler name and version for candidate metadata")
    args = parser.parse_args()
    if args.source_commit and not re.fullmatch(r"[0-9a-f]{40}", args.source_commit):
        parser.error("--source-commit must be a full lowercase Git SHA")
    if args.candidate and (not args.source_commit or not args.compiler_id):
        parser.error("--candidate requires --source-commit and --compiler-id")
    if args.compiler_id and not re.fullmatch(r"[A-Za-z0-9 ._+()/:-]{1,100}", args.compiler_id):
        parser.error("--compiler-id must be a short single-line compiler identifier")
    win = args.target != "el7"
    head = f"gen_sv_ut-v2-candidate-{args.source_commit[:12]}-" if args.candidate else "gen_sv_ut-preview-"
    marker = args.install / "share/svut/edition.txt"
    if marker.read_text(encoding="ascii").strip() != args.edition.upper():
        parser.error("Installed edition differs from requested package")
    if args.edition == "uvs":
        head += "uvs-"
    name = head + ("windows-x64-" + args.target if win else "linux-x86_64-el7")
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output) as tmp:
        stage = Path(tmp) / name
        for exe in ["svut", "svut-studio"]:
            file = "bin/" + exe + (".exe" if win else "")
            copy(args.install / file, stage / file)
        for file in ["JSON-LICENSE.txt", "PicoSHA2-LICENSE.txt"]:
            copy(args.install / "licenses" / file, stage / "licenses" / file)
        version = qt_notices(args, stage / "licenses")
        imports = (windows if win else linux)(args, stage)
        (stage / "bin/qt.conf").write_text("[Paths]\nPrefix=..\nPlugins=plugins\n", encoding="ascii")
        (stage / "share/svut").mkdir(parents=True, exist_ok=True)
        (stage / "share/svut/edition.txt").write_bytes((args.edition.upper() + "\n").encode("ascii"))
        for sample in ("rtl/rv_slice.v", "rm/rv_slice.sv"):
            copy(ROOT / "examples/own_dut" / sample, stage / "examples" / sample)
        copy(ROOT / "docs/OFFLINE_EDITIONS.md", stage / "OFFLINE_EDITIONS.md")
        copy(ROOT / "examples/increment.sv", stage / "examples/increment.sv")
        copy(ROOT / "docs/NATIVE_PACKAGE.md", stage / "README.md")
        if not win:
            copy(ROOT / "tools/verify-el7.sh", stage / "verify-el7.sh")
        metadata = {
            "edition": args.edition.upper(), "arch": "x86_64",
            "protocol_tools": (["uvs", "uvd"] if args.edition == "uvs" else
                               ["verilator", "verilator_coverage", "make", "c++", "iverilog", "vvp"]),
            "network_required": False, "protocol_python_required": False,
            "target": args.target, "qt": version, "imports": imports,
            "qt_source_sha256": digest(args.qt_source),
        }
        if not win:
            metadata["system_needed"] = sorted(EL7_SYSTEM & {dep for needed in imports.values() for dep in needed})
            metadata["xcb_private"] = sorted(EL7_XCB)
        if args.source_commit:
            metadata["source_commit"] = args.source_commit
        if args.compiler_id:
            metadata["compiler_id"] = args.compiler_id
        (stage / "dependencies.json").write_text(json.dumps(metadata, sort_keys=True, indent=2) + "\n",
                                                 encoding="utf8")
        manifest = "".join(f"{digest(p)}  {p.relative_to(stage).as_posix()}\n"
                           for p in sorted(stage.rglob("*")) if p.is_file())
        (stage / "SHA256SUMS").write_bytes(manifest.encode())
        archive = Path(shutil.make_archive(str(Path(tmp) / name), "zip" if win else "gztar", tmp, name))
        final = args.output / archive.name
        archive.replace(final)
        line = f"{digest(final)}  {final.name}\n"
        (args.output / (final.name + ".sha256")).write_bytes(line.encode())
        print(line, end="")


if __name__ == "__main__":
    main()
