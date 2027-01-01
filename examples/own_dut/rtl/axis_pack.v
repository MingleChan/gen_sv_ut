module axis_pack(
    input clk, rst_n,
    input s_valid, s_last, m_ready,
    input [7:0] s_data,
    output s_ready,
    output reg m_valid, m_last,
    output reg [1:0] m_keep,
    output reg [15:0] m_data
);
    // Little-endian AXI4-Stream subset. Odd length packets end with keep=01.
    reg half;
    reg [7:0] lo;
    assign s_ready = !m_valid || m_ready;
    always @(posedge clk) begin
        if (!rst_n) begin
            m_valid <= 0; m_last <= 0; m_keep <= 0; m_data <= 0;
            half <= 0; lo <= 0;
        end else if (s_ready) begin
            m_valid <= 0;
            if (s_valid) begin
                if (half || s_last) begin
                    half <= 0;
                    m_valid <= 1;
                    m_last <= s_last;
                    m_data <= half ? {s_data,lo} : {8'b0,s_data};
                    m_keep <= half ? 2'b11 : 2'b01;
                end else begin
                    half <= 1; lo <= s_data;
                end
            end
        end
    end
endmodule
