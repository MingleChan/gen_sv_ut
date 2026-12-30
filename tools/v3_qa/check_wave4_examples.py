"""Compare the same F1 experiments run independently via Studio and installed CLI."""
from hashlib import sha256
import json
from pathlib import Path
import re

from check_on04_evidence import DUTS, physical_example, require


def original_obligations(folder, run):
    """Reconcile field counters with the simulator even if outer reports were copied together."""
    raw = (folder / "simulation.log").read_bytes()
    exported = {n: sha256((folder / n).read_bytes()).hexdigest() for n in
                ("simulation.log", "simulation.log.provenance.json", "golden-light.sv", "quick.vcd")}
    require(exported["simulation.log"] == run["log_sha256"] == run["provenance"]["log_sha256"] and
            run["log"].encode() == raw and
            run["provenance"] == json.loads((folder / "simulation.log.provenance.json").read_bytes()),
            f"{folder.name}: inconsistent log provenance")
    require(exported == run["exported_evidence"] and
            exported["golden-light.sv"] == run["generated_harness_sha256"],
            f"{folder.name}: original artifact digest differs")
    expected = []
    for row in run["audit"]["obligations"]:
        require(row["reason"] == "" and row["reason_hex"] == "-", "unrecognized F1 exemption")
        expected.append(("[SVUT_OBLIGATION_V1] CH={channel} BEAT={beat} FIELD={field} REQUIRED={required} "
                         "CHECKED={checked} MISSED={missed} UNKNOWN={unknown} DIFF={diff} UNREACHED={unreached} "
                         "WAIVED={waived} MASK={mask} REASON={reason_hex}").format(**row))
    expected.append(f"[SVUT_OBLIGATIONS_END_V1] COUNT={len(expected)}")
    records = [line for line in raw.decode().splitlines() if line.startswith("[SVUT_OBLIGATION")]
    require(len(expected) > 1 and records == expected, f"{folder.name}: simulator field counters differ")


def observations(folder, model, variant):
    source = folder / "result.json"
    physical_example(source, model, variant == "fault")
    report = json.loads(source.read_bytes())
    run = report["backend_result"]
    original_obligations(folder, run)
    judgment, audit = run["judgment"], run["audit"]
    events = [json.loads(line[16:]) for line in run["log"].splitlines() if line.startswith("[SVUT_EVENT_V2] ")]
    # A given auxiliary instance and its task are local to one generated project.
    # Validate them against the matching evidence before comparing independent runs.
    if model in ("csr-datapath", "external-sram"):
        csr = model == "csr-datapath"
        kind, prefix, count = ("APB4", "p09", 15) if csr else ("SRAM", "p10", 25)
        receipt, = audit["auxiliary_receipts"]
        key = receipt.pop("id")
        require(re.fullmatch(prefix + r"_[0-9a-f]{24}", key) and receipt["kind"] == kind and
                f"ID={key} KIND={kind}" in run["log"].splitlines()[receipt["line"] - 1],
                f"{folder.name}: auxiliary receipt differs from physical log")
        scope = {"expected_auxiliaries": {key: kind}}
        if csr:
            scope["expected_csr_counts"] = {key: [8, 3]}
        require(run["auxiliary_scope"] == scope and all(judgment.pop(k) == v for k, v in scope.items()),
                f"{folder.name}: detached auxiliary identity or counters")
        identity = run["event_identity"]
        require(len(events) == count and audit["event_evidence"]["event_count"] == count and
                identity.keys() == {"run_id", "task_id"} and all(identity.values()),
                f"{folder.name}: missing events")
        first = next((e for e in events if e["result"] == "DIFF"), None)
        require(audit["event_evidence"]["first_error"] == first and bool(first) == (variant == "fault"),
                f"{folder.name}: wrong first error")
        for idx, event in enumerate(events, 1):
            require(event["event_seq"] == idx and all(event.pop(k) == v for k, v in identity.items()),
                    f"{folder.name}: wrong event identity or order")
        audit["event_evidence"]["first_error"] = first
    else:
        require(not events and not run.get("auxiliary_scope"), f"{folder.name}: unexpected E03 context")
    return judgment, audit, events


def compare_examples(gui, installed):
    compared = []
    for model in DUTS:
        for variant in ("normal", "fault"):
            label = f"{model}-{variant}"
            studio = observations(gui / label, model, variant)
            cli = observations(installed / label, model, variant)
            require(studio == cli, f"{label}: installed CLI and GUI differ in judgment, audit or events")
            compared.append(label)
    return compared


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("gui", type=Path)
    parser.add_argument("installed", type=Path)
    args = parser.parse_args()
    print(json.dumps(compare_examples(args.gui, args.installed), indent=2))
