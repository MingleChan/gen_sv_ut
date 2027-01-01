module svut_rm(
    input clk, rst_n, psel, penable, pwrite, pstrb, pready, pslverr, irq,
    input [2:0] paddr, input [7:0] pwdata, prdata,
    input s_valid, s_ready, m_valid, m_ready,
    input [7:0] s_data, m_data,
    input s_valid_b, s_ready_b, m_valid_b, m_ready_b,
    input [7:0] s_data_b, m_data_b
);
    integer checks=0;
    bit access;
    logic [7:0] config_byte, status;
    logic [7:0] expected[$], bypass_queue[$];
    always @(posedge clk) begin
        if (!rst_n) begin
            access=0;
            config_byte=0;
            status=0;
            expected.delete();
            bypass_queue.delete();
        end else begin
            `CHECK(s_ready_b,bypass_queue.size()==0 || m_ready_b)
            `CHECK(m_valid_b,bypass_queue.size()!=0)
            if(m_valid_b) begin
                `CHECK(m_data_b,bypass_queue[0])
                if(m_ready_b) void'(bypass_queue.pop_front());
            end
            if(s_valid_b && s_ready_b) bypass_queue.push_back(s_data_b);
            `CHECK(irq,status!=0)
            `CHECK(m_valid,expected.size()!=0)
            `CHECK(s_ready,expected.size()==0 || m_ready)
            if (m_valid) begin
                `CHECK(m_data,expected[0])
                if (m_ready) void'(expected.pop_front());
            end
            if (s_valid && s_ready) expected.push_back(s_data ^ config_byte);
            if (psel && penable) begin
                `CHECK(pready,access)
                if (access) begin
                    `CHECK(pslverr,paddr>=4)
                    if (pwrite && pstrb) begin
                        case(paddr)
                            0: config_byte=pwdata;
                            2: for(int i=0;i<8;i++) if(pwdata[i]) status[i]=0;
                            3: for(int i=0;i<8;i++) if(pwdata[i]) status[i]=1;
                            default: ;
                        endcase
                    end else if (!pwrite && paddr<4) begin
                        `CHECK(prdata,paddr==0?config_byte:paddr==1?8'hc6:paddr==2?status:8'b0)
                    end
                end
            end
            access=psel && penable && !access;
        end
    end
endmodule
