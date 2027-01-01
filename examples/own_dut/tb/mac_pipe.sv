`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic valid = 0;
    logic [3:0] a = 0, b = 0;
    logic [7:0] addend = 0;
    logic out_valid;
    logic [8:0] result;
    mac_pipe dut (.*);

    logic pending = 0;
    integer golden;
    task automatic push(input logic en, input integer x, z, c);
        valid=en; a=x[3:0]; b=z[3:0]; addend=c[7:0];
        step();
        `CHECK(out_valid, pending)
        if (pending) `CHECK(result, golden[8:0])
        pending=en;
        golden=x*z+c;
    endtask
    initial begin
        reset();
        push(1,15,15,255); push(1,0,0,0); push(0,0,0,0);
        for (int i=0; i<512; i++)
            push(i%5!=0, i%16, (i/16)%16, (i*83)%256);
        push(0,0,0,0); push(0,0,0,0);
        push(1,15,15,255); reset();
        `CHECK({out_valid,result}, 10'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module mac_pipe_sva(
    input clk, rst_n,
    input valid,
    input [3:0] a, b,
    input [7:0] addend,
    input out_valid,
    input [8:0] result
);
    `NEXT(accept, valid, ##1 out_valid)
    `NEXT(bubble, !valid, ##1 !out_valid)
    `BIN(back_to_back, out_valid && valid)
    `BIN(carry, out_valid && result[8])
    `BIN(zero, out_valid && result==0)
    `BIN(drain, out_valid && !valid)
endmodule
bind mac_pipe mac_pipe_sva monitor (.*);
`endif
