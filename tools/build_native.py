"""Build SVUT Studio and its CLI. See docs/NATIVE_QUICKSTART.md for prerequisites."""
import argparse
import importlib.util
import os
import platform
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import urllib.request

from package_native import EL7_XCB, ROOT, SOURCES, digest


def run(*args):
    print("+", *args, flush=True)
    subprocess.run(args, cwd=ROOT, check=True)


def qt_source(version, archive, work):
    name = f"qtbase-everywhere-src-{version}.tar.xz"
    if archive:
        return archive
    archive = work / name
    if not archive.exists():
        url = f"https://download.qt.io/archive/qt/{version.rsplit('.', 1)[0]}/{version}/submodules/{name}"
        print("Downloading", url, flush=True)
        with tempfile.TemporaryDirectory(dir=work) as tmp:
            download = Path(tmp) / name
            with urllib.request.urlopen(url, timeout=90) as response, download.open("wb") as out:
                shutil.copyfileobj(response, out)
            if digest(download) != SOURCES[version]:
                raise ValueError(f"Qt {version} download failed SHA256 check")
            download.replace(archive)
    elif digest(archive) != SOURCES[version]:
        raise ValueError(f"Unexpected SHA256 for {archive}")
    return archive


def find_crt():
    finder = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    vs = subprocess.check_output([
        finder, "-latest", "-products", "*", "-version", "[17.0,18.0)", "-utf8",
        "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
        "-property", "installationPath"], encoding="utf8").strip()
    if vs:
        dirs = Path(vs).glob("VC/Redist/MSVC/*/x64/Microsoft.VC143.CRT")
        return max(dirs, key=lambda p: p.parts[-3], default=None)


def check_qt(qt, version):
    header = qt / "include/QtCore/qtcoreversion.h"
    if f'QTCORE_VERSION_STR "{version}"' not in header.read_text():
        raise ValueError(f"Expected Qt {version} in {qt}")


def check_cmake():
    banner = subprocess.check_output(["cmake", "--version"], text=True).splitlines()[0]
    version = re.match(r"cmake version (\d+)\.(\d+)", banner)
    if not version or tuple(map(int, version.groups())) < (3, 23):
        raise ValueError(f"CMake >= 3.23 required, found {banner}")
    print(banner, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", nargs="?", default="centos7", choices=["dev", "msvc", "mingw", "centos7"],
                        help="Linux development, Windows VS2022, Linux to Windows, or CentOS 7 (default)")
    parser.add_argument("--qt", type=Path, help="target Qt prefix (CentOS 7 builds qtbase if omitted)")
    parser.add_argument("--qt-source", type=Path, help="local qtbase tar.xz instead of downloading")
    parser.add_argument("--host-qt", type=Path, help="Linux Qt host-tools prefix for MinGW")
    parser.add_argument("--runtime", type=Path, help="VC143.CRT directory or target usr tree")
    parser.add_argument("--work", type=Path, default=ROOT / ".work/native", help="parent of target directories")
    parser.add_argument("-j", "--jobs", type=int, default=2)
    parser.add_argument("--check", action="store_true", help="check prerequisites without downloading or building")
    parser.add_argument("--candidate", action="store_true",
                        help="build a revision-specific archive from a clean Git checkout")
    args = parser.parse_args()
    target = args.target
    cross = target == "mingw"
    if args.candidate and target == "dev":
        parser.error("--candidate requires a packaging target")
    if sys.version_info < (3, 12) or args.jobs < 1:
        parser.error("Python >= 3.12 and --jobs >= 1 required")
    if (target == "msvc" and os.name != "nt") or (target != "msvc" and sys.platform != "linux"):
        parser.error("Use Windows for msvc and Linux for dev, mingw or centos7")
    if target in ("msvc", "mingw") and not args.qt:
        parser.error("--qt is required for Windows packages")
    host_cmake = None
    if cross and args.host_qt:
        for relative in ("lib/cmake", "lib/x86_64-linux-gnu/cmake"):
            possible = args.host_qt.resolve() / relative
            if (possible / "Qt6CoreTools/Qt6CoreToolsConfig.cmake").is_file():
                host_cmake = possible
                break
    if cross and not host_cmake:
        parser.error("mingw requires --host-qt pointing to a Linux Qt host-tools prefix")
    if target in ("msvc", "mingw") and not importlib.util.find_spec("pefile"):
        parser.error("Install pefile==2024.8.26 in this Python environment")
    required = ["cmake", "ctest"]
    if args.candidate:
        required.append("git")
    if target != "msvc":
        required.append("ninja")
    if cross:
        required.extend("x86_64-w64-mingw32-" + tool for tool in ("g++-posix", "windres", "strip"))
    if target == "centos7":
        if platform.machine() != "x86_64" or os.confstr("CS_GNU_LIBC_VERSION") != "glibc 2.17":
            parser.error("Use CentOS 7 x86_64 with glibc 2.17. For modern Linux development use dev.")
        compiler = Path("/opt/rh/devtoolset-10/root/usr/bin")
        if not (compiler / "g++").is_file():
            parser.error("Install devtoolset-10-gcc-c++ on CentOS 7")
        os.environ["PATH"] = str(compiler) + os.pathsep + os.environ["PATH"]
        os.environ.update(CC=str(compiler / "gcc"), CXX=str(compiler / "g++"))
        if not args.qt:
            required.extend(["realpath", "tar", "xz", "perl", "pkg-config", "gcc", "g++", "sha256sum"])
        required.extend(["bash", "make", "readelf", "strip", "patchelf"])
        if not os.environ.get("DISPLAY"):
            required.extend(["xvfb-run", "Xvfb", "xauth"])
    missing = [tool for tool in required if not shutil.which(tool)]
    if missing:
        parser.error("Missing tools: " + ", ".join(missing))

    check_cmake()
    revision = None
    if args.candidate:
        if subprocess.check_output(["git", "status", "--porcelain", "--untracked-files=all"], cwd=ROOT).strip():
            raise ValueError("Candidate packages require a clean Git checkout, including no untracked inputs")
        revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    work = args.work.resolve() / (f"{target}-{revision[:12]}" if revision else target)
    build, install, dist = work / "build", work / "install", work / "dist"
    qt = args.qt.resolve() if args.qt else None
    jobs = str(args.jobs)
    if target != "dev":
        runtime = args.runtime or (find_crt() if target == "msvc" else Path("/usr"))
        if not runtime or not runtime.is_dir():
            parser.error("Supply a valid --runtime directory")
        version = "6.5.3" if target == "centos7" else "6.8.3"
        if target == "centos7":
            for name in [*(f"lib64/{soname}" for soname in EL7_XCB), *EL7_XCB.values()]:
                if not (runtime / name).is_file():
                    parser.error(f"Missing EL7 XCB runtime or license: {runtime / name}")
            if not qt:
                run("pkg-config", "--print-errors", "--exists", "fontconfig", "freetype2", "libpng",
                    "xcb", "xcb-cursor", "xcb-image", "xcb-keysyms", "xcb-renderutil", "xcb-icccm",
                    "xkbcommon-x11")
        if args.qt_source and digest(args.qt_source) != SOURCES[version]:
            parser.error(f"Expected original Qt {version} source")
        if qt:
            check_qt(qt, version)
    if args.check:
        if target == "centos7":
            run("g++", "--version")
        print("Prerequisite checks passed for", target)
        return
    work.mkdir(parents=True, exist_ok=True)
    if target != "dev":
        source = qt_source(version, args.qt_source, work)
        if not qt:
            os.environ["JOBS"] = jobs
            run("bash", "tools/build-qt-el7.sh", source.resolve(), work)
            qt = work / "qt"
            check_qt(qt, version)

    preset = {"msvc": "windows-x64", "centos7": "el7"}.get(target, "release")
    options = ["-DSVUT_GUI=ON"]
    if qt:
        options.append(f"-DCMAKE_PREFIX_PATH={qt}")
        if target != "dev":
            options.append(f"-DQt6_DIR={qt}/lib/cmake/Qt6")
    if target == "msvc":
        os.environ["PATH"] = str(qt / "bin") + os.pathsep + os.environ["PATH"]
    if cross:
        host = args.host_qt.resolve()
        options.extend(["-DCMAKE_SYSTEM_NAME=Windows", "-DCMAKE_SYSTEM_PROCESSOR=x86_64",
                        "-DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix",
                        "-DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres",
                        f"-DQT_HOST_PATH={host}", f"-DQT_HOST_PATH_CMAKE_DIR={host_cmake}",
                        "-DBUILD_TESTING=OFF"])
    else:
        options.extend(["-DBUILD_TESTING=ON", f"-DPython3_EXECUTABLE={sys.executable}"])
    run("cmake", "--preset", preset, "-B", build, *options)
    run("cmake", "--build", build, "--config", "Release", "--parallel", jobs)
    if not cross:
        run("ctest", "--test-dir", build, "-C", "Release", "--no-tests=error", "--output-on-failure")
    strip = ["--strip"] if target in ("centos7", "mingw") else []
    run("cmake", "--install", build, "--config", "Release", *strip, "--prefix", install)
    if target == "dev":
        print("Development install:", install)
        return

    package = "el7" if target == "centos7" else target
    provenance = []
    if revision:
        # The compiler/version is written by CMake to a separate description
        # even with generator-specific compiler settings.
        comp = sorted((build / "CMakeFiles").glob("*/CMakeCXXCompiler.cmake"))
        if not comp:
            raise ValueError("Cannot locate the CMake C++ compiler report")
        description = comp[-1].read_text(encoding="utf8")
        details = []
        for param in ("ID", "VERSION"):
            value = re.search(fr'set\(CMAKE_CXX_COMPILER_{param} "([^"]+)"\)', description)
            if not value:
                raise ValueError("Missing CMake C++ compiler identity")
            details.append(value[1])
        provenance = ["--candidate", "--source-commit", revision, "--compiler-id", " ".join(details)]
    run(sys.executable, "tools/package_native.py", "--target", package, "--install", install,
        "--qt", qt, "--qt-source", source.resolve(), "--runtime", runtime.resolve(), "--output", dist, *provenance)
    suffix = "linux-x86_64-el7.tar.gz" if target == "centos7" else f"windows-x64-{target}.zip"
    prefix = f"gen_sv_ut-v2-candidate-{revision[:12]}-" if revision else "gen_sv_ut-preview-"
    archive = dist / (prefix + suffix)
    checksum = dist / (archive.name + ".sha256")
    if checksum.read_text().split() != [digest(archive), archive.name]:
        raise ValueError(f"Invalid checksum for {archive}")
    if cross:
        print("Cross-build only. Run package_smoke.py and GUI checks on Windows.")
    else:
        display = ["xvfb-run", "-a"] if target == "centos7" and not os.environ.get("DISPLAY") else []
        run(*display, sys.executable, "native/tests/package_smoke.py", archive)
    print("Archive:", archive)
    print("Checksum:", checksum)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        sys.exit(f"Build failed: {exc}")
