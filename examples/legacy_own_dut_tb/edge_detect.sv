`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic pin = 0;
    logic rise, fall;
    logic sampled;
    edge_detect dut (.*);

    logic [2:0] history_bits=0;
    initial begin
        reset();
        for (int i=0; i<256; i++) begin
            pin=^(i[7:0]);
            history_bits={history_bits[1:0],pin};
            step();
            `CHECK(sampled, history_bits[1])
            `CHECK(rise, history_bits[2:1]==2'b01)
            `CHECK(fall, history_bits[2:1]==2'b10)
        end
        pin=1; repeat(5) step(); `CHECK({rise,fall}, 2'b00)
        reset();
        `CHECK({rise,fall,sampled}, 3'b000)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module edge_detect_sva(
    input clk, rst_n,
    input pin,
    input rise, fall,
    input sampled
);
    `SAME(never_both, 1, !(rise && fall))
    `NEXT(rise_pulse, rise, !rise)
    `NEXT(fall_pulse, fall, !fall)
    `BIN(rising, rise)
    `BIN(falling, fall)
    `BIN(high_steady, sampled && !rise)
    `BIN(narrow, fall && $past(rise))
endmodule
bind edge_detect edge_detect_sva monitor (.*);
`endif
