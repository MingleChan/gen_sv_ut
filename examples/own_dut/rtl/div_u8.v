module div_u8(
    input clk, rst_n,
    input start,
    input [7:0] numerator, denominator,
    output reg busy, done, div0,
    output reg [7:0] quotient, remainder
);
    // Restoring division, 8 unsigned iterations. Zero divisor returns FF and N.
    reg [7:0] divisor;
    reg [2:0] bit_no;
    wire [8:0] trial = {remainder,quotient[7]};
    always @(posedge clk) begin
        if (!rst_n) begin
            busy <= 0; done <= 0; div0 <= 0; bit_no <= 0;
            quotient <= 0; remainder <= 0; divisor <= 0;
        end else begin
            done <= 0; div0 <= 0;
            if (busy) begin
                if (trial >= {1'b0,divisor}) begin
                    remainder <= trial[7:0] - divisor;
                    quotient <= {quotient[6:0],1'b1};
                end else begin
                    remainder <= trial[7:0];
                    quotient <= {quotient[6:0],1'b0};
                end
                bit_no <= bit_no+1'b1;
                if (bit_no==7) begin busy <= 0; done <= 1; end
            end else if (start) begin
                divisor <= denominator;
                if (denominator==0) begin
                    div0 <= 1; done <= 1; quotient <= 255; remainder <= numerator;
                end else begin
                    busy <= 1; quotient <= numerator; remainder <= 0; bit_no <= 0;
                end
            end
        end
    end
endmodule
