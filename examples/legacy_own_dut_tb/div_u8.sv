`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic start = 0;
    logic [7:0] numerator = 0, denominator = 0;
    logic busy, done, div0;
    logic [7:0] quotient, remainder;
    div_u8 dut (.*);

    task automatic divide(input logic [7:0] x, d);
        numerator=x; denominator=d; start=1;
        step(); start=0;
        if (d!=0) begin
            for (int i=0; i<8; i++) begin
                `CHECK({busy,done}, 2'b10)
                // Attempt to replace the operands while the divider is busy.
                start=(i==3);
                numerator=~x; denominator=0;
                step();
            end
            `CHECK(quotient, x/d)
            `CHECK(remainder, x%d)
        end else begin
            `CHECK(quotient, 8'hff)
            `CHECK(remainder, x)
        end
        `CHECK({busy,done,div0}, {2'b01,d==0})
    endtask
    initial begin
        reset();
        for (int d=0; d<256; d++)
            for (int n=0; n<256; n++)
                divide(n[7:0],d[7:0]);
        step(); start=1; denominator=3; step(); start=0; reset();
        `CHECK({busy,done,div0}, 3'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module div_u8_sva(
    input clk, rst_n,
    input start,
    input [7:0] numerator, denominator,
    input busy, done, div0,
    input [7:0] quotient, remainder
);
    `NEXT(launch, start && !busy && denominator!=0, busy && !done)
    `NEXT(zero_div, start && !busy && denominator==0, done && div0 && !busy)
    `SAME(complete, done, !busy)
    `BIN(busy_restart, busy && start)
    `BIN(exact, done && !div0 && remainder==0)
    `BIN(residual, done && !div0 && remainder!=0)
    `BIN(zero_q, done && !div0 && quotient==0)
    `BIN(max_q, done && !div0 && quotient==255)
    `BIN(error, div0)
endmodule
bind div_u8 div_u8_sva monitor (.*);
`endif
