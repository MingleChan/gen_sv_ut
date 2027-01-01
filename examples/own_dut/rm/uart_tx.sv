module svut_rm(
    input clk, rst_n,
    input start, baud_tick,
    input [7:0] data,
    input tx, busy, done
);
    integer checks=0;
    logic [9:0] frame;
    integer pos;
    bit complete;
    always @(posedge clk) begin
        if(!rst_n) begin pos=10;complete=0; end
        else begin
            `CHECK(busy,pos<10)
            `CHECK(done,complete)
            `CHECK(tx,pos<10?frame[pos]:1'b1)
            complete=0;
            if(pos==10) begin
                if(start) begin pos=0; frame={1'b1,data,1'b0};end
            end else if(baud_tick) begin pos++;complete=pos==10;end
        end
    end
endmodule
