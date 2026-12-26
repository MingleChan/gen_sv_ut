// [文件功能]: 模块 @@TOP_MODULE@@ 的多通道自动比对计分板 (dut_scb)，按 txn.channel（默认 "default"）
//            自动分桶维护独立的期望与实际 FIFO 队列，天然支持多输出异构流水线延迟独立比对。
// [经典用法]: 单路输出无需设置 channel（自动走 "default"）；多路不同延迟输出只需在 RM 与 Monitor 中
//            为对应事务赋予相同的 txn.channel（如 "fast_ch" / "slow_ch"）并置位对应 check_<port>。
// [使用指南]: 已根据 DUT 输出端口自动生成逐字段十六进制差异对比表，并支持异步复位自动清空所有通道队列。
`ifndef @@TOP_MODULE_UPPER@@_DUT_SCB_SV
`define @@TOP_MODULE_UPPER@@_DUT_SCB_SV

// One obligation per expected transaction and port, even for unpacked arrays.
class dut_scb_field;
    longint unsigned checked_cnt = 0;
    longint unsigned missed_cnt  = 0;
    longint unsigned unknown_cnt = 0;
    longint unsigned diff_cnt    = 0;

    function bit record(bit enabled, bit has_unknown, bit has_diff);
        if (!enabled) begin
            missed_cnt++;
            return 1'b1;
        end
        checked_cnt++;
        if (has_unknown) unknown_cnt++;
        if (has_diff) diff_cnt++;
        return has_unknown || has_diff;
    endfunction

    function void report(string ch_name, string field_name, longint unsigned pending);
        longint unsigned missed = missed_cnt + pending;
        $display("[SVUT_FIELD_V1] CH=%s FIELD=%s REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d",
                 ch_name, field_name, checked_cnt + missed, checked_cnt, missed, unknown_cnt, diff_cnt);
    endfunction
endclass : dut_scb_field

class dut_scb_chan;
    dut_scb_field required_fields[string];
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
    local bit            issue_seen         = 1'b0;
    local bit            field_config_error = 1'b0;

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
        configure_required_fields();
    endfunction

    local string last_key;
    local dut_scb_chan last_chan;

    protected function dut_scb_chan get_chan(string key);
        if (last_chan != null && key == last_key) return last_chan;
        if (!channels.exists(key)) channels[key] = new();
        last_key = key;
        last_chan = channels[key];
        return last_chan;
    endfunction

    local function void configure_required_fields();
        // USER_CODE_BEGIN: required_fields
        // 可选：每个通道逐个声明必检的输出或 inout 端口（数组填端口名）。
        // RM 仍须对每笔期望置 check_<port> = 1，未声明时沿用旧策略。
        // require_field("ADD", "result_o");
        // require_field("ADD", "carry_o");
        // USER_CODE_END: required_fields
    endfunction

    local function bit known_field(string field_name);
@@SCB_FIELD_NAMES@@
        return 1'b0;
    endfunction

    local function string channel_token(string ch_name);
        bit valid = 1;
        if (ch_name.len() > 1024) return "-";
        for (int i = 0; i < ch_name.len(); i++) begin
            byte unsigned c = ch_name[i];
            bit letter = (c >= "A" && c <= "Z") || (c >= "a" && c <= "z") || c == "_";
            bit suffix = (c >= "0" && c <= "9") || c == "$";
            if (!letter && (i == 0 || !suffix)) valid = 0;
        end
        if (!valid || ch_name == "") return "-";
        return ch_name;
    endfunction

    // The wire protocol uses the port identifier. Keep indices in the human log.
    local function string port_token(string field_name);
        for (int i = 0; i < field_name.len(); i++)
            if (field_name[i] == "[") return field_name.substr(0, i-1);
        return field_name;
    endfunction

    // May also be called from the test's build() after env.build(), before run().
    function void require_field(string ch_name, string field_name);
        dut_scb_chan ch;
        if (ch_name == "") ch_name = "default";
        if (!known_field(field_name) || field_name.len() > 1024 ||
            channel_token(ch_name) == "-" || bypass_check) begin
            field_config_error = 1'b1;
            if (log != null)
                log.error(name, $sformatf("[ch=%s] Cannot require field '%s': check channel, output/inout name and +BYPASS_SCB.",
                                         ch_name, field_name));
            else $error("Invalid required field configuration: %s/%s", ch_name, field_name);
            return;
        end
        ch = get_chan(ch_name);
        if (!ch.required_fields.exists(field_name)) ch.required_fields[field_name] = new();
    endfunction

    local function void report_fields();
        int unsigned count = 0;
        foreach (channels[key]) begin
            dut_scb_chan ch = channels[key];
            foreach (ch.required_fields[f]) begin
                ch.required_fields[f].report(key, f, ch.exp_q.size());
                count++;
            end
        end
        if (count != 0) $display("[SVUT_FIELDS_END_V1] COUNT=%0d", count);
    endfunction

    // Emit before log.error(), which may terminate the simulation at +MAX_ERR.
    local function void first_issue(string kind, string ch_name, dut_txn exp, dut_txn act,
                                    string field_name = "-", string exp_hex = "-", string act_hex = "-");
        string txn_id = "-";
        string cycle = "-";
        string port_name;
        if (issue_seen) return;
        issue_seen = 1'b1;
        if (exp != null) txn_id = $sformatf("%0d", exp.txn_id);
        if (act != null && act.svut_cycle != '1) cycle = $sformatf("%0d", act.svut_cycle);
        port_name = port_token(field_name);
        if (port_name.len() > 1024) port_name = "-";
        $display("[SVUT_ISSUE_V1] KIND=%s CH=%s TXN=%s CYCLE=%s FIELD=%s EXP=%s ACT=%s",
                 kind, channel_token(ch_name), txn_id, cycle, port_name, exp_hex.tolower(), act_hex.tolower());
        if (port_name != field_name && log != null)
            log.info(name, $sformatf("[ch=%s] First %s at %s", ch_name, kind, field_name));
    endfunction

    // Keep compare_fields virtual and unchanged. Inspect optional fields only to
    // locate a legacy mismatch. A required port always uses strict four-state checks.
    local function bit audit_fields(string ch_name, dut_scb_chan ch, dut_txn exp, dut_txn act,
                                    bit legacy_failed);
        bit failed = 1'b0;
        bit must_check, enabled, has_unknown, has_diff;
@@SCB_AUDIT_BODY@@
        return failed;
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
        collect(exp_mbx,1);
    endtask

    virtual task collect_act_loop();
        collect(act_mbx,0);
    endtask

    protected task collect(mailbox #(dut_txn) source, bit expected);
        dut_txn txn;
        dut_scb_chan ch;
        string key;
        forever begin
            source.get(txn);
            key = txn.channel == "" ? "default" : txn.channel;
            ch = get_chan(key);
            if (expected) ch.exp_q.push_back(txn);
            else ch.act_q.push_back(txn);
            if (bypass_check || (ch.exp_q.size() && ch.act_q.size())) compare_channel(key,ch);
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
            if (ch_obj.required_fields.num() || (!ok && !issue_seen)) begin
                if (audit_fields(ch_name, ch_obj, exp_txn, act_txn, !ok)) ok = 1'b0;
            end
            if (field_cnt == 0) begin
                first_issue("SKIP", ch_name, exp_txn, act_txn);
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
        bit          pass           = !field_config_error;
        int unsigned total_missing  = 0;
        int unsigned total_unexpect = 0;

        if (bypass_check) begin
            $display("------------------------------------------------------------------------");
            $display("  [SCOREBOARD SUMMARY] BYPASS MODE (+BYPASS_SCB) | ACT OBSERVED: %0d | RESETS: %0d",
                     bypassed_cnt, reset_cnt);
            $display("------------------------------------------------------------------------");
            return pass;
        end

        foreach (channels[ch]) begin
            int unsigned m_sz = channels[ch].exp_q.size();
            int unsigned u_sz = channels[ch].act_q.size();
            total_missing  += m_sz;
            total_unexpect += u_sz;
            if (m_sz != 0) begin
                first_issue("MISSING", ch, channels[ch].exp_q[0], null);
                log.error(name, $sformatf(
                    "[ch=%s] MISSING DUT outputs at end of test! %0d expected transaction(s) never arrived (first missing txn_id=%0d).",
                    ch, m_sz, channels[ch].exp_q[0].txn_id
                ));
                pass = 1'b0;
            end
            if (u_sz != 0) begin
                first_issue("EXTRA", ch, null, channels[ch].act_q[0]);
                log.error(name, $sformatf(
                    "[ch=%s] UNEXPECTED extra DUT outputs at end of test! %0d unexpected output(s) observed (first act_seq=%0d).",
                    ch, u_sz, channels[ch].act_q[0].txn_id
                ));
                pass = 1'b0;
            end
        end

        report_fields();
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
