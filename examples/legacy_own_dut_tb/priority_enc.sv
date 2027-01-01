`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic [7:0] req = 0;
    logic valid;
    logic [2:0] index;
    priority_enc dut (.*);

    logic [2:0] chosen;
    initial begin
        req=255;
        reset();
        for (int x=0; x<256; x++) begin
            req=x[7:0]; chosen=0;
            for (int k=0; k<8; k++) if (req[k]) chosen=k[2:0];
            step();
            `CHECK(index, chosen)
            `CHECK(valid, x!=0)
        end
        req=0; step(); `CHECK(valid, 1'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module priority_enc_sva(
    input clk, rst_n,
    input [7:0] req,
    input valid,
    input [2:0] index
);
    `SAME(granted, valid, req[index])
    `SAME(highest, req[7], index==7)
    `BIN(none, !valid)
    `BIN(first, req==1)
    `BIN(all, req==255)
    `BIN(middle, index==4 && req[0])
endmodule
bind tb priority_enc_sva monitor (.*);
`endif
