    // Each accepted word creates one obligation. Backpressure can defer it.
    integer pending = 0;
    always @(posedge clk) begin
        if (!rst_n) pending <= 0;
        else case ({s_valid && s_ready, m_valid && m_ready})
            2'b10: pending <= pending + 1;
            2'b01: pending <= pending - 1;
            default: ;
        endcase
    end
