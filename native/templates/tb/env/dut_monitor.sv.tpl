// [文件功能]: 模块 @@TOP_MODULE@@ 的总线监听器 (dut_monitor)：mon_cb (#1step) 无竞争采样，
//            输入逐拍采样打 beat_valid；输出按 kind 位置化窗口归属（指令表 out_lat 延迟列表
//            按到期拍索引）；每拍内联扇出至全部 RM 后触发 0ps mon_step_ev。
// [经典用法]: 由 dut_env 自动例化并启动；RM 输入邮箱由 add_rm_in_mbx() 注册；
//            多路独立 valid 的输出通道可重写 monitor_extra_channels() 做补充采样。
// [使用指南]: 握手条件与 kind 位置参数统一在 dut_protocol.sv 中配置，本文件一般无需修改。
`ifndef @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV
`define @@TOP_MODULE_UPPER@@_DUT_MONITOR_SV

@@IF ELASTIC@@// Single physical request/response channel. The head is the actual ACCEPT
// snapshot, never a model-created prediction or an invented response tag.
class dut_elastic_pending;
    dut_txn head;
    bit available = 0;
    longint unsigned available_tick;
    bit available_timeout = 0;
    bit consume_timeout = 0;
@@IF P06@@    bit p06_known=0;
    string p06_id;
    longint unsigned p06_ordinal=0;
@@ENDIF@@@@IF P12@@    int unsigned p12_expected=0,p12_received=0;
    bit p12_bad=0,p12_last_seen=0,p12_offer_timeout=0;
    longint unsigned p12_progress=0;
@@ENDIF@@endclass

@@ENDIF@@class dut_monitor;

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

@@IF ELASTIC@@    dut_elastic_pending p08_pending[$];
    dut_txn p08_held_req, p08_held_rsp, p08_last_sample;
    bit p08_req_timeout = 0;
    bit p08_reported = 0;
    bit p08_mode_reported = 0;
    bit p08_busy_seen = 0;
    longint unsigned p08_next_tag = 0;
    longint unsigned p08_offered = 0, p08_accepted = 0, p08_available = 0,
        p08_completed = 0, p08_cancelled = 0, p08_errors = 0,
        p08_wait_ready = 0, p08_wait_available = 0, p08_wait_consume = 0;
@@IF P06@@    longint unsigned p06_next_ordinal[string];
    int unsigned p06_inflight[string];
    dut_elastic_pending p06_held_slot;
    longint unsigned p06_ops=0, p06_max_pending=0, p06_max_same_id=0;
@@ENDIF@@@@IF P12@@    dut_elastic_pending p12_w_queue[$],p12_held_w;
    string p12_held_raw;
    longint unsigned p12_offer_tick=0;
    bit p12_ready_timeout=0;
    longint unsigned p12_ops=0,p12_aw=0,p12_w_offers=0,p12_w_beats=0,p12_b=0,p12_cancelled=0,p12_errors=0;
@@ENDIF@@
@@ENDIF@@    function new(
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
@@IF ELASTIC@@        if (scb.obligations.size()==0) $fatal(1,"P08 requires independent output obligations; cannot bypass");
@@ENDIF@@        if (scb.obligations.size() == 0) return;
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
@@IFNOT ELASTIC@@        output_tags[deadline].push_back(tag);
@@ENDIF@@@@IF ELASTIC@@        // Elastic output is matched only when a true response handshake occurs.
@@ENDIF@@        if (!output_scb.channels.exists(kind)) return;
        ch = output_scb.channels[kind];
        if (ch.rules.size() == 0) return;
        if (ch.slots.exists(tag)) begin
            output_scb.obligation_error("Duplicate input and output index", kind, "-");
            return;
        end
        slot = new();
        slot.source_id = head.txn_id + int'(head.beat_valid);
@@IF COVERAGE_CAPTURE@@        dut_coverage_capture::plan_row("PLAN",kind,head,beat,"-","OK");
@@IFNOT ELASTIC@@        slot.coverage_head=head.clone();
        slot.coverage_head.svut_beat=beat;
@@IF F08_SUPPORTED@@        if(!output_scb.f08_mode())
@@ENDIF@@            dut_scb::emit_event("EXPECT","NONE",kind,slot.coverage_head,null,"COVERAGE_SCHEDULED_BEAT");
@@ENDIF@@@@ENDIF@@@@IF F08_SUPPORTED@@        slot.f08_epoch = head.svut_epoch;
@@IFNOT ELASTIC@@        if (output_scb.f08_mode()) begin
            slot.f08_head=head.clone();
            slot.f08_head.svut_beat=beat;
            // The real fixed scheduler declared this beat at an actual
            // ACCEPT. This is identity only; no future tick or sampled value
            // is invented. Actual COMPLETE is emitted by stamp_output.
            dut_scb::emit_event("EXPECT","NONE",kind,slot.f08_head,null,"F08_SCHEDULED_BEAT");
        end
@@ENDIF@@@@ENDIF@@
@@IF ELASTIC@@        slot.source_epoch = head.svut_epoch;
@@ENDIF@@        ch.slots[tag] = slot;
        foreach (ch.rules[i]) begin
            dut_output_rule rule = ch.rules[i];
            logic applies;
            if (rule.beat != beat) continue;
            applies = output_condition(rule.predicate, head, kind);
@@IF COVERAGE_CAPTURE@@            dut_coverage_capture::plan_row("REGISTER",kind,head,beat,rule.field_name,
                $isunknown(applies) ? "unknown" : !applies ? "unreached" : rule.reason!="" ? "waived" : "required");
@@ENDIF@@@@IF F08_SUPPORTED@@            if (!$isunknown(applies))
                output_scb.f08_record("REGISTER",kind,head.svut_epoch,head.svut_input_tick,beat,rule,
                    !applies ? "unreached" : rule.reason!="" ? "waived" : "required");
@@ENDIF@@            if ($isunknown(applies))
                output_scb.obligation_error("Unknown output predicate", kind, rule.field_name);
@@IFNOT ELASTIC@@            else if (rule.register_head(applies)) slot.active_rules.push_back(rule);
@@IF F08_SUPPORTED@@            else if (output_scb.f08_mode() && !applies) slot.f08_inactive_rules.push_back(rule);
            else if (output_scb.f08_mode() && rule.reason!="") slot.f08_waived_rules.push_back(rule);
@@ENDIF@@@@ENDIF@@@@IF ELASTIC@@            else if (rule.register_head(applies)) slot.active_rules.push_back(rule);
            else if (!applies) slot.inactive_rules.push_back(rule);
            else if (rule.reason != "") slot.waived_rules.push_back(rule);
@@ENDIF@@        end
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
@@IF COVERAGE_CAPTURE@@@@IFNOT ELASTIC@@@@IF F08_SUPPORTED@@        if (!output_scb.f08_mode()) begin
@@ENDIF@@        if(slot!=null && slot.coverage_head!=null && txn.svut_observed &&
            txn.svut_epoch==slot.coverage_head.svut_epoch &&
            txn.svut_input_tick==slot.coverage_head.svut_input_tick && txn.svut_beat==slot.coverage_head.svut_beat)
            dut_scb::emit_event("COMPLETE","OK",txn.channel,slot.coverage_head,txn);
@@IF F08_SUPPORTED@@        end
@@ENDIF@@@@ENDIF@@@@ENDIF@@@@IF F08_SUPPORTED@@@@IFNOT ELASTIC@@        // A fixed COMPLETE is emitted only at the actual monitor sampling
        // point, using the frozen real ACCEPT source retained by its F06
        // scheduler slot; never reconstruct epochs or keys from gold rows.
        if (output_scb.f08_mode()) begin
            if (slot==null)
                output_scb.obligation_error("Fixed sample lacks exact physical ACCEPT slot",txn.channel,"-");
            else if (slot.f08_head==null)
                output_scb.obligation_error("Fixed sample lacks original physical ACCEPT snapshot",txn.channel,"-");
            else if (!txn.svut_observed || slot.f08_epoch!=txn.svut_epoch ||
                slot.f08_head.svut_input_tick!=txn.svut_input_tick || slot.f08_head.svut_beat!=txn.svut_beat)
                output_scb.obligation_error("Fixed sample contradicts original physical ACCEPT",txn.channel,"-");
            else dut_scb::emit_event("COMPLETE","OK",txn.channel,slot.f08_head,txn);
        end
@@ENDIF@@@@ENDIF@@    endfunction

    virtual function bit has_pending_out_windows();
@@IFNOT ELASTIC@@        return due.num() != 0 || valid_tail;
@@ENDIF@@@@IF ELASTIC@@        return p08_pending.size()!=0 || p08_held_req!=null;
@@ENDIF@@    endfunction

@@IF COVERAGE_CAPTURE@@@@IF S05_SUPPORTED@@    bit coverage_s05_started=0;
    longint unsigned coverage_s05_generated=0;
    function void capture_s05_generation();
        if(!vif.s05_coverage_started)return;
        if(!coverage_s05_started)begin
            coverage_s05_started=1;dut_coverage_capture::generation_begin();
        end
        // Queue a receipt for each actually materialized SEND (serial/parallel
        // VM). No authored instruction count, OFFER or handshake is substituted.
        while(coverage_s05_generated<vif.s05_coverage_generated)begin
            coverage_s05_generated++;dut_coverage_capture::generated();
        end
    endfunction
@@ENDIF@@@@ENDIF@@    virtual function bit observer_ok();
@@IF COVERAGE_CAPTURE@@@@IF S05_SUPPORTED@@        capture_s05_generation();
@@ENDIF@@@@ENDIF@@
@@IFNOT ELASTIC@@        return valid_errors == 0 && (valid_field == "" || !has_pending_out_windows());
@@ENDIF@@@@IF ELASTIC@@        if (!p08_reported) begin
            p08_reported=1;
            if (p08_pending.size()!=0)
                p08_issue("DRAIN_PENDING",p08_pending[0].head,p08_last_sample);
            if (p08_accepted!=p08_completed+p08_cancelled+p08_pending.size())
                p08_issue("ACCOUNTING",null,p08_last_sample);
            $display("[P08_SUMMARY] MODE=@@P08_MODE@@ OFFERED=%0d ACCEPTED=%0d AVAILABLE=%0d COMPLETE=%0d CANCELLED=%0d PENDING=%0d WAIT_READY=%0d WAIT_AVAILABLE=%0d WAIT_CONSUME=%0d ERRORS=%0d",
                p08_offered,p08_accepted,p08_available,p08_completed,p08_cancelled,
                p08_pending.size(),p08_wait_ready,p08_wait_available,p08_wait_consume,p08_errors);
@@IF P06@@            if(dut_scb::p06_events_active())
                $display("[SVUT_P06_END_V1] {\"ops\":%0d,\"accepted\":%0d,\"available\":%0d,\"completed\":%0d,\"cancelled\":%0d,\"pending\":%0d,\"errors\":%0d,\"max_pending\":%0d,\"max_same_id\":%0d}",
                    p06_ops,p08_accepted,p08_available,p08_completed,p08_cancelled,p08_pending.size(),p08_errors,p06_max_pending,p06_max_same_id);
@@ENDIF@@@@IF P12@@            if(dut_scb::p06_events_active())
                $display("[SVUT_S12_END_V1] {\"ops\":%0d,\"aw\":%0d,\"w_offers\":%0d,\"w_beats\":%0d,\"b\":%0d,\"cancelled\":%0d,\"pending\":%0d,\"errors\":%0d}",
                    p12_ops,p12_aw,p12_w_offers,p12_w_beats,p12_b,p12_cancelled,p08_pending.size(),p12_errors);
@@ENDIF@@        end
        return p08_errors==0 && !has_pending_out_windows()@@IF P12@@ && p12_errors==0@@ENDIF@@;
@@ENDIF@@    endfunction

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
@@IF COVERAGE_CAPTURE@@        if(vif.is_reset_active())dut_coverage_capture::reset_row();
@@ENDIF@@@@IF ELASTIC@@        if (p08_held_req!=null)
            dut_scb::emit_event("CANCEL","OK","default",null,null,"OFFER_RESET");
        p08_cancel_all("RESET",null);
@@IF P06@@        p06_next_ordinal.delete();
        p06_inflight.delete();
        p06_held_slot=null;
@@ENDIF@@@@IF P12@@        p12_w_queue.delete();p12_held_w=null;p12_ready_timeout=0;
@@ENDIF@@        p08_held_req=null;
        p08_held_rsp=null;
        p08_req_timeout=0;
        p08_next_tag=0;
        p08_last_sample=null;
@@ENDIF@@        output_tags.delete();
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

@@IFNOT ELASTIC@@    // Unified Race-Free Input & Output Sampling Loop (Aligned on mon_cb)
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
            in_txn.svut_has_input = 1;
            in_txn.svut_cycle = tick;
            in_txn.svut_observed = 1;
            in_txn.svut_epoch = vif.mon_cb.ut_epoch;
            in_txn.svut_time_fs = longint'(($realtime / 1ns) * 1000000.0);
@@IF F08_SUPPORTED@@            dut_scb::f11_sample_inputs(in_txn);
@@ENDIF@@
            // 包首拍打 kind 戳：RM 克隆进 EXP 后与 ACT 同通道进 scb 比对
            beat_kind = "";
            foreach (kinds[k]) begin
                if (!dut_protocol::is_kind_head(kinds[k], in_txn)) continue;
                if (beat_kind == "") beat_kind = kinds[k];
                dut_scb::emit_event("ACCEPT", "OK", kinds[k], in_txn, in_txn);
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
            if (valid_field != "") begin
                bit expected_valid = due.exists(tick);
                logic actual_valid = dut_protocol::physical_out_valid(vif);
                string observed_channel = "-";
                string observed_result;
                if (expected_valid && due[tick].size() == 1)
                    observed_channel = kinds[due[tick][0]];
                observed_result = actual_valid === expected_valid ? "MATCH" :
                    $isunknown(actual_valid) ? "VALID_X" : expected_valid ? "MISSING" : "EXTRA";
                dut_scb::emit_event("OBSERVE", observed_result, observed_channel, null, in_txn,
                                    valid_field, 1, $sformatf("%b",expected_valid),
                                    $sformatf("%b",actual_valid), "1");
            end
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
@@IF F08_SUPPORTED@@                    // The ordinary fixed scheduler shares one sampled
                    // output bus. Without an independent channel binding,
                    // coincident different-channel claims are ambiguous.
                    if (output_scb!=null) begin
                        if (output_scb.f08_mode()) output_scb.obligation_error("F08 ambiguous coincident physical output channels","-","-");
                    end
@@ENDIF@@                end
                foreach (claims[c]) begin : out_claim_loop
                    out_pkt_cnt++;
                    out_txn           = new();
                    out_txn.txn_id    = out_pkt_cnt;
                    out_txn.copy_inputs(in_txn);
                    sample_outputs(out_txn);
                    out_txn.channel   = kinds[claims[c]];
                    out_txn.svut_cycle = sample_tick;
                    out_txn.svut_observed = 1;
                    out_txn.svut_epoch = in_txn.svut_epoch;
                    out_txn.svut_time_fs = in_txn.svut_time_fs;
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

@@ENDIF@@@@IF ELASTIC@@    // Retain V1 diagnostic cause vocabulary and exact E03 sampling metadata.
    // There is no source identity for extra or unmatched wire responses.
    function void p08_issue(string reason, dut_txn head, dut_txn sample,
                             string field_name="-", int width=0, string value="-"@@IF P06@@,
                             string p06_raw_id="-", string p06_req_epoch="-", string p06_req_seq="-",
                             string p06_rsp_epoch="-", string p06_rsp_seq="-"@@ENDIF@@);
        bit timeout = reason=="WAIT_READY"||reason=="WAIT_AVAILABLE"||reason=="WAIT_CONSUME";
        string event_kind = timeout ? "TIMEOUT" : "ISSUE";
        string result = timeout ? "TIMEOUT" : reason=="EXTRA" ? "EXTRA" : "FAIL";
        string seq = head==null ? "-" : $sformatf("%0d",head.svut_input_tick);
        string cy = sample==null ? "-" : $sformatf("%0d",sample.svut_cycle);
        string ep = sample==null ? "-" : $sformatf("%0d",sample.svut_epoch);
        if (reason=="WAIT_READY") p08_wait_ready++;
        if (reason=="WAIT_AVAILABLE") p08_wait_available++;
        if (reason=="WAIT_CONSUME") p08_wait_consume++;
        p08_errors++;
        valid_errors++;
        $display("[FLOW_ISSUE] KIND=%s CYCLE=%s EPOCH=%s SEQ=%s",reason,cy,ep,seq);
        dut_scb::emit_event(event_kind,result,"default",head,sample,
            field_name=="-"?reason:field_name,width,"-",value,"-");
@@IF P06@@        p06_emit_issue(reason,head,sample,p06_raw_id,p06_req_epoch,p06_req_seq,p06_rsp_epoch,p06_rsp_seq);
@@ENDIF@@    endfunction

@@IF P06@@    // The same exact physical wire-bit known predicate is used in the
    // generated class and the independent four-state probe.
    // P06_WIRE_GUARD_BEGIN
    function automatic bit p06_wire_known(logic [@@P06_WIRE_WIDTH@@-1:0] value);
        return !$isunknown(value);
    endfunction
    // P06_WIRE_GUARD_END

    function void p06_begin();
        if(dut_scb::p06_events_active())
            $display("[SVUT_P06_BEGIN_V1] {\"run_id\":%s,\"task_id\":%s,\"domain\":\"@@CLK_NAME@@\",\"channel\":\"default\",\"id_width\":@@P06_ID_WIDTH@@,\"same_id_depth\":@@P06_DEPTH@@,\"capacity\":@@P08_CAPACITY@@,\"reuse\":\"@@P06_REUSE@@\",\"witness\":@@P06_WITNESS_JSON@@,\"epoch_width\":@@P06_EPOCH_WIDTH_JSON@@,\"seq_width\":@@P06_SEQ_WIDTH_JSON@@}",
                 dut_scb::event_token(dut_scb::p06_event_run()),dut_scb::event_token(dut_scb::p06_event_task()));
    endfunction

    // Emission follows the matching E03 row immediately. The original
    // E03 raw payload independently includes the exact physical ID/witness.
    function void p06_emit_phase(string kind,dut_elastic_pending slot,dut_txn sample,string reason="-");
        bit req=(kind=="ACCEPT"||kind=="CANCEL");
        string raw,id_bits,qe="-",qs="-",re="-",rs="-";
        string ep,cy,seq;
        id_bits=req?$sformatf("%b",slot.head.@@P06_REQ_ID@@):$sformatf("%b",sample.@@P06_RSP_ID@@);
@@IF P06_WITNESS@@        qe=$sformatf("%b",slot.head.@@P08_REQ_EPOCH@@);qs=$sformatf("%b",slot.head.@@P08_REQ_SEQ@@);
        if(!req) begin re=$sformatf("%b",sample.@@P08_RSP_EPOCH@@);rs=$sformatf("%b",sample.@@P08_RSP_SEQ@@);end
@@ENDIF@@        raw=id_bits;
@@IF P06_WITNESS@@        if(req) raw={id_bits,qe,qs};else raw={id_bits,re,rs};
@@ENDIF@@        dut_scb::emit_event(kind,"OK","default",slot.head,sample,"P06_WIRE_ID",@@P06_WIRE_WIDTH@@,"-",raw,"-");
        if(!dut_scb::p06_events_active())return;
        ep=dut_scb::event_number(1,sample==null?slot.head.svut_epoch:sample.svut_epoch);
        cy=dut_scb::event_number(sample!=null&&sample.svut_observed,sample==null?0:sample.svut_cycle);
        seq=dut_scb::event_number(1,slot.head.svut_input_tick);
        p06_ops++;
        $display("[SVUT_P06_OP_V1] {\"op\":%s,\"event_seq\":%0d,\"epoch\":%s,\"tick\":%s,\"input_seq\":%s,\"id_bits\":%s,\"ordinal\":%s,\"request_epoch_bits\":%s,\"request_seq_bits\":%s,\"response_epoch_bits\":%s,\"response_seq_bits\":%s,\"reason\":%s}",
             dut_scb::event_token(kind),dut_scb::p06_event_sequence(),ep,cy,seq,dut_scb::event_token(id_bits),
             dut_scb::event_number(slot.p06_known,slot.p06_ordinal),
             dut_scb::event_token(qe),dut_scb::event_token(qs),dut_scb::event_token(re),dut_scb::event_token(rs),dut_scb::event_token(reason));
    endfunction

    function void p06_emit_issue(string reason,dut_txn head,dut_txn sample,
                    string id_bits,string qe,string qs,string re,string rs);
        bit observed,attributable,ordinal_known=0;
        longint unsigned ordinal=0;
        string ep,cy,seq;
        if(!dut_scb::p06_events_active())return;
        observed=sample!=null&&sample.svut_observed;
        attributable=reason!="EXTRA"&&head!=null&&head.svut_has_input&&head.svut_observed;
        if(observed&&attributable&&head.svut_epoch!=sample.svut_epoch)attributable=0;
        ep=observed?dut_scb::event_number(1,sample.svut_epoch):
            attributable?dut_scb::event_number(1,head.svut_epoch):"null";
        cy=dut_scb::event_number(observed,observed?sample.svut_cycle:0);
        seq=dut_scb::event_number(attributable,attributable?head.svut_input_tick:0);
        if(attributable)foreach(p08_pending[i])if(p08_pending[i].head==head&&p08_pending[i].p06_known)begin
            ordinal_known=1;ordinal=p08_pending[i].p06_ordinal;
        end
        p06_ops++;
        $display("[SVUT_P06_OP_V1] {\"op\":\"ISSUE\",\"event_seq\":%0d,\"epoch\":%s,\"tick\":%s,\"input_seq\":%s,\"id_bits\":%s,\"ordinal\":%s,\"request_epoch_bits\":%s,\"request_seq_bits\":%s,\"response_epoch_bits\":%s,\"response_seq_bits\":%s,\"reason\":%s}",
             dut_scb::p06_event_sequence(),ep,cy,seq,dut_scb::event_token(id_bits),dut_scb::event_number(ordinal_known,ordinal),
             dut_scb::event_token(qe),dut_scb::event_token(qs),dut_scb::event_token(re),dut_scb::event_token(rs),dut_scb::event_token(reason));
    endfunction

    // One source of obligations: only the actual P08 ACCEPT calls this.
    function void p06_register(dut_elastic_pending slot,dut_txn sample);
        string id_bits=$sformatf("%b",sample.@@P06_REQ_ID@@);
        string qe="-",qs="-",raw=id_bits;
        bit known;
@@IF P06_WITNESS@@        qe=$sformatf("%b",sample.@@P08_REQ_EPOCH@@);qs=$sformatf("%b",sample.@@P08_REQ_SEQ@@);
        raw={id_bits,qe,qs};known=p06_wire_known({sample.@@P06_REQ_ID@@,sample.@@P08_REQ_EPOCH@@,sample.@@P08_REQ_SEQ@@});
@@ENDIF@@@@IFNOT P06_WITNESS@@        known=p06_wire_known(sample.@@P06_REQ_ID@@);
@@ENDIF@@        slot.p06_id=id_bits;
        if(!known)begin
            p08_issue("UNKNOWN_REQUEST_ID",sample,sample,"-",@@P06_WIRE_WIDTH@@,raw,id_bits,qe,qs);return;
        end
@@IF P06_WITNESS@@        if($unsigned(sample.@@P08_REQ_EPOCH@@)!=sample.svut_epoch||$unsigned(sample.@@P08_REQ_SEQ@@)!=p08_next_tag)begin
            p08_issue("REQUEST_ID_WITNESS",sample,sample,"-",@@P06_WIRE_WIDTH@@,raw,id_bits,qe,qs);return;
        end
@@ENDIF@@        if(!p06_next_ordinal.exists(id_bits))begin
            if(p06_next_ordinal.num()>=65536)begin
                p08_issue("ID_EPOCH_LIMIT",sample,sample,"-",@@P06_WIRE_WIDTH@@,raw,id_bits,qe,qs);return;
            end
            p06_next_ordinal[id_bits]=0;
        end
        if(p06_next_ordinal[id_bits]==64'hffffffffffffffff)begin
            p08_issue("ID_ORDINAL_LIMIT",sample,sample);return;
        end
        slot.p06_known=1;slot.p06_ordinal=p06_next_ordinal[id_bits];p06_next_ordinal[id_bits]++;
        if(!p06_inflight.exists(id_bits))p06_inflight[id_bits]=0;
        p06_inflight[id_bits]++;
    endfunction

    function void p06_retire(dut_elastic_pending slot);
        if(!slot.p06_known)return;
        if(!p06_inflight.exists(slot.p06_id)||p06_inflight[slot.p06_id]==0)begin
            p08_issue("ID_ACCOUNTING",slot.head,p08_last_sample);return;
        end
        p06_inflight[slot.p06_id]--;
        if(p06_inflight[slot.p06_id]==0)p06_inflight.delete(slot.p06_id);
    endfunction

    // Bounded logical per-ID queues: scan the one global physical queue and
    // select its oldest entry of precisely the actually observed response ID.
    // Never use expected data or a younger same-ID witness to pick a slot.
    function int p06_response_index(dut_txn sample);
        string id_bits=$sformatf("%b",sample.@@P06_RSP_ID@@);
        string re="-",rs="-",raw=id_bits;
        bit known;
        int found=-1;
@@IF P06_WITNESS@@        re=$sformatf("%b",sample.@@P08_RSP_EPOCH@@);rs=$sformatf("%b",sample.@@P08_RSP_SEQ@@);
        raw={id_bits,re,rs};known=p06_wire_known({sample.@@P06_RSP_ID@@,sample.@@P08_RSP_EPOCH@@,sample.@@P08_RSP_SEQ@@});
@@ENDIF@@@@IFNOT P06_WITNESS@@        known=p06_wire_known(sample.@@P06_RSP_ID@@);
@@ENDIF@@        if(!known)begin
            p08_issue("UNKNOWN_ID_BITS",null,sample,"-",@@P06_WIRE_WIDTH@@,raw,id_bits,"-","-",re,rs);return -1;
        end
        foreach(p08_pending[i])if(found<0&&p08_pending[i].p06_known&&p08_pending[i].p06_id==id_bits)found=i;
        if(found<0)begin
            p08_issue("UNKNOWN_ID",null,sample,"-",@@P06_WIRE_WIDTH@@,raw,id_bits,"-","-",re,rs);return -1;
        end
@@IF P06_WITNESS@@        if(sample.@@P08_RSP_EPOCH@@!==p08_pending[found].head.@@P08_REQ_EPOCH@@||
           sample.@@P08_RSP_SEQ@@!==p08_pending[found].head.@@P08_REQ_SEQ@@)begin
            p08_issue("ID_ORDER",null,sample,"-",@@P06_WIRE_WIDTH@@,raw,id_bits,"-","-",re,rs);return -1;
        end
@@ENDIF@@        if(p06_held_slot!=null&&p06_held_slot!=p08_pending[found])return -1; // original held response was unstable
        return found;
    endfunction

    function void p06_check_depth(dut_txn sample);
        if(p08_pending.size()>p06_max_pending)p06_max_pending=p08_pending.size();
        foreach(p06_inflight[id_bits])begin
            if(p06_inflight[id_bits]>p06_max_same_id)p06_max_same_id=p06_inflight[id_bits];
            if(p06_inflight[id_bits]>@@P06_DEPTH@@)begin
                dut_txn offender=null;
                foreach(p08_pending[i])if(p08_pending[i].p06_known&&p08_pending[i].p06_id==id_bits)offender=p08_pending[i].head;
@@IF P06_EXCLUSIVE@@                p08_issue("ID_REUSE",offender,sample,"-",@@P06_ID_WIDTH@@,id_bits,id_bits);
@@ENDIF@@@@IFNOT P06_EXCLUSIVE@@                p08_issue("SAME_ID_DEPTH",offender,sample,"-",@@P06_ID_WIDTH@@,id_bits,id_bits);
@@ENDIF@@            end
        end
    endfunction

@@ENDIF@@@@IF P12@@    // S12 uses the P06 accepted AW slot as the only source and B
    // obligation. W has no ID: its sole physical owner consumes the global
    // oldest accepted AW that has not finished its data beats.
    function void p12_begin();
        if(dut_scb::p06_events_active())
            $display("[SVUT_S12_BEGIN_V1] {\"id\":\"@@P12_ID@@\",\"plan_sha256\":\"@@P12_PLAN_SHA@@\",\"plan_seed\":\"@@P12_PLAN_SEED@@\",\"run_id\":%s,\"task_id\":%s,\"domain\":\"@@CLK_NAME@@\",\"channel\":\"default\",\"address_width\":@@P12_ADDR_WIDTH@@,\"data_width\":@@P12_DATA_WIDTH@@,\"id_width\":@@P12_ID_WIDTH@@,\"max_beats\":@@P12_MAX_BEATS@@,\"b_resp_field\":\"@@P12_B_RESP@@\",\"wait_w_ready\":@@P12_WAIT_W_READY@@,\"wait_w_offer\":@@P12_WAIT_W_OFFER@@}",
                   dut_scb::event_token(dut_scb::p06_event_run()),dut_scb::event_token(dut_scb::p06_event_task()));
    endfunction

    // All S12 samples have an independent original E03 row, never a new
    // P06 ACCEPT/COMPLETE or F06 slot. The source's observed beat is local
    // to this burst proof, not a mutation of the original B obligation.
    function void p12_event(string op,dut_elastic_pending slot,dut_txn sample,int unsigned beat,
         string id_bits,string addr="-",string len="-",string size="-",string burst="-",
         string data="-",string strb="-",string last="-",string resp="-",string reason="-",
         string field="-",int width=0,string raw="-");
        dut_txn source=null;
        bit observed,attributable;
        string ep,cy,seq,beat_text;
        if(slot!=null)begin source=slot.head.clone();source.svut_beat=beat;end
        if(op=="ISSUE")dut_scb::emit_event("ISSUE","FAIL","default",source,sample,reason,width,"-",raw,"-");
        else dut_scb::emit_event("SAMPLE","OK","default",source,sample,field,width,"-",raw,"-");
        if(!dut_scb::p06_events_active())return;
        observed=sample!=null&&sample.svut_observed;
        attributable=source!=null&&source.svut_has_input&&source.svut_observed;
        if(observed&&attributable&&source.svut_epoch!=sample.svut_epoch)attributable=0;
        ep=observed?dut_scb::event_number(1,sample.svut_epoch):
           attributable?dut_scb::event_number(1,source.svut_epoch):"null";
        cy=dut_scb::event_number(observed,observed?sample.svut_cycle:0);
        seq=dut_scb::event_number(attributable,attributable?source.svut_input_tick:0);
        beat_text=dut_scb::event_number(attributable,beat);
        p12_ops++;
        $display("[SVUT_S12_OP_V1] {\"op\":%s,\"event_seq\":%0d,\"epoch\":%s,\"tick\":%s,\"input_seq\":%s,\"id_bits\":%s,\"beat\":%s,\"address_bits\":%s,\"length_bits\":%s,\"size_bits\":%s,\"burst_bits\":%s,\"data_bits\":%s,\"strobe_bits\":%s,\"last\":%s,\"bresp_bits\":%s,\"reason\":%s}",
            dut_scb::event_token(op),dut_scb::p06_event_sequence(),ep,cy,seq,dut_scb::event_token(id_bits),beat_text,
            dut_scb::event_token(addr),dut_scb::event_token(len),dut_scb::event_token(size),dut_scb::event_token(burst),
            dut_scb::event_token(data),dut_scb::event_token(strb),dut_scb::event_token(last),dut_scb::event_token(resp),dut_scb::event_token(reason));
    endfunction

    function void p12_issue(string reason,dut_elastic_pending slot,dut_txn sample,int unsigned beat,
         string id_bits="-",string addr="-",string len="-",string size="-",string burst="-",
         string data="-",string strb="-",string last="-",string resp="-",int width=0,string raw="-");
        p12_errors++;valid_errors++;
        if(slot!=null)begin
            slot.p12_bad=1;
            if(id_bits=="-")id_bits=$sformatf("%b",slot.head.@@P06_REQ_ID@@);
        end
        p12_event("ISSUE",slot,sample,beat,id_bits,addr,len,size,burst,data,strb,last,resp,reason,"-",width,raw);
    endfunction

    function void p12_register_aw(dut_elastic_pending slot,dut_txn sample);
        string id_bits=$sformatf("%b",sample.@@P06_REQ_ID@@);
        string addr=$sformatf("%b",sample.@@P12_AW_ADDR@@),len=$sformatf("%b",sample.@@P12_AW_LEN@@);
        string size=$sformatf("%b",sample.@@P12_AW_SIZE@@),burst=$sformatf("%b",sample.@@P12_AW_BURST@@);
        string raw={addr,len,size,burst};
        logic [64:0] address_wide,final_address,limit;
        int unsigned first_cross;
        slot.p12_progress=tick;p12_aw++;
        p12_event("AW",slot,sample,0,id_bits,addr,len,size,burst,"-","-","-","-","-","S12_WIRE_AW",@@P12_AW_WIRE_WIDTH@@,raw);
        if($isunknown({sample.@@P12_AW_ADDR@@,sample.@@P12_AW_LEN@@,sample.@@P12_AW_SIZE@@,sample.@@P12_AW_BURST@@}))begin
            p12_issue("AW_UNKNOWN",slot,sample,0,id_bits,addr,len,size,burst,"-","-","-","-",@@P12_AW_WIRE_WIDTH@@,raw);return;
        end
        slot.p12_expected=int'($unsigned(sample.@@P12_AW_LEN@@))+1;
        p12_w_queue.push_back(slot);
        address_wide=65'($unsigned(sample.@@P12_AW_ADDR@@));
        final_address=address_wide+65'(slot.p12_expected*@@P12_STRB_WIDTH@@)-1;
        limit=(65'd1 << @@P12_ADDR_WIDTH@@)-1;
        if(sample.@@P12_AW_SIZE@@!==3'd@@P12_SIZE@@)
            p12_issue("AW_SIZE",slot,sample,0,id_bits,addr,len,size,burst,"-","-","-","-",@@P12_AW_WIRE_WIDTH@@,raw);
        if(sample.@@P12_AW_BURST@@!==2'b01)
            p12_issue("AW_BURST",slot,sample,0,id_bits,addr,len,size,burst,"-","-","-","-",@@P12_AW_WIRE_WIDTH@@,raw);
        if(slot.p12_expected>@@P12_MAX_BEATS@@)
            p12_issue("AW_LENGTH",slot,sample,@@P12_MAX_BEATS@@,id_bits,addr,len,size,burst,"-","-","-","-",@@P12_AW_WIRE_WIDTH@@,raw);
        if(address_wide%@@P12_STRB_WIDTH@@!=0)
            p12_issue("AW_ALIGNMENT",slot,sample,0,id_bits,addr,len,size,burst,"-","-","-","-",@@P12_AW_WIRE_WIDTH@@,raw);
        if(final_address>limit)
            p12_issue("AW_OVERFLOW",slot,sample,int'((limit-address_wide+1)/@@P12_STRB_WIDTH@@),
                id_bits,addr,len,size,burst,"-","-","-","-",@@P12_AW_WIRE_WIDTH@@,raw);
        if((address_wide>>12)!=(final_address>>12))begin
            first_cross=int'((4096-(address_wide&65'hfff))/@@P12_STRB_WIDTH@@);
            p12_issue("BOUNDARY_4K",slot,sample,first_cross,id_bits,addr,len,size,burst,"-","-","-","-",@@P12_AW_WIRE_WIDTH@@,raw);
        end
    endfunction

    function void p12_sample_w(dut_txn sample);
        dut_elastic_pending slot;
        string data=$sformatf("%b",vif.mon_cb.@@P12_W_DATA@@),strb=$sformatf("%b",vif.mon_cb.@@P12_W_STRB@@),
            last=$sformatf("%b",vif.mon_cb.@@P12_W_LAST@@);
        string raw={data,strb,last},id_bits;
        bit valid=(vif.mon_cb.@@P12_W_V@@===1'b1),ready=(vif.mon_cb.@@P12_W_R@@===1'b1);
        if($isunknown({vif.mon_cb.@@P12_W_V@@,vif.mon_cb.@@P12_W_R@@}))
            p12_issue("W_CONTROL_UNKNOWN",null,sample,0);
        if(p12_w_queue.size()==0)begin
            if(valid)p12_issue("W_NO_AW",null,sample,0,"-","-","-","-","-",data,strb,last,"-",@@P12_W_WIRE_WIDTH@@,raw);
            return;
        end
        slot=p12_w_queue[0];id_bits=$sformatf("%b",slot.head.@@P06_REQ_ID@@);
        if(p12_held_w==null)begin
            if(!slot.p12_offer_timeout&&tick-slot.p12_progress>@@P12_WAIT_W_OFFER@@)begin
                slot.p12_offer_timeout=1;p12_issue("WAIT_W_OFFER",slot,sample,slot.p12_received);
            end
            if(valid)begin
                p12_held_w=slot;p12_held_raw=raw;p12_offer_tick=tick;p12_ready_timeout=0;p12_w_offers++;
                p12_event("W_OFFER",slot,sample,slot.p12_received,id_bits,"-","-","-","-",data,strb,last,"-","-","S12_WIRE_W",@@P12_W_WIRE_WIDTH@@,raw);
            end
        end else if(p12_held_w!=slot||!valid||p12_held_raw!=raw)
            p12_issue("W_UNSTABLE",slot,sample,slot.p12_received,id_bits,"-","-","-","-",data,strb,last,"-",@@P12_W_WIRE_WIDTH@@,raw);
        if(p12_held_w!=null&&!p12_ready_timeout&&tick-p12_offer_tick>@@P12_WAIT_W_READY@@)begin
            p12_ready_timeout=1;p12_issue("WAIT_W_READY",slot,sample,slot.p12_received);
        end
        if(!valid||!ready)return;
        p12_w_beats++;
        p12_event("W",slot,sample,slot.p12_received,id_bits,"-","-","-","-",data,strb,last,"-","-","S12_WIRE_W",@@P12_W_WIRE_WIDTH@@,raw);
        if($isunknown({vif.mon_cb.@@P12_W_DATA@@,vif.mon_cb.@@P12_W_STRB@@,vif.mon_cb.@@P12_W_LAST@@}))
            p12_issue("W_UNKNOWN",slot,sample,slot.p12_received,id_bits,"-","-","-","-",data,strb,last,"-",@@P12_W_WIRE_WIDTH@@,raw);
        if(slot.p12_received+1==slot.p12_expected)begin
            if(vif.mon_cb.@@P12_W_LAST@@!==1'b1)
                p12_issue("MISSING_LAST",slot,sample,slot.p12_received,id_bits,"-","-","-","-",data,strb,last,"-",@@P12_W_WIRE_WIDTH@@,raw);
            else slot.p12_last_seen=1;
        end else if(vif.mon_cb.@@P12_W_LAST@@===1'b1)
            p12_issue("EARLY_LAST",slot,sample,slot.p12_received,id_bits,"-","-","-","-",data,strb,last,"-",@@P12_W_WIRE_WIDTH@@,raw);
        slot.p12_received++;slot.p12_progress=tick;slot.p12_offer_timeout=0;
        p12_held_w=null;p12_ready_timeout=0;
        if(slot.p12_received==slot.p12_expected)void'(p12_w_queue.pop_front());
    endfunction

    function bit p12_allow_b(dut_elastic_pending slot,dut_txn sample);
        string id_bits=$sformatf("%b",sample.@@P06_RSP_ID@@),resp=$sformatf("%b",sample.@@P12_B_RESP@@);
        string raw={id_bits,resp};
        if(slot.p12_received!=slot.p12_expected||!slot.p12_last_seen)begin
            p12_issue("B_BEFORE_W",slot,sample,slot.p12_received,id_bits,"-","-","-","-","-","-","-",resp,@@P12_B_WIRE_WIDTH@@,raw);return 0;
        end
        if(slot.p12_bad)begin
            p12_issue("B_INVALID_BURST",slot,sample,slot.p12_received,id_bits,"-","-","-","-","-","-","-",resp,@@P12_B_WIRE_WIDTH@@,raw);return 0;
        end
        return 1;
    endfunction

    function void p12_complete_b(dut_elastic_pending slot,dut_txn sample);
        string id_bits=$sformatf("%b",sample.@@P06_RSP_ID@@),resp=$sformatf("%b",sample.@@P12_B_RESP@@);
        string raw={id_bits,resp};
        p12_b++;
        p12_event("B",slot,sample,0,id_bits,"-","-","-","-","-","-","-",resp,"-","S12_WIRE_B",@@P12_B_WIRE_WIDTH@@,raw);
    endfunction

    function void p12_cancel_aw(dut_elastic_pending slot,dut_txn sample,string reason);
        string id_bits=$sformatf("%b",slot.head.@@P06_REQ_ID@@);
        for(int i=p12_w_queue.size()-1;i>=0;i--)if(p12_w_queue[i]==slot)p12_w_queue.delete(i);
        if(p12_held_w==slot)begin p12_held_w=null;p12_ready_timeout=0;end
        p12_cancelled++;
        p12_event("CANCEL",slot,sample,slot.p12_received,id_bits,"-","-","-","-","-","-","-","-",reason,"S12_WIRE_CANCEL",@@P12_ID_WIDTH@@,id_bits);
    endfunction

@@ENDIF@@    // This method is called by the real environment before observer_ok()
    // finalizes the independent physical denominator. It deliberately does
    // not alter either count or synthesize a missing ACCEPT.
    function bit p08_check_driver_count(longint unsigned driver_accepted);
        if (driver_accepted == p08_accepted) return 1;
        p08_issue("DRIVER_COUNT",null,null);
        return 0;
    endfunction

    function bit p08_req_stable(dut_txn now_in,dut_txn old_in);
        bit stable=1;
@@P08_REQ_STABLE@@
        return stable;
    endfunction
    function bit p08_rsp_stable(dut_txn now_out,dut_txn old_out);
        bit stable=1;
@@P08_RSP_STABLE@@
        return stable;
    endfunction

    // Cancel previously accepted requests only, never the new same-edge
    // acceptance. A masked or waived declaration doesn't make cancellation
    // a successful comparison. Reset can be asynchronous: no fake tick.
    function void p08_cancel(int index,string reason,dut_txn sample);
        dut_elastic_pending slot=p08_pending[index];
@@IF P06@@        if(p06_held_slot==slot)begin p06_held_slot=null;p08_held_rsp=null;end
        p06_retire(slot);
@@ENDIF@@@@IFNOT P06@@        if (index==0) p08_held_rsp=null;
@@ENDIF@@        output_scb.elastic_cancel(slot.head);
        p08_pending.delete(index);
        p08_cancelled++;
        $display("[P08_CANCEL] REASON=%s INPUT=%0d",reason,slot.head.svut_input_tick);
@@IF P06@@        p06_emit_phase("CANCEL",slot,sample,reason);
@@ENDIF@@@@IF P12@@        p12_cancel_aw(slot,sample,reason);
@@ENDIF@@@@IFNOT P06@@        dut_scb::emit_event("CANCEL","OK","default",slot.head,sample,reason);
@@ENDIF@@    endfunction

    function void p08_cancel_all(string reason,dut_txn sample);
        while (p08_pending.size()!=0) p08_cancel(0,reason,sample);
    endfunction

@@IF P08_KILL@@    function void p08_cancel_key(dut_txn sample);
        int found=-1;
        if ($isunknown({sample.@@P08_KILL_EPOCH@@,sample.@@P08_KILL_SEQ@@})) begin
            p08_issue("UNKNOWN_KILL",null,sample);
            return;
        end
        if ($unsigned(sample.@@P08_KILL_EPOCH@@)!=sample.svut_epoch) begin
            p08_issue("STALE_KILL",null,sample);
            return;
        end
        foreach(p08_pending[i])
            if (p08_pending[i].head.@@P08_REQ_EPOCH@@ === sample.@@P08_KILL_EPOCH@@ &&
                p08_pending[i].head.@@P08_REQ_SEQ@@ === sample.@@P08_KILL_SEQ@@) found=i;
        if (found<0) p08_issue("MISSING_KILL",null,sample);
        else p08_cancel(found,"KILL",sample);
    endfunction
@@ENDIF@@
@@IFNOT P06@@    function bit p08_response_identity(dut_txn sample);
@@IF P08_TAGGED@@        if ($isunknown({sample.@@P08_RSP_EPOCH@@,sample.@@P08_RSP_SEQ@@})) begin
            p08_issue("UNKNOWN_TAG",null,sample);
            return 0;
        end
        if ($unsigned(sample.@@P08_RSP_EPOCH@@)!=sample.svut_epoch) begin
            p08_issue("STALE",null,sample);
            return 0;
        end
        if (p08_pending.size()==0) begin
            p08_issue($unsigned(sample.@@P08_RSP_SEQ@@)<p08_next_tag?"REPLAY":"EXTRA",null,sample);
            return 0;
        end
        if ($unsigned(sample.@@P08_RSP_SEQ@@)<$unsigned(p08_pending[0].head.@@P08_REQ_SEQ@@)) begin
            p08_issue("REPLAY",null,sample);
            return 0;
        end
        if ($unsigned(sample.@@P08_RSP_SEQ@@)>$unsigned(p08_pending[0].head.@@P08_REQ_SEQ@@)) begin
            p08_issue("GAP",p08_pending[0].head,sample);
            return 0;
        end
        if (sample.@@P08_RSP_EPOCH@@ !== p08_pending[0].head.@@P08_REQ_EPOCH@@ ||
            sample.@@P08_RSP_SEQ@@ !== p08_pending[0].head.@@P08_REQ_SEQ@@) begin
            p08_issue("TAG_MISMATCH",null,sample);
            return 0;
        end
@@ENDIF@@@@IFNOT P08_TAGGED@@        if (p08_pending.size()==0) begin
            p08_issue("EXTRA",null,sample);
            return 0;
        end
        // An ordered candidate exists, not an observed identity. Equal
        // payloads don't distinguish loss, replay or stale generations.
@@ENDIF@@        return 1;
    endfunction

@@ENDIF@@    virtual task monitor_main_loop();
        dut_txn sample, out_txn, rm_sample;
        dut_elastic_pending slot;
        bit accepted,consumed;
        bit was_held;
@@IF P06@@        int response_index;
@@ENDIF@@        if (!p08_mode_reported) begin
            p08_mode_reported=1;
            $display("[P08_MODE] @@P08_MODE@@; one request/one response; cancel-before-accept-before-response");
@@IF P06@@            p06_begin();
@@IF P12@@            p12_begin();
@@ENDIF@@@@IFNOT P06_WITNESS@@            $display("[P08_LIMITATION] ID-only same-ID equal payload or reused old response cannot prove unique wire identity; per-ID FIFO and independent data comparisons remain active");
@@ENDIF@@@@ENDIF@@@@IFNOT P06@@@@IFNOT P08_TAGGED@@            $display("[P08_LIMITATION] Identical payloads cannot prove per-request wire identity; GAP/REPLAY/STALE not claimed for ordered_untagged");
@@ENDIF@@@@ENDIF@@        end
        forever begin
            @(vif.mon_cb);
            if (vif.is_reset_active() || vif.mon_cb.ut_enabled !== 1'b1) continue;
            sample=new();
            sample_inputs(sample);
            sample_outputs(sample);
            sample.svut_cycle=tick;
            sample.svut_observed=1;
            sample.svut_epoch=vif.mon_cb.ut_epoch;
            sample.svut_time_fs=longint'(($realtime / 1ns)*1000000.0);
@@IF F08_SUPPORTED@@            dut_scb::f11_sample_inputs(sample);
@@ENDIF@@            sample.svut_input_tick=tick;
            p08_last_sample=sample;
@@IF COVERAGE_CAPTURE@@@@IF S05_SUPPORTED@@            capture_s05_generation();
@@ENDIF@@@@ENDIF@@
            if ($isunknown(sample.@@P08_REQ_V@@))
                p08_issue("UNKNOWN_CONTROL",null,sample,"@@P08_REQ_V@@",1,$sformatf("%b",sample.@@P08_REQ_V@@));
            if ($isunknown(sample.@@P08_REQ_R@@))
                p08_issue("UNKNOWN_CONTROL",null,sample,"@@P08_REQ_R@@",1,$sformatf("%b",sample.@@P08_REQ_R@@));
            if ($isunknown(sample.@@P08_RSP_V@@))
                p08_issue("UNKNOWN_CONTROL",null,sample,"@@P08_RSP_V@@",1,$sformatf("%b",sample.@@P08_RSP_V@@));
            if ($isunknown(sample.@@P08_RSP_R@@))
                p08_issue("UNKNOWN_CONTROL",null,sample,"@@P08_RSP_R@@",1,$sformatf("%b",sample.@@P08_RSP_R@@));

            // Same-edge priority. Cancellation invalidates only physical
            // accepted work in the prior queue.
@@IF P08_FLUSH@@            if ($isunknown(sample.@@P08_FLUSH_PORT@@))
                p08_issue("UNKNOWN_CONTROL",null,sample,"@@P08_FLUSH_PORT@@",1,$sformatf("%b",sample.@@P08_FLUSH_PORT@@));
            if (sample.@@P08_FLUSH_PORT@@ === 1'b1) p08_cancel_all("FLUSH",sample);
@@ENDIF@@@@IF P08_KILL@@            if ($isunknown(sample.@@P08_KILL_PORT@@))
                p08_issue("UNKNOWN_CONTROL",null,sample,"@@P08_KILL_PORT@@",1,$sformatf("%b",sample.@@P08_KILL_PORT@@));
            if (sample.@@P08_KILL_PORT@@ === 1'b1@@IF P08_FLUSH@@ && sample.@@P08_FLUSH_PORT@@ !== 1'b1@@ENDIF@@)
                p08_cancel_key(sample);
@@ENDIF@@
            // Capture and maintain OFFER until the true READY handshake.
            accepted=sample.@@P08_REQ_V@@ === 1'b1 && sample.@@P08_REQ_R@@ === 1'b1;
            was_held=p08_held_req!=null;
            if (was_held && (sample.@@P08_REQ_V@@ !== 1'b1 || !p08_req_stable(sample,p08_held_req)))
                p08_issue("REQ_UNSTABLE",null,sample);
            if (!was_held && sample.@@P08_REQ_V@@ === 1'b1) begin
                p08_held_req=sample;
                p08_req_timeout=0;
                p08_offered++;
                dut_scb::emit_event("OFFER","OK","default",null,sample);
            end
            if (p08_held_req!=null && !p08_req_timeout &&
                tick-p08_held_req.svut_cycle>@@P08_WAIT_READY@@) begin
                p08_issue("WAIT_READY",null,sample);
                p08_req_timeout=1;
            end
            if (accepted) begin
                p08_held_req=null;
                p08_req_timeout=0;
                p08_accepted++;
                in_pkt_cnt++;
                sample.txn_id=in_pkt_cnt;
                sample.beat_valid=1;
                sample.svut_has_input=1;
                sample.svut_beat=0;
@@IF P08_TAGGED@@                if ($isunknown({sample.@@P08_REQ_EPOCH@@,sample.@@P08_REQ_SEQ@@}))
                    p08_issue("UNKNOWN_REQUEST_TAG",sample,sample);
                else if ($unsigned(sample.@@P08_REQ_EPOCH@@)!=sample.svut_epoch ||
                         $unsigned(sample.@@P08_REQ_SEQ@@)!=p08_next_tag)
                    p08_issue("REQUEST_TAG",sample,sample);
@@ENDIF@@@@IF P06@@                slot=new();
                slot.head=sample;
                p06_register(slot,sample);
                p08_next_tag++;
@@IF P09_ENABLED@@@@P09_ACCEPT_SNAPSHOT@@
@@ENDIF@@                p08_pending.push_back(slot);
                p06_emit_phase("ACCEPT",slot,sample);
@@IF P12@@                p12_register_aw(slot,sample);
@@ENDIF@@@@ENDIF@@@@IFNOT P06@@                p08_next_tag++;
@@IF P09_ENABLED@@@@P09_ACCEPT_SNAPSHOT@@
@@ENDIF@@                dut_scb::emit_event("ACCEPT","OK","default",sample,sample);
                slot=new();
                slot.head=sample;
                p08_pending.push_back(slot);
@@ENDIF@@                // F06 denominator is physically accepted work, before RM
                // fanout/prediction. The full/waived/predicate rule stays intact.
                register_output("default",0,tick,sample);
                if (mon2cov_in_mbx!=null) mon2cov_in_mbx.put(sample);
                p08_busy_seen=1;
            end else if (sample.@@P08_REQ_V@@ !== 1'b1) begin
                p08_held_req=null;
                p08_req_timeout=0;
            end

@@IF P12@@            p12_sample_w(sample);
@@ENDIF@@            // Output data/tag must remain stable through the consuming edge.
            // The only legal exception is a prior response explicitly canceled.
            if (p08_held_rsp!=null &&
                (sample.@@P08_RSP_V@@ !== 1'b1 || !p08_rsp_stable(sample,p08_held_rsp)))
                p08_issue("RSP_UNSTABLE",null,sample);
            consumed=sample.@@P08_RSP_V@@ === 1'b1 && sample.@@P08_RSP_R@@ === 1'b1;
@@IF P06@@            response_index = (sample.@@P08_RSP_V@@ === 1'b1) ? p06_response_index(sample) : -1;
@@IF P12@@            if(response_index>=0&&!p12_allow_b(p08_pending[response_index],sample))response_index=-1;
@@ENDIF@@            if (response_index>=0) begin
                slot=p08_pending[response_index];
@@ENDIF@@@@IFNOT P06@@            if (sample.@@P08_RSP_V@@ === 1'b1 && p08_response_identity(sample)) begin
                slot=p08_pending[0];
@@ENDIF@@                if (!slot.available) begin
                    slot.available=1;
                    slot.available_tick=tick;
                    p08_available++;
@@IF P06@@                    p06_emit_phase("AVAILABLE",slot,sample);
@@ENDIF@@@@IFNOT P06@@                    dut_scb::emit_event("AVAILABLE","OK","default",slot.head,sample);
@@ENDIF@@                end
                if (!slot.available_timeout && slot.available_tick-slot.head.svut_cycle>@@P08_WAIT_AVAILABLE@@) begin
                    slot.available_timeout=1;
                    p08_issue("WAIT_AVAILABLE",slot.head,sample);
                end
                if (!slot.consume_timeout && tick-slot.available_tick>@@P08_WAIT_CONSUME@@) begin
                    slot.consume_timeout=1;
                    p08_issue("WAIT_CONSUME",slot.head,sample);
                end
                if (consumed) begin
                    out_txn=sample.clone();
                    out_txn.copy_inputs(slot.head);
@@IF P09_ENABLED@@                    out_txn.p09_valid=slot.head.p09_valid; out_txn.p09_snapshot=slot.head.p09_snapshot;
                    out_txn.p09_epoch=slot.head.p09_epoch; out_txn.p09_version=slot.head.p09_version;
@@ENDIF@@                    out_txn.svut_has_input=1;
                    out_txn.svut_input_tick=slot.head.svut_input_tick;
                    out_txn.svut_beat=0;
                    out_txn.channel="default";
                    out_pkt_cnt++;
                    out_txn.txn_id=out_pkt_cnt;
                    dut_scb::observe_claim(output_scb.channels["default"].slots[{slot.head.svut_input_tick,32'd0}]);
@@IF P06@@                    p06_emit_phase("COMPLETE",slot,sample);
@@IF P12@@                    p12_complete_b(slot,sample);
@@ENDIF@@@@ENDIF@@@@IFNOT P06@@                    dut_scb::emit_event("COMPLETE","OK","default",slot.head,sample);
@@ENDIF@@                    if (mon2scb_mbx!=null) mon2scb_mbx.put(out_txn);
                    if (mon2cov_out_mbx!=null) mon2cov_out_mbx.put(out_txn);
@@IF P06@@                    p06_retire(slot);
                    p08_pending.delete(response_index);
                    p06_held_slot=null;
@@ENDIF@@@@IFNOT P06@@                    void'(p08_pending.pop_front());
@@ENDIF@@                    p08_completed++;
                    p08_held_rsp=null;
@@IF P06@@                end else if (p08_held_rsp==null) begin p08_held_rsp=sample;p06_held_slot=slot;end
            end else if (sample.@@P08_RSP_V@@ !== 1'b1) begin p08_held_rsp=null;p06_held_slot=null;end
@@ENDIF@@@@IFNOT P06@@                end else if (p08_held_rsp==null) p08_held_rsp=sample;
            end else if (sample.@@P08_RSP_V@@ !== 1'b1) p08_held_rsp=null;
@@ENDIF@@
            // The oldest and later pending requests have independent
            // ACCEPT-to-first-AVAILABLE deadlines. Already available work
            // never repeatedly emits AVAILABLE or accrues this timeout.
            foreach(p08_pending[i]) begin
                slot=p08_pending[i];
                if (!slot.available && !slot.available_timeout && tick-slot.head.svut_cycle>@@P08_WAIT_AVAILABLE@@) begin
                    slot.available_timeout=1;
                    p08_issue("WAIT_AVAILABLE",slot.head,sample);
                end
                if (slot.available && !slot.consume_timeout && tick-slot.available_tick>@@P08_WAIT_CONSUME@@) begin
                    slot.consume_timeout=1;
                    p08_issue("WAIT_CONSUME",slot.head,sample);
                end
            end
            // Full queue has one transient extra entry so a simultaneous
            // response consumes the head before the capacity check.
@@IF P06@@            p06_check_depth(sample);
@@ENDIF@@            if (p08_pending.size()>@@P08_CAPACITY@@) begin
                p08_issue("CAPACITY",p08_pending[0].head,sample);
                $fatal(1,"P08 capacity exceeded: no silent dropped obligations");
            end
            if (p08_busy_seen && p08_pending.size()==0) begin
                p08_busy_seen=0;
                dut_scb::emit_event("DRAIN","OK","default",null,sample);
            end

            // The existing RM/coverage/SCB are the same formal pipeline. The
            // model can be silent, disabled, masked or waived; no source
            // ACCEPT is manufactured by the model.
            foreach (rm_in_mbxs[i]) begin
                rm_sample=sample.clone();
                rm_sample.beat_valid=accepted;
                rm_in_mbxs[i].put(rm_sample);
            end
@@IF S05_SUPPORTED@@            // Publish the same authoritative P08 sampling step after
            // cancel/accept/response accounting; S05 never guesses a transfer.
            vif.s05_publish(sample.svut_time_fs,sample.svut_epoch,tick,p08_offered,
                p08_accepted,p08_completed,p08_cancelled,p08_errors);
@@ENDIF@@            tick++;
            -> vif.mon_step_ev;
        end
    endtask

@@ENDIF@@    virtual task monitor_extra_channels();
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
