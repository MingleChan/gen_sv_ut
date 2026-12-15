module pipe(input logic clk, rst_n, input logic [15:0] din,
            output logic [15:0] dout);
    logic [15:0] temp;
    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n) begin
            temp <= 0;
            dout <= 0;
        end else begin
            temp <= din;
            dout <= temp;
        end
endmodule
