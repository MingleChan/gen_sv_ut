    // A complete transfer ends with SDA rising while SCL remains high.
    logic prev_scl, prev_sda;
    always @(posedge clk) begin
        prev_scl <= rst_n && scl;
        prev_sda <= !rst_n || sda_i;
    end
