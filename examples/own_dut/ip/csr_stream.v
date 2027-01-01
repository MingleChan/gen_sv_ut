// APB4, byte-wide registers. 0 = mask, 1 = read-only ID,
// 2 = sticky IRQ status (write one to clear), 3 = software set.
module csr_stream(
    input clk, rst_n, psel, penable, pwrite, pstrb,
    input [2:0] paddr, input [7:0] pwdata,
    output pready, pslverr, output reg [7:0] prdata,
    output irq,
    input s_valid, m_ready, input [7:0] s_data,
    output s_ready, output reg m_valid, output reg [7:0] m_data
);
    reg [7:0] mask, pending;
    reg waited;
    assign pready = psel && penable && waited;
    assign pslverr = pready && paddr[2];
    assign irq = |pending;
    always @* begin
        case (paddr)
            0: prdata = mask;
            1: prdata = 8'hc6;
            2: prdata = pending;
            default: prdata = 0;
        endcase
    end
    always @(posedge clk) begin
        if (!rst_n) begin
            waited <= 0;
            mask <= 0;
            pending <= 0;
        end else begin
            waited <= psel && penable && !waited;
            if (pready && pwrite && pstrb) begin
                if (paddr==0) mask <= pwdata;
                if (paddr==2) pending <= pending & ~pwdata;
                if (paddr==3) pending <= pending | pwdata;
            end
        end
    end

    assign s_ready = !m_valid || m_ready;
    always @(posedge clk) begin
        if (!rst_n) begin
            m_valid <= 0;
            m_data <= 0;
        end else if (s_ready) begin
            m_valid <= s_valid;
            if (s_valid) m_data <= s_data ^ mask;
        end
    end
endmodule
