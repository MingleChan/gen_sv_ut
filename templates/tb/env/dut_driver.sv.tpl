// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的总线驱动器 (dut_driver)，实现闭环数据驱动线程。
//            每笔事务驱动完成后通过 item_done_ev 通知激励发生器释放下一笔请求。
// [经典用法]: 顺序运行数据驱动线程；支持仿真中途异步复位安全中止与恢复。
// [使用指南]: 1. 已自动填充输入信号驱动，请核对 drive_payload() / drive_idle() 赋值体；
//            2. 若协议包含多拍突发帧头/帧尾握手（如 AXI WLAST/TLAST），可扩展 drive_one_txn()。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_DRIVER_SV
`define @@TOP_MODULE_UPPER@@_DUT_DRIVER_SV

class dut_driver;
    string               name;
    dut_vif_t            vif;
    dut_logger           log;
    mailbox #(dut_txn)   req_mbx;

    // Handshake completion & reset abort notification events back to Stimulus
    event                item_done_ev;
    event                reset_abort_ev;

    int unsigned         driven_cnt = 0;

    function new(
        string             name    = "dut_driver",
        dut_vif_t          vif     = null,
        mailbox #(dut_txn) req_mbx = null,
        dut_logger         log     = null
    );
        this.name    = name;
        this.vif     = vif;
        this.req_mbx = req_mbx;
        this.log     = log;
    endfunction

    // Reset cleanup invoked by dut_env::on_reset()
    virtual function void on_reset();
        dut_txn dummy;
        while (req_mbx != null && req_mbx.try_get(dummy)) begin end
        -> reset_abort_ev;
        log.info(name, "Driver state and pending request queue cleared on reset.");
    endfunction

    virtual task run();
        // Align onto mon_cb (#1step sampled inputs ready, drv_cb output #0 Re-NBA pending)
        @(vif.mon_cb);
        drive_idle();
        if (dut_protocol::SINK == "") drive_data_loop();
        else fork
            drive_data_loop();
            drive_backpressure();
        join
    endtask

    // Independent of request traffic, including bubbles, long stalls and drain.
    virtual task drive_backpressure();
        int pct = 0;
        void'($value$plusargs("STALL_PCT=%d", pct));
        if (pct < 0 || pct > 100) log.fatal(name, "STALL_PCT must be 0..100");
        forever begin
            dut_protocol::drive_sink(vif, pct == 0 || $urandom_range(99) >= pct);
            @(vif.mon_cb);
        end
    endtask

    // -------------------------------------------------------------------------
    // Closed-Loop Data Driver Thread (One Beat Per Transaction)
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
        dut_protocol::prepare(txn);
        drive_payload(txn);
        do @(vif.mon_cb); while (!dut_protocol::accepting(vif));
    endtask

    // -------------------------------------------------------------------------
    // Protocol Delegation (Configured Centrally in dut_protocol.sv)
    // -------------------------------------------------------------------------
    virtual task drive_payload(dut_txn txn);
@@DRV_DRIVE_PAYLOAD_BODY@@
    endtask

    virtual task drive_idle();
        // TODO [可选]: 空闲拍默认将所有输入置零；若有低有效空闲控制信号请在此覆盖
@@DRV_DRIVE_IDLE_BODY@@
    endtask

endclass : dut_driver

`endif // @@TOP_MODULE_UPPER@@_DUT_DRIVER_SV
