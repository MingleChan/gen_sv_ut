module svut_rm(
    input clk, rst_n,
    input flush, in_valid, out_ready,
    input [7:0] in_data,
    input in_ready, out_valid,
    input [7:0] out_data
);
    integer checks=0;
    logic [7:0] q[$];
    always @(posedge clk) begin
        if(!rst_n) q.delete();
        else begin
            `CHECK(in_ready,!flush && (q.size()==0 || out_ready))
            if(flush) q.delete();
            else if(in_valid && in_ready) q.push_back(in_data);
            `CHECK(out_valid,q.size()!=0)
            if(out_valid) `CHECK(out_data,q[0])
            if(out_valid && out_ready) void'(q.pop_front());
        end
    end
endmodule
