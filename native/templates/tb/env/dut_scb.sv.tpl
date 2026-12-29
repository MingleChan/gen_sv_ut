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
@@IF COVERAGE_CAPTURE@@@@IFNOT ELASTIC@@    dut_txn coverage_head;
@@ENDIF@@@@ENDIF@@@@IF F08_SUPPORTED@@    longint unsigned f08_epoch;
@@IFNOT ELASTIC@@    dut_txn f08_head;
    dut_output_rule f08_inactive_rules[$];
    dut_output_rule f08_waived_rules[$];
@@ENDIF@@@@ENDIF@@@@IF ELASTIC@@    longint unsigned source_epoch;
    dut_output_rule inactive_rules[$];
    dut_output_rule waived_rules[$];
@@ENDIF@@    dut_txn exp, act;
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

    // Production event stream. The launcher supplies stable run/task identities;
    // an old hand-run simulator without these plusargs emits only V1 (no invented ID).
    local static bit events_enabled = 0;
    local static longint unsigned events_seq = 0;
    local static string event_run, event_task;
@@IF F08_SUPPORTED@@    local static bit f08_active = 0;
    local static bit f11_active = 0;
    local static string f11_binding;
    local static longint unsigned f08_sequence = 0;
    local static string f08_param, f08_scene, f08_golden;
    longint unsigned f08_observed_fields = 0;
    static function bit f08_mode(); return f08_active; endfunction
    static function bit f11_mode(); return f11_active; endfunction
@@ENDIF@@    static function void begin_events();
        if (!$value$plusargs("SVUT_EVENT_RUN=%s", event_run) ||
            !$value$plusargs("SVUT_EVENT_TASK=%s", event_task)) begin
@@IF F08_SUPPORTED@@            if ($test$plusargs("SVUT_OFFLINE_GOLDEN") || $test$plusargs("SVUT_OFFLINE_SCRIPT"))
                $fatal(1,"[F08/F11] Original run/task identity required");
@@ENDIF@@            $display("E03: run/task identity unavailable; V2 event capture disabled");
            return;
        end
        events_enabled = 1;
        events_seq = 0;
        $display("[SVUT_EVENTS_BEGIN_V2]");
@@IF COVERAGE_CAPTURE@@        dut_coverage_capture::begin_capture(event_run,event_task);
@@ENDIF@@@@IF F08_SUPPORTED@@        f08_active = $test$plusargs("SVUT_OFFLINE_GOLDEN");
        f11_active = $test$plusargs("SVUT_OFFLINE_SCRIPT");
        if (f11_active && !f08_active) $fatal(1,"[F11] Independent offline obligations required");
        if (f08_active) begin
            string explicit_case;
            if (!$test$plusargs("SVUT_SCENARIO_MEMH") || $test$plusargs("BYPASS_SCB") ||
                !$value$plusargs("TC=%s",explicit_case) || explicit_case == "all" ||
                !$value$plusargs("SVUT_GOLDEN_PARAM=%s",f08_param) ||
                !$value$plusargs("SVUT_GOLDEN_SCENE=%s",f08_scene))
                $fatal(1,"[F08] Explicit single reviewed scenario, identities and no scoreboard bypass required");
            f08_sequence = 0;
            if (f11_active) begin
                if (!$value$plusargs("SVUT_SCRIPT_PLAN_SHA=%s",f11_binding) || $test$plusargs("SVUT_GOLDEN_SHA"))
                    $fatal(1,"[F11] Explicit deferred comparison binding required; no preexisting golden digest");
                $display("[SVUT_F08_BEGIN_V1] {\"run_id\":%s,\"task_id\":%s,\"param_group\":%s,\"scene_layout_sha256\":%s,\"comparison_binding_kind\":\"script_plan\",\"comparison_binding_sha256\":%s}",
                         event_token(event_run),event_token(event_task),event_token(f08_param),event_token(f08_scene),event_token(f11_binding));
            end else begin
                if (!$value$plusargs("SVUT_GOLDEN_SHA=%s",f08_golden))
                    $fatal(1,"[F08] External golden identity required");
                $display("[SVUT_F08_BEGIN_V1] {\"run_id\":%s,\"task_id\":%s,\"param_group\":%s,\"scene_layout_sha256\":%s,\"golden_sha256\":%s}",
                         event_token(event_run),event_token(event_task),event_token(f08_param),event_token(f08_scene),event_token(f08_golden));
            end
        end
@@ENDIF@@    endfunction
    static function void end_events();
        if (!events_enabled) return;
@@IF F08_SUPPORTED@@        if (f08_active) $display("[SVUT_F08_END_V1] COUNT=%0d",f08_sequence);
@@ENDIF@@@@IF COVERAGE_CAPTURE@@        dut_coverage_capture::finish_capture();
@@ENDIF@@        $display("[SVUT_EVENTS_END_V2] COUNT=%0d", events_seq);
        events_enabled = 0;
    endfunction
    static function string event_token(string value);
        if (value == "" || value == "-") return "null";
        for (int i = 0; i < value.len(); i++) begin
            byte unsigned c = value[i];
            if (c < 8'h21 || c > 8'h7e || c == 8'h22 || c == 8'h5c)
                return "null";
        end
        return {"\"", value, "\""};
    endfunction
@@IF P06@@    static function bit p06_events_active(); return events_enabled; endfunction
    static function longint unsigned p06_event_sequence(); return events_seq; endfunction
    static function string p06_event_run(); return event_run; endfunction
    static function string p06_event_task(); return event_task; endfunction
@@ENDIF@@    static function string event_number(bit available, longint unsigned value);
        return available ? $sformatf("%0d", value) : "null";
    endfunction
    static function void emit_event(string kind, string verdict, string channel,
                                    dut_txn source, dut_txn sample, string field_name = "-",
                                    int width = 0, string expected = "-", string actual = "-", string mask = "-");
        bit observed, attributable;
        string domain, epoch, tick, simulation_time, region, seq, beat, row;
        if (!events_enabled) return;
        observed = sample != null && sample.svut_observed;
        attributable = verdict != "EXTRA" && source != null &&
                       source.svut_has_input && source.svut_observed;
        domain = (observed || attributable) ? event_token("@@CLK_NAME@@") : "null";
        epoch = observed ? event_number(1, sample.svut_epoch) :
                attributable ? event_number(1, source.svut_epoch) : "null";
        if (observed && attributable && source.svut_epoch != sample.svut_epoch)
            attributable = 0;
        tick = observed ? event_number(1, sample.svut_cycle) : "null";
        simulation_time = observed ? event_token(event_number(1, sample.svut_time_fs)) : "null";
        region = observed ? "\"clocking_1step\"" : "null";
        seq = attributable ? event_number(1, source.svut_input_tick) : "null";
        beat = attributable && kind != "ACCEPT" ? event_number(1, source.svut_beat) : "null";
        events_seq++;
        // A concatenation of string literals is a packed integral value on
        // some simulators (including Verilator), not a display format.
        row = $sformatf("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":%s,\"task_id\":%s,\"event_seq\":%0d,\"domain\":%s,\"epoch\":%s,\"tick\":%s,\"sim_time_fs\":%s,\"sample_region\":%s,\"channel\":%s,\"input_seq\":%s,\"beat\":%s,\"event\":%s,\"field\":%s,\"width\":%s,\"expected\":%s,\"actual\":%s,\"compare_mask\":%s,\"result\":%s}",
                 event_token(event_run), event_token(event_task), events_seq,
                 domain, epoch, tick, simulation_time, region,
                 event_token(channel), seq, beat, event_token(kind), event_token(field_name),
                 event_number(width > 0, width), event_token(expected), event_token(actual),
                 event_token(mask), event_token(verdict));
        $display("%s", row);
@@IF COVERAGE_CAPTURE@@        dut_coverage_capture::event_row(events_seq,kind,domain,event_token(channel),epoch,tick,seq,beat,event_token(field_name),verdict,source,sample);
@@ENDIF@@    endfunction
@@IF P07_ACTIVE@@    // Passive P07 evidence never increments the main data obligations.
    static function void p07_emit(string domain, string field, string region,
                                  longint unsigned epoch, tick, time_fs,
                                  int width, string actual);
        if (!events_enabled) return;
        events_seq++;
        $display("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":%s,\"task_id\":%s,\"event_seq\":%0d,\"domain\":%s,\"epoch\":%0d,\"tick\":%0d,\"sim_time_fs\":%s,\"sample_region\":%s,\"channel\":\"p07\",\"input_seq\":null,\"beat\":null,\"event\":\"SAMPLE\",\"field\":%s,\"width\":%0d,\"expected\":null,\"actual\":%s,\"compare_mask\":null,\"result\":\"NONE\"}",
                 event_token(event_run),event_token(event_task),events_seq,event_token(domain),
                 epoch,tick,event_token(event_number(1,time_fs)),event_token(region),event_token(field),
                 width,event_token(actual));
    endfunction
@@ENDIF@@@@IF F08_SUPPORTED@@    // F11 input-only physical sample. The reference sees exact 01xz input
    // bits and time/epoch; no output value and no fabricated ACCEPT identity.
    static function void f11_sample_inputs(dut_txn txn);
        if (!f11_active) return;
        if (txn==null) $fatal(1,"[F11] Missing actual sampled input");
        else if (!txn.svut_observed) $fatal(1,"[F11] Unobserved input sample");
@@F11_INPUT_BODY@@
    endfunction
    // Physical bits are independent of any RM. The runtime log carries the
    // complete capture only; external goldens are compared by the host.
    local function string f08_actual_bits(string field_name, dut_txn txn);
@@F08_ACTUAL_BODY@@
        return "";
    endfunction
    function void f08_require_mode();
        if (!f08_active) return;
        if (obligations.size()==0) $fatal(1,"[F08] Independent F06 output obligations are required");

        foreach (channels[ch]) if (channels[ch].required_fields.num()!=0)
            $fatal(1,"[F08] Legacy non-keyed field requirements cannot be used with offline golden");
    endfunction
    function void f08_record(string op, string channel, longint unsigned epoch, longint unsigned input_seq,
                             int unsigned beat, dut_output_rule rule, string state = "", string actual = "");
        string row, mask_bits, reason_hex = "";
        int width;
        if (!f08_active) return;
        width = output_width(rule.field_name);
        if (width<=0 || width>1024) $fatal(1,"[F08] Unsupported physical output width");
        // Detect unsupported arrays/custom types at registration, even if
        // cancellation later prevents a physical ACT.
        begin
            dut_txn probe = new();
            string probe_bits;
            probe_bits=f08_actual_bits(rule.field_name,probe);
            if (probe_bits.len()!=width)
                $fatal(1,"[F08] Unsupported non-packed output field");
        end
        if (op=="ACTUAL" && actual.len()!=width) $fatal(1,"[F08] Raw actual width differs from rule");
        mask_bits=$sformatf("%b",rule.mask);
        mask_bits=mask_bits.substr(1024-width,1023);
        for(int i=0;i<rule.reason.len();i++) reason_hex={reason_hex,$sformatf("%02h",rule.reason[i])};
        if (reason_hex=="") reason_hex="-";
        f08_sequence++;
        row=$sformatf("[SVUT_F08_ROW_V1] {\"record_seq\":%0d,\"kind\":%s,\"param_group\":%s,\"channel\":%s,\"epoch\":\"%0d\",\"input_seq\":\"%0d\",\"beat\":\"%0d\",\"field\":%s,\"width\":%0d,\"mask\":%s",
             f08_sequence,event_token(op),event_token(f08_param),event_token(channel),epoch,input_seq,beat,
             event_token(rule.field_name),width,event_token(mask_bits));
        if(op=="REGISTER") row={row,$sformatf(",\"state\":%s,\"reason_hex\":%s",event_token(state),$sformatf("\"%s\"",reason_hex))};
        if(op=="ACTUAL") row={row,$sformatf(",\"actual_bits\":%s",event_token(actual))};
        $display("%s", {row,"}"});
    endfunction
    local function void f08_cancel_slot(string channel, dut_output_tag_t tag, dut_output_slot slot);
        if (!f08_active) return;
        foreach(slot.active_rules[i])
            f08_record("CANCEL",channel,slot.f08_epoch,tag[95:32],tag[31:0],slot.active_rules[i]);
@@IF ELASTIC@@        foreach(slot.inactive_rules[i])
            f08_record("CANCEL",channel,slot.f08_epoch,tag[95:32],tag[31:0],slot.inactive_rules[i]);
        foreach(slot.waived_rules[i])
            f08_record("CANCEL",channel,slot.f08_epoch,tag[95:32],tag[31:0],slot.waived_rules[i]);
@@ENDIF@@@@IFNOT ELASTIC@@        foreach(slot.f08_inactive_rules[i]) begin
            f08_record("CANCEL",channel,slot.f08_epoch,tag[95:32],tag[31:0],slot.f08_inactive_rules[i]);
            if (slot.f08_inactive_rules[i].unreached==0) obligation_error("Invalid fixed cancelled unreached count",channel,slot.f08_inactive_rules[i].field_name);
            else slot.f08_inactive_rules[i].unreached--;
        end
        foreach(slot.f08_waived_rules[i]) begin
            f08_record("CANCEL",channel,slot.f08_epoch,tag[95:32],tag[31:0],slot.f08_waived_rules[i]);
            if (slot.f08_waived_rules[i].waived==0) obligation_error("Invalid fixed cancelled waived count",channel,slot.f08_waived_rules[i].field_name);
            else slot.f08_waived_rules[i].waived--;
        end
        if (slot.f08_head==null) obligation_error("Fixed reset lacks original physical ACCEPT",channel,"-");
        else emit_event("CANCEL","OK",channel,slot.f08_head,null,"RESET");
@@ENDIF@@    endfunction
@@ENDIF@@    // Use width-preserving %b rather than %0h, which loses mixed X/Z.
    function void compare_event(string channel, dut_txn exp, dut_txn act,
                                string field_name, int width, string raw_exp,
                                string raw_act, string compare_mask, bit enabled,
                                bit strict_unknown);
        bit has_diff=0, has_unknown=0;
        string verdict;
        if (!events_enabled) return;
        for (int i=0; i<width; i++) begin
            if (compare_mask[i] != "1") continue;
            has_diff |= raw_exp[i] != raw_act[i];
            has_unknown |= raw_exp[i] == "x" || raw_exp[i] == "z" ||
                           raw_act[i] == "x" || raw_act[i] == "z";
        end
        // V2 is four-state evidence: selected unknown bits never certify a match;
        // legacy V1 case-equality and independent F01/F06 counts are unchanged.
        verdict = !enabled ? "SKIP" : has_unknown ? "UNKNOWN" :
                  has_diff ? "DIFF" : "MATCH";
        emit_event("COMPARE", verdict, channel, exp, act, field_name,
                   width, raw_exp, raw_act, compare_mask);
    endfunction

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
@@IF ELASTIC@@@@P08_AUTO_RULES@@
@@ENDIF@@    endfunction

@@IF ELASTIC@@    // Explicit user masks, predicates and waivers win over the managed
    // full-width rule. Default rules are still independent of model emission.
    local function void elastic_require(string field);
        dut_scb_chan ch = get_chan("default");
        foreach (ch.rules[i]) if (ch.rules[i].field_name==field) return;
        require_output("default",0,field);
    endfunction

    function void elastic_cancel(dut_txn head);
        dut_output_tag_t tag = {head.svut_input_tick,32'd0};
        dut_scb_chan ch = get_chan("default");
        dut_output_slot slot;
        if (!ch.slots.exists(tag)) begin
            obligation_error("Cancelled request has no independent slot","default","-");
            return;
        end
        slot=ch.slots[tag];
@@IF F08_SUPPORTED@@        f08_cancel_slot("default",tag,slot);
@@ENDIF@@        foreach (slot.active_rules[i]) begin
            if (slot.active_rules[i].pending==0)
                obligation_error("Invalid cancelled obligation count","default",slot.active_rules[i].field_name);
            else slot.active_rules[i].pending--;
        end
        foreach (slot.inactive_rules[i]) slot.inactive_rules[i].unreached--;
        foreach (slot.waived_rules[i]) slot.waived_rules[i].waived--;
        ch.slots.delete(tag);
    endfunction

@@ENDIF@@    local function bit known_field(string field_name);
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

    local function void emit_original_fields(string ch_name, dut_scb_chan ch, dut_txn exp,
                                              dut_txn act, dut_output_slot slot);
        if (!events_enabled) return;
@@SCB_EVENT_BODY@@
    endfunction

    // Reset cleanup invoked by dut_env::on_reset()
    virtual function void on_reset();
        dut_txn dummy;
        reset_cnt++;
@@IF F08_SUPPORTED@@        if (f08_active) begin
            foreach (channels[ch]) begin
                dut_scb_chan current=channels[ch];
                foreach (current.slots[tag]) f08_cancel_slot(ch,tag,current.slots[tag]);
            end
        end
@@ENDIF@@@@IF COVERAGE_CAPTURE@@@@IFNOT ELASTIC@@@@IF F08_SUPPORTED@@        if (!f08_active) begin
@@ENDIF@@        foreach (channels[ch]) begin
            dut_scb_chan current=channels[ch];
            foreach (current.slots[tag]) begin
                dut_output_slot slot=current.slots[tag];
                if(slot.coverage_head!=null)
                    emit_event("CANCEL","OK",ch,slot.coverage_head,null,"RESET");
            end
        end
@@IF F08_SUPPORTED@@        end
@@ENDIF@@@@ENDIF@@@@ENDIF@@        foreach (obligations[i]) obligations[i].pending = 0;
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
@@IF F08_SUPPORTED@@            if (f08_active && (expected || ch.rules.size()==0)) begin
                obligation_error("Offline capture requires keyed physical ACT only; independent field missing or unexpected RM EXP",key,"-");
                continue;
            end
@@ENDIF@@            if (ch.rules.size() != 0) begin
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
@@IF ELASTIC@@        if (txn.svut_epoch != slot.source_epoch) begin
            obligation_error("Elastic obligation epoch mismatch",key,"-");
            return;
        end
@@ENDIF@@@@IF F08_SUPPORTED@@        if (f08_active) begin
            if (expected || !txn.svut_observed || txn.svut_epoch != slot.f08_epoch || slot.act != null) begin
                obligation_error("Offline capture rejected unobserved, wrong epoch or duplicate ACT",key,"-");
                return;
            end
            slot.act = txn;
            foreach(slot.active_rules[i]) begin
                dut_output_rule rule=slot.active_rules[i];
                f08_record("ACTUAL",key,slot.f08_epoch,txn.svut_input_tick,txn.svut_beat,rule,
                           "",f08_actual_bits(rule.field_name,txn));
                if(rule.pending==0) obligation_error("Offline capture missing independent pending rule",key,rule.field_name);
                else begin
                    // Ordinary F06 is deliberately pending external golden.
                    // Preserve its independent denominator across resets but
                    // never increment checked or MATCH in the raw run.
                    rule.pending--; rule.missed_cnt++;
                end
                f08_observed_fields++;
            end
            ch.slots.delete(tag);
            return;
        end
@@ENDIF@@        if ((expected && slot.exp != null) || (!expected && slot.act != null)) begin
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
                emit_original_fields(ch_name, ch_obj, exp_txn, act_txn, slot);
                if (slot.active_rules.size() != 0) begin
                    exp_txn = exp_txn.clone();
                    act_txn = act_txn.clone();
                    foreach (slot.active_rules[i]) begin
                        dut_output_rule rule = slot.active_rules[i];
                        if (apply_output_rule(rule, exp_txn, act_txn)) output_failed = 1;
                    end
                end
            end else emit_original_fields(ch_name,ch_obj,exp_txn,act_txn,null);
            ok = exp_txn.compare_fields(act_txn, field_cnt);
            if (output_failed) ok = 0;
            checked_fields_cnt += field_cnt;
            if (ch_obj.required_fields.num() || (!ok && !issue_seen)) begin
                if (audit_fields(ch_name, ch_obj, exp_txn, act_txn, !ok)) ok = 1'b0;
            end
            if (field_cnt == 0) begin
                emit_event("ISSUE", "SKIP", ch_name, exp_txn, act_txn);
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
            emit_event("ISSUE", slot.exp == null ? "SKIP" : "MISSING", key, slot.exp, slot.act, field_name);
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
                emit_event("ISSUE", "MISSING", ch, channels[ch].exp_q[0], null);
                first_issue("MISSING", ch, channels[ch].exp_q[0], null);
                log.error(name, $sformatf(
                    "[ch=%s] MISSING DUT outputs at end of test! %0d expected transaction(s) never arrived (first missing txn_id=%0d).",
                    ch, m_sz, channels[ch].exp_q[0].txn_id
                ));
                pass = 1'b0;
            end
            if (u_sz != 0) begin
                emit_event("ISSUE", "EXTRA", ch, null, channels[ch].act_q[0]);
                first_issue("EXTRA", ch, null, channels[ch].act_q[0]);
                log.error(name, $sformatf(
                    "[ch=%s] UNEXPECTED extra DUT outputs at end of test! %0d unexpected output(s) observed (first act_seq=%0d).",
                    ch, u_sz, channels[ch].act_q[0].txn_id
                ));
                pass = 1'b0;
            end
        end

        report_fields();
@@IF F08_SUPPORTED@@        if (f08_active) begin
            $display("[F08 CAPTURE] independently observed fields=%0d; external comparison pending",f08_observed_fields);
            return pass && f08_observed_fields!=0;
        end
@@ENDIF@@        if (match_cnt == 0 && mismatch_cnt == 0) begin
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
