#!/usr/bin/env python3
"""Exercise each reference model on a clean DUT and one temporary fault."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

from run import CASES, ROOT, require, save

# Each substitution must be unique, compile successfully and cause a mismatch.
FAULTS = {
    "rv2": ("m_data<=saved", "m_data<=~saved"),
    "apb_zero": ("regs[paddr]<=pwdata", "regs[paddr]<=~pwdata"),
    "sat_addsub": ("wide = a + b", "wide = a - b"),
    "mac_pipe": ("a * b", "a + b"),
    "div_timer": ("count==1", "count==2"),
    "req_timeout": ("age==3", "age==2"),
    "rv_slice": ("m_data <= s_data", "m_data <= ~s_data"),
    "sync_fifo": ("mem[wr] <= din", "mem[wr] <= ~din"),
    "rr_arbiter": ("turn <= grant[0]", "turn <= grant[1]"),
    "apb_reg": ("r1 <= pwdata", "r1 <= ~pwdata"),
    "byte_ram": ("<= wdata[7:0]", "<= ~wdata[7:0]"),
    "axis_pack": ("{s_data,lo}", "{lo,s_data}"),
    "priority_enc": ("if (req[7]) index = 7", "if (req[7]) index = 6"),
    "barrel_shift": ("data << amount", "data >> amount"),
    "div_u8": ("trial >=", "trial >"),
    "pwm": ("<threshold", "<=threshold"),
    "edge_detect": ("sampled && !previous", "sampled && previous"),
    "serial_rx": ("{staging,din}", "{staging,~din}"),
    "uart_tx": ("tx <= shifter[0]", "tx <= shifter[7]"),
    "spi_master": ("{sr[6:0],miso}", "{sr[6:0],~miso}"),
    "wb_slave": ("value & ~(dat_w & lanes)", "value | (dat_w & lanes)"),
    "bypass_pipe": ("full ? held : in_data", "full ? held : held"),
}


def check(name, work, svut):
    env = work / name
    tb = env / "tb.sv"
    dut = ROOT / "rtl" / (name + ".v")
    subprocess.run([svut, "protocol", "generate", dut, ROOT / "rm" / (name + ".sv"), env],
                   timeout=60, stdout=subprocess.DEVNULL, check=True)
    before, after = FAULTS[name]
    source = dut.read_text()
    require(source.count(before) == 1, f"{name}: ambiguous or missing injection site")
    mutant = work / dut.name
    mutant.write_text(source.replace(before, after))

    def simulate(path):
        binary = work / "sim"
        subprocess.run(["iverilog", "-g2012", "-DSVUT_RM_ONLY", "-I", tb.parent,
                        "-s", "tb", "-o", binary, path, tb], timeout=60, check=True)
        return subprocess.run(["vvp", binary], timeout=60, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True)

    clean = simulate(dut)
    passed = re.findall(r"^RM_PASS checks=([1-9]\d*) transfers=\d+ cycles=\d+$", clean.stdout, re.M)
    require(clean.returncode == 0 and len(passed) == 1, f"{name}: {clean.stdout}")
    failure = simulate(mutant)
    require(failure.returncode > 0 and "RM_PASS" not in failure.stdout and
            re.search(r"FATAL: .*expected=\S+ got=\S+", failure.stdout),
            f"{name}: fault did not cause a checker mismatch: {failure.stdout}")
    return dict(dut=name, original=before, fault=after, comparisons=int(passed[0]),
                clean=clean.stdout, detected=failure.stdout, exit_code=failure.returncode)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--svut", default="svut")
    parser.add_argument("--out", type=Path, required=True, help="new JSON report file")
    args = parser.parse_args()
    if args.out.exists():
        parser.error("choose a new file")
    require(set(FAULTS) == set(CASES), "fault list out of sync with cases")
    rows = []
    with tempfile.TemporaryDirectory() as tmp:
        for name in CASES:
            rows.append(check(name, Path(tmp), args.svut))
            print(f"{name}: clean PASS, fault detected", flush=True)
    save(args.out, dict(simulator="Icarus Verilog", mode="SVUT_RM_ONLY", cases=rows,
                        detected=len(rows), total=len(CASES)))


if __name__ == "__main__":
    main()
