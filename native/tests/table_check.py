"""ON02. Actual E06 creation from nested lists and real Icarus/vvp."""
from copy import deepcopy
from pathlib import Path
import hashlib
import json
import re
import shutil
import subprocess
import sys
import tempfile

CLI, CC, VVP = map(str, map(Path.resolve, map(Path, sys.argv[1:4])))
SOURCE = Path(__file__).parent / "fixtures" / "on02"


def call(*args, code=0):
    p = subprocess.run([CLI, *args], text=True, capture_output=True, timeout=60)
    assert p.returncode == code, (p.returncode, args, p.stderr, p.stdout[:1200])
    return json.loads(p.stdout)


def create(name, old="", new=""):
    src = root / (name+" sources")
    shutil.copytree(SOURCE, src)
    rtl = src / "rtl" / "sat_add13.sv"
    if old:
        text = rtl.read_text()
        assert old in text
        rtl.write_text(text.replace(old, new))
    project = root / name
    call("project-ir", "create", src/"top.f", project, "-m", "sat_add13",
         "--clk", "clk", "--edge", "posedge", "--rst", "rst_n", "--rst_pol", "low")
    return project


def run(project, table, ok=True, *args):
    file = root / "输入与期望.json"
    file.write_text(json.dumps(table))
    result = call("backend", "quick", project, "--profile", "table", "--table", file,
                  "--iverilog", CC, "--vvp", VVP, *args, code=0 if ok else 1)
    assert not result["judgment"]["formal_pass"]
    assert result["judgment"]["smoke_pass"] is ok
    if "error" not in result:
        assert result["table"]["sha256"] == hashlib.sha256(file.read_bytes()).hexdigest()
        assert result["judgment"]["qualification"] == "LIMITED"
    return result


with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    good = create("normal")
    layout = call("backend", "table-layout", good)
    assert [c["name"] for c in layout["columns"] if c["signed"]] == ["a","b","result"]
    table = dict(schema="svut.table.v1", binding=layout["binding"], latency=2,
                 input_valid="in_valid", output_valid="out_valid", masks={"result":"0x1fff"},
                 rows=[dict(in_valid="1", a=str(a), b=str(b), result=str(expected))
                       for a,b,expected in [(1,2,3),(4095,1,4095),(-4096,-1,-4096),(-3,2,-1)]])
    evidence = root / "evidence"
    evidence.mkdir()
    good_result = run(good,table,True,"--evidence",evidence)
    obligation, = good_result["audit"]["obligations"]
    assert (obligation["required"],obligation["checked"],obligation["diff"],obligation["missed"]) == (4,4,0,0)
    assert not call("audit", evidence/"simulation.log", "--json")["judgment"]["formal_pass"]
    fault = create("wrap", "sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum", "sum")
    result = run(fault,table,False)
    first = result["audit"]["first_issue"]
    assert first == dict(channel="quick", field="result", txn="2", cycle="3", kind="DIFF",
                         expected="0fff", actual="1000"), first
    assert result["audit"]["obligations"][0]["diff"] == 2
    print("F2 normal",obligation,"wrap",first)
    missing = run(create("missing","out_valid <= v1;", "out_valid <= 0;"),table,False)
    assert missing["audit"]["obligations"][0]["missed"] == 4
    assert missing["audit"]["first_issue"]["kind"] == "MISSING"
    assert run(good,{**table,"latency":3},False)["audit"]["first_issue"]["kind"] == "EXTRA"
    bubble = deepcopy(table)
    bubble["rows"].insert(1,dict(in_valid="0",a="0",b="0"))
    assert run(good,bubble)["audit"]["obligations"][0]["required"] == 4
    unknown = create("unknown","result <= saturated;","result <= {saturated[12:1],1'bx};")
    assert run(unknown,table,False)["audit"]["first_issue"]["kind"] == "UNKNOWN"
    run(unknown,{**table,"masks":{"result":"0x1ffe"}})
    invalid = [dict(rows=[]),dict(masks={"result":"0"}),dict(input_valid="a"),
               dict(output_valid="result"),dict(latency=-1),dict(binding="previous"),
               dict(rows=[dict(in_valid="0",a="0",b="0")])]
    for value in [None,"","4096","-4097","0x2000","1; $finish;"]:
        row = table["rows"][0].copy()
        if value is None:
            del row["result"]
        else:
            row["result"] = value
        invalid.append(dict(rows=[row]))
    for change in invalid:
        denied = run(good,{**table,**change},False)
        assert "error" in denied and "run_exit_code" not in denied, change
    wider = create("new width","[12:0] a, b","[13:0] a, b")
    assert "error" in run(wider,table,False)
    print("F2 negative cases, bubble, unknowns, masks, interface identity OK")

    # Exercise the flat table format actually written by Studio and the
    # production preview/accept transaction. A new digest alone is insufficient.
    for name in ["renamed", "widened", "narrowed"]:
        evolved = create(name)
        saved = evolved / "svut.table.json"
        saved.write_text(json.dumps(table))
        source = root / (name + " sources") / "rtl/sat_add13.sv"
        args = ["project-ir", "evolve", evolved]
        if name == "renamed":
            source.write_text(re.sub(r"\ba\b", "in_a", source.read_text()))
            args += ["--renames", "a=in_a"]
        else:
            width = "15" if name == "widened" else "7"
            source.write_text(source.read_text().replace("[12:0] a, b", f"[{width}:0] a, b"))
        if name == "narrowed":
            p = subprocess.run([CLI, *args], text=True, capture_output=True, timeout=60)
            assert p.returncode and json.loads(saved.read_text()) == table
            continue
        review = call(*args)
        assert not review["committed"] and json.loads(saved.read_text()) == table
        receipt = call(*args, "--accept", review["review_digest"])
        edited = json.loads(saved.read_text())
        assert receipt["committed"] and len(edited["rows"]) == 4
        if name == "renamed":
            assert all("in_a" in r and "a" not in r for r in edited["rows"])
        assert edited["binding"] == call("backend", "table-layout", evolved)["binding"]
        assert run(evolved, edited)["audit"]["obligations"][0]["checked"] == 4
    print("table migration: width, rename and overflow PASS")
