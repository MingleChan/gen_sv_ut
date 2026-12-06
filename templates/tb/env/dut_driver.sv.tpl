// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的总线驱动器 (dut_driver) 与独立反压策略控制器 (dut_stall_cfg)。
//            实现反压闭环：反压有效时保持当前总线数据不变，并挂起激励发生器的下一笔请求。
// [经典用法]: 并行运行数据驱动线程与局部 Stall 驱动线程；支持仿真中途异步复位安全中止与恢复。
// [使用指南]: 1. 已自动填充输入信号驱动与反压条件，请核对 is_backpressured() 及 drive_stall_pin()；
//            2. 若协议包含多拍突发帧头/帧尾握手（如 AXI WLAST/TLAST），可扩展 drive_one_txn()。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_DRIVER_SV
`define @@TOP_MODULE_UPPER@@_DUT_DRIVER_SV

class dut_stall_cfg;
    bit          stall_enable  = 1'b0; // Enable local/downstream stall generation
    int unsigned stall_prob    = 30;   // Probability (0~100) of asserting stall
    int unsigned min_stall_cyc = 1;    // Minimum hold cycles per stall event
    int unsigned max_stall_cyc = 4;    // Maximum hold cycles per stall event
endclass : dut_stall_cfg

class dut_driver;
    string               name;
    dut_vif_t            vif;
    dut_logger           log;
    mailbox #(dut_txn)   req_mbx;
    dut_stall_cfg        stall_cfg;

    // Handshake completion & reset abort notification events back to Stimulus
    event                item_done_ev;
    event                reset_abort_ev;

    int unsigned         driven_cnt     = 0;
    protected bit        curr_stall_val = 1'b0;

    function new(
        string             name    = "dut_driver",
        dut_vif_t          vif     = null,
        mailbox #(dut_txn) req_mbx = null,
        dut_logger         log     = null
    );
        this.name      = name;
        this.vif       = vif;
        this.req_mbx   = req_mbx;
        this.log       = log;
        this.stall_cfg = new();
    endfunction

    // Reset cleanup invoked by dut_env::on_reset()
    virtual function void on_reset();
        dut_txn dummy;
        curr_stall_val = 1'b0;
        while (req_mbx != null && req_mbx.try_get(dummy)) begin end
        -> reset_abort_ev;
        log.info(name, "Driver state and pending request queue cleared on reset.");
    endfunction

    virtual task run();
        // Align onto mon_cb (#1step sampled inputs ready, drv_cb output #0 Re-NBA pending)
        @(vif.mon_cb);
        curr_stall_val = 1'b0;
        drive_idle();
        drive_stall_pin(1'b0);
        fork
            drive_data_loop();
            drive_stall_loop();
        join
    endtask

    // -------------------------------------------------------------------------
    // Closed-Loop Data Driver Thread (Holds Data & Suspends Req Under Stall/BP)
    // -------------------------------------------------------------------------
    virtual task drive_data_loop();
        dut_txn txn;
        forever begin
            // Wait for next transaction; if none immediately queued, hold bus idle
            // and re-align onto mon_cb edge after req_mbx.get() unblocks
            if (!req_mbx.try_get(txn)) begin
                drive_idle();
                req_mbx.get(txn);
                @(vif.mon_cb);
            end

            // Optional inter-transaction bubble cycles before asserting valid
            repeat (txn.idle_cycles) begin
                drive_idle();
                @(vif.mon_cb);
            end

            drive_one_txn(txn);
            driven_cnt++;
            `DUT_LOG_DBG(log, name, $sformatf("Handshake completed for %s", txn.sprint()));

            // Notify Stimulus Generator that bus accepted this txn (closed-loop release)
            -> item_done_ev;
            // Yield 1 delta cycle so back-to-back burst stimulus can enqueue next txn cleanly
            #0;
        end
    endtask

    virtual task drive_one_txn(dut_txn txn);
        drive_payload(txn);
        // Sample handshake on next clock edge(s); hold payload unchanged while backpressured
        do begin
            @(vif.mon_cb);
        end while (is_backpressured());
    endtask

    // -------------------------------------------------------------------------
    // Decoupled Local/Downstream Stall Controller Thread (Phase-Aligned to mon_cb)
    // -------------------------------------------------------------------------
    virtual task drive_stall_loop();
        int unsigned hold_cycles = 0;
        bit          next_stall;
        forever begin
            @(vif.mon_cb);
            if (!stall_cfg.stall_enable) begin
                hold_cycles = 0;
                next_stall  = 1'b0;
            end else if (hold_cycles > 0) begin
                hold_cycles--;
                next_stall = 1'b1;
            end else if ($urandom_range(0, 99) < stall_cfg.stall_prob) begin
                next_stall  = 1'b1;
                hold_cycles = $urandom_range(stall_cfg.min_stall_cyc, stall_cfg.max_stall_cyc);
                if (hold_cycles > 0) hold_cycles--;
            end else begin
                next_stall = 1'b0;
            end

            curr_stall_val = next_stall;
            drive_stall_pin(curr_stall_val);
        end
    endtask

    // -------------------------------------------------------------------------
    // Protocol Delegation (Configured Centrally in dut_protocol.sv)
    // -------------------------------------------------------------------------
    virtual task drive_payload(dut_txn txn);
@@DRV_DRIVE_PAYLOAD_BODY@@
        // Re-apply active downstream stall pin so payload drive never clobbers drive_stall_loop
        dut_protocol::drive_stall(vif, curr_stall_val);
    endtask

    virtual task drive_idle();
        // TODO [可选]: 空闲拍默认将所有输入置零；若有低有效空闲控制信号请在此覆盖
@@DRV_DRIVE_IDLE_BODY@@
        dut_protocol::drive_stall(vif, curr_stall_val);
    endtask

    virtual task drive_stall_pin(bit stall_val);
        dut_protocol::drive_stall(vif, stall_val);
    endtask

    virtual function bit is_backpressured();
        return dut_protocol::is_backpressured(vif);
    endfunction

endclass : dut_driver

`endif // @@TOP_MODULE_UPPER@@_DUT_DRIVER_SV
