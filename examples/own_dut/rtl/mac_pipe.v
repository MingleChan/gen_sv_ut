module mac_pipe(
    input clk, rst_n,
    input valid,
    input [3:0] a, b,
    input [7:0] addend,
    output reg out_valid,
    output reg [8:0] result
);
    reg [7:0] product, delayed;
    reg occupied;
    always @(posedge clk) begin
        if (!rst_n) begin
            product <= 0; delayed <= 0; occupied <= 0;
            out_valid <= 0; result <= 0;
        end else begin
            occupied <= valid;
            out_valid <= occupied;
            if (valid) begin
                product <= a * b;
                delayed <= addend;
            end
            if (occupied) result <= {1'b0,product} + {1'b0,delayed};
        end
    end
endmodule
