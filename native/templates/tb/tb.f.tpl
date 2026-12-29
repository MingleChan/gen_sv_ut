// =============================================================================
// Testbench Filelist for DUT: @@TOP_MODULE@@
// Note: Class files included inside dut_pkg.sv MUST NOT be listed separately!
// =============================================================================
+incdir+../tb/env
+incdir+../tb/tests

@@IF P09_ENABLED@@../tb/env/dut_csr_agent.sv
@@ENDIF@@@@IF P10_ACTIVE@@../tb/peripheral/svut_responders.sv
@@ENDIF@@@@IF P07_ACTIVE@@../tb/observation/svut_multiclock.sv
@@ENDIF@@../tb/env/dut_if.sv
../tb/env/dut_pkg.sv
../tb/sva/dut_sva.sv
../tb/sva/dut_sva_bind.sv
../tb/tb_top.sv
