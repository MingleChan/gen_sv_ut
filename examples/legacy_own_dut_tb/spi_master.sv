`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic start = 0, miso = 0;
    logic [7:0] tx_data = 0;
    logic cs_n, sclk, mosi, done;
    logic [7:0] rx_data;
    spi_master dut (.*);

    task automatic exchange(input logic [7:0] outbound, inbound);
        logic [7:0] observed;
        tx_data=outbound; start=1; step(); start=0;
        for (int i=7; i>=0; i--) begin
            `CHECK({cs_n,sclk,done}, 3'b000)
            miso=inbound[i]; step();
            `CHECK({cs_n,sclk}, 2'b01)
            observed[i]=mosi;
            miso=!inbound[i]; step();
        end
        `CHECK(observed, outbound)
        `CHECK(rx_data, inbound)
        `CHECK({cs_n,sclk,done}, 3'b101)
        step();
    endtask
    initial begin
        reset();
        exchange(0,255); exchange(255,0);
        for (int i=0; i<32; i++) exchange(8'(i*17),8'(i*53+23));
        start=1; step(); start=0; step(); reset();
        `CHECK({cs_n,sclk,done}, 3'b100)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module spi_master_sva(
    input clk, rst_n,
    input start, miso,
    input [7:0] tx_data,
    input cs_n, sclk, mosi, done,
    input [7:0] rx_data
);
    `SAME(idle_low, cs_n, !sclk)
    `NEXT(sample_edge, !cs_n && !sclk, sclk && $stable(mosi))
    `NEXT(falling, sclk, !sclk)
    `BIN(tx0_rx1, !cs_n && !sclk && !mosi && miso)
    `BIN(tx1_rx0, !cs_n && !sclk && mosi && !miso)
    `BIN(byte_done, done)
    `BIN(idle, cs_n && !start)
endmodule
bind spi_master spi_master_sva monitor (.*);
`endif
