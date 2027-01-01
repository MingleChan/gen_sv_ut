module serial_rx(
    input clk, rst_n,
    input bit_valid, din, abort_frame,
    output reg valid,
    output reg [7:0] data
);
    // MSB first. An abort discards the partial byte and wins over valid.
    reg [6:0] staging;
    reg [2:0] count;
    always @(posedge clk) begin
        if (!rst_n) begin
            count <= 0; data <= 0; valid <= 0; staging <= 0;
        end else begin
            valid <= 0;
            if (abort_frame) count <= 0;
            else if (bit_valid) begin
                staging <= {staging[5:0],din};
                count <= count+1'b1;
                if (count==7) begin
                    data <= {staging,din};
                    valid <= 1;
                end
            end
        end
    end
endmodule
