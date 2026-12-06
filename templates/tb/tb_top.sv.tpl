// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的纯 SV UT 仿真顶层 (tb_top)，负责时钟复位产生、
//            dut_if 与 DUT 参数化例化连接、Watchdog 超时保护以及委托 dut_test_mgr 启动测试。
// [经典用法]: 仿真运行无需修改本文件以切换用例，直接通过仿真器命令行传入
//            +TC=<tc_name|all> +TXN_NUM=<int> +TIMESCALE=<unit/prec> +TIMEOUT=<ns> +VERBOSITY=<level>。
// [使用指南]: 1. 如需调整时钟频率或上电复位脉宽，可修改 CLK_PERIOD_NS / INIT_RST_HOLD_NS；
//            2. 若 DUT 包含多时钟域或特殊电源/测试引脚，可在 u_dut 例化处补充静态绑定；
//            3. 严禁在本文件中编写 case 分支例化具体 TC，所有用例均由 dut_test_mgr 自注册调度。
// =============================================================================

module tb_top;
    import dut_pkg::*;

    // -------------------------------------------------------------------------
    // 1. Simulation Timing Parameters (DUT Parameters Imported from dut_pkg)
    // -------------------------------------------------------------------------
    parameter real CLK_PERIOD_NS      = 10.0;
    parameter int  INIT_RST_HOLD_NS   = 35;
    parameter real DEFAULT_TIMEOUT_NS = 1000000.0; // Default 1ms (1,000,000 ns)

    // -------------------------------------------------------------------------
    // 2. Clock Generation & Interface-Managed Asynchronous Reset Wire
    // -------------------------------------------------------------------------
    logic @@CLK_NAME@@ = 1'b0;
    wire  @@RST_NAME@@;

    always #((CLK_PERIOD_NS / 2.0) * 1ns) @@CLK_NAME@@ = ~@@CLK_NAME@@;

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

    // Instantiate SVA bind wrapper so single-top (-top tb_top) elaboration activates assertions
    dut_sva_bind u_dut_sva_bind();

    // -------------------------------------------------------------------------
    // 4. Power-On Reset & Test Manager Dispatch
    // -------------------------------------------------------------------------
    initial begin
        bit pass_flag;

        // Initialize global %0t log timestamp format (+TIMESCALE=<unit/prec>, default 1ns/1ps)
        dut_logger::init_timeformat();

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
            if ($test$plusargs("BYPASS_SCB")) begin
                $display("  [TB_TOP] SIMULATION PASS (BYPASS_SCB UNCHECKED)  |  DUT: @@TOP_MODULE@@  |  TIME: %0t", $time);
            end else begin
                $display("  [TB_TOP] SIMULATION PASS  |  DUT: @@TOP_MODULE@@  |  TIME: %0t", $time);
            end
            $display("========================================================================");
            $display("");
            $finish;
        end else begin
            $display("  [TB_TOP] SIMULATION FAIL  |  DUT: @@TOP_MODULE@@  |  TIME: %0t", $time);
            $display("========================================================================");
            $display("");
            $fatal(1, "[TB_TOP] Simulation failed for @@TOP_MODULE@@.");
        end
    end

    // -------------------------------------------------------------------------
    // 5. Watchdog Timeout Protection (+TIMEOUT=<ns>, default 1ms = 1000000ns)
    // -------------------------------------------------------------------------
    initial begin
        real timeout_ns  = DEFAULT_TIMEOUT_NS;
        real timeout_arg = 0.0;
        real rem_ns;

        if ($value$plusargs("TIMEOUT=%f", timeout_arg) && timeout_arg > 0.0) begin
            timeout_ns = timeout_arg;
            $display("[TB_TOP] Runtime override +TIMEOUT=%0g ns", timeout_ns);
        end

        rem_ns = timeout_ns;
        while (rem_ns > 0.0) begin
            real step_ns = (rem_ns > 1.0e6) ? 1.0e6 : rem_ns;
            #(step_ns * 1ns);
            rem_ns -= step_ns;
        end

        $display("");
        $display("========================================================================");
        $error("[TB_TOP][WATCHDOG] Simulation timed out after %0g ns (%0t)!", timeout_ns, $time);
        $display("  [TB_TOP] SIMULATION FAIL (WATCHDOG TIMEOUT)");
        $display("========================================================================");
        $fatal(1, "[TB_TOP][WATCHDOG] Simulation timed out.");
    end

endmodule : tb_top
