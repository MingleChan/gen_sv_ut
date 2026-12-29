"""P7 regression tests. Run only in temporary projects with mock UVS processes."""
import os
import re
from pathlib import Path
import shutil
import signal
import time
import subprocess
import sys
import tempfile

from generation import EXE, ROOT, run

REFERENCE = ROOT/"templates/sim/uvs_tools.py.tpl"


def invoke(folder, *args, ok=True, **env):
    p = subprocess.run(args, cwd=folder, text=True, encoding="utf8", stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, env={**os.environ, **env}, timeout=40)
    if (p.returncode == 0) != ok:
        raise AssertionError((args, p.returncode, p.stdout[-3000:]))
    return p.stdout


def executable(path, body):
    path.write_text("#!/bin/sh\nset -eu\n" + body + "\n", encoding="utf8")
    path.chmod(0o755)


def reports(sim):
    folder = sim/"log"
    folder.mkdir(exist_ok=True)
    (folder/"regress_summary.log").write_text("JOBS=1, TASKS=1)\n all SEED=1 : FAIL\n")
    (folder/"sim_all_1.log").write_text("[TEST_MGR] Running ALL 2 registered testcases\n"
        "[ERROR] <script>alert('x')</script> & mismatch\n[COVERAGE SUMMARY] IN 50.25% OUT 50.00%\n")
    bits = folder/"regress_all_1.bins"
    block = "BEGIN 2\nIN pin 4 3\nOUT pin 4 3\nEND\n"
    for other in (block.replace("IN pin 4 3", "IN pin 4 6"), "", block.replace("pin", "other"),
                  block.replace("4 3", "4 FF"), block[:-4], block.replace("OUT", "IN")):
        bits.write_text(block+other)
        invoke(sim, sys.executable, REFERENCE, "report", "log")
        expected = (folder/"report.html").read_bytes()
        (folder/"report.html").unlink()
        invoke(sim, EXE, "uvs", "report", "log")
        html = (folder/"report.html").read_bytes()
        # Keep byte-equivalence of coverage/details and format. Only strip the
        # deliberately added judgment attribute, append-only transport column;
        # restore the legacy transport projection at its original position.
        normalized = re.sub(rb' data-judgment="[^"]*"', b"", html)
        normalized = normalized.replace(b"<th>Original summary (not proof)", b"")
        normalized = re.sub(rb'(<tr><td><a href="[^"]+">[^<]+</a><td>[^<]+<td>)[^<]+(<td>.*?<td>.*?)<td>([A-Z_]+)(?=</table>|<tr>)',
                            rb'\1\3\2', normalized, flags=re.S)
        assert normalized == expected.replace(b"\r\n", b"\n")
        assert b"<script>" not in html and b"&lt;script&gt;" in html
    print("HTML and coverage matched for multiple collectors, missing, malformed and incompatible bins")


def freshness(sim, rtl):
    """Even with identical file sizes and mtimes, the executable and tool must still match."""
    exe, tool, stamp = sim/"uvsim", sim/"compiler", sim/".uvs-key"
    executable(tool, """echo built >> attempts
test ! -f noop || exit 0
printf '#!/bin/sh\\necho version=A\\n' > uvsim
chmod +x uvsim
sleep 0.03
# compiler A""")

    def replace(path, old, new):
        stat = path.stat()
        data = path.read_bytes()
        assert old in data and len(old) == len(new)
        path.write_bytes(data.replace(old, new))
        os.utime(path, ns=(stat.st_atime_ns, stat.st_mtime_ns))

    def make(target, builds, ok=True):
        text = invoke(sim, "make", target, "MODE=normal", "UVS=./compiler", SVUT=str(EXE), ok=ok)
        assert len((sim/"attempts").read_text().splitlines()) == builds
        return text

    assert "version=A" in make("all", 1)
    assert "reusing uvsim" in make("all", 1)
    print("Cache validation:", "local revision" if stamp.stat().st_size == 128 else "content digest")
    replace(exe, b"version=A", b"version=B")
    assert "version=B" in make("sim", 1)  # Explicit command-line sim remains simulation only.
    assert "version=A" in make("all", 2)
    replace(tool, b"compiler A", b"compiler B")
    make("all", 3)
    with (sim/"Makefile").open("a") as out:
        out.write("\n# changed recipe\n")
    make("all", 4)
    # A full-digest-only record must also work on filesystems without a local revision.
    stamp.write_bytes(stamp.read_bytes()[:64])
    assert "reusing uvsim" in make("all", 4)
    stamp.write_bytes(stamp.read_bytes()+b"x")
    make("all", 5)
    # Exercise the streaming digest across the 64 KiB chunk boundary.
    with exe.open("ab") as out:
        out.write(b"#"+b"x"*65536+b"A\n")
    make("all", 6)
    replace(rtl, b"din +", b"din -")
    (sim/"noop").touch()
    result = make("all", 7, ok=False)
    assert "fresh executable" in result and "version=A" not in result and not stamp.exists()
    (sim/"noop").unlink()
    make("all", 8)
    print("Same-stat executable/tool changes, Makefile, damaged stamp, no-op compiler and raw make sim passed")


def cache(sim):
    executable(sim/"compiler", """echo compile >>builds
test ! -f fail || exit 7
echo '#!/bin/sh' > uvsim
chmod +x uvsim""")
    stamp = sim/".uvs-key"

    def build(n, *extra, ok=True):
        invoke(sim, "make", "comp", "MODE=normal", "UVS=./compiler", *extra,
               ok=ok, SVUT=str(EXE), PYTHON="false")
        assert len((sim/"builds").read_text().splitlines()) == n

    build(1)
    build(1)
    # Varying LOG_DIR (per-run UUID directories used by the desktop Run page) must NOT invalidate cache.
    build(1, "LOG_DIR=log/run-1111")
    build(1, "LOG_DIR=log/run-2222")
    build(2, "DEFINES=OPT")
    build(2, "DEFINES=OPT", "LOG_DIR=log/run-3333")
    deps = sim.parent/"tb/env"
    child = deps/"sub.svh"
    child.write_text("// first\n/* block comment with `include \"missing.svh\" */\n")
    with (deps/"dut_txn.sv").open("a") as stream:
        stream.write('\n`include "sub.svh"\n')
    build(3)
    build(3, "LOG_DIR=log/run-4444")
    original = child.stat()
    child.write_text("// other\n")
    os.utime(child, ns=(original.st_atime_ns, original.st_mtime_ns))
    build(4)
    # Env var expansion ($VAR / ${VAR}) and # comments in rtl.f must be cached and invalidate on env/file change.
    extra_dir = sim.parent/"rtl/extra_env"
    extra_dir.mkdir(exist_ok=True)
    extra_sv = extra_dir/"helper.sv"
    extra_sv.write_text("module helper_env; endmodule\n")
    rtlf = sim.parent/"rtl/rtl.f"
    orig_rtlf = rtlf.read_text(encoding="utf8")
    rtlf.write_text(orig_rtlf + "\n# env-expanded rtl\n$SVUT_TEST_RTL_DIR/helper.sv\n", encoding="utf8")
    invoke(sim, "make", "comp", "MODE=normal", "UVS=./compiler", "LOG_DIR=log/run-env1",
           SVUT=str(EXE), PYTHON="false", SVUT_TEST_RTL_DIR=str(extra_dir))
    assert len((sim/"builds").read_text().splitlines()) == 5
    invoke(sim, "make", "comp", "MODE=normal", "UVS=./compiler", "LOG_DIR=log/run-env2",
           SVUT=str(EXE), PYTHON="false", SVUT_TEST_RTL_DIR=str(extra_dir))
    assert len((sim/"builds").read_text().splitlines()) == 5
    extra_sv.write_text("module helper_env; wire x; endmodule\n")
    invoke(sim, "make", "comp", "MODE=normal", "UVS=./compiler", "LOG_DIR=log/run-env3",
           SVUT=str(EXE), PYTHON="false", SVUT_TEST_RTL_DIR=str(extra_dir))
    assert len((sim/"builds").read_text().splitlines()) == 6
    rtlf.write_text(orig_rtlf, encoding="utf8")
    build(7)
    with (sim/"uvsim").open("a") as stream:
        stream.write("# replaced\n")
    build(8)
    (sim/"fail").touch()
    build(9, "DEFINES=FAIL", ok=False)
    assert not stamp.exists()
    (sim/"fail").unlink()
    build(10)
    child.write_text("`include HEADER_MACRO\n")
    build(11)
    build(12)
    assert not stamp.exists()
    print("Cache hit, LOG_DIR stability, env-var filelist, command change, nested headers, replacement, failure and unresolved include passed")


def regress(tmp, sim):
    # Keep the frozen Python shell source unchanged and run a disposable
    # native-only copy against the generated Makefile. E02 requires a real
    # fresh physical uvsim publication even when no source graph can prove
    # reuse. The old UVS=true/coverage stub intentionally only simulated a
    # successful rc; adapt ONLY their compiler producer to publish the saved
    # fixture executable anew. Retain every status, concurrency, coverage,
    # ordering and cleanup assertion in the original shell test.
    fixtures = tmp/"templates/sim"
    fixtures.mkdir(parents=True)
    shutil.copyfile(sim/"Makefile", fixtures/"Makefile.tpl")
    (fixtures/"uvs_tools.py.tpl").touch()
    frozen = ROOT/"tests/regress.sh"
    original = frozen.read_bytes()
    script = original.decode()
    startup = "chmod +x uvsim\nfor status in PASS FAIL UNCHECKED ERROR TIMEOUT; do"
    plain = """chmod +x uvsim
cp uvsim fixture_uvsim
cat >mock_plain <<'NATIVE_COMP'
#!/bin/sh
set -eu
cp fixture_uvsim uvsim
chmod +x uvsim
NATIVE_COMP
chmod +x mock_plain
for status in PASS FAIL UNCHECKED ERROR TIMEOUT; do"""
    coverage = "cat >mock_comp <<'EOF'\n#!/bin/sh\nmkdir -p cov/uvs.cdb"
    replacement = "cat >mock_comp <<'EOF'\n#!/bin/sh\nset -eu\ncp fixture_uvsim uvsim\nchmod +x uvsim\nmkdir -p cov/uvs.cdb"
    assert script.count(startup)==script.count("UVS=true REGRESS_COV=0")==script.count(coverage)==1
    script = script.replace(startup, plain).replace("UVS=true REGRESS_COV=0", "UVS=./mock_plain REGRESS_COV=0").replace(coverage, replacement)
    native_fixture = tmp/"native-regress.sh"
    native_fixture.write_text(script, encoding="utf8")
    out = invoke(tmp, "bash", native_fixture, PYTHON="false", SVUT=str(EXE))
    assert frozen.read_bytes()==original
    assert "Regression status tests passed" in out
    executable(sim/"uvsim", """printf '%s\n' '[SVUT_FIELD_V1] CH=default FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION PASS  | DUT: x | TIME: 100' > "$2"
echo 'custom_bad' >> "$2"
case "$SCENARIO" in
  double) echo '[TB_TOP] SIMULATION PASS  |' >> "$2";;
  fail) echo 'SIMULATION FAIL' >> "$2";;
  timeout) echo 'DRAIN TIMEOUT' >> "$2";;
  nonzero) exit 3;;
  selective)
    case "$2" in
      *sim_tc_add_carry_102.log)
        printf '%s\n' '[SCB MISMATCH][ch=ADD] RM txn_id=7 (@ 100) vs DUT out_seq=28 (@ 101)' \
          '[SVUT_FAIL_V1] tc=tc_add_carry seed=102 ch=ADD epoch=1 sample=37 out_seq=28' \
          '[DIFF] dout | EXP: 42 | ACT: 41' '[TB_TOP] SIMULATION FAIL' > "$2";;
    esac
    sleep 0.04;;
esac""")
    args = ["make", "log", "increment", "2", "alpha beta alpha", "1 2 1", "0", "0", "50"]
    run_id = "77777777-7777-7777-7777-777777777777"
    event_args = ["make", "log", "increment", "2", "alpha beta alpha", "1 2 1", "0", "0", "50"]
    captured = invoke(sim, EXE, "uvs", "regress", *event_args, "NEVER", SCENARIO="ok",
                      SVUT=str(EXE), SVUT_RUN_EVENTS=run_id)
    active, finished = set(), set()
    for line in captured.splitlines():
        if not line.startswith("[SVUT_RUN_V1] "):
            continue
        tag, token, action, tc, seed, *verdict = line.split()
        assert token == run_id, line
        pair = (tc, seed)
        if action == "START":
            assert not verdict and pair not in active | finished
            active.add(pair)
            assert len(active) <= 2
        else:
            assert action == "END" and verdict == ["PASS"] and pair in active
            active.remove(pair)
            finished.add(pair)
    assert not active and finished == {("alpha", "1"), ("alpha", "2"), ("beta", "1"), ("beta", "2")}
    assert "[SVUT_RUN_V1]" not in (sim/"log/regress_summary.log").read_text()
    names, seeds = ("tc_add_smoke", "tc_add_carry", "tc_xor_mask"), ("101", "102")
    captured = invoke(sim, EXE, "uvs", "regress", "make", "log", "increment", "2",
                      " ".join(names), " ".join(seeds), "0", "0", "50", "NEVER",
                      ok=False, SCENARIO="selective", SVUT=str(EXE), SVUT_RUN_EVENTS=run_id)
    executing, verdicts, peak = set(), {}, 0
    for line in captured.splitlines():
        if not line.startswith("[SVUT_RUN_V1] "):
            continue
        _, identifier, action, testcase, seed, *state = line.split()
        assert identifier == run_id
        pair = (testcase, seed)
        if action == "START":
            assert pair not in executing and pair not in verdicts
            executing.add(pair)
            peak = max(peak, len(executing))
        else:
            assert action == "END" and pair in executing and len(state) == 1
            executing.remove(pair)
            verdicts[pair] = state[0]
    assert not executing and set(verdicts) == {(tc, seed) for tc in names for seed in seeds}
    assert peak == 2 and list(verdicts.values()).count("PASS") == 5
    assert verdicts[("tc_add_carry", "102")] == "FAIL"
    assert "sample=37" in (sim/"log/sim_tc_add_carry_102.log").read_text()
    print("S9 native scheduler: 3 cases × 2 seeds, peak=2, PASS=5 FAIL=1, exact sample marker=37")

    for scenario, pattern, verdict in [("ok", "bad$", "FAIL"), ("ok", "NEVER", "PASS"),
        ("double", "NEVER", "ERROR"), ("fail", "NEVER", "FAIL"), ("timeout", "NEVER", "TIMEOUT"),
        ("nonzero", "NEVER", "ERROR"), ("ok", "[", "ERROR")]:
        expected = None
        for helper in ([sys.executable, REFERENCE], [EXE, "uvs"]):
            invoke(sim, *helper, "regress", *args, pattern, ok=verdict=="PASS",
                   SCENARIO=scenario, SVUT=str(EXE))
            data = (sim/"log/regress_summary.log").read_bytes()
            assert data.count(b": "+verdict.encode()) == 4
            if expected is not None:
                assert data == expected
            expected = data
    for i, value in [(3,"65"), (4,"../bad"), (5,"1 -2")]:
        bad = args.copy()
        bad[i] = value
        invoke(sim, EXE, "uvs", "regress", *bad, "FAIL", ok=False)
    print("Verdicts, return codes, ordering, concurrency, waves, isolation and invalid options passed")


def interrupted(sim):
    executable(sim/"uvsim", """case "$2" in
  *alpha*) printf '%s\n' '[SVUT_FIELD_V1] CH=default FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION PASS  | DUT: x | TIME: 100' > "$2";;
  *) touch started; sleep 30;;
esac""")
    summary = sim/"log/regress_summary.log"
    args = [EXE, "uvs", "regress", "make", "log", "increment", "1", "alpha beta", "1",
            "0", "0", "50", "FAIL"]
    proc = subprocess.Popen(args, cwd=sim, start_new_session=True, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        for _ in range(200):
            if (sim/"started").exists():
                break
            assert proc.poll() is None
            time.sleep(.025)
        assert (sim/"started").exists()
    finally:
        if proc.poll() is None:
            os.killpg(proc.pid, signal.SIGTERM)
        proc.wait(timeout=5)
    data = summary.read_text(encoding="utf8")
    assert "TASKS=2" in data and data.count(": PASS") == 1 and "Total=" not in data
    (sim/"log/regress_alpha_1.bins").write_text("BEGIN 2\nIN i 1 1\nOUT o 1 1\nEND\n")
    invoke(sim, EXE, "uvs", "report", "log")
    html = (sim/"log/report.html").read_text(encoding="utf8")
    assert "总覆盖率 N/A" in html and "1/2" in html
    print("Interrupted sweep preserved progress and rejected partial coverage")


def main(tmp):
    out = tmp/"中文 UT"
    run(tmp, "-f", ROOT/"examples/increment.sv", "-o", out)
    sim = out/"sim"
    assert not list(out.rglob("*.py"))
    assert "PYTHON" not in (sim/"Makefile").read_text(encoding="utf8")
    reports(sim)
    if os.name == "posix":
        local = tmp/"increment.sv"
        shutil.copyfile(ROOT/"examples/increment.sv", local)
        run(tmp, "-f", local, "-o", tmp/"freshness")
        freshness(tmp/"freshness/sim", local)
        cache(sim)
        regress(tmp, sim)
        interrupted(sim)
    legacy = tmp/"legacy"
    base = ["-f",ROOT/"examples/increment.sv","-o",legacy]
    run(tmp, *base, "-t", ROOT/"templates")
    helper = legacy/"sim/uvs_tools.py"
    original = helper.read_bytes()
    make = legacy/"sim/Makefile"
    before = make.read_bytes()
    run(tmp, *base, "--update")
    assert make.read_bytes() == (sim/"Makefile").read_bytes()
    assert original == helper.read_bytes()
    assert any(p.read_bytes()==before for p in legacy.glob(".ut-backup-*/sim/Makefile"))
    assert "Written: 0" in run(tmp, *base, "--update").stdout


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        main(Path(tmp))
