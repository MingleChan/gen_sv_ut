// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的流水线反压与中途异步复位综合压力用例 (tc_backpressure)，
//            演示多态切换至隔拍流水线参考模型 (dut_rm_pipe)，闭环验证全局/局部反压挂起保持机制，
//            并包含仿真运行中途触发异步复位与恢复续跑的完整工程示范。
// [经典用法]: 仿真命令行指定 +TC=tc_backpressure +TXN_NUM=200 运行反压与中途复位回归。
// [使用指南]: 1. 请根据 DUT 实际流水线级数修改 PIPE_LATENCY 参数（默认为 1 拍）；
//            2. 若不希望在本用例中触发中途异步复位，可将 enable_mid_reset 设为 1'b0。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_TC_BACKPRESSURE_SV
`define @@TOP_MODULE_UPPER@@_TC_BACKPRESSURE_SV

class tc_backpressure extends base_test;
    `DUT_REGISTER_TEST(tc_backpressure)

    // TODO [用户修改]: 请将 PIPE_LATENCY 调整为 @@TOP_MODULE@@ 的真实流水线级数
    localparam int PIPE_LATENCY = 1;
    bit enable_mid_reset        = 1'b1;

    function new(string name = "tc_backpressure");
        super.new(name);
    endfunction

    virtual function void build();
        int                         eff_latency = PIPE_LATENCY;
        dut_rm_pipe #(PIPE_LATENCY) pipe_rm;
        super.build();

        if ($value$plusargs("PIPE_LATENCY=%d", eff_latency) && eff_latency >= 1) begin
            log.info(name, $sformatf("Runtime override +PIPE_LATENCY=%0d", eff_latency));
        end else begin
            eff_latency = PIPE_LATENCY;
        end
        if ($test$plusargs("NO_MID_RST")) begin
            enable_mid_reset = 1'b0;
            log.info(name, "Runtime override +NO_MID_RST: mid-simulation async reset disabled.");
        end

        // Polymorphically inject N-cycle pipeline RM (supports stall freeze)
        pipe_rm = new("bp_pipe_rm", eff_latency);
        env.set_rm(pipe_rm);

        // Enable initial random local/downstream stall controller in Driver
        env.drv.stall_cfg.stall_enable  = 1'b1;
        env.drv.stall_cfg.stall_prob    = 35;
        env.drv.stall_cfg.min_stall_cyc = 1;
        env.drv.stall_cfg.max_stall_cyc = 4;
    endfunction

    virtual task run_stim();
        int unsigned     first_half;
        int unsigned     second_half;
        burst_stall_stim bp_stim_1 = new("bp_burst_phase1");
        burst_stall_stim bp_stim_2 = new("bp_burst_phase2");

        first_half  = (txn_num >= 2) ? (txn_num / 2) : txn_num;
        second_half = txn_num - first_half;

        // Phase 1: Run burst + stall closed-loop traffic
        start_stim(bp_stim_1, first_half);

        // Mid-Simulation Asynchronous Reset Injection & Seamless Recovery Demo
        if (enable_mid_reset && second_half > 0) begin
            log.info(name, "Injecting mid-simulation asynchronous reset during active traffic...");
            vif.apply_async_reset(33);
            vif.wait_reset_release();
            log.info(name, "Mid-simulation reset released; starting Phase 2 traffic.");
        end

        // Phase 2: Resume burst + stall closed-loop traffic post-reset
        if (second_half > 0) begin
            start_stim(bp_stim_2, second_half);
        end
    endtask

endclass : tc_backpressure

`endif // @@TOP_MODULE_UPPER@@_TC_BACKPRESSURE_SV
