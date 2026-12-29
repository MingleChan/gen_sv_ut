"""Generated adapter wiring must not survive a changed accepted-disk binding."""
import json,subprocess,sys,tempfile
from pathlib import Path
from p10_responders import typed_contract
cli=Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="aux-ownership-") as tmp:
    p=typed_contract(cli,Path(tmp))
    ir=p/"svut.project.json"
    original=ir.read_bytes();top=p/"tb/tb_top.sv";text=top.read_text()
    assert ".payload({dut_if_inst.out_data})" in text
    top.write_text(text.replace(".payload({dut_if_inst.out_data})",".payload(8'h00)"))
    check=subprocess.run([cli,"sync",p,"--save","--accept-disk"],capture_output=True,text=True)
    assert check.returncode!=0 and ir.read_bytes()==original,(check.returncode,check.stdout[-1000:],check.stderr)
    top.write_text(text)
    # Named user region changes must remain possible; structural ownership is
    # protected independently of content in intentional editable regions.
    rm=p/"tb/env/dut_rm.sv";src=rm.read_text()
    assert "// USER_CODE_BEGIN: rm0" in src
    rm.write_text(src.replace("// USER_CODE_BEGIN: rm0","// USER_CODE_BEGIN: rm0\n        // user reviewed additional model comment"))
    check=subprocess.run([cli,"sync",p,"--save","--accept-disk"],capture_output=True,text=True)
    assert check.returncode==0,(check.stdout[-1000:],check.stderr)
    doc=json.loads(ir.read_text())
    row=next(r for r in doc["sources"] if r["path"]=="tb/env/dut_rm.sv")
    owner=doc["ownership"][row["id"]]
    assert owner["kind"]=="managed" and owner.get("auxiliary_skeleton_sha256")
print("auxiliary structural ownership preserved, reviewed user region retained: PASS")
