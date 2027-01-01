// A slave that will deadlock a serialized master. Retire four IDs in reverse.
// AW must be accepted after the first W transfer, W can then be throttled.
module axi_reorder(
    input clk, rst_n,
    input [31:0] awaddr, araddr,
    input [7:0] awlen, arlen,
    input [2:0] awsize, arsize,
    input [1:0] awid, arid, awburst, arburst,
    input awvalid, arvalid, bready, rready, wvalid, wlast,
    input [31:0] wdata,
    input [3:0] wstrb,
    output awready, arready, wready, bvalid, rvalid, rlast,
    output [1:0] bid, rid, bresp, rresp,
    output [31:0] rdata
);
    reg [2:0] aw, w, b, ar, r;
    reg [7:0] beat, lengths[0:3];
    reg pause_w;
    assign awready = aw < 4 && w != 0;
    assign wready = w < 4 && !pause_w;
    assign bvalid = aw == 4 && w == 4 && b < 4;
    assign bid = 3 - b[1:0];
    assign bresp = 0;
    assign arready = ar < 4;
    assign rvalid = ar == 4 && r < 4;
    assign rid = 3 - r[1:0];
    assign rresp = 0;
    assign rdata = {22'b0, rid, beat};
    assign rlast = rvalid && beat == lengths[rid];

    always @(posedge clk) begin
        if (!rst_n) begin
            aw <= 0; w <= 0; b <= 0; ar <= 0; r <= 0; beat <= 0; pause_w <= 0;
        end else begin
            pause_w <= !pause_w;
            if (awvalid && awready) aw <= aw + 1'b1;
            if (wvalid && wready && wlast) w <= w + 1'b1;
            if (bvalid && bready) b <= b + 1'b1;
            if (arvalid && arready) begin
                ar <= ar + 1'b1;
                lengths[arid] <= arlen;
            end
            if (rvalid && rready) begin
                beat <= rlast ? 0 : beat + 1'b1;
                if (rlast) r <= r + 1'b1;
            end
        end
    end
endmodule
