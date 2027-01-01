`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic load = 0, enable = 0, periodic = 0;
    logic [3:0] preset = 0;
    logic [3:0] count;
    logic done;
    div_timer dut (.*);

    integer remaining=0, period_ticks=0;
    logic expired;
    task automatic cycle(input logic ld, en, wrap, input logic [3:0] value);
        load=ld; enable=en; periodic=wrap; preset=value;
        expired=0;
        if (ld) begin
            period_ticks=2*value; remaining=period_ticks;
        end else if (en && remaining>0) begin
            remaining--;
            expired=(remaining==0);
            if (expired && wrap) remaining=period_ticks;
        end
        step();
        `CHECK(count, 4'((remaining+1)/2))
        `CHECK(done, expired)
    endtask
    initial begin
        reset();
        for (int i=0; i<16; i++) begin
            cycle(1,1,0,i[3:0]);
            for (int j=0; j<40; j++) cycle(0,j%7!=2,i[0],0);
        end
        cycle(1,1,0,0); cycle(0,1,0,0);
        cycle(1,1,1,15); reset();
        `CHECK({done,count}, 5'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module div_timer_sva(
    input clk, rst_n,
    input load, enable, periodic,
    input [3:0] preset,
    input [3:0] count,
    input done
);
    `NEXT(freeze, !enable && !load, $stable(count))
    `NEXT(load_first, load, count==$past(preset))
    `BIN(disabled, !enable && count!=0)
    `BIN(reloaded, done && count!=0)
    `BIN(stopped, done && count==0)
    `BIN(load_zero, load && preset==0)
endmodule
bind div_timer div_timer_sva monitor (.*);
`endif
