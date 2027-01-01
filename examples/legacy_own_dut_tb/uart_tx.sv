`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic start = 0, baud_tick = 0;
    logic [7:0] data = 0;
    logic tx, busy, done;
    uart_tx dut (.*);

    task automatic transmit(input logic [7:0] payload);
        logic [9:0] frame;
        frame={1'b1,payload,1'b0};
        data=payload; start=1; baud_tick=0; step();
        data=~payload; start=0;
        for (int i=0; i<10; i++) begin
            `CHECK({busy,tx,done}, {1'b1,frame[i],1'b0})
            // A spurious request while busy must not corrupt the frame.
            baud_tick=0; start=i==4; step();
            `CHECK(tx, frame[i])
            start=0; baud_tick=1; step();
        end
        `CHECK({busy,tx,done}, 3'b011)
        baud_tick=0; step();
    endtask
    initial begin
        reset();
        transmit(0); transmit(255); transmit(8'ha5); transmit(8'h5a);
        for (int i=0; i<16; i++) transmit(8'(i*37));
        start=1; step(); start=0; reset();
        `CHECK({busy,tx,done}, 3'b010)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module uart_tx_sva(
    input clk, rst_n,
    input start, baud_tick,
    input [7:0] data,
    input tx, busy, done
);
    `NEXT(start_bit, start && !busy, busy && !tx)
    `NEXT(baud_hold, busy && !baud_tick, $stable(tx))
    `SAME(stop_bit, done, tx && !busy)
    `BIN(busy_request, busy && start)
    `BIN(bit_zero, baud_tick && !tx)
    `BIN(bit_one, baud_tick && tx)
    `BIN(frame_end, done)
endmodule
bind uart_tx uart_tx_sva monitor (.*);
`endif
