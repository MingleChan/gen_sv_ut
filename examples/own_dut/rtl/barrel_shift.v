module barrel_shift(
    input [7:0] data,
    input [2:0] amount,
    input [1:0] mode,
    output reg [7:0] y
);
    always @* begin
        if (amount==0) y = data;
        else begin
            case (mode)
                2'd0: y = data << amount;
                2'd1: y = data >> amount;
                2'd2: y = $signed(data) >>> amount;
                default: y = (data >> amount) | (data << (8-amount));
            endcase
        end
    end
endmodule
