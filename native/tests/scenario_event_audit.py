"""S05 typed plan receipt is restriction-only, including detached raw audit."""
import json,subprocess,sys,tempfile
from pathlib import Path
cli=Path(sys.argv[1]).resolve();lh="a"*64;ph="b"*64
begin=f"[SVUT_S05_BEGIN_V1] LAYOUT={lh} PROGRAM={ph}"
stop=f"[SVUT_S05_STOP_V1] LAYOUT={lh} PROGRAM={ph} STATE=COMPLETE REASON=OK TICKS=10 DRIVE=3 ACCEPT=3 COMPLETE=3 CANCEL=0 LINE=0 COL=0"
failed=stop.replace("STATE=COMPLETE REASON=OK","STATE=FAIL REASON=TIMEOUT").replace("ACCEPT=3 COMPLETE=3","ACCEPT=2 COMPLETE=2").replace("LINE=0 COL=0","LINE=9 COL=3")
base=["[SVUT_FIELD_V1] CH=default FIELD=out REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0",
      "[SVUT_FIELDS_END_V1] COUNT=1","[TB_TOP] SIMULATION PASS"]
cases=[
 ("COMPLETE",[]),("INVALID",[begin]),("INVALID",[stop]),("INVALID",[begin,begin,stop]),
 ("INVALID",[begin,stop]), # a plan receipt by itself never proves actual physical P08/E03
 ("FAIL",[begin,failed]),("INVALID",[begin,failed.replace("TIMEOUT","OK")]),
 ("INVALID",[begin,failed.replace("STATE=FAIL","STATE=COMPLETE")]),
 ("INVALID",[begin,failed.replace("ACCEPT=2","ACCEPT=4")]),
 ("INVALID",[begin,failed.replace("COMPLETE=2","COMPLETE=3")]),
 ("INVALID",[begin,failed.replace("CANCEL=0","CANCEL=1")]),
 ("INVALID",[begin,failed.replace("TICKS=10","TICKS=18446744073709551616")]),
 ("INVALID",[begin,failed.replace(ph,"c"*64)]),
 ("INVALID",["prefix "+begin,failed]),("INVALID",[begin,failed+" "]),
 ("INVALID",[begin,failed,failed]),("INVALID",[begin,"[SVUT_S05_BAD_V1]"]),
]
with tempfile.TemporaryDirectory() as d:
 log=Path(d)/"case.log"
 for expected,rows in cases:
    log.write_text("\n".join(rows+base)+"\n")
    p=subprocess.run([cli,"audit",log,"--json","--qualification","FULL"],capture_output=True,text=True)
    result=json.loads(p.stdout)
    assert result["verdict"]==expected,(expected,rows,result)
    assert not result["judgment"]["formal_pass"] and result["judgment"]["qualification"]!="FULL",result
    assert result["judgment"]["audit"]==expected,result
    unbound=json.loads(subprocess.run([cli,"audit",log,"--json"],capture_output=True,text=True).stdout)
    assert unbound["verdict"]==expected and unbound["judgment"]["formal_pass"] is False,unbound
print(f"{len(cases)} S05 raw receipt restrictions passed")
