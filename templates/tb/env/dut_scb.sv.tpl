// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的多通道自动比对计分板 (dut_scb)，按 txn.channel（默认 "default"）
//            自动分桶维护独立的期望与实际 FIFO 队列，天然支持多输出异构流水线延迟独立比对。
// [经典用法]: 单路输出无需设置 channel（自动走 "default"）；多路不同延迟输出只需在 RM 与 Monitor 中
//            为对应事务赋予相同的 txn.channel（如 "fast_ch" / "slow_ch"）并置位对应 check_<port>。
// [使用指南]: 已根据 DUT 输出端口自动生成逐字段十六进制差异对比表，并支持异步复位自动清空所有通道队列。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_SCB_SV
`define @@TOP_MODULE_UPPER@@_DUT_SCB_SV

class dut_scb_chan;
    dut_txn      exp_q[$];
    dut_txn      act_q[$];
    int unsigned match_cnt    = 0;
    int unsigned mismatch_cnt = 0;
endclass : dut_scb_chan

class dut_scb;
    string               name;
    dut_logger           log;
    mailbox #(dut_txn)   exp_mbx;
    mailbox #(dut_txn)   act_mbx;

    dut_scb_chan         channels[string];

    int unsigned         match_cnt          = 0;
    int unsigned         mismatch_cnt       = 0;
    int unsigned         checked_fields_cnt = 0;
    int unsigned         bypassed_cnt       = 0;
    int unsigned         reset_cnt          = 0;
    bit                  bypass_check       = 1'b0;

    function new(
        string             name    = "dut_scb",
        mailbox #(dut_txn) exp_mbx = null,
        mailbox #(dut_txn) act_mbx = null,
        dut_logger         log     = null
    );
        this.name    = name;
        this.exp_mbx = exp_mbx;
        this.act_mbx = act_mbx;
        this.log     = log;
        if ($test$plusargs("BYPASS_SCB")) begin
            this.bypass_check = 1'b1;
            if (this.log != null) begin
                this.log.warn(name, "+BYPASS_SCB active: Scoreboard comparison bypassed (bring-up mode).");
            end
        end
    endfunction

    protected function dut_scb_chan get_chan(string ch_key);
        string eff_key = (ch_key.len() > 0) ? ch_key : "default";
        if (!channels.exists(eff_key)) begin
            channels[eff_key] = new();
        end
        return channels[eff_key];
    endfunction

    // Reset cleanup invoked by dut_env::on_reset()
    virtual function void on_reset();
        dut_txn dummy;
        reset_cnt++;
        foreach (channels[ch]) begin
            channels[ch].exp_q.delete();
            channels[ch].act_q.delete();
        end
        while (exp_mbx != null && exp_mbx.try_get(dummy)) begin end
        while (act_mbx != null && act_mbx.try_get(dummy)) begin end
        log.info(name, $sformatf("Scoreboard channel queues flushed on async reset (reset_cnt=%0d).", reset_cnt));
    endfunction

    virtual function bit is_idle();
        if (exp_mbx.num() != 0 || act_mbx.num() != 0) return 1'b0;
        foreach (channels[ch]) begin
            if (channels[ch].exp_q.size() != 0 || channels[ch].act_q.size() != 0) return 1'b0;
        end
        return 1'b1;
    endfunction

    virtual task run();
        fork
            collect_exp_loop();
            collect_act_loop();
        join
    endtask

    virtual task collect_exp_loop();
        dut_txn      exp_txn;
        dut_scb_chan ch_obj;
        string       ch_key;
        forever begin
            exp_mbx.get(exp_txn);
            ch_key = (exp_txn.channel.len() > 0) ? exp_txn.channel : "default";
            ch_obj = get_chan(ch_key);
            ch_obj.exp_q.push_back(exp_txn);
            compare_channel(ch_key, ch_obj);
        end
    endtask

    virtual task collect_act_loop();
        dut_txn      act_txn;
        dut_scb_chan ch_obj;
        string       ch_key;
        forever begin
            act_mbx.get(act_txn);
            ch_key = (act_txn.channel.len() > 0) ? act_txn.channel : "default";
            ch_obj = get_chan(ch_key);
            ch_obj.act_q.push_back(act_txn);
            compare_channel(ch_key, ch_obj);
        end
    endtask

    virtual function void compare_channel(string ch_name, dut_scb_chan ch_obj);
        dut_txn      exp_txn;
        dut_txn      act_txn;
        int unsigned field_cnt;
        bit          ok;
        if (bypass_check) begin
            while (ch_obj.exp_q.size() > 0) void'(ch_obj.exp_q.pop_front());
            while (ch_obj.act_q.size() > 0) begin
                act_txn = ch_obj.act_q.pop_front();
                bypassed_cnt++;
                `DUT_LOG_DBG(log, name, $sformatf("BYPASS [ch=%s, act_seq=%0d] %s",
                                                  ch_name, act_txn.txn_id, act_txn.sprint_outputs()));
            end
            return;
        end
        while (ch_obj.exp_q.size() > 0 && ch_obj.act_q.size() > 0) begin
            exp_txn = ch_obj.exp_q.pop_front();
            act_txn = ch_obj.act_q.pop_front();
            ok = exp_txn.compare_fields(act_txn, field_cnt);
            checked_fields_cnt += field_cnt;
            if (field_cnt == 0) begin
                mismatch_cnt++;
                ch_obj.mismatch_cnt++;
                log.error(name, $sformatf(
                    "[ch=%s] RM txn_id=%0d has 0 enabled check_<port> fields! Enable check_<port>=1 or pass +BYPASS_SCB.",
                    ch_name, exp_txn.txn_id
                ));
            end else if (ok) begin
                match_cnt++;
                ch_obj.match_cnt++;
                `DUT_LOG_DBG(log, name, $sformatf("PASS [ch=%s, txn_id=%0d, fields=%0d] %s",
                                                  ch_name, exp_txn.txn_id, field_cnt, act_txn.sprint_outputs()));
            end else begin
                mismatch_cnt++;
                ch_obj.mismatch_cnt++;
                log.error(name, format_mismatch_report(ch_name, exp_txn, act_txn));
            end
        end
    endfunction

    virtual function string format_mismatch_report(string ch_name, dut_txn exp, dut_txn act);
        string diff_s;
        diff_s = "\n========================================================================\n";
        diff_s = {diff_s, $sformatf("  [SCB MISMATCH][ch=%s] RM txn_id=%0d (@ %0t) vs DUT out_seq=%0d (@ %0t)\n",
                                    ch_name, exp.txn_id, exp.timestamp, act.txn_id, act.timestamp)};
        diff_s = {diff_s, "------------------------------------------------------------------------\n"};
        diff_s = {diff_s, $sformatf("  Trigger Input Snapshot : { %s}\n", exp.sprint_inputs())};
        diff_s = {diff_s, "------------------------------------------------------------------------\n"};
        diff_s = {diff_s, "  Field-by-Field Hex Comparison (Expected RM vs Actual DUT):\n"};
@@SCB_DIFF_BODY@@
        diff_s = {diff_s, "========================================================================"};
        return diff_s;
    endfunction

    virtual function bit check_and_report();
        bit          pass           = 1'b1;
        int unsigned total_missing  = 0;
        int unsigned total_unexpect = 0;

        if (bypass_check) begin
            $display("------------------------------------------------------------------------");
            $display("  [SCOREBOARD SUMMARY] BYPASS MODE (+BYPASS_SCB) | ACT OBSERVED: %0d | RESETS: %0d",
                     bypassed_cnt, reset_cnt);
            $display("------------------------------------------------------------------------");
            return 1'b1;
        end

        foreach (channels[ch]) begin
            int unsigned m_sz = channels[ch].exp_q.size();
            int unsigned u_sz = channels[ch].act_q.size();
            total_missing  += m_sz;
            total_unexpect += u_sz;
            if (m_sz != 0) begin
                log.error(name, $sformatf(
                    "[ch=%s] MISSING DUT outputs at end of test! %0d expected transaction(s) never arrived (first missing txn_id=%0d).",
                    ch, m_sz, channels[ch].exp_q[0].txn_id
                ));
                pass = 1'b0;
            end
            if (u_sz != 0) begin
                log.error(name, $sformatf(
                    "[ch=%s] UNEXPECTED extra DUT outputs at end of test! %0d unexpected output(s) observed (first act_seq=%0d).",
                    ch, u_sz, channels[ch].act_q[0].txn_id
                ));
                pass = 1'b0;
            end
        end

        if (match_cnt == 0 && mismatch_cnt == 0) begin
            log.error(name, "0 transactions compared by Scoreboard (vacuous run)! Check handshake hooks in dut_protocol.sv or pass +BYPASS_SCB for bring-up.");
            pass = 1'b0;
        end
        if (mismatch_cnt != 0) begin
            pass = 1'b0;
        end
        $display("------------------------------------------------------------------------");
        $display("  [SCOREBOARD SUMMARY] CHANNELS: %0d | MATCH: %0d | MISMATCH: %0d | FIELDS: %0d | MISSING: %0d | UNEXPECTED: %0d | RESETS: %0d",
                 channels.num(), match_cnt, mismatch_cnt, checked_fields_cnt, total_missing, total_unexpect, reset_cnt);
        if (channels.num() > 1) begin
            foreach (channels[ch]) begin
                $display("    - [ch=%-12s] MATCH: %0d | MISMATCH: %0d | MISSING: %0d | UNEXPECTED: %0d",
                         ch, channels[ch].match_cnt, channels[ch].mismatch_cnt,
                         channels[ch].exp_q.size(), channels[ch].act_q.size());
            end
        end
        $display("------------------------------------------------------------------------");
        return pass;
    endfunction

endclass : dut_scb

`endif // @@TOP_MODULE_UPPER@@_DUT_SCB_SV
