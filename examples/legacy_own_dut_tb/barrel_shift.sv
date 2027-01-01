`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic [7:0] data = 0;
    logic [2:0] amount = 0;
    logic [1:0] mode = 0;
    logic [7:0] y;
    barrel_shift dut (.*);

    // Reference moves one bit per iteration, independent of barrel logic.
    logic [7:0] ref_y;
    initial begin
        data=255;
        reset();
        for (int i=0; i<8192; i++) begin
            {mode,amount,data}=i[12:0];
            ref_y=data;
            repeat (int'(amount)) begin
                case (mode)
                    0: ref_y={ref_y[6:0],1'b0};
                    1: ref_y={1'b0,ref_y[7:1]};
                    2: ref_y={ref_y[7],ref_y[7:1]};
                    3: ref_y={ref_y[0],ref_y[7:1]};
                endcase
            end
            step(); `CHECK(y, ref_y)
        end
        mode=0; amount=0; data=0; step(); `CHECK(y, 8'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module barrel_shift_sva(
    input clk, rst_n,
    input [7:0] data,
    input [2:0] amount,
    input [1:0] mode,
    input [7:0] y
);
    `SAME(identity, amount==0, y==data)
    `SAME(rotate, mode==3, $countones(y)==$countones(data))
    `SAME(sign_bit, mode==2, y[7]==data[7])
    `BIN(left, mode==0 && amount==7)
    `BIN(right, mode==1 && amount==7)
    `BIN(negative, mode==2 && data[7])
    `BIN(wrap, mode==3 && amount==1 && data[0])
endmodule
bind tb barrel_shift_sva monitor (.*);
`endif
