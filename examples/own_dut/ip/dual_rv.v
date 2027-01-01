module dual_rv(
    input clk, rst_n,
    input s_valid, m_ready,
    input [7:0] s_data,
    output s_ready,
    output reg m_valid,
    output reg [7:0] m_data,
    input s_valid_b, m_ready_b,
    input [7:0] s_data_b,
    output s_ready_b,
    output reg m_valid_b,
    output reg [7:0] m_data_b
);
    assign s_ready = !m_valid || m_ready;
    always @(posedge clk) begin
        if (!rst_n) begin
            m_valid <= 0; m_data <= 0;
        end else if (s_ready) begin
            m_valid <= s_valid;
            if (s_valid) m_data <= s_data;
        end
    end

    assign s_ready_b = !m_valid_b || m_ready_b;
    always @(posedge clk) begin
        if (!rst_n) begin
            m_valid_b <= 0; m_data_b <= 0;
        end else if (s_ready_b) begin
            m_valid_b <= s_valid_b;
            if (s_valid_b) m_data_b <= s_data_b;
        end
    end
endmodule
