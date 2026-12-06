// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的总线监听器 (dut_monitor)，通过 mon_cb (#1step) 无竞争采样总线，
//            调用 dut_protocol 中的握手钩子分别提取有效输入与有效输出，并内置无物理 valid_o 模块专用的
//            延迟有效拍移位链 (out_vld_sr)，同时在每拍采样完成后触发 0ps mon_step_ev 同步参考模型。
// [经典用法]: 由 dut_env 自动例化并启动；无物理 valid_o 的流水线模块只需调用 set_out_latency(N)；
//            多输出异构延迟模块可重写 monitor_extra_channels() 按不同 channel 分桶投递至计分板。
// [使用指南]: 握手与反压条件统一在 dut_protocol.sv 中配置，本文件一般无需修改。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV
`define @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV

class dut_monitor;
    localparam int MAX_OUT_LATENCY = 64;

    string               name;
    dut_vif_t            vif;
    dut_logger           log;
    mailbox #(dut_txn)   mon2rm_mbx;
    mailbox #(dut_txn)   mon2scb_mbx;
    mailbox #(dut_txn)   mon2cov_in_mbx;
    mailbox #(dut_txn)   mon2cov_out_mbx;

    int unsigned         in_pkt_cnt  = 0;
    int unsigned         out_pkt_cnt = 0;
    int unsigned         out_latency = 0; // Virtual output valid delay for DUTs without valid_o
    logic [MAX_OUT_LATENCY-1:0] out_vld_sr = '0;

    function new(
        string             name            = "dut_monitor",
        dut_vif_t          vif             = null,
        mailbox #(dut_txn) mon2rm_mbx      = null,
        mailbox #(dut_txn) mon2scb_mbx     = null,
        mailbox #(dut_txn) mon2cov_in_mbx  = null,
        mailbox #(dut_txn) mon2cov_out_mbx = null,
        dut_logger         log             = null
    );
        this.name            = name;
        this.vif             = vif;
        this.mon2rm_mbx      = mon2rm_mbx;
        this.mon2scb_mbx     = mon2scb_mbx;
        this.mon2cov_in_mbx  = mon2cov_in_mbx;
        this.mon2cov_out_mbx = mon2cov_out_mbx;
        this.log             = log;
    endfunction

    // Configure expected output valid latency (0..64) when DUT has no physical valid_o port
    virtual function void set_out_latency(int unsigned lat);
        out_latency = (lat > MAX_OUT_LATENCY) ? MAX_OUT_LATENCY : lat;
    endfunction

    // Return 1'b1 if any valid beat is still propagating inside out_vld_sr[0 .. out_latency-1]
    virtual function bit has_pending_out_slots();
        for (int unsigned k = 0; k < out_latency && k < MAX_OUT_LATENCY; k++) begin
            if (out_vld_sr[k] === 1'b1) return 1'b1;
        end
        return 1'b0;
    endfunction

    // Reset cleanup invoked by dut_env::on_reset()
    virtual function void on_reset();
        dut_txn dummy;
        out_vld_sr = '0;
        while (mon2rm_mbx      != null && mon2rm_mbx.try_get(dummy))      begin end
        while (mon2scb_mbx     != null && mon2scb_mbx.try_get(dummy))     begin end
        while (mon2cov_in_mbx  != null && mon2cov_in_mbx.try_get(dummy))  begin end
        while (mon2cov_out_mbx != null && mon2cov_out_mbx.try_get(dummy)) begin end
        log.info(name, "Monitor transient state, shift slots, and mailboxes flushed on reset.");
    endfunction

    virtual task run();
        fork
            monitor_main_loop();
            monitor_extra_channels();
        join
    endtask

    // -------------------------------------------------------------------------
    // Unified Race-Free Input & Output Sampling Loop (Aligned on mon_cb)
    // -------------------------------------------------------------------------
    virtual task monitor_main_loop();
        dut_txn in_txn;
        dut_txn out_txn;
        bit     in_fire;
        bit     stalled;
        bit     auto_out_fire;
        bit     out_fire;

        forever begin
            @(vif.mon_cb);
            if (vif.is_reset_active() || (vif.mon_cb.ut_enabled !== 1'b1)) begin
                out_vld_sr = '0;
                -> vif.mon_step_ev;
                continue;
            end

            in_fire       = dut_protocol::is_in_handshake(vif);
            stalled       = dut_protocol::is_pipeline_stalled(vif);
            auto_out_fire = (out_latency == 0)
                ? in_fire
                : (!stalled && (out_vld_sr[out_latency - 1] === 1'b1));
            out_fire      = dut_protocol::is_out_handshake(vif, auto_out_fire);

            if (in_fire) begin
                in_pkt_cnt++;
                in_txn           = new();
                in_txn.txn_id    = in_pkt_cnt;
                in_txn.timestamp = $realtime;
                sample_inputs(in_txn);

                if (mon2rm_mbx     != null) mon2rm_mbx.put(in_txn.clone());
                if (mon2cov_in_mbx != null) mon2cov_in_mbx.put(in_txn.clone());
                `DUT_LOG_DBG(log, name, $sformatf("Sampled valid INPUT  txn #%0d: %s",
                                                  in_txn.txn_id, in_txn.sprint_inputs()));
            end

            if (out_fire) begin
                out_pkt_cnt++;
                out_txn           = new();
                out_txn.txn_id    = out_pkt_cnt;
                out_txn.timestamp = $realtime;
                sample_inputs(out_txn);
                sample_outputs(out_txn);

                if (mon2scb_mbx     != null) mon2scb_mbx.put(out_txn.clone());
                if (mon2cov_out_mbx != null) mon2cov_out_mbx.put(out_txn);
                `DUT_LOG_DBG(log, name, $sformatf("Sampled valid OUTPUT txn #%0d [ch=%s]: %s",
                                                  out_txn.txn_id, out_txn.channel, out_txn.sprint_outputs()));
            end

            // Advance virtual valid shift pipeline when not stalled
            if (!stalled) begin
                out_vld_sr = {out_vld_sr[MAX_OUT_LATENCY-2:0], in_fire};
            end

            // Notify cycle-accurate Reference Models in 0ps (eliminates #1ps delay hacks)
            -> vif.mon_step_ev;
        end
    endtask

    // Extension hook for multi-output DUTs with distinct valid signals / pipeline latencies
    virtual task monitor_extra_channels();
        // TODO [可选]: 若模块存在多路不同延迟的输出通道，可在此处编写独立采样循环并设置 out_txn.channel = "ch_name" 投递至 mon2scb_mbx
    endtask

    virtual function void sample_inputs(dut_txn in_txn);
@@MON_SAMPLE_IN_BODY@@
    endfunction

    virtual function void sample_outputs(dut_txn out_txn);
@@MON_SAMPLE_OUT_BODY@@
    endfunction

endclass : dut_monitor

`endif // @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV
