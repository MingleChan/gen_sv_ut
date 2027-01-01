module wb_slave(
    input clk, rst_n,
    input cyc, stb, we,
    input [1:0] addr, sel,
    input [15:0] dat_w,
    output ack, err,
    output [15:0] dat_r
);
    // Wishbone Classic, one wait. Address 0: RW, 1: write-one-to-clear.
    reg [15:0] value;
    reg pending;
    wire active = cyc && stb;
    wire [15:0] lanes = {{8{sel[1]}},{8{sel[0]}}};
    assign ack = active && pending && !addr[1];
    assign err = active && pending && addr[1];
    assign dat_r = value;
    always @(posedge clk) begin
        if (!rst_n) begin
            value <= 0; pending <= 0;
        end else begin
            pending <= active && !pending;
            if (ack && we) begin
                if (addr[0]) value <= value & ~(dat_w & lanes);
                else value <= (value & ~lanes) | (dat_w & lanes);
            end
        end
    end
endmodule
