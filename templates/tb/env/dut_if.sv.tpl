// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的验证接口 (dut_if)，统一承载 DUT 同步信号、
//            独立的 drv_cb / mon_cb 时钟块（规避边沿竞争）以及 0ns 硬件门控异步复位。
// [经典用法]: 在 tb_top 中例化并通过 virtual interface (dut_vif_t) 注入验证环境；
//            支持上电异步复位及仿真运行中途任意时刻调用 apply_async_reset() 触发复位，
//            ut_enabled + ut_epoch 硬件门控确保复位瞬间 0ns 归零且旧写回不会在复位后复活。
// [使用指南]: 1. 默认设置 input #1step 采样 skew 与 output #0 驱动 skew（Re-NBA 无竞争），门级后仿可按需调整；
//            2. 若某些输入信号在复位期间需保持高电平（如特定低有效片选），请调整 drive_reset_values()。
// =============================================================================

interface dut_if @@IF_PARAM_DECL@@(
    input logic @@CLK_NAME@@
);
@@PKG_IMPORTS@@

    // -------------------------------------------------------------------------
    // 1. Asynchronous Reset (Active-@@RST_POL@@), Epoch Counter & 0ns Hardware Gate
    // -------------------------------------------------------------------------
    logic            @@RST_NAME@@ = @@RST_ACTIVE_VAL@@;
    longint unsigned ut_epoch     = 1; // Increments on every async reset assertion
    longint unsigned ut_drive_epoch;   // 2-state default 0 (!= ut_epoch until Driver activates)
    logic            ut_valid_slot;    // 1'b1 only while Driver is actively driving a payload beat
    logic            ut_soft_stall;    // Software-only stall mirror when DUT has no physical stall pin
    event            rst_assert_ev;
    event            rst_release_ev;
    event            mon_step_ev;      // Triggered by Monitor after sampling each mon_cb edge (0ps, race-free RM sync)

    always @(@@RST_ACTIVE_EDGE@@ @@RST_NAME@@) begin
        if (@@RST_NAME@@ === @@RST_ACTIVE_VAL@@) begin
            ut_epoch++;
            -> rst_assert_ev;
        end
    end

    always @(@@RST_NAME@@) begin
        if (@@RST_NAME@@ === @@RST_INACTIVE_VAL@@) begin
            -> rst_release_ev;
        end
    end

    // Hardware gate: forces all DUT inputs to '0 (and inout to 'z) in 0ns during async reset,
    // and blocks stale pre-reset clocking-block writes from resurrecting after reset release.
    wire ut_enabled = (@@RST_NAME@@ === @@RST_INACTIVE_VAL@@) && (ut_drive_epoch === ut_epoch);
    wire ut_slot_active = ut_enabled && (ut_valid_slot === 1'b1);

    // -------------------------------------------------------------------------
    // 2. Auto-Extracted DUT Port Signals (0ns Reset-Gated + Inout Tri-State)
    // -------------------------------------------------------------------------
@@IF_SIGNAL_DECLS@@

    initial begin
@@IF_ZERO_INIT_BODY@@
    end

    // -------------------------------------------------------------------------
    // 3. Driver & Monitor Clocking Blocks (Race-Free Skew Configuration)
    // -------------------------------------------------------------------------
    clocking drv_cb @(posedge @@CLK_NAME@@);
        default input #1step output #0;
        output ut_drive_epoch;
        output ut_valid_slot;
        output ut_soft_stall;
@@IF_DRV_CB_SIGNALS@@
    endclocking : drv_cb

    clocking mon_cb @(posedge @@CLK_NAME@@);
        default input #1step output #0;
        input  ut_epoch;
        input  ut_enabled;
        input  ut_slot_active;
        input  ut_soft_stall;
@@IF_MON_CB_SIGNALS@@
    endclocking : mon_cb

    // Optional Modports for Reference
    modport drv_mp (clocking drv_cb, input @@CLK_NAME@@, input ut_epoch, output @@RST_NAME@@);
    modport mon_mp (clocking mon_cb, input @@CLK_NAME@@, input ut_epoch, input  @@RST_NAME@@);

    // -------------------------------------------------------------------------
    // 4. Asynchronous Reset Helper Tasks & Status Queries
    // -------------------------------------------------------------------------
    function automatic bit is_reset_active();
        return (@@RST_NAME@@ === @@RST_ACTIVE_VAL@@);
    endfunction

    // Schedule safe idle values into drv_cb registers (hardware gate already zeroes pins in 0ns)
    task automatic drive_reset_values();
        drv_cb.ut_valid_slot <= 1'b0;
        drv_cb.ut_soft_stall <= 1'b0;
        // TODO [可选]: 若个别输入端口的安全复位态非全0（如低有效控制信号），请在此处覆盖
@@IF_RESET_SIGS_BODY@@
    endtask

    // Block until asynchronous reset asserts
    task automatic wait_reset_assert();
        @(rst_assert_ev);
    endtask

    // Block until asynchronous reset is deasserted and aligned to next posedge clk
    task automatic wait_reset_release();
        wait (@@RST_NAME@@ === @@RST_INACTIVE_VAL@@);
        @(posedge @@CLK_NAME@@);
    endtask

    // Trigger asynchronous reset (usable both at time-0 power-on and mid-simulation)
    task automatic apply_async_reset(int hold_ns = 35);
        @@RST_NAME@@ = @@RST_ACTIVE_VAL@@;
        drive_reset_values();
        #(hold_ns * 1ns);
        @(posedge @@CLK_NAME@@);
        #1ns;
        @@RST_NAME@@ = @@RST_INACTIVE_VAL@@;
    endtask

endinterface : dut_if
