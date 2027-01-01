`include "width.vh"
module apb_stream #(parameter W=`STREAM_WIDTH)(
    input clk, rst_n, psel, penable, pwrite,
    input [1:0] paddr,
    input [7:0] pwdata,
    output pready, pslverr,
    output [7:0] prdata,
    input s_valid, m_ready,
    input [W-1:0] s_data,
    output s_ready, m_valid,
    output [W-1:0] m_data
);
    // Byte offsets 0/1 hold the XOR mask and independent scratch byte.
    reg waited;
    reg [7:0] mask, scratch;
    assign pready = psel && penable && waited;
    assign pslverr = pready && paddr[1];
    assign prdata = paddr[1] ? 8'b0 : (paddr[0] ? scratch : mask);
    always @(posedge clk) begin
        if(!rst_n) begin
            waited<=0; mask<=0; scratch<=0;
        end else begin
            waited<=psel && penable && !waited;
            if(pready && pwrite && !pslverr) begin
                if(paddr[0]) scratch<=pwdata;
                else mask<=pwdata;
            end
        end
    end
    masked_stage #(.W(W)) data_path(clk,rst_n,s_valid,m_ready,s_data,{(W/8){mask}},s_ready,m_valid,m_data);
endmodule
