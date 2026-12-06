// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的纯 SV UT 仿真顶层 (tb_top)，负责时钟复位产生、
//            dut_if 与 DUT 参数化例化连接、Watchdog 超时保护以及委托 dut_test_mgr 启动测试。
// [经典用法]: 仿真运行无需修改本文件以切换用例，直接通过仿真器命令行传入
//            +TC=<tc_name> +TXN_NUM=<int> +TIMEOUT=<cycles> +VERBOSITY=<level>。
// [使用指南]: 1. 如需调整时钟频率或上电复位脉宽，可修改 CLK_PERIOD_NS / INIT_RST_HOLD_NS；
//            2. 若 DUT 包含多时钟域或特殊电源/测试引脚，可在 u_dut 例化处补充静态绑定；
//            3. 严禁在本文件中编写 case 分支例化具体 TC，所有用例均由 dut_test_mgr 自注册调度。
// =============================================================================
`timescale 1ns/1ps

module tb_top;
    import dut_pkg::*;

    // -------------------------------------------------------------------------
    // 1. DUT Parameters & Simulation Timing Parameters
    // -------------------------------------------------------------------------
@@PKG_PARAM_DECLS@@

    parameter real CLK_PERIOD_NS    = 10.0;
    parameter int  INIT_RST_HOLD_NS = 35;
    parameter int  DEFAULT_TIMEOUT  = 200000;

    // -------------------------------------------------------------------------
    // 2. Clock Generation & Interface-Managed Asynchronous Reset Wire
    // -------------------------------------------------------------------------
    logic @@CLK_NAME@@ = 1'b0;
    wire  @@RST_NAME@@;

    always #(CLK_PERIOD_NS / 2.0) @@CLK_NAME@@ = ~@@CLK_NAME@@;

    // -------------------------------------------------------------------------
    // 3. Interface & DUT Instantiation
    // -------------------------------------------------------------------------
    dut_if@@IF_PARAM_INST@@ dut_if_inst (
        .@@CLK_NAME@@(@@CLK_NAME@@)
    );

    assign @@RST_NAME@@ = dut_if_inst.@@RST_NAME@@;

@@TB_INOUT_COMMENT_OR_LOGIC@@

    @@TOP_MODULE@@@@IF_PARAM_INST@@ u_dut (
@@DUT_PORT_CONNS@@
    );

    // -------------------------------------------------------------------------
    // 4. Initial Power-On Reset & Test Manager Dispatch
    // -------------------------------------------------------------------------
    initial begin
        bit pass_flag;
        // Initialize all DUT inputs to safe reset state before time-0 edges
        dut_if_inst.drive_reset_values();

        // Trigger initial power-on asynchronous reset via interface task
        fork
            dut_if_inst.apply_async_reset(INIT_RST_HOLD_NS);
        join_none

        // Delegate testcase creation, execution, and summary to dut_test_mgr
        dut_test_mgr::run_test(dut_if_inst, pass_flag);

        $display("");
        $display("========================================================================");
        if (pass_flag) begin
            $display("  [TB_TOP] SIMULATION PASS  |  DUT: @@TOP_MODULE@@  |  TIME: %0t", $time);
        end else begin
            $display("  [TB_TOP] SIMULATION FAIL  |  DUT: @@TOP_MODULE@@  |  TIME: %0t", $time);
        end
        $display("========================================================================");
        $display("");
        $finish;
    end

    // -------------------------------------------------------------------------
    // 5. Watchdog Timeout Protection (+TIMEOUT=<cycles>)
    // -------------------------------------------------------------------------
    initial begin
        int unsigned timeout_cycles;
        int unsigned cyc_cnt;
        timeout_cycles = DEFAULT_TIMEOUT;
        if ($value$plusargs("TIMEOUT=%d", timeout_cycles)) begin
            $display("[TB_TOP] Runtime override +TIMEOUT=%0d cycles", timeout_cycles);
        end

        cyc_cnt = 0;
        while (cyc_cnt < timeout_cycles) begin
            @(posedge @@CLK_NAME@@);
            cyc_cnt++;
        end

        $display("");
        $display("========================================================================");
        $error("[TB_TOP][WATCHDOG] Simulation timed out after %0d clock cycles (%0t)!",
               timeout_cycles, $time);
        $display("  [TB_TOP] SIMULATION FAIL (WATCHDOG TIMEOUT)");
        $display("========================================================================");
        $finish;
    end

    // -------------------------------------------------------------------------
    // 6. Optional Waveform Dump (+DUMP_FSDB / +DUMP_VCD)
    // -------------------------------------------------------------------------
    initial begin
        if ($test$plusargs("DUMP_VCD")) begin
            $dumpfile("@@TOP_MODULE@@_ut.vcd");
            $dumpvars(0, tb_top);
        end
`ifdef FSDB
        if ($test$plusargs("DUMP_FSDB")) begin
            $fsdbDumpfile("@@TOP_MODULE@@_ut.fsdb");
            $fsdbDumpvars(0, tb_top, "+all");
        end
`endif
    end

endmodule : tb_top
