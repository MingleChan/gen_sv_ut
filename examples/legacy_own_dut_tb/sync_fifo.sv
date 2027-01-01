`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic push = 0, pop = 0;
    logic [7:0] din = 0;
    logic full, empty;
    logic [7:0] dout;
    logic [2:0] level;
    sync_fifo dut (.*);

    logic [7:0] q[$];
    task automatic cycle(input logic p, g, input logic [7:0] data);
        push=p; pop=g; din=data;
        #1;
        `CHECK(level, 3'(q.size()))
        `CHECK(empty, q.size()==0)
        `CHECK(full, q.size()==4)
        if (q.size()>0) `CHECK(dout, q[0])
        if (g && q.size()>0) void'(q.pop_front());
        if (p && q.size()<4) q.push_back(data);
        step();
    endtask
    initial begin
        reset();
        cycle(0,1,0); cycle(1,1,255);
        for (int i=0; i<6; i++) cycle(1,0,8'(i*37));
        for (int i=0; i<40; i++) cycle(1,1,(i%8<4) ? 8'hff : 8'h00);
        repeat (6) cycle(0,1,0);
        cycle(0,0,0);
        `CHECK(q.size(), 0)
        cycle(1,0,123); reset();
        `CHECK({empty,full,level}, 5'b10000)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module sync_fifo_sva(
    input [1:0] wr,
    input clk, rst_n,
    input push, pop,
    input [7:0] din,
    input full, empty,
    input [7:0] dout,
    input [2:0] level
);
    `SAME(bounds, 1, level<=4 && !(empty && full))
    `NEXT(full_hold, full && push && !pop, full && $stable(dout))
    `NEXT(empty_hold, empty && !push && pop, empty)
    `BIN(empty_read, empty && pop && !push)
    `BIN(full_write, full && push && !pop)
    `BIN(replace_full, full && push && pop)
    `BIN(dual_empty, empty && push && pop)
    `BIN(wrap, wr==3 && push && !full)
endmodule
bind sync_fifo sync_fifo_sva monitor (.*);
`endif
