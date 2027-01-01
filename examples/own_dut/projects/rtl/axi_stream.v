`include "width.vh"
// One register bank with an independent AW/W handshake. Offsets >= 8
// are unmapped. Writes use byte strobes. Data is masked by byte zero.
module axi_stream #(parameter W=`STREAM_WIDTH)(
    input clk, rst_n, awvalid, wvalid, bready, arvalid, rready,
    input [3:0] awaddr, araddr, wstrb,
    input [31:0] wdata,
    output awready, wready, arready,
    output reg bvalid, rvalid,
    output reg [1:0] bresp, rresp,
    output reg [31:0] rdata,
    input s_valid, m_ready, input [W-1:0] s_data,
    output s_ready, m_valid, output [W-1:0] m_data
);
    reg [31:0] value, payload;
    reg [3:0] bytes_en;
    reg buffered;
    assign wready = !buffered && !bvalid;
    assign awready = buffered;
    assign arready = !rvalid;
    integer lane;
    always @(posedge clk) begin
        if(!rst_n) begin
            buffered<=0; bvalid<=0; rvalid<=0; bresp<=0; rresp<=0;
            value<=0; rdata<=0; payload<=0; bytes_en<=0;
        end else begin
            if(wvalid && wready) begin
                payload<=wdata; bytes_en<=wstrb; buffered<=1;
            end
            if(awvalid && awready) begin
                if(!awaddr[3])
                    for(lane=0;lane<4;lane=lane+1)
                        if(bytes_en[lane]) value[lane*8+:8]<=payload[lane*8+:8];
                buffered<=0; bvalid<=1;
                bresp<=awaddr[3]?2'b11:2'b00;
            end
            if(bvalid && bready) bvalid<=0;
            if(arvalid && arready) begin
                rvalid<=1; rresp<=araddr[3]?2'b11:2'b00;
                rdata<=araddr[3]?0:value;
            end
            if(rvalid && rready) rvalid<=0;
        end
    end
    masked_stage #(.W(W)) data_path(clk,rst_n,s_valid,m_ready,s_data,{(W/8){value[7:0]}},s_ready,m_valid,m_data);
endmodule
