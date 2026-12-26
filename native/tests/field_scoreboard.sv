// Standalone class test. Include the generated field_dut tb/env directory.
`include "dut_logger.sv"
`include "dut_txn.sv"
`include "dut_scb.sv"

module field_scoreboard;
    dut_logger logger;
    dut_scb scb;
    dut_txn e, a, snapshot;
    string scenario;

    task automatic submit(input string key);
        dut_scb_chan ch;
        if (!scb.channels.exists(key)) scb.channels[key] = new();
        ch = scb.channels[key];
        ch.exp_q.push_back(e);
        ch.act_q.push_back(a);
        scb.compare_channel(key, ch);
    endtask

    initial begin
        bit want_pass, pass;
        if (!$value$plusargs("CASE=%s", scenario)) $fatal(1, "Missing +CASE");
`ifdef VERILATOR
        // A two-state simulator cannot establish any X/Z verdict, even for legacy checks.
        case (scenario)
            "legacy_x", "array_x", "same_x", "same_z", "act_x", "exp_z":
                $fatal(1, "FOUR_STATE_REQUIRED %s", scenario);
            default: ;
        endcase
`endif
        logger = new();
        scb = new("scb", null, null, logger);
        e = new();
        a = new();
        e.txn_id = 17;
        a.txn_id = 999;
        a.svut_cycle = 42;
        snapshot = a.clone();
        if (snapshot.svut_cycle != 42) $fatal(1, "cycle metadata lost");
        e.result_o = 'h5a;
        a.result_o = 'h5a;
        e.check_result_o = 1;
        e.carry_o = 1;
        a.carry_o = 0;
        want_pass = 0;
        case (scenario)
            "legacy", "legacy_x": begin
                if (scenario == "legacy_x") begin
                    e.check_carry_o = 1;
                    e.carry_o = 'x;
                    a.carry_o = 'x;
                end
                want_pass = 1;
                submit("ADD");
            end
            "channel": begin
                scb.require_field("ADD", "carry_o");
                submit("XOR");
                e.check_carry_o = 1;
                a.carry_o = 1;
                submit("ADD");
                scb.require_field("ADD", "carry_o"); // idempotent
                if (scb.channels["ADD"].required_fields["carry_o"].checked_cnt != 1)
                    $fatal(1, "bad channel isolation or duplicate");
                want_pass = 1;
            end
            "invalid": begin
                scb.require_field("ADD", "data_i");
                scb.require_field("9bad", "carry_o");
                submit("ADD");
                if (logger.error_cnt != 2) $fatal(1, "bad configuration accepted");
            end
            "bypass", "bypass_conflict": begin
                if (!scb.bypass_check) $fatal(1, "Missing +BYPASS_SCB");
                if (scenario == "bypass_conflict") scb.require_field("ADD", "carry_o");
                else want_pass = 1;
                submit("ADD");
            end
            "partial": begin
                scb.require_field("ADD", "carry_o");
                e.check_carry_o = 1;
                a.carry_o = 1;
                repeat (2) begin
                    submit("ADD");
                    e = e.clone();
                    e.txn_id++;
                    a = a.clone();
                    a.svut_cycle++;
                end
                scb.channels["ADD"].exp_q.push_back(e);
                if (scb.match_cnt != 2 || scb.channels["ADD"].exp_q.size() != 1 ||
                    scb.channels["ADD"].required_fields["carry_o"].checked_cnt != 2 ||
                    scb.channels["ADD"].required_fields["carry_o"].missed_cnt != 0)
                    $fatal(1, "expected two checked pairs plus one pending obligation");
            end
            "complete", "skip": begin
                scb.require_field("ADD", "result_o");
                scb.require_field("ADD", "carry_o");
                e.data_i = 8'hff;
                a.carry_o = 1;
                want_pass = scenario == "complete";
                e.check_carry_o = want_pass;
                submit("ADD");
            end
            "mixed": begin
                scb.require_field("ADD", "carry_o");
                scb.require_field("ADD", "result_o");
                submit("ADD");
                e.check_carry_o = 1;
                a.carry_o = 1;
                repeat (9) submit("ADD");
                if (scb.match_cnt != 9 || scb.mismatch_cnt != 1 ||
                    scb.channels["ADD"].required_fields["carry_o"].missed_cnt != 1 ||
                    scb.channels["ADD"].required_fields["result_o"].checked_cnt != 10)
                    $fatal(1, "partial skip or double counting");
            end
            "zero": begin
                e.check_result_o = 0;
                submit("ADD");
            end
            "array", "array_x": begin
                scb.require_field("ADD", "lanes");
                scb.require_field("ADD", "pad");
                e.check_lanes = 1;
                e.check_pad = 1;
                e.pad = 0;
                a.pad = 0;
                foreach (e.lanes[i,j]) begin
                    e.lanes[i][j] = 0;
                    a.lanes[i][j] = 0;
                end
                want_pass = scenario == "array";
                if (!want_pass) begin
`ifndef VERILATOR
                    e.lanes[0][2] = 'z;
                    a.lanes[0][2] = 'z;
`endif
                    a.lanes[0][3] = 1;
                end
                submit("ADD");
                if (scb.checked_fields_cnt != 6 ||
                    scb.channels["ADD"].required_fields["lanes"].checked_cnt != 1 ||
                    scb.channels["ADD"].required_fields["lanes"].unknown_cnt != !want_pass ||
                    scb.channels["ADD"].required_fields["lanes"].diff_cnt != !want_pass)
                    $fatal(1, "array aggregation");
            end
            "missing", "extra", "reset": begin
                scb.require_field("ADD", "carry_o");
                if (scenario == "extra") scb.channels["ADD"].act_q.push_back(a);
                else scb.channels["ADD"].exp_q.push_back(e);
                if (scenario == "reset") begin
                    scb.on_reset();
                    e.check_carry_o = 1;
                    a.carry_o = 1;
                    submit("ADD");
                    want_pass = 1;
                end
            end
            "diff", "same_x", "same_z", "act_x", "exp_z": begin
                scb.require_field("ADD", "carry_o");
                e.check_carry_o = 1;
                if (scenario == "same_x" || scenario == "act_x") a.carry_o = 'x;
                if (scenario == "same_x") e.carry_o = 'x;
`ifndef VERILATOR
                if (scenario == "same_z" || scenario == "exp_z") e.carry_o = 'z;
                if (scenario == "same_z") a.carry_o = 'z;
`endif
                if (scenario == "diff") a.result_o = 0; // two failing fields in the first pair
                submit("ADD");
                e.txn_id = 18;
                a.svut_cycle = 45;
                a.result_o = 0;
                submit("ADD"); // a later error must not overwrite the first
                if (scb.mismatch_cnt != 2) $fatal(1, "missed mismatch");
            end
            default: $fatal(1, "unknown scenario");
        endcase
        pass = scb.check_and_report();
        if (pass != want_pass) $fatal(1, "unexpected verdict for %s", scenario);
        $display("FIELD_TEST_OK %s", scenario);
        $finish;
    end
endmodule
