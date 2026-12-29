"""ON01 core read-only preflight and optimistic create (no GUI/signoff claims).

Run with the actual candidate CLI. The test modifies *only* its private
temporary F2 source copies, never a repository DUT or existing project.
"""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


cli = Path(sys.argv[1]).resolve()
sample = Path(__file__).resolve().parent / "fixtures/on02/rtl/sat_add13.sv"


def snapshot(root):
    return {str(p.relative_to(root)): (
        p.stat().st_mode, p.stat().st_mtime_ns,
        hashlib.sha256(p.read_bytes()).hexdigest() if p.is_file() else None)
        for p in root.rglob("*")}


def invoke(*args, ok=True):
    result = subprocess.run([cli, "project-ir", *map(str, args)], text=True,
                            encoding="utf8", stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, timeout=20)
    print(">", args, "rc", result.returncode, flush=True)
    if ok:
        assert result.returncode == 0, result.stderr
        return json.loads(result.stdout)
    assert result.returncode > 0, (result.returncode, result.stdout, result.stderr)
    return result.stderr


with tempfile.TemporaryDirectory(prefix="on01-preflight-") as temp:
    root = Path(temp).resolve()
    source = root / "只读 RTL"
    rtl = source / "rtl"
    inc = source / "inc"
    rtl.mkdir(parents=True)
    inc.mkdir()
    main = rtl / "sat_add13.sv"
    leaf = rtl / "leaf.sv"
    top = source / "top.f"
    nested = rtl / "inputs.f"
    header = inc / "widths.vh"
    value = inc / "value.vh"
    original = sample.read_text().replace("[12:0]", "[`ON01_WIDTH-1:0]")
    original = '`include "widths.vh"\n' + original.replace("    logic v0, v1;",
        "    logic v0, v1;\n    logic leaf_unused;\n    tiny_leaf u_leaf(.i(in_valid), .o(leaf_unused));")
    main.write_text(original)
    leaf.write_text("module tiny_leaf(input logic i, output logic o); assign o=i; endmodule\n")
    header.write_text('`include "value.vh"\n')
    value.write_text("`define ON01_WIDTH 13\n")
    top.write_text("-F rtl/inputs.f\n")
    nested_text = "+incdir+../inc\nleaf.sv\nsat_add13.sv\n"
    nested.write_text(nested_text)
    dest = root / "generated"

    def inspect(*flags, target=dest, ok=True):
        before = snapshot(root)
        result = invoke("inspect-import", top, target, *flags, ok=ok)
        assert snapshot(root) == before, "inspection changed source/output tree"
        return result

    def create(proof, *flags, target=dest, ok=True):
        before = snapshot(root)
        result = invoke("create", top, target, *flags, "--accept-inputs", proof, ok=ok)
        if not ok:
            assert snapshot(root) == before, "rejected creation changed tree"
        return result

    def ready(report, yes=True):
        assert report["ready"] == yes, report
        if yes:
            assert len(report["review_digest"]) == 64
            assert all(c in "0123456789abcdef" for c in report["review_digest"])
        else:
            assert report["review_digest"] is None, "incomplete review granted create token"
        return report["review_digest"]

    # Legacy behavior remains available: without -m multiple source files
    # are an error. New GUI-reviewed creation must accept a fresh digest.
    failed = invoke("create", top, dest, ok=False)
    assert "-m" in failed and not dest.exists(), failed
    report = inspect()
    proof = ready(report)
    assert report["top"]["selected"] == "sat_add13", report["top"]
    assert report["top"]["requires_confirmation"] is False
    assert [Path(p) for p in report["source_order"]] == [leaf, main]
    sources = {Path(row["path"]): row for row in report["inputs"]}
    assert set(sources) == {top,nested,leaf,main,header,value}, sources
    for path, row in sources.items():
        assert row["sha256"] == hashlib.sha256(path.read_bytes()).hexdigest()
    assert sources[nested]["origin"] == {"file": str(top), "line": 1}
    assert sources[leaf]["origin"] == {"file": str(nested), "line": 2}
    assert sources[main]["origin"] == {"file": str(nested), "line": 3}
    assert [Path(p) for p in report["include_dirs"]] == [inc]
    binding = report["binding"]
    assert binding["clock"]["selected"]["port"] == "clk"
    assert binding["reset"]["selected"]["port"] == "rst_n"
    assert binding["reset"]["selected"]["polarity"] == "low"
    assert binding["reset"]["selected"]["polarity_source"] == "name"
    ports = {row["name"]: row for row in binding["ports"]}
    assert [(ports[n]["direction"],ports[n]["width"]) for n in ["a","b","result"]] == [
        ("input",13),("input",13),("output",13)]
    assert all(ports[n]["width_source"] != "unresolved" for n in ("a","b","result"))
    assert any(x["valid"] == "in_valid" and x["direction"] == "input" for x in binding["channels"])
    assert any(x["valid"] == "out_valid" and x["direction"] == "output" for x in binding["channels"])
    assert ready(inspect()) == proof, "same reviewed graph changed digest"
    assert not dest.exists()

    # Header mutation with restored mtime and size must invalidate review.
    stamp = value.stat()
    previous = value.read_bytes()
    value.write_bytes(previous.replace(b"13",b"12"))
    os.utime(value, ns=(stamp.st_atime_ns,stamp.st_mtime_ns))
    assert ready(inspect()) != proof, "hash missed consumed header drift"
    assert "review" in create(proof, ok=False).lower()
    value.write_bytes(previous)
    assert ready(inspect()) == proof

    # Auxiliary JSON bytes, not its temporary pathname, belong to review.
    aux1,aux2=root/"reviewed-aux.json",root/"gui-temp-aux.json"
    aux_data=b'{"schema":"svut.sva.v1","rules":[]}'
    aux1.write_bytes(aux_data);aux2.write_bytes(aux_data)
    aux_proof=ready(inspect("--assertions",aux1))
    assert aux_proof!=proof and ready(inspect("--assertions",aux2))==aux_proof
    aux2.write_bytes(aux_data+b" ")
    create(aux_proof,"--assertions",aux2,ok=False)
    aux2.write_bytes(aux_data)
    assert ready(inspect("--assertions",aux2))==aux_proof

    # Different order, options and output must not reuse a reviewed token.
    nested.write_text("+incdir+../inc\nsat_add13.sv\nleaf.sv\n")
    assert ready(inspect()) != proof
    create(proof, ok=False)
    nested.write_text(nested_text)
    assert ready(inspect("-D", "ON01_VARIANT=1")) != proof
    create(proof, "-D", "ON01_VARIANT=1", ok=False)
    other = root / "other-project"
    assert ready(inspect(target=other)) != proof
    create(proof, target=other, ok=False)
    create("0"*64, ok=False)

    # A newly inserted higher-priority implicit include changes the graph
    # despite all *old* graph files retaining their exact original bytes.
    shadow = rtl / "widths.vh"
    shadow.write_bytes(header.read_bytes())
    shadow_proof = ready(inspect())
    assert shadow_proof != proof, "new consumed include missed graph identity"
    create(proof, ok=False)
    shadow.unlink()
    assert ready(inspect()) == proof

    # Invalid dependency must cite the nested list and physical line; it
    # cannot create partial output or use another similarly named RTL.
    nested.write_text(nested_text.replace("sat_add13.sv","missing.sv"))
    missing = inspect(ok=False)
    assert str(nested) + ":3:" in missing and "missing.sv" in missing, missing
    create(proof, ok=False)
    nested.write_text(nested_text)

    # Two independent top roots: a filename matching sat_add13 is not
    # sufficient grounds to silently prefer one. Explicit selection is
    # re-inspected, not a token shared with the ambiguous graph.
    leaf_original = leaf.read_text()
    leaf.write_text(leaf_original + "module second_top(input logic clk); endmodule\n")
    unclear = inspect()
    ready(unclear, False)
    assert unclear["top"]["requires_confirmation"] and unclear["top"]["selected"] is None
    assert {x["module"] for x in unclear["top"]["candidates"]} >= {"sat_add13","second_top"}
    create(proof, ok=False)
    assert ready(inspect("-m", "sat_add13"))
    leaf.write_text(leaf_original)

    # Two scalar clocks. A wide input/output which merely includes "clk"
    # must not be accepted as a one-bit clock.
    main.write_text(original.replace("input logic clk, rst_n, in_valid,",
        "input logic clk, clk_b, rst_n, in_valid,\n    input logic [1:0] debug_clk, output logic clk_out,"))
    choice = inspect()
    ready(choice, False)
    clock = choice["binding"]["clock"]
    assert clock["requires_confirmation"] and clock["selected"] is None, clock
    assert {x["port"] for x in clock["candidates"]} == {"clk","clk_b"}, clock
    create(proof, ok=False)
    chosen = inspect("--clk", "clk_b", "--edge", "negedge", "--rst", "rst_n", "--rst_pol", "low")
    chosen_proof = ready(chosen)
    assert chosen["binding"]["clock"]["selected"]["port"] == "clk_b"
    assert chosen["binding"]["clock"]["selected"]["edge"] == "negedge"
    assert chosen["binding"]["clock"]["status"] == "confirmed"
    assert chosen["binding"]["reset"]["status"] == "confirmed"
    create(chosen_proof, "--clk", "clk", "--edge", "negedge", "--rst", "rst_n", "--rst_pol", "low", ok=False)
    inspect("--clk","debug_clk",ok=False)
    inspect("--clk","clk_out",ok=False)
    main.write_text(original)

    main.write_text(original.replace("input logic clk, rst_n, in_valid,",
        "input logic clk, rst_n, rst_b, in_valid,"))
    reset_choice=inspect()
    ready(reset_choice,False)
    reset_info=reset_choice["binding"]["reset"]
    assert reset_info["selected"] is None and reset_info["requires_confirmation"]
    assert {x["port"] for x in reset_info["candidates"]}=={"rst_n","rst_b"}
    reset_confirm=inspect("--rst","rst_b","--rst_pol","high")
    ready(reset_confirm)
    assert reset_confirm["effective"]["reset"]=="rst_b" and reset_confirm["effective"]["polarity"]=="high"
    main.write_text(original)

    # Unknown width must be visibly unknown and cannot yield a creation
    # token (never convert it to a scalar input for timing or payload).
    value.write_text("`define ON01_WIDTH UNDECLARED\n")
    unknown=inspect()
    ready(unknown,False)
    assert {p["name"]:p["width"] for p in unknown["binding"]["ports"]}["result"] is None
    assert unknown["blocked_reason"]
    create(proof,ok=False)
    value.write_bytes(previous)

    # Existing destination: review must never authorize overwrite.
    existing = root / "occupied"
    existing.mkdir()
    sentinel = existing / "keep.txt"
    sentinel.write_text("untouched")
    occupied = inspect(target=existing)
    ready(occupied, False)
    assert occupied["output"]["reason"], occupied
    create(proof,target=existing,ok=False)

    # Read-only source is valid with a writable external output location.
    # On POSIX enforce real permissions, not a fake failure string.
    if os.name != "nt":
        # A privileged installer (including root in the EL7 build image)
        # can pass access(W_OK|X_OK) despite declared zero write/search
        # permissions. Inspect must still enforce the parent's declaration.
        # Freeze a real valid token for this *same* output first, then ensure
        # newly revoked permission cannot be bypassed during reviewed create.
        permission_parent = root / "permission-parent"
        permission_parent.mkdir()
        permission_target = permission_parent / "new_project"
        permitted = ready(inspect(target=permission_target))
        for mode in (0o555, 0o666):
            permission_parent.chmod(mode)
            try:
                print("actual parent mode", oct(mode), "euid", os.geteuid(),
                      "OS access W+X", os.access(permission_parent, os.W_OK | os.X_OK), flush=True)
                blocked = inspect(target=permission_target)
                ready(blocked, False)
                assert blocked["output"]["status"] == "blocked" and blocked["output"]["reason"], blocked
                create(permitted,target=permission_target,ok=False)
            finally:
                permission_parent.chmod(0o755)
            assert not permission_target.exists()
            assert ready(inspect(target=permission_target)) == permitted
        permission_parent.rmdir()
        source.chmod(0o555); rtl.chmod(0o555); inc.chmod(0o555)
        for path in [top,nested,leaf,main,header,value]:
            path.chmod(0o444)
        try:
            blocked = inspect(target=rtl/"new_project")
            ready(blocked, False)
            assert blocked["output"]["reason"], blocked
            create(proof,target=rtl/"new_project",ok=False)
            readonly_snapshot = snapshot(source)
            reviewed = ready(inspect())
            ir = create(reviewed)
            assert snapshot(source) == readonly_snapshot
        finally:
            source.chmod(0o755); rtl.chmod(0o755); inc.chmod(0o755)
            for path in [top,nested,leaf,main,header,value]:
                path.chmod(0o644)
    else:
        print("POSIX chmod-only read-only test not applicable to Windows; actual ACL/desktop pending")
        ir = create(ready(inspect()))
    persisted = invoke("inspect", dest)
    assert ir == persisted and persisted["schema"] == "svut.project.v1"
    assert persisted["dut"]["module"] == "sat_add13"
    files = {r["id"]:r for r in persisted["sources"]}
    assert [Path(files[k]["path"]) for k in persisted["dut"]["source_order"]] == [leaf,main]
    assert all(any(x["path"] == str(p) and
                   persisted["ownership"][x["id"]]["kind"] == "external"
                   for x in persisted["sources"]) for p in [top,nested,leaf,main,header,value])
    assert persisted["clock_domains"][0]["name"] == "clk"
    assert persisted["resets"][0]["name"] == "rst_n"
    assert persisted["resets"][0]["polarity"] == "low"
    assert next(p for p in persisted["ports"] if p["name"]=="result")["width"]["bits"]==13
    # Existing create with an explicit -m is still legacy compatible.
    legacy = invoke("create",top,root/"legacy","-m","sat_add13")
    assert legacy["dut"]["module"]=="sat_add13"
print("ON01 core import review: ordered graph, bindings, immutable reviewed identity and rejected writes passed")
