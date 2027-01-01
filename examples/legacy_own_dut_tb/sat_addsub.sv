`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic signed [7:0] a = 0, b = 0;
    logic sub = 0;
    logic signed [7:0] y;
    logic clip;
    sat_addsub dut (.*);

    // Exhaust the signed input space using mathematical bounds.
    integer ref_y;
    initial begin
        reset();
        for (int op=0; op<2; op++)
            for (int x=-128; x<=127; x++)
                for (int z=-128; z<=127; z++) begin
                    sub = op[0]; a = x[7:0]; b = z[7:0];
                    ref_y = sub ? x-z : x+z;
                    step();
                    `CHECK(clip, ref_y > 127 || ref_y < -128)
                    if (ref_y > 127) ref_y = 127;
                    if (ref_y < -128) ref_y = -128;
                    `CHECK(y, ref_y[7:0])
                end
        sub=0; a=0; b=0; step();
        `CHECK(y, 8'h00)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module sat_addsub_sva(
    input clk, rst_n,
    input signed [7:0] a, b,
    input sub,
    input signed [7:0] y,
    input clip
);
    `SAME(limit, clip, y == 8'sd127 || y == -8'sd128)
    `SAME(cancel, sub && a==b, y == 0 && !clip)
    `BIN(add_high, !sub && clip && y>0)
    `BIN(add_low, !sub && clip && y<0)
    `BIN(sub_high, sub && clip && y>0)
    `BIN(sub_low, sub && clip && y<0)
    `BIN(exact_max, !clip && y==127)
    `BIN(exact_min, !clip && y==-128)
endmodule
bind tb sat_addsub_sva monitor (.*);
`endif
