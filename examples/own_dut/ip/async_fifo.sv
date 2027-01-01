module svut_rm(
    input clk, rclk, rst_n, push, pop, full, empty,
    input [7:0] din, dout
);
    integer checks=0;
    integer writes, reads, sampled_reads, visible_reads, sampled_writes, visible_writes;
    logic [7:0] queue[$];

    always @(posedge clk) begin
        if (!rst_n) begin
            writes=0;
            sampled_reads=0;
            visible_reads=0;
            queue.delete();
        end else begin
            `CHECK(full, writes-visible_reads==4)
            if (push && !full) begin
                queue.push_back(din);
                writes++;
            end
            visible_reads=sampled_reads;
            sampled_reads=reads;
        end
    end

    always @(posedge rclk) begin
        if (!rst_n) begin
            reads=0;
            sampled_writes=0;
            visible_writes=0;
        end else begin
            `CHECK(empty, reads==visible_writes)
            if (!empty) begin
                `CHECK(dout,queue[0])
                if (pop) begin
                    void'(queue.pop_front());
                    reads++;
                end
            end
            visible_writes=sampled_writes;
            sampled_writes=writes;
        end
    end
endmodule
