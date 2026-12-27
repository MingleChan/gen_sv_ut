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

// The rule exists even when its instruction or predicate is never reached.
typedef logic [1023:0] dut_output_mask_t;
typedef bit [95:0] dut_output_tag_t; // {head tick, out_lat index}, scoped to one channel

class dut_output_rule extends dut_scb_field;
    string kind, field_name, predicate, reason;
    int unsigned beat;
    dut_output_mask_t mask;
    longint unsigned pending = 0;
    longint unsigned unreached = 0;
    longint unsigned waived = 0;

    function bit register_head(bit applies);
        if (!applies) unreached++;
        else if (reason != "") waived++;
        else begin
            pending++;
            return 1;
        end
        return 0;
    endfunction

    function void report_output();
        string reason_hex = "";
        for (int i = 0; i < reason.len(); i++)
            reason_hex = {reason_hex, $sformatf("%02h", reason[i])};
        if (reason == "") reason_hex = "-";
        $display("[SVUT_OBLIGATION_V1] CH=%s BEAT=%0d FIELD=%s REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=%0d WAIVED=%0d MASK=%0h REASON=%s",
                 kind, beat, field_name, checked_cnt + missed_cnt + pending, checked_cnt,
                 missed_cnt + pending, unknown_cnt, diff_cnt, unreached, waived, mask, reason_hex);
    endfunction
endclass : dut_output_rule

// One entry per input and output position, not per matched EXP. An incomplete
// pair cannot shift the next comparison, even with repeated or unsorted delays.
class dut_output_slot;
    dut_output_rule active_rules[$];
    int unsigned source_id;
    dut_txn exp, act;
endclass : dut_output_slot

class dut_scb_chan;
    dut_output_rule rules[$];
    dut_output_slot slots[dut_output_tag_t];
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
    dut_output_rule      obligations[$];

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

    // 可选 F06，在下方保留区内按指令、out_lat 下标和输出名声明。条件在 monitor 定义。
    // require_output("ADD", 0, "result_o", 'hff, "low_byte");
    // require_output("ADD", 1, "carry_o", '1, "", "reserved by spec");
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
        foreach (ch.rules[i]) begin
            if (ch.rules[i].field_name == field_name) begin
                obligation_error("Overlapping require_field and require_output", ch_name, field_name);
                return;
            end
        end
        if (!ch.required_fields.exists(field_name)) ch.required_fields[field_name] = new();
    endfunction

    function void obligation_error(string msg, string kind, string field_name);
        field_config_error = 1;
        msg = $sformatf("[ch=%s field=%s] %s", kind, field_name, msg);
        if (log != null) log.error(name, msg);
        else $error("%s", msg);
    endfunction

    local function int output_width(string field_name);
@@SCB_OUTPUT_WIDTHS@@
        return 0;
    endfunction

    function void require_output(string kind, int beat, string field_name,
                                 dut_output_mask_t mask = '1, string predicate = "", string reason = "");
        int width = output_width(field_name);
        dut_output_mask_t full = '1;
        bit has_text = 0;
        dut_output_rule rule;
        dut_scb_chan ch;
        if (width <= 0 || width > $bits(full) || field_name.len() > 1024 ||
            beat < 0 || channel_token(kind) == "-" || bypass_check) begin
            obligation_error("Invalid output obligation (kind, beat, port width/name or bypass)", kind, field_name);
            return;
        end
        full >>= $bits(full) - width;
        if (mask === '1) mask = full;
        if ($isunknown(mask) || mask == 0 || (mask & ~full) != 0) begin
            obligation_error("Invalid output mask", kind, field_name);
            return;
        end
        for (int i = 0; i < reason.len(); i++)
            if (reason[i] > 8'h20) has_text = 1;
        if (reason.len() > 1024 || (reason != "" && !has_text)) begin
            obligation_error("Blank or oversized waiver reason", kind, field_name);
            return;
        end
        ch = get_chan(kind);
        if (ch.required_fields.exists(field_name)) begin
            obligation_error("Overlapping require_field and require_output", kind, field_name);
            return;
        end
        foreach (ch.rules[i]) begin
            rule = ch.rules[i];
            if (rule.beat != beat || rule.field_name != field_name) continue;
            if (rule.mask != mask || rule.predicate != predicate || rule.reason != reason)
                obligation_error("Conflicting output obligation", kind, field_name);
            return;
        end
        rule = new();
        rule.kind = kind;
        rule.beat = beat;
        rule.field_name = field_name;
        rule.mask = mask;
        rule.predicate = predicate;
        rule.reason = reason;
        ch.rules.push_back(rule);
        obligations.push_back(rule);
    endfunction

    // Concurrent assertions sample before the edge and run their failure actions
    // in Reactive, after monitor sampling. Delegate X/Z to the strict masked
    // check only if *every* ACT claiming this edge checks this port.
    local static realtime claim_time = -1.0;
    local static int unsigned claim_count;
    local static int unsigned masked_claims[string];

    static function void observe_claim(dut_output_slot slot);
        if (claim_time != $realtime) begin
            claim_time = $realtime;
            claim_count = 0;
            masked_claims.delete();
        end
        claim_count++;
        if (slot != null) begin
            foreach (slot.active_rules[i]) begin
                string port_name = slot.active_rules[i].field_name;
                masked_claims[port_name]++;
            end
        end
    endfunction

    static function bit masked_sample(string port_name);
        return claim_time == $realtime && masked_claims.exists(port_name) &&
               masked_claims[port_name] == claim_count;
    endfunction

    local function void report_fields();
        int unsigned rule_count = obligations.size();
        int unsigned count = 0;
        foreach (obligations[i]) obligations[i].report_output();
        if (rule_count != 0) $display("[SVUT_OBLIGATIONS_END_V1] COUNT=%0d", rule_count);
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

    // Mask private copies before the virtual comparison, F01 audit and diff table.
    // Clear unselected bits individually so selected X and Z remain distinct.
    local function bit apply_output_rule(dut_output_rule rule, dut_txn exp, dut_txn act);
        bit enabled, has_unknown = 0, has_diff = 0;
@@SCB_OUTPUT_RULES@@
        rule.pending--;
        return rule.record(enabled, has_unknown, has_diff);
    endfunction

    // Reset cleanup invoked by dut_env::on_reset()
    virtual function void on_reset();
        dut_txn dummy;
        reset_cnt++;
        foreach (obligations[i]) obligations[i].pending = 0;
        foreach (channels[ch]) begin
            channels[ch].slots.delete();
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
            if (channels[ch].slots.num() != 0 ||
                channels[ch].exp_q.size() != 0 || channels[ch].act_q.size() != 0) return 1'b0;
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
            if (ch.rules.size() != 0) begin
                collect_output(key, ch, txn, expected);
                continue;
            end
            if (expected) ch.exp_q.push_back(txn);
            else ch.act_q.push_back(txn);
            if (bypass_check || (ch.exp_q.size() && ch.act_q.size())) compare_channel(key,ch);
        end
    endtask

    function void collect_output(string key, dut_scb_chan ch, dut_txn txn, bit expected);
        dut_output_tag_t tag = {txn.svut_input_tick, txn.svut_beat};
        dut_output_slot slot;
        if (!ch.slots.exists(tag)) begin
            obligation_error($sformatf("Unregistered output input_tick=%0d beat=%0d", txn.svut_input_tick, txn.svut_beat), key, "-");
            return;
        end
        slot = ch.slots[tag];
        if ((expected && slot.exp != null) || (!expected && slot.act != null)) begin
            obligation_error($sformatf("Duplicate output input_tick=%0d beat=%0d", txn.svut_input_tick, txn.svut_beat), key, "-");
            return;
        end
        if (expected) slot.exp = txn;
        else slot.act = txn;
        if (slot.exp == null || slot.act == null) return;
        ch.exp_q.push_back(slot.exp);
        ch.act_q.push_back(slot.act);
        compare_channel(key, ch);
        ch.slots.delete(tag);
    endfunction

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
            bit output_failed = 0;
            exp_txn = ch_obj.exp_q.pop_front();
            act_txn = ch_obj.act_q.pop_front();
            if (ch_obj.rules.size() != 0) begin
                dut_output_tag_t tag = {exp_txn.svut_input_tick, exp_txn.svut_beat};
                dut_output_slot slot = ch_obj.slots[tag];
                if (slot.active_rules.size() != 0) begin
                    exp_txn = exp_txn.clone();
                    act_txn = act_txn.clone();
                    foreach (slot.active_rules[i]) begin
                        dut_output_rule rule = slot.active_rules[i];
                        if (apply_output_rule(rule, exp_txn, act_txn)) output_failed = 1;
                    end
                end
            end
            ok = exp_txn.compare_fields(act_txn, field_cnt);
            if (output_failed) ok = 0;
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

    // Close outstanding keyed pairs once, at shutdown. Preserve the legacy
    // pending EXP counts for other require_field ports on the same channel.
    local function bit close_outputs(string key, dut_scb_chan ch);
        bit ok = 1;
        foreach (ch.slots[tag]) begin
            dut_output_slot slot = ch.slots[tag];
            dut_txn source = slot.exp;
            string field_name = "-";
            if (slot.active_rules.size() != 0) field_name = slot.active_rules[0].field_name;
            if (source == null) begin
                source = new();
                source.txn_id = slot.source_id;
            end
            first_issue(slot.exp == null ? "SKIP" : "MISSING", key, source, slot.act, field_name);
            if (slot.exp != null) ch.exp_q.push_back(slot.exp);
            // A scheduled ACT without an RM prediction is a skipped check, not EXTRA.
            ok = 0;
        end
        if (!ok) begin
            log.error(name, $sformatf("[ch=%s] %0d output position(s) lack EXP or ACT", key, ch.slots.num()));
            ch.slots.delete();
        end
        return ok;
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
            int unsigned m_sz, u_sz;
            if (!close_outputs(ch, channels[ch])) pass = 0;
            m_sz = channels[ch].exp_q.size();
            u_sz = channels[ch].act_q.size();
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
