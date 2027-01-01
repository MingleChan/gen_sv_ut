`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic [1:0] req = 0;
    logic ready = 0;
    logic [1:0] grant;
    rr_arbiter dut (.*);

    logic [1:0] waiting=0, last=2, predicted;
    task automatic cycle(input logic [1:0] mask, input logic consume);
        req=mask; ready=consume;
        predicted = waiting!=0 ? waiting : (mask==3 ? ~last : mask);
        #1;
        `CHECK(grant, predicted)
        if (consume && predicted!=0) last=predicted;
        waiting = consume ? 0 : predicted;
        step();
    endtask
    initial begin
        reset();
        cycle(0,0); cycle(1,0); cycle(3,0); cycle(3,1);
        repeat (10) cycle(3,1);
        cycle(2,0); cycle(3,0); cycle(3,1);
        cycle(2,1); cycle(1,1); cycle(0,0);
        cycle(0,1); cycle(2,0); req=3; reset(); #1;
        `CHECK(grant, 2'b01)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module rr_arbiter_sva(
    input clk, rst_n,
    input [1:0] req,
    input ready,
    input [1:0] grant
);
    `SAME(legal, 1, $onehot0(grant) && (grant & ~req)==0)
    `NEXT(locked_win, !ready && grant!=0, $stable(grant))
    `NEXT(fair, req==3 && ready, req!=3 || grant!=$past(grant))
    `BIN(idle, req==0)
    `BIN(solo_0, req==1)
    `BIN(solo_1, req==2)
    `BIN(win_0, ready && req==3 && grant==1)
    `BIN(win_1, ready && req==3 && grant==2)
    `BIN(stall, grant!=0 && !ready)
endmodule
bind rr_arbiter rr_arbiter_sva monitor (.*);
`endif
