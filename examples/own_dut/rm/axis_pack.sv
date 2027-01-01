module svut_rm(
    input clk, rst_n,
    input s_valid, s_last, m_ready,
    input [7:0] s_data,
    input s_ready,
    input m_valid, m_last,
    input [1:0] m_keep,
    input [15:0] m_data
);
    integer checks=0;
    logic [7:0] bytes_q[$];
    logic [18:0] words[$];
    always @(posedge clk) begin
        if(!rst_n) begin words.delete();bytes_q.delete();end
        else begin
            `CHECK(m_valid,words.size()!=0)
            `CHECK(s_ready,words.size()==0 || m_ready)
            if(m_valid) begin
                `CHECK({m_last,m_keep,m_data},words[0])
                if(m_ready) void'(words.pop_front());
            end
            if(s_valid && s_ready) begin
                bytes_q.push_back(s_data);
                if(bytes_q.size()==2) begin
                    words.push_back({s_last,2'b11,bytes_q[1],bytes_q[0]});
                    bytes_q.delete();
                end else if(s_last) begin
                    words.push_back({1'b1,2'b01,8'b0,bytes_q[0]});
                    bytes_q.delete();
                end
            end
        end
    end
endmodule
