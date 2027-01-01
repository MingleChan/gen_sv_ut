"""Protocol detection/generation, Verilator lint, live positive and negative checks."""
from pathlib import Path
from tempfile import TemporaryDirectory
import json
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from protocol_samples import PEERS, sources

HERE = Path(__file__).resolve().parent
EXAMPLES = HERE.parents[1] / "examples" / "own_dut"
FIXTURES = HERE / "fixtures" / "protocol"
SVUT = sys.argv[1]


def cli(*args, reject=False):
    proc = subprocess.run([SVUT, "protocol", *args], text=True, capture_output=True, timeout=400)
    if reject:
        assert proc.returncode != 0, args
        return proc
    if proc.returncode:
        raise RuntimeError(f"{args}\n{proc.stderr}\n{proc.stdout[:600]}")
    return json.loads(proc.stdout)


def contract(tmp, verilator=None):
    catalog = {entry["id"]: entry for entry in cli("list")}
    assert len(catalog) >= 31
    def generate(rtl, rm, **options):
        out = tmp / rtl.stem
        cfg = cli("generate", rtl, rm, out, *(arg for k, v in options.items() for arg in ("--" + k, v)))
        assert not cfg["issues"] and cfg["expected"]
        assert cfg["bindings"].keys() == cfg["roles"].keys()
        assert (out / "user_rm.sv").read_bytes() == rm.read_bytes()
        assert (out / "protocol.json").is_file() and len(cfg["files"]) == 7
        assert "bind svut_monitor" in (out / "assertions.sv").read_text()
        if verilator:
            subprocess.run([verilator, "--lint-only", "--assert", "--timing", "--coverage-user",
                            "--timescale", "1ns/1ps", "--top-module", "tb", "-I" + str(out),
                            rtl, out / "tb.sv"], check=True, cwd=tmp, capture_output=False, timeout=60)
        return cfg["profile"]

    observed = set()
    for rtl in sorted((EXAMPLES / "rtl").glob("*.v")):
        observed.add(generate(rtl, EXAMPLES / "rm" / (rtl.stem + ".sv")))
    assert len(observed) == 20  # 22 DUTs, two pairs share a pin signature
    simple = EXAMPLES / "rtl" / "apb_zero.v"
    fixed = cli("detect", simple)
    assert set(fixed["constants"]) == {"pready", "pslverr"}
    assert not cli("detect", EXAMPLES / "rtl" / "apb_reg.v")["constants"]
    # Comment text and expressions are not proof of a constant driver.
    annotated = tmp / "ambiguous_apb.v"
    annotated.write_text(simple.read_text().replace("assign pready=1'b1;",
        "// assign pready=1'b1;\n  assign pready = paddr[0];"))
    assert "pready" not in cli("detect", annotated)["constants"]
    cli("generate", annotated, EXAMPLES / "rm/apb_zero.sv", tmp / "stale",
        "--rtl-sha256", fixed["rtl_sha256"], reject=True)
    assert not (tmp / "stale").exists()
    for stem, kind in (("axi_reorder", "axi4"), ("axi_lite", "axi_lite")):
        assert generate(FIXTURES / (stem + ".v"), FIXTURES / (stem + ".sv")) == kind
        observed.add(kind)
    # Other signatures share one module name. Recognition uses only ports.
    for kind in PEERS:
        rtl, rm = sources(tmp, catalog[kind]["roles"], kind)
        assert generate(rtl, rm) == kind
        observed.add(kind)
    assert observed == set(catalog)
    rtl = EXAMPLES / "rtl" / "rv_slice.v"
    rm = EXAMPLES / "rm" / "rv_slice.sv"
    changed = tmp / "renamed.v"
    source = rtl.read_text().replace("rv_slice", "stage").replace("s_data", "payload_x")
    source = source.replace("s_valid", "S_AXIS_TVALID").replace("rst_n", "reset_i").replace("!reset_i", "reset_i")
    changed.write_text(source)
    d = cli("detect", changed, "--profile", "ready_valid")
    assert d["issues"] and "s_data" not in d["bindings"] and d["bindings"]["s_valid"] == "S_AXIS_TVALID"
    assert generate(changed, rm, map="s_data=payload_x", reset="high", pattern="random", seed="42") == "ready_valid"
    assert ".reset_i(!rst_n)" in (tmp / "renamed" / "tb.sv").read_text()
    assert "SEED = 42;" in (tmp / "renamed" / "driver.sv").read_text()
    ambiguous = tmp / "ties.v"
    ambiguous.write_text(rtl.read_text().replace("m_data", "a_m_data").replace("a_m_data\n);", "a_m_data, b_m_data\n);"))
    assert any("ambiguous" in x for x in cli("detect", ambiguous, "--profile", "ready_valid")["issues"])
    bad = tmp / "bad.v"
    bad.write_text(rtl.read_text().replace("input s_valid, m_ready", "input [1:0] s_valid, m_ready"))
    assert any("width" in x for x in cli("detect", bad, "--profile", "ready_valid")["issues"])
    out = tmp / "must_not_exist"
    for args in (("--map", "m_ready=s_ready"), ("--map", "clk=clk", "--map", "clk=clk"),
                 ("--map", "m_ready=s_valid"), ("--pattern", "bogus"), ("--count", "0")):
        cli("generate", rtl, rm, out, "--profile", "ready_valid", *args, reject=True)
    for args in (("--outstanding", "5"), ("--burst_kind", "2", "--burst", "3"),
                 ("--burst_kind", "0", "--burst", "17"), ("--base", "0x1001")):
        cli("generate", FIXTURES / "axi_reorder.v", FIXTURES / "axi_reorder.sv", out, "--profile", "axi4",
            *args, reject=True)
    cli("generate", rtl, rm, tmp / rtl.stem, reject=True)
    cli("run", rtl, rm, out, reject=True)
    assert not out.exists()
    print(f"{len(observed)} signatures, overrides and negative gates PASS")


def actual(tmp, verilator, coverage_tool):
    opts = ["--execute", "--verilator", verilator, "--coverage-tool", coverage_tool]
    for stem, n, transfers, checks in (("axi_reorder", "4", 8, 100), ("axi_lite", "16", 32, 48)):
        row = cli("run", FIXTURES / (stem + ".v"), FIXTURES / (stem + ".sv"), tmp / stem,
                  *opts, "--count", n, "--burst", "8", "--outstanding", "4")
        assert row["passed"] and row["transfers"] == transfers and row["comparisons"] == checks
        assert row["evidence"] == "VERIFIED" and all(row["hits"].values())
        print(stem, "PASS", row["coverage"])
    catalog = {item["id"]: item["roles"] for item in cli("list")}
    def exercise(kind):
        rtl, rm = sources(tmp, catalog[kind], kind)
        row = cli("run", rtl, rm, tmp / kind, *opts, "--count", "32")
        assert row["profile"] == kind and row["passed"] and row["evidence"] == "VERIFIED"
        assert row["comparisons"] > 0 and all(row["hits"].values()), (kind, row["hits"])
        if kind == "i2c_target":
            assert row["transfers"] == row["hits"]["bin_stop"] == 32
        print(kind, "PASS", row["coverage"], flush=True)
    with ThreadPoolExecutor(max_workers=3) as pool:
        list(pool.map(exercise, PEERS))
    # No traffic stalls, so the strict gate must list missing coverage and fail.
    rtl = EXAMPLES / "rtl" / "rv_slice.v"
    result = cli("run", rtl, EXAMPLES / "rm" / "rv_slice.sv", tmp / "uncovered",
                 *opts, "--strict", "--count", "3", "--pattern", "continuous", reject=True)
    partial = json.loads(result.stdout)
    assert not partial["passed"] and "active_hold" in partial["missing"] and "bin_stall" in partial["missing"]
    # Change data while a beat is held. A passive ready-only checker leaves
    # detection to the generated concurrent assertion.
    mutant = tmp / "mutant.v"
    mutant.write_text(rtl.read_text().replace("else if (s_ready)", "else if (s_valid || s_ready)"))
    rm = tmp / "ready.sv"
    rm.write_text("module svut_rm(input clk, rst_n, s_ready, m_ready, m_valid);\n"
                  "integer checks=0;\nalways @(posedge clk) if(rst_n) `CHECK(s_ready,!m_valid || m_ready)\nendmodule\n")
    cli("run", mutant, rm, tmp / "fault", *opts, reject=True)
    log = (tmp / "fault" / "session" / "runtime.log").read_text()
    assert "ap_hold" in log and "RM_PASS" not in log and not (tmp / "fault" / "report.json").exists(), log
    print("strict gate and SVA failure detection PASS")
    # Pin names cannot select the architectural one-cycle property. Confirming
    # that contract must still catch an additional stage.
    rv2 = EXAMPLES / "rtl/rv2.v"
    cli("run", rv2, EXAMPLES / "rm/rv2.sv", tmp / "one_cycle", *opts, "--rv-mode", "registered", reject=True)
    failure = json.loads((tmp / "one_cycle/failure.json").read_text())
    assert "ap_push" in failure["first_error"] and not (tmp / "one_cycle/report.json").exists()
    a = cli("run", rtl, EXAMPLES / "rm/rv_slice.sv", tmp / "registered", *opts,
            "--rv-mode", "registered", "--strict")
    assert a["full"] and a["hits"]["active_push"] > 0
    # Retain every point in raw mode. Live APB designs must not get an
    # exception for an unexercised but possible response.
    for name, options, missing in [
        ("apb_zero", ["--require-raw"], {"active_wait_one", "bin_waited", "bin_write_err", "bin_read_err"}),
        ("apb_reg", ["--access", "read"], {"bin_write_err", "bin_write_ok"}),
    ]:
        partial = json.loads(cli("run", EXAMPLES / f"rtl/{name}.v", EXAMPLES / f"rm/{name}.sv",
                                 tmp / f"partial-{name}", *opts, "--strict", *options, reject=True).stdout)
        assert not partial["passed"] and not partial["not_applicable"]
        assert missing.issubset(partial["missing"]) and partial["coverage"] == partial["raw_coverage"]
    print("explicit timing, raw and dynamic APB gates PASS")


if __name__ == "__main__":
    with TemporaryDirectory() as temp:
        (actual if len(sys.argv) == 4 else contract)(Path(temp), *sys.argv[2:])
