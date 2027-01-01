`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic psel = 0, penable = 0, pwrite = 0;
    logic [1:0] paddr = 0;
    logic [7:0] pwdata = 0;
    logic pready, pslverr;
    logic [7:0] prdata;
    apb_reg dut (.*);

    logic [7:0] mirror [0:1];
    task automatic transfer(input logic wr, input logic [1:0] addr, input logic [7:0] val);
        psel=1; penable=0; pwrite=wr; paddr=addr; pwdata=val;
        step();
        penable=1;
        #1; `CHECK(pready, 1'b0)
        step();
        `CHECK(pready, 1'b1)
        `CHECK(pslverr, addr>1)
        if (!wr && addr<2) `CHECK(prdata, mirror[addr[0]])
        if (wr && addr<2) mirror[addr[0]]=val;
        step();
        penable=0; psel=0;
    endtask
    initial begin
        mirror[0]=0; mirror[1]=0;
        reset();
        for (int i=0; i<4; i++) begin
            transfer(0,i[1:0],0);
            transfer(1,i[1:0],255);
            transfer(0,i[1:0],0);
        end
        transfer(1,2,0); transfer(0,0,0);
        transfer(1,0,0); transfer(1,1,0);
        transfer(0,1,0); transfer(0,0,0);
        step();
        transfer(1,0,255); reset(); mirror[0]=0;
        transfer(0,0,0); step();
        `DONE
    end
endmodule

`ifndef RM_ONLY
module apb_reg_sva(
    input clk, rst_n,
    input psel, penable, pwrite,
    input [1:0] paddr,
    input [7:0] pwdata,
    input pready, pslverr,
    input [7:0] prdata
);
    `NEXT(setup, psel && !penable, psel && penable && !pready)
    `NEXT(wait_one, psel && penable && !pready, pready && $stable({paddr,pwrite,pwdata}))
    `SAME(err_phase, pslverr, pready && penable && psel && paddr[1])
    `BIN(read_ok, pready && !pwrite && !pslverr)
    `BIN(write_ok, pready && pwrite && !pslverr)
    `BIN(read_err, pslverr && !pwrite)
    `BIN(write_err, pslverr && pwrite)
    `BIN(waited, penable && !pready)
endmodule
bind apb_reg apb_reg_sva monitor (.*);
`endif
