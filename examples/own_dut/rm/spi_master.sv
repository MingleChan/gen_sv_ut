module svut_rm(
    input clk, rst_n,
    input start, miso,
    input [7:0] tx_data,
    input cs_n, sclk, mosi, done,
    input [7:0] rx_data
);
    integer checks=0;
    logic [7:0] sent,received;
    integer half_bit;
    bit complete;
    always @(posedge clk) begin
        if(!rst_n) begin half_bit=16;complete=0;end
        else begin
            `CHECK(cs_n,half_bit==16)
            `CHECK(done,complete)
            `CHECK(sclk,half_bit[0])
            if(complete) `CHECK(rx_data,received)
            complete=0;
            if(half_bit==16) begin
                if(start) begin half_bit=0;sent=tx_data;end
            end else begin
                `CHECK(mosi,sent[7-half_bit/2])
                if(!half_bit[0]) received[7-half_bit/2]=miso;
                half_bit++;complete=half_bit==16;
            end
        end
    end
endmodule
