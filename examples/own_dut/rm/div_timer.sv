module svut_rm(
    input clk, rst_n,
    input load, enable, periodic,
    input [3:0] preset,
    input [3:0] count,
    input done
);
    integer checks=0;
    integer remaining,period_ticks,units;
    bit expired;
    always @(posedge clk) begin
        if(!rst_n) begin remaining=0;period_ticks=0;expired=0;end
        else begin
            units=(remaining+1)/2;
            `CHECK(count,units[3:0])
            `CHECK(done,expired)
            expired=0;
            if(load) begin period_ticks=2*int'(preset);remaining=period_ticks;end
            else if(enable && remaining>0) begin
                remaining--;expired=remaining==0;
                if(expired && periodic) remaining=period_ticks;
            end
        end
    end
endmodule
