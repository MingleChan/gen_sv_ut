// APB4 halfword CSR and an elastic 16-bit datapath. The register
// bank at offsets 0/2/4/6 contains mask, ID, IRQ clear and IRQ set.
module byte_csr(
    input clk, rst_n, psel, penable, pwrite, input [1:0] pstrb,
    input [3:0] paddr, input [15:0] pwdata,
    output pready, pslverr, irq, output reg [15:0] prdata,
    input s_valid, m_ready, input [15:0] s_data,
    output s_ready, output reg m_valid, output reg [15:0] m_data
);
    reg [15:0] mask, pending;
    reg delay;
    wire [15:0] lanes = {{8{pstrb[1]}},{8{pstrb[0]}}};
    assign pready = psel && penable && delay;
    assign pslverr = pready && paddr[3];
    assign irq = |pending;
    always @* begin
        case (paddr[2:1])
            0: prdata = mask;
            1: prdata = 16'h1d53;
            2: prdata = pending;
            default: prdata = 0;
        endcase
    end

    always @(posedge clk) begin
        if (!rst_n) begin
            mask <= 0;
            pending <= 0;
            delay <= 0;
        end else begin
            delay <= psel && penable && !delay;
            if (pready && !pslverr && pwrite) begin
                if (paddr==0) mask <= (mask & ~lanes) | (pwdata & lanes);
                if (paddr==4) pending <= pending & ~(pwdata & lanes);
                if (paddr==6) pending <= pending | (pwdata & lanes);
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
