`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic [1:0] waddr = 0, raddr = 0, be = 0;
    logic [15:0] wdata = 0;
    logic re = 0;
    logic [15:0] rdata;
    byte_ram dut (.*);

    logic [15:0] mirror[0:3];
    logic [15:0] held=0;
    task automatic cycle(input logic [1:0] wa, ra, lanes, input logic [15:0] d, input logic read_en);
        logic [15:0] mask;
        waddr=wa; raddr=ra; be=lanes; wdata=d; re=read_en;
        mask={{8{lanes[1]}},{8{lanes[0]}}};
        if (read_en) held=mirror[ra];
        mirror[wa]=(mirror[wa]&~mask)|(d&mask);
        step();
        `CHECK(rdata, held)
    endtask
    initial begin
        reset();
        for (int i=0; i<4; i++) cycle(i[1:0],0,3,0,0);
        for (int i=0; i<4; i++) begin
            cycle(i[1:0],i[1:0],3,16'hffff,1);
            cycle(i[1:0],i[1:0],1,0,1);
            cycle(i[1:0],i[1:0],2,0,1);
            cycle(i[1:0],~i[1:0],0,0,1);
        end
        cycle(0,0,0,0,0);
        cycle(1,1,3,16'h55aa,0); cycle(1,1,0,0,1); reset();
        `CHECK(rdata, 16'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module byte_ram_sva(
    input clk, rst_n,
    input [1:0] waddr, raddr, be,
    input [15:0] wdata,
    input re,
    input [15:0] rdata
);
    `NEXT(no_read, !re, $stable(rdata))
    `NEXT(read_after_write, re && $past(be)==3 && raddr==$past(waddr), rdata==$past(wdata,2))
    `BIN(collision, re && be==3 && waddr==raddr)
    `BIN(lo_only, be==1)
    `BIN(hi_only, be==2)
    `BIN(read_only, re && be==0)
    `BIN(write_only, !re && be==3)
endmodule
bind byte_ram byte_ram_sva monitor (.*);
`endif
