`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic bit_valid = 0, din = 0, abort_frame = 0;
    logic valid;
    logic [7:0] data;
    serial_rx dut (.*);

    integer pos=7;
    logic [7:0] assembling, complete=0;
    logic fire;
    task automatic send(input logic en, bit_in, cancel);
        bit_valid=en; din=bit_in; abort_frame=cancel;
        fire=0;
        if (cancel) pos=7;
        else if (en) begin
            assembling[pos]=bit_in;
            pos--;
            if (pos<0) begin
                complete=assembling; fire=1; pos=7;
            end
        end
        step();
        `CHECK(valid, fire)
        `CHECK(data, complete)
    endtask
    initial begin
        reset();
        repeat (7) send(1,1,0);
        send(1,0,1);
        for (int i=0; i<256; i++)
            for (int k=7; k>=0; k--) begin
                if (k==3 && i%2==0) send(0,1,0);
                send(1,i[k],0);
            end
        send(0,0,0); send(1,0,0); reset();
        `CHECK({valid,data}, 9'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module serial_rx_sva(
    input clk, rst_n,
    input bit_valid, din, abort_frame,
    input valid,
    input [7:0] data
);
    `NEXT(abort_priority, abort_frame, !valid)
    `NEXT(gap, !bit_valid, !valid)
    `NEXT(short_strobe, valid, !valid)
    `BIN(cancel, abort_frame && bit_valid)
    `BIN(pause, !bit_valid && !valid)
    `BIN(zero, valid && data==0)
    `BIN(ones, valid && data==255)
endmodule
bind serial_rx serial_rx_sva monitor (.*);
`endif
