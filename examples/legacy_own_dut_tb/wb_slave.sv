`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic cyc = 0, stb = 0, we = 0;
    logic [1:0] addr = 0, sel = 0;
    logic [15:0] dat_w = 0;
    logic ack, err;
    logic [15:0] dat_r;
    wb_slave dut (.*);

    logic [15:0] mirror=0;
    task automatic access(input logic [1:0] a, mask, input logic wr, input logic [15:0] d);
        cyc=1; stb=1; addr=a; sel=mask; we=wr; dat_w=d;
        #1; `CHECK({ack,err}, 2'b00)
        step();
        `CHECK({ack,err}, a>1 ? 2'b01 : 2'b10)
        if (!wr && a<2) `CHECK(dat_r, mirror)
        if (wr && a<2)
            for (int j=0; j<16; j++)
                if (mask[j/8]) mirror[j]=a==0 ? d[j] : (mirror[j] && !d[j]);
        step();
        stb=0;
        `CHECK(dat_r, mirror)
    endtask
    initial begin
        reset();
        for (int m=0; m<4; m++) begin
            access(0,m[1:0],1,16'hffff);
            access(0,3,0,0);
            access(1,m[1:0],1,16'h55aa);
            access(2,3,1,0);
            access(3,3,0,0);
            access(0,3,1,0);
        end
        stb=1; step(); cyc=0; stb=0; step();
        `CHECK({ack,err}, 2'b00)
        access(0,3,1,16'hffff); cyc=0; reset();
        `CHECK(dat_r, 16'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module wb_slave_sva(
    input clk, rst_n,
    input cyc, stb, we,
    input [1:0] addr, sel,
    input [15:0] dat_w,
    input ack, err,
    input [15:0] dat_r
);
    `SAME(response, ack || err, cyc && stb && !(ack && err))
    `SAME(bad_address, err, addr[1])
    `NEXT(wait_slot, cyc && stb && !ack && !err, !cyc || ack || err)
    `BIN(low, ack && we && sel==1)
    `BIN(high, ack && we && sel==2)
    `BIN(w1c, ack && we && addr==1)
    `BIN(read, ack && !we)
    `BIN(unmapped, err)
    `BIN(aborted, !cyc && $past(cyc && stb && !ack && !err))
endmodule
bind wb_slave wb_slave_sva monitor (.*);
`endif
