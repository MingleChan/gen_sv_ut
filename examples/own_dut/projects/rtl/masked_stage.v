module masked_stage #(parameter W=8)(
    input clk, rst_n, s_valid, m_ready,
    input [W-1:0] s_data, mask,
    output s_ready, output reg m_valid,
    output reg [W-1:0] m_data
);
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
