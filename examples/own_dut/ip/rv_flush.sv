module svut_rm(
    input clk, rst_n, flush,
    input s_valid, m_ready,
    input [7:0] s_data,
    input s_ready,
    input m_valid,
    input [7:0] m_data
);
    integer checks=0;
    logic [7:0] pending[$];
    always @(posedge clk) begin
        if(!rst_n) pending.delete();
        else begin
            `CHECK(s_ready,pending.size()==0 || m_ready)
            `CHECK(m_valid,pending.size()!=0)
            if(m_valid) `CHECK(m_data,pending[0])
            if(m_valid && m_ready) void'(pending.pop_front());
            if(s_valid && s_ready) pending.push_back(s_data);
            if(flush) pending.delete();
        end
    end
endmodule
