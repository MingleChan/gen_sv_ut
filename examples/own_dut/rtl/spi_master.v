module spi_master(
    input clk, rst_n,
    input start, miso,
    input [7:0] tx_data,
    output reg cs_n, sclk, mosi, done,
    output reg [7:0] rx_data
);
    // SPI mode 0, full duplex, MSB first. One system clock per half-bit.
    reg [7:0] sr;
    reg [2:0] samples;
    always @(posedge clk) begin
        if (!rst_n) begin
            cs_n <= 1; sclk <= 0; done <= 0; mosi <= 0;
            samples <= 0; sr <= 0; rx_data <= 0;
        end else begin
            done <= 0;
            if (cs_n) begin
                if (start) begin
                    cs_n <= 0; sr <= tx_data; mosi <= tx_data[7]; samples <= 0;
                end
            end else begin
                sclk <= !sclk;
                if (!sclk) begin
                    sr <= {sr[6:0],miso};
                    samples <= samples+1'b1;
                end else if (samples==0) begin
                    rx_data <= sr; cs_n <= 1; done <= 1;
                end else mosi <= sr[7];
            end
        end
    end
endmodule
