module sat_addsub(
    input signed [7:0] a, b,
    input sub,
    output signed [7:0] y,
    output clip
);
    reg signed [8:0] wide;
    always @* begin
        if (sub) wide = a - b;
        else wide = a + b;
    end
    assign clip = wide[8] ^ wide[7];
    assign y = clip ? (wide[8] ? -8'sd128 : 8'sd127) : wide[7:0];
endmodule
