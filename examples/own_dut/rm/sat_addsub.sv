module svut_rm(
    input clk,rst_n,
    input signed [7:0] a, b,
    input sub,
    input signed [7:0] y,
    input clip
);
    integer checks=0;
    integer v;
    always @(posedge clk) if(rst_n) begin
        v=sub ? int'(a)-int'(b) : int'(a)+int'(b);
        `CHECK(clip,v < -128 || v > 127)
        if(v>127) v=127;
        if(v< -128) v=-128;
        `CHECK(y,v[7:0])
    end
endmodule
