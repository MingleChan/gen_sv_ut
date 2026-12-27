// Generated clocking blocks, monitor, RM, mailboxes and scoreboard.
// The single interface's event is moved to compilation-unit scope in the test copy.
event mon_step_ev;
`include "dut_if.sv"
typedef virtual dut_if dut_vif_t;
`include "dut_logger.sv"
`include "dut_txn.sv"
`include "dut_protocol.sv"
`include "dut_scb.sv"
`include "dut_monitor.sv"
`include "dut_rm.sv"

module obligation_bench;
    bit clk;
    dut_if pins(clk);
    dut_monitor mon;
    dut_scb scb;
    dut_rm_multicycle #(1) rm;
    dut_logger logger;
    mailbox #(dut_txn) in_box, exp_box, act_box;
    string scenario;

    always #5 clk = ~clk;

    // Drive at the opposite edge from the generated #1step sample.
    task automatic step(input logic [7:0] data, result, input bit fire = 0);
        pins.ut_valid_slot = fire;
        pins.ut_drv_data_i = data;
        pins.result_o = result;
        @(negedge clk);
    endtask

    initial begin
        bit pass;
        if (!$value$plusargs("CASE=%s", scenario)) $fatal(1, "Missing CASE");
        in_box = new();
        exp_box = new();
        act_box = new();
        logger = new();
        mon = new("mon", pins, act_box, null, null, logger);
        scb = new("scb", exp_box, act_box, logger);
        case (scenario)
            "bad_port": scb.require_output("ADD", 0, "data_i");
            "bad_index": scb.require_output("ADD", 3, "carry_o");
            "bad_kind": scb.require_output("MUL", 0, "result_o");
            "blank": scb.require_output("ADD", 0, "carry_o", '1, "", "   ");
            "bad_mask": scb.require_output("ADD", 0, "carry_o", 0);
            "overflow": scb.require_output("ADD", 0, "carry_o", 2);
            "conflict": scb.require_output("ADD", 0, "result_o", 3);
            "overlap": scb.require_field("ADD", "result_o");
            "bad_cond": scb.require_output("ADD", 0, "carry_o", '1, "unknown_predicate");
            default: ;
        endcase
        mon.connect_obligations(scb);
        mon.add_rm_in_mbx(in_box);
        rm = new("rm", 1);
        rm.bind_channels(pins, in_box, exp_box, logger);
        fork
            mon.monitor_main_loop();
            scb.collect_exp_loop();
            scb.collect_act_loop();
            rm.run();
        join_none
        @(negedge clk);
        pins.rst_n = 1;
        pins.ut_drive_epoch = pins.ut_epoch;
        pins.carry_o = 0;
        // ADD positions 0,1,2 have delays 2,0,2. Independent XOR at C4.
        step('h15, 'h52, scenario != "no_fire");
        if (scenario == "reset") begin
            pins.rst_n = 0;
            mon.on_reset();
            rm.on_reset();
            scb.on_reset();
            @(negedge clk);
            pins.rst_n = 1;
            pins.ut_drive_epoch = pins.ut_epoch;
        end
        step('h16, 'h62, scenario != "no_fire");
        step(0, scenario == "diff" ? 'ha4 : 'ha5);
        step(0, 'ha6);
        if (scenario != "silent_all") step('h85, 'h85, 1);
        repeat (3) step(0, 0);
        if (scenario == "no_fire" && mon.in_pkt_cnt != 1) $fatal(1, "unexpected valid inputs");
        if (scenario == "silent_all" && rm.produced_cnt != 0) $fatal(1, "RM was not silent");
        $display("TRAFFIC IN=%0d ACT=%0d EXP=%0d IDLE=%0d", mon.in_pkt_cnt, mon.out_pkt_cnt,
                 rm.produced_cnt, scb.is_idle());
        pass = scb.check_and_report();
        $display("[TB_TOP] SIMULATION %s", pass ? "PASS" : "FAIL");
        $finish;
    end
endmodule
