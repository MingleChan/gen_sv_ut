"""Exercise a real build of one edition without EDA tools on PATH."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def check(exe, edition):
    examples = Path(__file__).resolve().parents[2] / "examples" / "own_dut"
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp) / "two editions 测试"
        root.mkdir()

        def run(*argv, reject=False):
            result = subprocess.run([exe, *argv], cwd=root, capture_output=True, timeout=60,
                                    env={**os.environ, "PATH": ""})
            if reject:
                assert result.returncode, argv
                return result.stderr
            assert not result.returncode, result.stderr
            return json.loads(result.stdout)

        site = edition == "UVS"
        info = run("edition")
        assert not info["network_required"] and not info["protocol_python_required"]
        assert info["edition"] == edition and not info["formal_signoff"]
        assert set(info["protocol_tools"]) == ({"uvs", "uvd"} if site else
                {"verilator", "verilator_coverage", "make", "c++", "iverilog", "vvp"})
        sources = [examples / "projects/axi.f", examples / "projects/axi_checker.sv"]
        dest = root / "preview"
        cfg = run("protocol", "generate", *sources, dest, "--strict")
        assert cfg["edition"] == edition and cfg["profile"] == "axi_lite_rv"
        assert (dest / "uvs.json").exists() == site and not (dest / "report.json").exists()
        assert (dest / "user_rm.sv").read_bytes() == sources[1].read_bytes()
        other = ["--verilator", exe, "--coverage-tool", exe] if site else ["--uvs", exe]
        run("protocol", "run", *sources, root / "cross", "--execute", *other, reject=True)
        assert not (root / "cross").exists()
        if not site:
            return
        plan = json.loads((dest / "uvs.json").read_text())
        compile_args = plan["compile"]
        assert compile_args[:4] == ["uvs", "-sv", "-top", "tb"]
        assert compile_args.index("../source/tree/rtl/masked_stage.v") < compile_args.index("../tb.sv")
        assert "LANE_BITS=8" in compile_args and "../source/tree/include" in compile_args
        assert plan["wave"][0] == plan["coverage"][0] == "uvd"
        assert plan["run"][0] == "uvsim" and "+usdbfile=wave.usdb" in plan["run"]
        text = (dest / "coverage.svh").read_text()
        assert all(text.count("SVUT_COVER " + name + " %0d") == 1 for name in cfg["expected"])
        assert "$isunknown(svut_x_probe)" in text and "SVUT_4STATE OBSERVED" in text
        # A missing compiler, zero exit without an image, and a token without
        # SVA/field evidence must all be rejected. No vendor license used.
        def blocked(label, tool, expected):
            output = root / label
            err = run("protocol", "run", *sources, output, "--execute", "--strict", "--uvs", tool, reject=True)
            assert expected in err, err
            failure = json.loads((output / "failure.json").read_text())
            assert failure["passed"] is False and not (output / "report.json").exists()

        blocked("missing", root / "absent", b"absolute path")
        if os.name == "posix":
            blocked("no executable", "/bin/true", b"did not produce")
            tool = root / "no assertions"
            tool.write_text("#!/bin/sh\n/bin/cat > uvsim <<'EOF'\n#!/bin/sh\n"
                            "echo 'RM_PASS checks=1 transfers=1 cycles=1'\nEOF\n/bin/chmod +x uvsim\n")
            tool.chmod(0o700)
            blocked("missing counters", tool, b"SVA counters missing")
            original = tool.read_text()
            markers = "".join("echo 'SVUT_COVER " + name + " 1'\n" for name in cfg["expected"])
            tool.write_text(original.replace("echo 'RM_PASS", markers + "echo 'RM_PASS"))
            blocked("two state", tool, b"four-state probe")
            tool.write_text(original.replace("echo 'RM_PASS", "echo 'ERROR: assertion failed'\necho 'RM_PASS"))
            blocked("zero exit with failure", tool, b"reported a failure")

            # Log parser unit test only. Even complete protocol evidence must
            # never promote the run to a verified code-coverage result.
            inputs = [examples / "rtl/rv_slice.v", examples / "rm/rv_slice.sv"]
            plan = run("protocol", "generate", *inputs, root / "rv")
            lines = ["SVUT_FLOW m_data accepted=1 delivered=1 cancelled=0",
                     "SVUT_FIELD m_data required=1 checked=1",
                     "SVUT_FIELD m_valid required=1 checked=1",
                     "SVUT_FIELD s_ready required=1 checked=1",
                     "SVUT_4STATE OBSERVED"]
            lines.extend("SVUT_COVER " + name + " 1" for name in plan["expected"])
            transcript = "".join("echo '" + line + "'\n" for line in lines)
            tool.write_text(original.replace("echo 'RM_PASS", transcript + "echo 'RM_PASS"))
            report = run("protocol", "run", *inputs, root / "log parser", "--execute", "--strict", "--uvs", tool)
            assert report["scope"] == "PROTOCOL_ONLY" and report["evidence"] == "UVS_LOG_ONLY"
            assert report["code_coverage"] == "UVD_REVIEW_REQUIRED" and report["full"]
            assert set(report["coverage"]) == {"sva", "functional"}
            assert not report["strict_pass"] and not report["formal_signoff"]
            tool.write_text(tool.read_text().replace("m_data required=1 checked=1", "m_data required=1 checked=0"))
            err = run("protocol", "run", *inputs, root / "missed", "--execute", "--strict", "--uvs", tool, reject=True)
            assert b"incomplete field audit" in err


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve(), sys.argv[2])
    print(sys.argv[2], "offline edition contract PASS")
