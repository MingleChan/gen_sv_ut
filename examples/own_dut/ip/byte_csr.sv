module svut_rm(
    input clk, rst_n, psel, penable, pwrite, pready, pslverr, irq,
    input [1:0] pstrb, input [3:0] paddr, input [15:0] pwdata, prdata,
    input s_valid, s_ready, m_valid, m_ready, input [15:0] s_data, m_data
);
    integer checks=0;
    bit waiting;
    logic [15:0] config_word, status, reference;
    logic [15:0] queue[$];
    always @(posedge clk) begin
        if (!rst_n) begin
            config_word=0;
            status=0;
            waiting=0;
            queue.delete();
        end else begin
            `CHECK(irq,status!=0)
            `CHECK(m_valid,queue.size()!=0)
            `CHECK(s_ready,queue.size()==0 || m_ready)
            if (m_valid) begin
                `CHECK(m_data,queue[0])
                if (m_ready) void'(queue.pop_front());
            end
            if (s_valid && s_ready) queue.push_back(s_data ^ config_word);
            if (psel && penable) begin
                `CHECK(pready,waiting)
                if (waiting) begin
                    `CHECK(pslverr,paddr>=8)
                    if (paddr<8 && !pwrite) begin
                        reference=paddr==0?config_word:paddr==2?16'h1d53:paddr==4?status:0;
                        `CHECK(prdata,reference)
                    end
                    if (pwrite) for (int bit_n=0;bit_n<16;bit_n++) begin
                        if (pstrb[bit_n/8]) begin
                            if (paddr==0) config_word[bit_n]=pwdata[bit_n];
                            if (paddr==4 && pwdata[bit_n]) status[bit_n]=0;
                            if (paddr==6 && pwdata[bit_n]) status[bit_n]=1;
                        end
                    end
                end
            end
            waiting=psel && penable && !waiting;
        end
    end
endmodule
