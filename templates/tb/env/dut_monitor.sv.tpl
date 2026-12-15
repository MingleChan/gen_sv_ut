// [文件功能]: 模块 @@TOP_MODULE@@ 的总线监听器 (dut_monitor)：mon_cb (#1step) 无竞争采样，
//            输入逐拍采样打 beat_valid；输出按 kind 位置化窗口归属（指令表 out_lat 延迟列表
//            按到期拍索引，弹性模式按实际握手取队首）；每拍内联扇出至全部 RM 后触发 0ps mon_step_ev。
// [经典用法]: 由 dut_env 自动例化并启动；RM 输入邮箱由 add_rm_in_mbx() 注册；
//            多路独立 valid 的输出通道可重写 monitor_extra_channels() 做补充采样。
// [使用指南]: 握手条件与 kind 位置参数统一在 dut_protocol.sv 中配置，本文件一般无需修改。
`ifndef @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV
`define @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV

class dut_monitor;

    string               name;
    dut_vif_t            vif;
    dut_logger           log;
    mailbox #(dut_txn)   mon2scb_mbx;
    mailbox #(dut_txn)   mon2cov_in_mbx;
    mailbox #(dut_txn)   mon2cov_out_mbx;

    mailbox #(dut_txn)   rm_in_mbxs[$];        // Per-RM input mailboxes (inline fan-out)
    string               kinds[$];
    longint unsigned tick;
    string due[longint unsigned][$];
    bit held_valid;
    string pending[$]; // One physical beat per successful output transfer
    int unsigned latencies[string][$];

    int unsigned         in_pkt_cnt  = 0;
    int unsigned         out_pkt_cnt = 0;

    function new(
        string             name            = "dut_monitor",
        dut_vif_t          vif             = null,
        mailbox #(dut_txn) mon2scb_mbx     = null,
        mailbox #(dut_txn) mon2cov_in_mbx  = null,
        mailbox #(dut_txn) mon2cov_out_mbx = null,
        dut_logger         log             = null
    );
        this.name            = name;
        this.vif             = vif;
        this.mon2scb_mbx     = mon2scb_mbx;
        this.mon2cov_in_mbx  = mon2cov_in_mbx;
        this.mon2cov_out_mbx = mon2cov_out_mbx;
        this.log             = log;
        dut_protocol::get_instruction_kinds(kinds);
        foreach (kinds[i]) latencies[kinds[i]] = dut_protocol::get_instr_cfg(kinds[i]).out_lat;
    endfunction

    virtual function void add_rm_in_mbx(mailbox #(dut_txn) rm_mbx);
        rm_in_mbxs.push_back(rm_mbx);
    endfunction

    virtual function bit has_pending_out_windows();
        return held_valid || pending.size() != 0 || due.num() != 0;
    endfunction

    virtual function void on_reset();
        dut_txn dummy;
        due.delete(); pending.delete(); tick = 0; held_valid = 0;
        while (mon2scb_mbx     != null && mon2scb_mbx.try_get(dummy))     begin end
        while (mon2cov_in_mbx  != null && mon2cov_in_mbx.try_get(dummy))  begin end
        while (mon2cov_out_mbx != null && mon2cov_out_mbx.try_get(dummy)) begin end
        foreach (rm_in_mbxs[i]) begin
            while (rm_in_mbxs[i].try_get(dummy)) begin end
        end
        log.info(name, "Monitor window state and mailboxes flushed on reset.");
    endfunction

    virtual task run();
        fork
            monitor_main_loop();
            monitor_extra_channels();
        join
    endtask

    // Unified Race-Free Input & Output Sampling Loop (Aligned on mon_cb)
    virtual task monitor_main_loop();
        dut_txn in_txn;
        dut_txn out_txn;
        bit     in_fire;
        bit     advance_tick;
        string  claims[$];
        string  beat_kind;
        bit     multi_kind_claim;
        int unsigned lat_list[$];

        forever begin
            @(vif.mon_cb);
            if (vif.is_reset_active() || (vif.mon_cb.ut_enabled !== 1'b1)) continue;

            if (!dut_protocol::advancing(vif)) continue;
            in_fire = dut_protocol::accepting(vif) && dut_protocol::is_in_handshake(vif);

            // Legacy protocols may use data beats without valid. A stalled physical
            // slot is never a new sample, but outputs may transfer independently.
            in_txn = null;
            if (!dut_protocol::GATED || (vif.mon_cb.ut_slot_active && dut_protocol::accepting(vif))) begin
                // 每拍采样输入：多拍拼包的数据拍可能无 vld，也需送达 RM 累加
                in_txn            = new();
                in_txn.beat_valid = in_fire;
                sample_inputs(in_txn);
                in_txn.txn_id = in_pkt_cnt;

                // 包首拍打 kind 戳：RM 克隆进 EXP 后与 ACT 同通道进 scb 比对
                beat_kind = "";
                foreach (kinds[k]) begin
                    if (!dut_protocol::is_kind_head(kinds[k], in_txn)) continue;
                    if (beat_kind == "") beat_kind = kinds[k];
                    lat_list = latencies[kinds[k]];
                    foreach (lat_list[b]) begin
                        if (dut_protocol::ELASTIC) pending.push_back(kinds[k]);
                        else due[tick + lat_list[b]].push_back(kinds[k]);
                    end
                end
                if (beat_kind != "") in_txn.channel = beat_kind;

                if (in_fire) begin
                    in_pkt_cnt++;
                    in_txn.txn_id = in_pkt_cnt;
                    if (mon2cov_in_mbx != null) mon2cov_in_mbx.put(in_txn);
                    `DUT_LOG_DBG(log, name, $sformatf("Sampled valid INPUT  txn #%0d: %s",
                                                      in_txn.txn_id, in_txn.sprint_inputs()));
                end else begin
                    `DUT_LOG_DBG(log, name, $sformatf("Captured data beat (no valid) for multi-beat RM: %s",
                                                      in_txn.sprint_inputs()));
                end
            end

            claims.delete();
            advance_tick = 1;
            if (dut_protocol::ELASTIC) begin
                // No nominal latency deadline. A held valid consumes exactly once on ready.
                if (held_valid && !dut_protocol::present(vif))
                    log.error(name, "Output valid withdrawn during backpressure");
                held_valid = dut_protocol::present(vif) && !dut_protocol::retiring(vif);
                if (dut_protocol::retiring(vif) && dut_protocol::is_out_handshake(vif, 1'b1)) begin
                    if (pending.size()) claims.push_back(pending.pop_front());
                    else log.error(name, "Unexpected output transfer without a pending request");
                end
            end else if (due.exists(tick)) begin
                if (dut_protocol::is_out_handshake(vif, 1'b1)) begin
                    claims = due[tick];
                    due.delete(tick);
                end else begin
                    // A fixed-window gate defers these claims without losing them.
                    advance_tick = 0;
                end
            end
            if (advance_tick) tick++;
            if (claims.size()) begin
                // 2 个以上不同 kind 同拍认领 = 疑似总线冲突（同 kind 的 '{2,2} 双输出合法）
                multi_kind_claim = 1'b0;
                for (int i = 1; i < claims.size(); i++) begin
                    if (claims[i] != claims[i-1]) multi_kind_claim = 1'b1;
                end
                if ((claims.size() > 1) && multi_kind_claim) begin
                    log.warn(name, $sformatf("%0d kind output windows claim the same beat; delivering to all channels (possible bus conflict).", claims.size()));
                end
                foreach (claims[c]) begin : out_claim_loop
                    out_pkt_cnt++;
                    out_txn           = new();
                    out_txn.txn_id    = out_pkt_cnt;
                    out_txn.timestamp = $realtime;
                    sample_inputs(out_txn);
                    sample_outputs(out_txn);
                    out_txn.channel   = claims[c];

                    if (mon2scb_mbx     != null) mon2scb_mbx.put(out_txn);
                    if (mon2cov_out_mbx != null) mon2cov_out_mbx.put(out_txn);
                    `DUT_LOG_DBG(log, name, $sformatf("Sampled valid OUTPUT txn #%0d [ch=%s]: %s",
                                                      out_txn.txn_id, out_txn.channel, out_txn.sprint_outputs()));
                end
            end

            // 内联扇出至全部 RM（须在 mon_step_ev 前完成，保证 RM 0ps 周期同步无竞争）
            if (in_txn != null) foreach (rm_in_mbxs[i]) begin : rm_fanout
                if (i == rm_in_mbxs.size()-1 && (!in_fire || mon2cov_in_mbx == null))
                    rm_in_mbxs[i].put(in_txn);
                else rm_in_mbxs[i].put(in_txn.clone());
            end

            -> vif.mon_step_ev;
        end
    endtask

    virtual task monitor_extra_channels();
        // TODO [可选]: 若模块存在独立于指令表之外的额外输出通道，可在此处编写独立采样循环并设置 out_txn.channel 投递至 mon2scb_mbx
    endtask

    virtual function void sample_inputs(dut_txn in_txn);
@@MON_SAMPLE_IN_BODY@@
    endfunction

    virtual function void sample_outputs(dut_txn out_txn);
@@MON_SAMPLE_OUT_BODY@@
    endfunction

endclass : dut_monitor

`endif // @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV
