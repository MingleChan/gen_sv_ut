"""Black-box CLI tests of single-run evidence, independent of the producer."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

field = "[SVUT_FIELD_V1] CH=ADD FIELD=carry_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0"
issue = "[SVUT_ISSUE_V1] KIND=EXTRA CH=- TXN=- CYCLE=43 FIELD=valid_o EXP=0 ACT=1"
end = "[SVUT_FIELDS_END_V1] COUNT=1"
ok = "  [TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100"
fail = "  [TB_TOP] SIMULATION FAIL  |  DUT: demo_alu  |  TIME: 100"
skip = field.replace("CHECKED=1 MISSED=0","CHECKED=0 MISSED=1")
none = field.replace("REQUIRED=1 CHECKED=1","REQUIRED=0 CHECKED=0")
bypass = ok.replace("PASS","PASS (BYPASS_SCB UNCHECKED)")
huge = field.replace("REQUIRED=1","REQUIRED=18446744073709551616")
indexed = issue.replace("FIELD=valid_o","FIELD=lanes[0][2]").replace("ACT=1","ACT=aXzF")
lane = field.replace("carry_o","lanes[0][2]")
maximum = "18446744073709551615"
summary = "[SCOREBOARD SUMMARY] CHANNELS: 1 | MATCH: 1 | MISMATCH: 0 | FIELDS: 1 | MISSING: 0 | UNEXPECTED: 0 | RESETS: 0"
logger = "[LOGGER SUMMARY] INFO: 2 | WARN: 0 | ERROR: 0 (MaxAllowed: 20)"
tests = [
    ("COMPLETE",[field,end,ok]),
    ("COMPLETE",[field,field.replace("ADD","XOR"),end[:-1]+"2",ok]),
    ("INCOMPLETE",[skip,end,ok]),
    ("INCOMPLETE",[none,end,ok]),
    ("FAIL",[field.replace("UNKNOWN=0","UNKNOWN=1"),end,ok]),
    ("FAIL",[field.replace("DIFF=0","DIFF=1"),end,ok]),
    ("FAIL",[issue,field,end,ok]),
    ("FAIL",[issue.replace("EXTRA","MISSING").replace("CYCLE=43 FIELD=valid_o","CYCLE=- FIELD=-"),fail]),
    ("FAIL",[fail]),("FAIL",[field,end,fail]),("FAIL",["[ERROR] X",field,end,ok]),
    ("INVALID",[issue.replace("EXTRA","BAD"),field,end,ok]),
    ("INVALID",[field,end,ok,fail]),("INVALID",[field,end,ok,ok]),
    ("INVALID",[field,field,end[:-1]+"2",ok]),("INVALID",[huge,end,ok]),
    ("INVALID",[field.replace("CHECKED=1","CHECKED=2"),end,ok]),
    ("INVALID",[field.replace("MISSED=0","MISSED=1"),end,ok]),
    ("INVALID",[field,end[:-1]+"0",ok]),("INVALID",[field,end,end,ok]),
    ("INVALID",[field,ok,end]),("INVALID",[field.replace("ADD","<bad>"),end,ok]),
    ("UNVERIFIED",[field,end,bypass]),("UNVERIFIED",[field,end]),
    ("UNVERIFIED",[field,ok]),("UNVERIFIED",[ok]),("UNVERIFIED",[]),
    # A01. Array suffixes belong to the field only. UNKNOWN and DIFF can overlap.
    ("COMPLETE",[lane,lane.replace("[2]","[3]"),end[:-1]+"2",ok]),
    ("COMPLETE",[field.replace("=1","="+maximum),end,ok]),
    ("FAIL",[indexed,issue,lane,end,ok]),
    ("FAIL",[field.replace("UNKNOWN=0 DIFF=0","UNKNOWN=1 DIFF=1"),end,ok]),
    ("INVALID",[field.replace("ADD","ADD[2]"),end,ok]),
    ("INVALID",[field.replace("UNKNOWN=0","UNKNOWN=2"),end,ok]),
    ("INVALID",[field.replace("DIFF=0","DIFF=2"),end,ok]),
    ("INVALID",[issue.replace("CYCLE=43","CYCLE="+maximum+"0"),field,end,ok]),
    ("INVALID",[issue.replace("ACT=1","ACT=<failure/>"),field,end,ok]),
    # A02. A malformed or hidden record cannot be ignored beside a good set.
    ("INVALID",["prefix "+issue,field,end,ok]),
    ("INVALID",[issue+" ",field,end,ok]),
    ("INVALID",[field.replace(" CH=", "  CH="),end,ok]),
    ("INVALID",[field,end,ok+" [TB_TOP] SIMULATION FAIL"]),
    ("INVALID",[field,end,ok,"prefix "+fail]),
    ("INVALID",[field,end,ok,"[TB_TOP] SIMULATION"]),
    ("INVALID",[field,end,ok,"[TB_TOP]  SIMULATION FAIL"]),
    ("INVALID",[field,end,ok,"[TB_TOP] SIMU"]),
    ("INVALID",[field,end,ok,"[SVUT_ISSU"]),
    ("INVALID",[field,end,ok,"[SVUT_FIEL"]),
    ("INVALID",[field,end,ok+"\x00FAIL"]),
    ("INVALID",[field,end,ok.split("DUT:")[0]]),
    ("INVALID",[field,end,ok.split("100")[0]]),
    ("INVALID",[field,end,ok+" [ERROR]"]),
    ("INVALID",[field,end,issue,ok]),
    ("INVALID",[field,end,ok,issue]),
    ("INVALID",[field,end,ok,"[SVUT_ISSUE_V1] KIND="]),
    ("INVALID",[field,end,ok,"[SVUT_FIELD_V2] future"]),
    ("INVALID",[field,end,ok,"[SVUT_ISSUE_V1] "+"A"*65536]),
    # A03. Preserve actual failure evidence even with a superficially good terminal.
    ("COMPLETE",[field,end,summary,logger,ok.replace("100","100.250ns")]),
    ("COMPLETE",[field,end,"[TB_TOP] SIMULATION PASS"]),
    ("UNVERIFIED",["[SCOREBOARD SUMMARY] BYPASS MODE (+BYPASS_SCB)",field,end,ok]),
    ("UNVERIFIED",["[WARN ] +BYPASS_SCB active: Scoreboard comparison bypassed",field,end,ok]),
    ("UNVERIFIED",["[TEST_MGR] Runtime config: +TC=main +TXN_NUM=1 +BYPASS_SCB",field,end,ok]),
    ("FAIL",[field,end,ok,"[FAIL] tc_bad"]),
    ("FAIL",[field,end,ok,"[TIMEOUT] simulation"]),
    ("FAIL",[field,end,ok,"[TEST_MGR] +TC=all Summary: TOTAL=2 | PASS=1 | FAIL=1"]),
    ("FAIL",[field,end,ok,"[INFO] Finished Testcase abc (Result=FAIL)"]),
    ("FAIL",[field,end,summary.replace("| MATCH: 1","| MATCH: 0"),ok]),
    ("FAIL",[field,end,summary.replace("FIELDS: 1","FIELDS: 0"),ok]),
    ("FAIL",[field,end,logger.replace("ERROR: 0","ERROR: 1"),ok]),
    ("FAIL",[field,end,ok,"DRAIN TIMEOUT"]),
    ("FAIL",[field,end,ok,"[FATAL] aborted"]),
    ("FAIL",[issue,skip,end,bypass]),
    ("INCOMPLETE",[issue.replace("EXTRA","SKIP"),field,end,ok]),
]
for bad in ("[0]", "lanes[]", "lanes[-1]", "lanes[1:0]", "lanes[01]", "lanes[0]oops",
            "lanes[2][", "lanes[3][x]", "lanes[18446744073709551616]", "a"*1025):
    tests.extend([("INVALID",[field.replace("carry_o",bad),end,ok]),
                  ("INVALID",[indexed.replace("lanes[0][2]",bad),field,end,ok])])
for key in ("MISMATCH", "MISSING", "UNEXPECTED"):
    tests.append(("FAIL",[field,end,summary.replace(key+": 0",key+": 1"),ok]))
rule = ("[SVUT_OBLIGATION_V1] CH=ADD BEAT=1 FIELD=result_o REQUIRED=1 CHECKED=1 "
        "MISSED=0 UNKNOWN=0 DIFF=0 UNREACHED=2 WAIVED=0 MASK=ff REASON=-")
trailer = "[SVUT_OBLIGATIONS_END_V1] COUNT=1"
unreached = rule.replace("REQUIRED=1 CHECKED=1", "REQUIRED=0 CHECKED=0")
waived = unreached.replace("WAIVED=0", "WAIVED=1").replace("REASON=-", "REASON=73706563")
missing = rule.replace("CHECKED=1 MISSED=0", "CHECKED=0 MISSED=1")
tests.extend([
    ("COMPLETE",[rule,trailer,ok]),
    ("COMPLETE",[rule,rule.replace("BEAT=1","BEAT=0"),trailer[:-1]+"2",field,end,ok]),
    ("COMPLETE",[waived,trailer,field,end,ok]),
    ("INCOMPLETE",[waived,trailer,ok]),
    ("INCOMPLETE",[unreached,trailer,field,end,ok]),
    ("INCOMPLETE",[missing,trailer,field,end,ok]),
    ("FAIL",[rule.replace("UNKNOWN=0","UNKNOWN=1"),trailer,field,end,ok]),
    ("FAIL",[rule.replace("DIFF=0","DIFF=1"),trailer,ok]),
    ("UNVERIFIED",[rule,field,end,ok]),
    ("UNVERIFIED",[rule,trailer,field,ok]),
    ("INVALID",[rule,trailer,field.replace("carry_o","result_o"),end,ok]),
    ("INVALID",[waived.replace("73706563","20"),trailer,field,end,ok]),
    ("INVALID",[waived.replace("73706563","ff"),trailer,field,end,ok]),
    ("INVALID",[rule,rule,trailer[:-1]+"2",ok]),
    ("INVALID",[rule,trailer,trailer,ok]),
    ("INVALID",[rule,trailer[:-1]+"2",ok]),
    ("INVALID",[field,end,ok,"[SVUT_OBL"]),
    ("INVALID",[waived.replace("73706563","-"),trailer,field,end,ok]),
])
for before,after in [("MASK=ff","MASK=0"),("BEAT=1","BEAT=-1"),("MASK=ff","MASK=fx"),
                     ("REASON=-","REASON=f"),("MISSED=0","MISSED=2")]:
    tests.append(("INVALID",[rule.replace(before,after),trailer,field,end,ok]))
with tempfile.TemporaryDirectory() as tmp:
    log=Path(tmp)/"日志 with spaces.log"
    for ix,(expect,lines) in enumerate(tests):
        log.write_bytes(("\r\n".join(lines)+"\r\n").encode())
        for option in ("--json","--junit",""):
            p=subprocess.run([sys.argv[1],"audit",str(log),*([option] if option else [])],
                             capture_output=True,text=True,timeout=10)
            assert p.returncode == int(expect!="COMPLETE"), (ix,p)
            if option=="--json":
                data=json.loads(p.stdout)
                assert data["verdict"]==expect,(ix,data)
                if lines == [waived,trailer,field,end,ok]:
                    o = data["obligations"][0]
                    assert o["reason"]=="spec"
                    assert (o["beat"],o["unreached"],o["waived"],o["reason_hex"]) == (1,2,1,"73706563")
                if lines and lines[0] == indexed:
                    assert data["first_issue"]["field"]=="lanes[0][2]" and data["first_issue"]["actual"]=="aXzF"
                elif lines and lines[0] == issue:
                    assert data["first_issue"]["cycle"]=="43" and data["first_issue"]["txn"]=="-"
            elif option:
                root=ET.fromstring(p.stdout)
                assert int(root.attrib["failures"])==p.returncode
                if p.returncode:
                    assert root.find("testcase/failure").attrib["type"]==expect
            else:
                assert p.stdout.startswith(expect+" "), (ix,p)
    errors = [([],2),(["--json"],2),(["--junit"],2),([str(log),"--bad"],2),
              ([str(log),"--json","--junit"],2),([str(log)+".absent"],1),([tmp],1)]
    for args,rc in errors:
        assert subprocess.run([sys.argv[1],"audit",*args],capture_output=True).returncode==rc
    for option in ("--json","--junit"):
        missing=subprocess.run([sys.argv[1],"audit",str(log)+".absent",option],capture_output=True,text=True)
        assert missing.returncode==1
        if option=="--json":
            assert json.loads(missing.stdout)["verdict"]=="UNVERIFIED"
        else:
            assert ET.fromstring(missing.stdout).attrib["failures"]=="1"
print(len(tests),"audit fixtures, text/JSON/JUnit;",len(errors)+2,"CLI errors passed")
