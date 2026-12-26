`timescale 1ns/1ps
// Port-level RTL with a controllable fault on the observed wire only.
// observer_extract.svh is built from generated SV in a private temp directory.
module observer_tb;
    logic clk = 0, rst_n = 1, valid_i = 0;
    wire rtl_valid;
    demo_alu dut(.clk, .rst_n, .valid_i, .opcode_i(1'b0),
                 .data_a_i(16'hffff), .data_b_i(16'h0001),
                 .valid_o(rtl_valid), .result_o(), .carry_o());
    logic [1:0] injection;
    wire valid_o = injection[1] ? injection[0] : rtl_valid;
    wire done_o = valid_o;
    wire [15:0] result_o = '0; // invalid multi-bit binding test
    bit vif, enabled = 1, filter_ok = 1, bypass_check, scb_result = 1;
    int unsigned g_sva_err_cnt, sva_err_base, error_cnt, drain_cycles = 1024;
    longint unsigned tick, sample_tick, last_cycle = '1;
    bit [127:0] due;
    int unsigned latency = 2, nclaims, delivered, samples;
    bit has_due, shared;
    string due_channel, channel = "ADD";
    int inject_at = -1;
    reg [255:0] scenario;

    `include "observer_extract.svh"

    // Sample at the end of the low phase, before the next RTL update.
    task automatic beat(input bit issue = 0, input logic [1:0] fault = 0);
        valid_i = issue;
        injection = (tick == inject_at) ? 2'b11 : fault;
        #4;
        sample_pins();
        #1 clk = 1;
        #5 clk = 0;
    endtask

    task automatic reset_monitor;
        rst_n = 0;
        reset_state();
        beat(0, 2'b1x);
        beat(0, 2'b11);
        if (tick !== 0 || has_pending_out_windows()) $fatal(1, "reset did not cancel deadlines");
        rst_n = 1;
    endtask

    task automatic send_at_40;
        repeat (40) beat();
        beat(1);
        if (tick != 41 || !has_pending_out_windows()) $fatal(1, "missing C40 deadline");
    endtask

    task automatic through_42(input logic [1:0] fault = 0);
        send_at_40();
        beat();
        beat(0, fault);
    endtask

    initial begin
        bit verdict;
        if (!$value$plusargs("CASE=%s", scenario)) $fatal(1);
        valid_field = physical_valid_field();
        reset_monitor();
        case (scenario)
            "normal": begin through_42(); beat(); end
            "legacy": begin through_42(2'b1x); beat(0, 2'b11); end
            "filtered": begin filter_ok = 0; through_42(); beat(); end
            "filtered_missing": begin filter_ok = 0; through_42(2'b10); beat(); end
            "extra": begin through_42(); beat(0, 2'b11); end
            "missing": begin through_42(2'b10); beat(); end
            "late": begin through_42(2'b10); beat(0, 2'b11); end
            "burst": begin send_at_40(); beat(1); beat(); beat(); beat(); end
            "shared": begin shared = 1; through_42(2'b10); beat(); end
            "unsafe": begin channel = "bad name"; through_42(2'b10); beat(); end
            "comb": begin latency = 0; beat(1, 2'b11); beat(); end
            "x_due": begin through_42(2'b1x); beat(); end
            "z_due": begin through_42(2'b1z); beat(); end
            "x_idle": beat(0, 2'b1x);
            "z_idle": beat(0, 2'b1z);
            "disabled": begin enabled = 0; beat(0, 2'b11); enabled = 1; beat(); end
            "cancel": begin send_at_40(); reset_monitor(); repeat (44) beat(); end
            "after_reset": begin send_at_40(); reset_monitor(); beat(0, 2'b11); end
            "reset_tail": begin through_42(); reset_monitor(); beat(); end
            "sticky": begin beat(0, 2'b11); reset_monitor(); beat(0, 2'b1z); end
            "stop_early": begin bypass_check = 1; through_42(); end
            "drain": begin send_at_40(); wait_drain(); end
            "drain_extra": begin inject_at = 43; send_at_40(); wait_drain(); end
            "drain_last": begin inject_at = 54; send_at_40(); wait_drain(); end
            "bypass": begin bypass_check = 1; inject_at = 43; send_at_40(); wait_drain(); end
            "timeout": begin drain_cycles = 1; send_at_40(); wait_drain(); end
            "scb_fail": begin scb_result = 0; through_42(); beat(); end
            default: $fatal(1, "bad scenario");
        endcase
        verdict = check_and_report();
        $display("RESULT ok=%0b ticks=%0d samples=%0d errors=%0d delivered=%0d last=%0d pending=%0b",
                 verdict, tick, samples, valid_errors, delivered, delivered ? last_cycle : 0,
                 has_pending_out_windows());
        if (!verdict) $fatal(1, "OBSERVER_REJECT");
    end
endmodule
