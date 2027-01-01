`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic [3:0] duty = 0;
    logic invert = 0;
    logic [2:0] phase;
    logic wave;
    pwm dut (.*);

    integer high_cycles;
    logic [7:0] pattern;
    initial begin
        reset();
        repeat (7) step();
        for (int k=0; k<32; k++) begin
            duty=k[3:0]; invert=k[4];
            high_cycles=0;
            pattern=8'((1 << duty)-1);
            if (invert) pattern=~pattern;
            for (int j=0; j<8; j++) begin
                step();
                `CHECK(phase, j[2:0])
                `CHECK(wave, pattern[j])
                if (wave) high_cycles++;
                // Deliberately alter the command inside the current frame.
                duty=~duty; invert=~invert;
            end
            `CHECK(high_cycles, $countones(pattern))
        end
        reset();
        `CHECK({phase,wave}, 4'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module pwm_sva(
    input clk, rst_n,
    input [3:0] duty,
    input invert,
    input [2:0] phase,
    input wave
);
    `NEXT(wrap, phase==7, phase==0)
    `NEXT(advance, phase!=7, phase==$past(phase)+3'd1)
    `BIN(zero, phase==7 && duty==0)
    `BIN(full, phase==7 && duty==8)
    `BIN(clamped, phase==7 && duty>8)
    `BIN(inverted, phase==7 && invert)
    `BIN(mid_update, phase==3 && $changed(duty))
endmodule
bind pwm pwm_sva monitor (.*);
`endif
