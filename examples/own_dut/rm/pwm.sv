module svut_rm(
    input clk, rst_n,
    input [3:0] duty,
    input invert,
    input [2:0] phase,
    input wave
);
    integer checks=0;
    logic [7:0] pattern;
    integer pos;
    always @(posedge clk) begin
        if(!rst_n) begin pos=0;pattern=0;end
        else begin
            `CHECK(phase,pos[2:0])
            `CHECK(wave,pattern[pos])
            pos=(pos+1)%8;
            if(pos==0) begin
                pattern=~(8'hff << duty);
                if(invert) pattern=~pattern;
            end
        end
    end
endmodule
