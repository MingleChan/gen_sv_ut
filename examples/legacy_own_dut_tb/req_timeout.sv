`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic start = 0, ack = 0;
    logic req, success, timeout;
    req_timeout dut (.*);

    integer slots=0;
    logic ok, late;
    task automatic cycle(input logic issue, reply);
        start=issue; ack=reply;
        ok=slots>0 && reply;
        late=slots==1 && !reply;
        if (slots==0) slots=issue ? 4 : 0;
        else slots=reply ? 0 : slots-1;
        step();
        `CHECK({req,success,timeout}, {slots!=0,ok,late})
    endtask
    initial begin
        reset();
        cycle(0,1);
        for (int delay=0; delay<=5; delay++) begin
            cycle(1,0);
            for (int i=0; i<6; i++) cycle(i==0,i==delay);
        end
        cycle(1,0); cycle(0,1); cycle(1,0);
        repeat (4) cycle(0,0);
        cycle(1,0); cycle(0,1);
        cycle(0,0);
        cycle(1,0); reset();
        `CHECK({req,success,timeout}, 3'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module req_timeout_sva(
    input [1:0] age, state,
    input clk, rst_n,
    input start, ack,
    input req, success, timeout
);
    `SAME(exclusive, success || timeout, !(success && timeout) && !req)
    `NEXT(reply, req && ack, success && !timeout)
    `NEXT(hold, req && !ack && age!=3, req)
    `BIN(first, req && age==0 && ack)
    `BIN(deadline, req && age==3 && ack)
    `BIN(expired, timeout)
    `BIN(stray, !req && ack)
    `BIN(busy_start, start && req)
    `BIN(retry_after_timeout, timeout && start)
    `BIN(restart_after_ok, success && start)

    // Cover legal arcs explicitly, including self-loops and immediate reissue.
    localparam [1:0] IDLE=0, WAIT_ACK=1, OK=2, EXPIRED=3;
    `BIN(arc_idle_to_idle, $past(rst_n) && $past(state)==IDLE && state==IDLE)
    `BIN(arc_idle_to_wait_ack, $past(rst_n) && $past(state)==IDLE && state==WAIT_ACK)
    `BIN(arc_wait_ack_to_wait_ack, $past(rst_n) && $past(state)==WAIT_ACK && state==WAIT_ACK)
    `BIN(arc_wait_ack_to_ok, $past(rst_n) && $past(state)==WAIT_ACK && state==OK)
    `BIN(arc_wait_ack_to_expired, $past(rst_n) && $past(state)==WAIT_ACK && state==EXPIRED)
    `BIN(arc_ok_to_idle, $past(rst_n) && $past(state)==OK && state==IDLE)
    `BIN(arc_ok_to_wait_ack, $past(rst_n) && $past(state)==OK && state==WAIT_ACK)
    `BIN(arc_expired_to_idle, $past(rst_n) && $past(state)==EXPIRED && state==IDLE)
    `BIN(arc_expired_to_wait_ack, $past(rst_n) && $past(state)==EXPIRED && state==WAIT_ACK)
endmodule
bind req_timeout req_timeout_sva monitor (.*);
`endif
