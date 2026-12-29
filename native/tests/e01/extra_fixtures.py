"""Post-baseline E01 hard negatives and complementary positive controls.
The 117 individually frozen A01/A02/A03/F06 tests remain unchanged.
"""
F='[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0'
E='[SVUT_FIELDS_END_V1] COUNT=1'
P='[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100'
GOOD=[F,E,P]
EXTRA=[
 ('FAIL',['',*GOOD,'[SVA][a_no_xz_result] bad']),
 ('FAIL',['','', '[FLOW_ISSUE] KIND=GAP CYCLE=8 EPOCH=0 SEQ=1',*GOOD]),
 ('COMPLETE',['[INFO] example failure tag: [FLOW_ISSUE]',*GOOD]),
 ('COMPLETE',['[INFO] checks enabled: [SVA] assertions armed',*GOOD]),
 ('FAIL',[*GOOD,'[FLOW_ISSUE] KIND=GAP CYCLE=8 EPOCH=0 SEQ=1']),
 ('FAIL',[*GOOD,'[SVA][assert_ok] violated']),
 ('FAIL',[*GOOD,'UVM_FATAL @ 102: failed']),
 ('FAIL',[*GOOD,'Error-[SV] malformed']),
 ('FAIL',[*GOOD,'"test.sv", 34: Error-[SV] unexpected']),
 ('FAIL',[*GOOD,'[SVUT_FAIL_V1] tc=caseA seed=9 ch=ADD epoch=0 sample=2 out_seq=1']),
 ('INVALID',[*GOOD,'[SVA][bad name] invalid']),
 ('INVALID',[*GOOD,'[FLOW_ISSUE] KIND=bad-name']),
 ('INVALID',[*GOOD,P]),
 ('INVALID',[*GOOD,'[SVUT_FIELD_V1]']),
 ('UNVERIFIED',[F,P]),
 ('UNVERIFIED',[P]),
 ('UNVERIFIED',['[TEST_MGR] Running ALL 2 registered testcases',*GOOD]),
 ('COMPLETE',['x'*65536,*GOOD]),
 ('INVALID',['x'*65537,*GOOD]),
 ('FAIL',[*GOOD,'DRAIN TIMEOUT']),
]
