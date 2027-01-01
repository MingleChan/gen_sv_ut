module priority_enc(
    input [7:0] req,
    output reg valid,
    output reg [2:0] index
);
    // Highest numbered request wins.
    always @* begin
        valid = |req;
        if (!valid) index = 0;
        else begin
            if (req[7]) index = 7;
            else if (req[6]) index = 6;
            else if (req[5]) index = 5;
            else if (req[4]) index = 4;
            else if (req[3]) index = 3;
            else if (req[2]) index = 2;
            else if (req[1]) index = 1;
            else index = 0;
        end
    end
endmodule
