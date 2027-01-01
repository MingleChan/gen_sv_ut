module byte_ram(
    input clk, rst_n,
    input [1:0] waddr, raddr, be,
    input [15:0] wdata,
    input re,
    output reg [15:0] rdata
);
    // Simple dual-port RAM. Same-address reads return the old word.
    reg [15:0] mem [0:3];
    always @(posedge clk) begin
        if (!rst_n) rdata <= 0;
        else begin
            if (be[0]) mem[waddr][7:0] <= wdata[7:0];
            if (be[1]) mem[waddr][15:8] <= wdata[15:8];
            if (re) rdata <= mem[raddr];
        end
    end
endmodule
