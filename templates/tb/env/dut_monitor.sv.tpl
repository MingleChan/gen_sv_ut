// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的总线监听器 (dut_monitor)，通过 mon_cb 无竞争采样总线，
//            仅在有效握手拍（非反压拍）提取输入/输出事务并分别分发至 RM、Scoreboard 与 Coverage。
// [经典用法]: 由 dut_env 自动例化并启动；输入有效事务同时送往 RM 与功能覆盖率收集器，
//            输出有效事务送往 Scoreboard 进行自动比对。
// [使用指南]: 1. 请核对下方 is_in_handshake() 与 is_out_handshake() 的有效握手判定表达式；
//            2. 若协议为多拍拼帧输出（如串转并/AXI Burst），可在 monitor_output_loop() 中组装完整帧。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV
`define @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV

class dut_monitor;
    string               name;
    dut_vif_t            vif;
    dut_logger           log;
    mailbox #(dut_txn)   mon2rm_mbx;
    mailbox #(dut_txn)   mon2scb_mbx;
    mailbox #(dut_txn)   mon2cov_mbx;

    int unsigned         in_pkt_cnt  = 0;
    int unsigned         out_pkt_cnt = 0;

    function new(
        string             name        = "dut_monitor",
        dut_vif_t          vif         = null,
        mailbox #(dut_txn) mon2rm_mbx  = null,
        mailbox #(dut_txn) mon2scb_mbx = null,
        mailbox #(dut_txn) mon2cov_mbx = null,
        dut_logger         log         = null
    );
        this.name        = name;
        this.vif         = vif;
        this.mon2rm_mbx  = mon2rm_mbx;
        this.mon2scb_mbx = mon2scb_mbx;
        this.mon2cov_mbx = mon2cov_mbx;
        this.log         = log;
    endfunction

    // Reset cleanup invoked by dut_env::on_reset()
    virtual function void on_reset();
        dut_txn dummy;
        while (mon2rm_mbx  != null && mon2rm_mbx.try_get(dummy))  begin end
        while (mon2scb_mbx != null && mon2scb_mbx.try_get(dummy)) begin end
        while (mon2cov_mbx != null && mon2cov_mbx.try_get(dummy)) begin end
        log.info(name, "Monitor transient state and mailboxes flushed on reset.");
    endfunction

    virtual task run();
        fork
            monitor_input_loop();
            monitor_output_loop();
        join
    endtask

    // -------------------------------------------------------------------------
    // Input Valid Handshake Sampling Thread
    // -------------------------------------------------------------------------
    virtual task monitor_input_loop();
        dut_txn in_txn;
        forever begin
            @(vif.mon_cb);
            if (!vif.is_reset_active() && (vif.mon_cb.ut_enabled === 1'b1) && is_in_handshake()) begin
                in_pkt_cnt++;
                in_txn           = new();
                in_txn.txn_id    = in_pkt_cnt;
                in_txn.timestamp = $realtime;
                sample_inputs(in_txn);
                sample_outputs(in_txn); // Capture concurrent outputs for 0-cycle/cov visibility

                if (mon2rm_mbx != null)  mon2rm_mbx.put(in_txn.clone());
                if (mon2cov_mbx != null) mon2cov_mbx.put(in_txn.clone());
                log.debug(name, $sformatf("Sampled valid INPUT  txn #%0d: %s",
                                          in_txn.txn_id, in_txn.sprint_inputs()));
            end
        end
    endtask

    // -------------------------------------------------------------------------
    // Output Valid Handshake Sampling Thread
    // -------------------------------------------------------------------------
    virtual task monitor_output_loop();
        dut_txn out_txn;
        forever begin
            @(vif.mon_cb);
            if (!vif.is_reset_active() && (vif.mon_cb.ut_enabled === 1'b1) && is_out_handshake()) begin
                out_pkt_cnt++;
                out_txn           = new();
                out_txn.txn_id    = out_pkt_cnt;
                out_txn.timestamp = $realtime;
                sample_inputs(out_txn);
                sample_outputs(out_txn);

                if (mon2scb_mbx != null) mon2scb_mbx.put(out_txn);
                log.debug(name, $sformatf("Sampled valid OUTPUT txn #%0d: %s",
                                          out_txn.txn_id, out_txn.sprint_outputs()));
            end
        end
    endtask

    // -------------------------------------------------------------------------
    // Auto-Populated Handshake Conditions & Signal Samplers
    // -------------------------------------------------------------------------
    virtual function bit is_in_handshake();
        // TODO [用户修改]: 请核对输入侧有效握手条件（仅在非反压的有效数据拍返回 1'b1）
        return (@@MON_IN_HANDSHAKE_EXPR@@);
    endfunction

    virtual function bit is_out_handshake();
        // TODO [用户修改]: 请核对输出侧有效握手条件（例如 valid_o && !stall_i）
        return (@@MON_OUT_HANDSHAKE_EXPR@@);
    endfunction

    virtual function void sample_inputs(dut_txn in_txn);
@@MON_SAMPLE_IN_BODY@@
    endfunction

    virtual function void sample_outputs(dut_txn out_txn);
@@MON_SAMPLE_OUT_BODY@@
    endfunction

endclass : dut_monitor

`endif // @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV
