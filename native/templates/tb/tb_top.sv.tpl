// [文件功能]: 模块 @@TOP_MODULE@@ 的纯 SV UT 仿真顶层 (tb_top)，负责时钟复位产生、
//            dut_if 与 DUT 参数化例化连接、Watchdog 超时保护以及委托 dut_test_mgr 启动测试。
// [经典用法]: 仿真运行无需修改本文件以切换用例，直接通过仿真器命令行传入
//            +TC=<tc_name|all> +TXN_NUM=<int> +TIMESCALE=<unit/prec> +TIMEOUT=<ns> +VERBOSITY=<level>。
// [使用指南]: 1. 如需调整时钟频率或上电复位脉宽，可修改 CLK_PERIOD_NS / INIT_RST_HOLD_NS；
//            2. 若 DUT 包含多时钟域或特殊电源/测试引脚，可在 u_dut 例化处补充静态绑定；
//            3. 严禁在本文件中编写 case 分支例化具体 TC，所有用例均由 dut_test_mgr 自注册调度。

module tb_top;
@@IF P07_ACTIVE@@    timeunit 1ns;
    timeprecision @@P07_PRECISION@@;
@@ENDIF@@    import dut_pkg::*;

    // 1. Simulation Timing Parameters (DUT Parameters Imported from dut_pkg)
    parameter real CLK_PERIOD_NS      = 10.0;
    parameter int  INIT_RST_HOLD_NS   = 35;
    parameter real DEFAULT_TIMEOUT_NS = 1000000.0; // Default 1ms (1,000,000 ns)

    // 2. Clock Generation & Interface-Managed Asynchronous Reset Wire
@@IF P07_ACTIVE@@@@P07_CLOCKS@@@@ENDIF@@@@IFNOT P07_ACTIVE@@    logic @@CLK_NAME@@ = 1'b0;
    wire  @@RST_NAME@@;

    always #((CLK_PERIOD_NS / 2.0) * 1ns) @@CLK_NAME@@ = ~@@CLK_NAME@@;@@ENDIF@@

    // 3. Interface & DUT Instantiation
    dut_if@@IF_PARAM_INST@@ dut_if_inst (
        .@@CLK_NAME@@(@@CLK_NAME@@)
    );

    assign @@RST_NAME@@ = dut_if_inst.@@RST_NAME@@;

@@TB_INOUT_COMMENT_OR_LOGIC@@

@@IF P09_ENABLED@@@@P09_TOP_WIRING@@
@@ENDIF@@    @@TOP_MODULE@@@@IF_PARAM_INST@@ u_dut (
@@DUT_PORT_CONNS@@
    );

@@IF P10_ACTIVE@@@@P10_INSTANTIATIONS@@
@@ENDIF@@@@IF P07_ACTIVE@@@@P07_OBSERVERS@@@@ENDIF@@    // Instantiate SVA bind wrapper so single-top (-top tb_top) elaboration activates assertions
    // TODO [可选]: 编译时设置 DEFINES=UT_ENABLE_SVA 即可启用 SVA 绑定
@@IF F10_ACTIVE@@    dut_sva_bind u_dut_sva_bind();
@@ENDIF@@@@IFNOT F10_ACTIVE@@`ifdef UT_ENABLE_SVA
    dut_sva_bind u_dut_sva_bind();
`endif
@@ENDIF@@
    // 4. Power-On Reset & Test Manager Dispatch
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
        dut_scb::begin_events();
@@IF P07_ACTIVE@@@@P07_START@@@@ENDIF@@        dut_test_mgr::run_test(dut_if_inst, pass_flag);
@@IF F10_ACTIVE@@        // Allow all sampled Reactive assertion actions to arrive before verdict.
        @(@@F10_FINISH_EDGE@@ @@CLK_NAME@@);
        if (!svut_f10_finish() || g_sva_err_cnt != 0) pass_flag=0;
@@ENDIF@@@@IF P10_ACTIVE@@        @(@@CLK_OPPOSITE_EDGE@@ @@CLK_NAME@@);
@@P10_FINISH@@
@@ENDIF@@@@IF P07_ACTIVE@@@@P07_FINISH@@@@ENDIF@@        dut_scb::end_events();

        $display("");
        $display("========================================================================");
        if (pass_flag) begin
@@IF F08_SUPPORTED@@            if (dut_scb::f08_mode()) begin
                $display("[TB_TOP] OFFLINE_CAPTURE_COMPLETE");
            end else
@@ENDIF@@            if ($test$plusargs("BYPASS_SCB")) begin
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

    // 5. Watchdog Timeout Protection (+TIMEOUT=<ns>, default 1ms = 1000000ns)
    initial begin
        static longint unsigned timeout_ns  = DEFAULT_TIMEOUT_NS;

        if ($value$plusargs("TIMEOUT=%d", timeout_ns)) begin
            $display("[TB_TOP] Runtime override +TIMEOUT=%0d ns", timeout_ns);
        end

        #(timeout_ns * 1ns);
        $display("");
        $display("========================================================================");
        $error("[TB_TOP][WATCHDOG] Simulation timed out after %0g ns (%0t)!", timeout_ns, $time);
        $display("  [TB_TOP] SIMULATION FAIL (WATCHDOG TIMEOUT)");
        $display("========================================================================");
        $fatal(1, "[TB_TOP][WATCHDOG] Simulation timed out.");
    end

endmodule : tb_top
