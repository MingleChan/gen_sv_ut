`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic flush = 0, in_valid = 0, out_ready = 0;
    logic [7:0] in_data = 0;
    logic in_ready, out_valid;
    logic [7:0] out_data;
    bypass_pipe dut (.*);

    logic [7:0] q[$];
    task automatic cycle(input logic cancel, send, accept, input logic [7:0] d);
        flush=cancel; in_valid=send; out_ready=accept; in_data=d;
        #1;
        `CHECK(in_ready, !cancel && (q.size()==0 || accept))
        if (cancel) q.delete();
        else if (send && in_ready) q.push_back(d);
        `CHECK(out_valid, q.size()!=0)
        if (out_valid) `CHECK(out_data, q[0])
        if (out_valid && accept) void'(q.pop_front());
        step();
    endtask
    initial begin
        reset();
        cycle(0,1,1,42); cycle(0,1,0,255);
        cycle(0,1,0,0); cycle(0,1,1,0); cycle(0,0,1,0);
        cycle(0,1,0,255); cycle(1,1,1,99); cycle(0,0,1,0);
        for (int i=0; i<256; i++) begin
            cycle(0,1,0,i[7:0]); cycle(0,0,0,0);
            cycle(0,0,1,0);
        end
        cycle(0,1,0,72); in_valid=0; reset(); #1;
        `CHECK(out_valid, 1'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module bypass_pipe_sva(
    input full,
    input clk, rst_n,
    input flush, in_valid, out_ready,
    input [7:0] in_data,
    input in_ready, out_valid,
    input [7:0] out_data
);
    `SAME(flush_block, flush, !in_ready && !out_valid)
    `NEXT(stable, out_valid && !out_ready, flush || (out_valid && $stable(out_data)))
    `SAME(bypass, !flush && !full && in_valid, out_valid && out_data==in_data)
    `BIN(cut_through, !full && out_valid && out_ready)
    `BIN(buffered, full && !out_ready)
    `BIN(replace, full && in_valid && in_ready)
    `BIN(discard, full && flush)
    `BIN(drain, full && !in_valid && out_ready && !flush)
endmodule
bind bypass_pipe bypass_pipe_sva monitor (.*);
`endif
