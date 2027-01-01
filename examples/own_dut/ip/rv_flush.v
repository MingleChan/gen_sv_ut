module rv_flush(
    input clk, rst_n, flush,
    input s_valid, m_ready,
    input [7:0] s_data,
    output s_ready,
    output reg m_valid,
    output reg [7:0] m_data
);
    assign s_ready = !m_valid || m_ready;
    always @(posedge clk) begin
        if (!rst_n || flush) begin
            m_valid <= 0; m_data <= 0;
        end else if (s_ready) begin
            m_valid <= s_valid;
            if (s_valid) m_data <= s_data;
        end
    end
endmodule
