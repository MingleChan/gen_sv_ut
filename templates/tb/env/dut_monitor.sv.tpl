// [文件功能]: 模块 @@TOP_MODULE@@ 的总线监听器 (dut_monitor)：mon_cb (#1step) 无竞争采样，
//            输入逐拍采样打 beat_valid；输出按 kind 位置化窗口归属（指令表 out_lat 延迟列表
//            按到期拍索引）；每拍内联扇出至全部 RM 后触发 0ps mon_step_ev。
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
    int unsigned due[longint unsigned][$];
    int unsigned latencies[int][$];

    dut_scb output_scb;
    dut_output_tag_t output_tags[longint unsigned][$];

    // Reset cancels deadlines and the trailing sample, never a recorded failure.
    local string valid_field;
    local bit valid_tail = 0;
    longint unsigned valid_errors = 0;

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
        valid_field = dut_protocol::physical_valid_field();
        if (valid_field != "" && valid_token(valid_field) == "-")
            $fatal(1, "Physical valid binding requires a simple port name");
        dut_protocol::get_instruction_kinds(kinds);
        foreach (kinds[i]) latencies[i] = dut_protocol::get_instr_cfg(kinds[i]).out_lat;
    endfunction

    virtual function void add_rm_in_mbx(mailbox #(dut_txn) rm_mbx);
        rm_in_mbxs.push_back(rm_mbx);
    endfunction

    function void connect_obligations(dut_scb scb);
        if (scb.obligations.size() == 0) return;
        output_scb = scb;
        foreach (scb.obligations[i]) begin
            dut_output_rule rule = scb.obligations[i];
            int kind_count = 0;
            foreach (kinds[k])
                if (kinds[k] == rule.kind && rule.beat < latencies[k].size()) kind_count++;
            if (kind_count != 1)
                scb.obligation_error($sformatf("Invalid instruction or output index %0d", rule.beat),
                                     rule.kind, rule.field_name);
        end
    endfunction

    virtual function logic output_condition(string predicate, dut_txn head, string kind);
        if (predicate == "") return 1'b1;
        // USER_CODE_BEGIN: output_conditions
        // 可选 F06：在包首采样输入上判定，禁止读取 RM 结果或 DUT 输出。
        // if (predicate == "low_byte") return head.a_i[0] == 1'b1;
        // USER_CODE_END: output_conditions
        output_scb.obligation_error({"Undefined output predicate: ", predicate}, kind, "-");
        return 1'b0;
    endfunction

    // Register from the kind head, before either output filtering or RM fan-out.
    function void register_output(string kind, int unsigned beat, longint unsigned deadline, dut_txn head);
        dut_output_tag_t tag = {head.svut_input_tick, beat};
        dut_scb_chan ch;
        dut_output_slot slot;
        output_tags[deadline].push_back(tag);
        if (!output_scb.channels.exists(kind)) return;
        ch = output_scb.channels[kind];
        if (ch.rules.size() == 0) return;
        if (ch.slots.exists(tag)) begin
            output_scb.obligation_error("Duplicate input and output index", kind, "-");
            return;
        end
        slot = new();
        slot.source_id = head.txn_id + int'(head.beat_valid);
        ch.slots[tag] = slot;
        foreach (ch.rules[i]) begin
            dut_output_rule rule = ch.rules[i];
            logic applies;
            if (rule.beat != beat) continue;
            applies = output_condition(rule.predicate, head, kind);
            if ($isunknown(applies))
                output_scb.obligation_error("Unknown output predicate", kind, rule.field_name);
            else if (rule.register_head(applies)) slot.active_rules.push_back(rule);
        end
    endfunction

    function void stamp_output(dut_txn txn, longint unsigned sample, int index);
        dut_output_tag_t tag = output_tags[sample][index];
        dut_output_slot slot;
        {txn.svut_input_tick, txn.svut_beat} = tag;
        if (output_scb.channels.exists(txn.channel)) begin
            dut_scb_chan ch = output_scb.channels[txn.channel];
            if (ch.slots.exists(tag)) slot = ch.slots[tag];
        end
        dut_scb::observe_claim(slot);
    endfunction

    virtual function bit has_pending_out_windows();
        return due.num() != 0 || valid_tail;
    endfunction

    virtual function bit observer_ok();
        return valid_errors == 0 && (valid_field == "" || !has_pending_out_windows());
    endfunction

    local function string valid_token(string channel);
        bit ok = 1;
        if (channel.len() == 0 || channel.len() > 1024) return "-";
        for (int i = 0; i < channel.len(); i++) begin
            byte unsigned c = channel[i];
            bit letter = (c >= "A" && c <= "Z") || (c >= "a" && c <= "z") || c == "_";
            bit suffix = (c >= "0" && c <= "9") || c == "$";
            if (!letter && (i == 0 || !suffix)) ok = 0;
        end
        if (ok) return channel;
        return "-";
    endfunction

    // A single physical bit covers all coincident windows.
    local function void observe_valid(bit expected, logic actual, string channel);
        string kind;
        // A due beat must be followed by at least one more active sample.
        valid_tail = expected;
        if (actual === expected) return;
        if (actual !== 1'b0 && actual !== 1'b1) kind = "VALID_X";
        else if (expected) kind = "MISSING";
        else kind = "EXTRA";
        valid_errors++;
        if (valid_errors == 1)
            $display("[SVUT_ISSUE_V1] KIND=%s CH=%s TXN=- CYCLE=%0d FIELD=%s EXP=%0h ACT=%0h",
                     kind, valid_token(channel), tick, valid_field, expected, actual);
    endfunction

    virtual function void on_reset();
        dut_txn dummy;
        output_tags.delete();
        due.delete();
        valid_tail = 0;
        tick = 0;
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
        int unsigned claims[$];
        string  beat_kind;
        string  due_channel;
        bit     has_due;
        longint unsigned sample_tick;
        bit     multi_kind_claim;

        forever begin
            @(vif.mon_cb);
            if (vif.is_reset_active() || (vif.mon_cb.ut_enabled !== 1'b1)) continue;

            in_fire = dut_protocol::is_in_handshake(vif);
            // 每拍采样输入：多拍拼包的数据拍可能无 vld，也需送达 RM 累加
            in_txn            = new();
            in_txn.beat_valid = in_fire;
            sample_inputs(in_txn);
            in_txn.txn_id = in_pkt_cnt;
            in_txn.svut_input_tick = tick;

            // 包首拍打 kind 戳：RM 克隆进 EXP 后与 ACT 同通道进 scb 比对
            beat_kind = "";
            foreach (kinds[k]) begin
                if (!dut_protocol::is_kind_head(kinds[k], in_txn)) continue;
                if (beat_kind == "") beat_kind = kinds[k];
                for (int b = 0; b < latencies[k].size(); b++) begin
                    due[tick + latencies[k][b]].push_back(k);
                    if (output_scb != null)
                        register_output(kinds[k], b, tick + latencies[k][b], in_txn);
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

            // Check the physical pin before the optional sampling filter, including
            // latency zero, idle and drain. This observer never manufactures claims.
            sample_tick = tick;
            has_due = due.exists(tick);
            if (valid_field != "") begin
                due_channel = "-";
                if (has_due && due[tick].size() == 1) due_channel = kinds[due[tick][0]];
                observe_valid(has_due, dut_protocol::physical_out_valid(vif), due_channel);
            end

            // A sampling filter may reject a due beat, but never moves its deadline.
            claims.delete();
            if (has_due) begin
                if (dut_protocol::is_out_handshake(vif, 1'b1)) claims = due[tick];
                due.delete(tick);
            end
            tick++;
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
                    out_txn.copy_inputs(in_txn);
                    sample_outputs(out_txn);
                    out_txn.channel   = kinds[claims[c]];
                    out_txn.svut_cycle = sample_tick;
                    if (output_scb != null) stamp_output(out_txn, sample_tick, c);

                    if (mon2scb_mbx     != null) mon2scb_mbx.put(out_txn);
                    if (mon2cov_out_mbx != null) mon2cov_out_mbx.put(out_txn);
                    `DUT_LOG_DBG(log, name, $sformatf("Sampled valid OUTPUT txn #%0d [ch=%s]: %s",
                                                      out_txn.txn_id, out_txn.channel, out_txn.sprint_outputs()));
                end
            end

            if (output_scb != null && has_due) output_tags.delete(sample_tick);

            // 内联扇出至全部 RM（须在 mon_step_ev 前完成，保证 RM 0ps 周期同步无竞争）
            foreach (rm_in_mbxs[i]) begin : rm_fanout
                if (i == rm_in_mbxs.size()-1 && (!in_fire || mon2cov_in_mbx == null))
                    rm_in_mbxs[i].put(in_txn);
                else begin
                    dut_txn snapshot = new();
                    snapshot.copy_metadata(in_txn);
                    snapshot.copy_inputs(in_txn);
                    rm_in_mbxs[i].put(snapshot);
                end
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
