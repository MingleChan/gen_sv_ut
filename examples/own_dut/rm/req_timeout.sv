module svut_rm(
    input clk, rst_n,
    input start, ack,
    input req, success, timeout
);
    integer checks=0;
    integer slots;
    bit ok,late;
    always @(posedge clk) begin
        if(!rst_n) begin slots=0;ok=0;late=0; end
        else begin
            `CHECK({req,success,timeout},{slots!=0,ok,late})
            ok=slots>0 && ack;late=slots==1 && !ack;
            if(slots==0) slots=start?4:0;
            else slots=ack?0:slots-1;
        end
    end
endmodule
