"""Independent audit negative cases: auxiliary events may only restrict PASS."""
import json, subprocess, sys, tempfile
from pathlib import Path
cli=Path(sys.argv[1]).resolve()
field="[SVUT_FIELD_V1] CH=ADD FIELD=out REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0"
end="[SVUT_FIELDS_END_V1] COUNT=1"
terminal="[TB_TOP] SIMULATION PASS"
p9="p09_"+"1"*24
p10="p10_"+"2"*24
b9=f"[SVUT_P09_BEGIN_V1] ID={p9} KIND=APB4"
b10=f"[SVUT_P10_BEGIN_V1] ID={p10} KIND=SRAM"
s9=f"[SVUT_P09_SUMMARY_V1] ID={p9} KIND=APB4 TICKS=12 STARTED=2 COMPLETED=1 CANCELLED=1 PENDING=0 ERRORS=0 DATA=1"
s10=f"[SVUT_P10_SUMMARY_V1] ID={p10} KIND=SRAM TICKS=10 STARTED=2 COMPLETED=2 CANCELLED=0 PENDING=0 ERRORS=0"
i10=f"[SVUT_P10_ISSUE_V1] ID={p10} KIND=OOB PORT=A TICK=3"
i9=f"[SVUT_P09_ISSUE_V1] ID={p9} KIND=RESPONSE_ERR TICK=2"
tests=[
 ("COMPLETE",[]),("COMPLETE",[b9,s9,b10,s10]),
 ("INVALID",[b9]),("INVALID",[b9,b9,s9]),("INVALID",[s9]),("INVALID",[b9,s9,s9]),
 ("INVALID",[b9,s9.replace("APB4","AXI4_LITE")]),("INVALID",[b9,s9.replace("CANCELLED=1","CANCELLED=0")]),
 ("INVALID",[b9,s9.replace("TICKS=12","TICKS=18446744073709551616")]),
 ("FAIL",[b9,s9.replace("DATA=1","DATA=0")]),
 ("FAIL",[b9,i9,s9.replace("ERRORS=0","ERRORS=1")]),
 ("INVALID",[b9,i9,s9]),
 ("FAIL",[b10,i10,s10.replace("ERRORS=0","ERRORS=1")]),
 ("INVALID",[b10,i10,s10]),("INVALID",[b10,s10,i10]),
 ("INVALID",[b10,s10.replace("COMPLETED=2","COMPLETED=3")]),
 ("FAIL",[b10,s10.replace("COMPLETED=2","COMPLETED=0").replace("CANCELLED=0","CANCELLED=2")]),
 ("FAIL",[b10,s10.replace("COMPLETED=2","COMPLETED=1").replace("PENDING=0","PENDING=1")]),
 ("INVALID",["prefix "+b10,s10]),("INVALID",[b10,s10+" "]),
 ("INVALID",[b10,i10.replace("TICK=3","TICK=99"),s10.replace("ERRORS=0","ERRORS=1")]),
 ("INVALID",[b10,s10.replace("ID="+p10,"ID=p10_bad")]),
]
with tempfile.TemporaryDirectory() as t:
 p=Path(t)/"log"
 for expected, rows in tests:
    p.write_text("\n".join(rows+[field,end,terminal])+"\n")
    r=subprocess.run([cli,"audit",p,"--json","--qualification","FULL"],capture_output=True,text=True)
    j=json.loads(r.stdout)
    assert j["verdict"]==expected,(expected,rows,j)
    assert j["judgment"]["formal_pass"] is False and j["judgment"]["qualification"]!="FULL",j
    assert j["judgment"]["audit"]==expected,j
    unbound=json.loads(subprocess.run([cli,"audit",p,"--json"],capture_output=True,text=True).stdout)
    assert unbound["verdict"]==expected and unbound["judgment"]["formal_pass"] is False,unbound
print(f"{len(tests)} auxiliary receipt cases passed")
