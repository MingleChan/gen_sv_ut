// A 64-byte AXI-Lite window. AW may only complete after independent W.
module lite_bank(
    input S_AXI_ACLK, S_AXI_ARESETN,
    input [5:0] S_AXI_AWADDR, S_AXI_ARADDR,
    input [2:0] S_AXI_AWPROT, S_AXI_ARPROT,
    input [31:0] S_AXI_WDATA,
    input [3:0] S_AXI_WSTRB,
    input S_AXI_AWVALID, S_AXI_WVALID, S_AXI_ARVALID, S_AXI_BREADY, S_AXI_RREADY,
    output S_AXI_AWREADY, S_AXI_WREADY, S_AXI_ARREADY,
    output reg S_AXI_BVALID, S_AXI_RVALID,
    output [1:0] S_AXI_BRESP, S_AXI_RRESP,
    output reg [31:0] S_AXI_RDATA
);
    reg [31:0] mem[0:15], payload;
    reg [3:0] enabled;
    reg have_w;
    assign S_AXI_WREADY = !have_w && !S_AXI_BVALID;
    assign S_AXI_AWREADY = have_w;
    assign S_AXI_ARREADY = !S_AXI_RVALID;
    assign S_AXI_BRESP = 0;
    assign S_AXI_RRESP = 0;
    integer lane;
    always @(posedge S_AXI_ACLK) begin
        if (!S_AXI_ARESETN) begin
            have_w <= 0;
            S_AXI_BVALID <= 0; S_AXI_RVALID <= 0;
            for (lane=0;lane<16;lane=lane+1) mem[lane] <= 0;
        end else begin
            if (S_AXI_WREADY && S_AXI_WVALID) begin
                have_w <= 1; payload <= S_AXI_WDATA; enabled <= S_AXI_WSTRB;
            end
            if (S_AXI_AWREADY && S_AXI_AWVALID) begin
                for (lane=0;lane<4;lane=lane+1)
                    if (enabled[lane])
                        mem[S_AXI_AWADDR[5:2]][8*lane+:8] <= payload[8*lane+:8];
                have_w <= 0; S_AXI_BVALID <= 1;
            end
            if (S_AXI_BVALID && S_AXI_BREADY) S_AXI_BVALID <= 0;
            if (S_AXI_ARREADY && S_AXI_ARVALID) begin
                S_AXI_RVALID <= 1;
                S_AXI_RDATA <= mem[S_AXI_ARADDR[5:2]];
            end
            if (S_AXI_RVALID && S_AXI_RREADY) S_AXI_RVALID <= 0;
        end
    end
endmodule
