module svut_rm(
    input clk, rst_n,
    input push, pop,
    input [7:0] din,
    input full, empty,
    input [7:0] dout,
    input [2:0] level
);
    integer checks=0;
    logic [7:0] queue[$];
    always @(posedge clk) begin
        if(!rst_n) queue.delete();
        else begin
            `CHECK(level,3'(queue.size()))
            `CHECK(empty,queue.size()==0)
            `CHECK(full,queue.size()==4)
            if(!empty) `CHECK(dout,queue[0])
            if(pop && queue.size()>0) void'(queue.pop_front());
            if(push && queue.size()<4) queue.push_back(din);
        end
    end
endmodule
