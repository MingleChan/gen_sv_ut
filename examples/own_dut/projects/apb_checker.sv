module svut_rm(
    input clk,rst_n,psel,penable,pwrite,pready,pslverr,
    input [1:0] paddr, input [7:0] pwdata,prdata,
    input s_valid,s_ready,m_valid,m_ready,
    input [7:0] s_data,m_data
);
    integer checks=0;
    bit access;
    logic [7:0] model [0:1];
    logic [7:0] queue[$];
    always @(posedge clk) begin
        if(!rst_n) begin
            access=0; model[0]=0; model[1]=0; queue.delete();
        end else begin
            if(psel && penable) begin
                `CHECK(pready,access)
                if(access) begin
                    `CHECK(pslverr,paddr>=2)
                    if(paddr<2) begin
                        if(pwrite) model[paddr[0]]=pwdata;
                        else `CHECK(prdata,model[paddr[0]])
                    end
                end
            end
            access=psel && penable && !access;
            `CHECK(m_valid,queue.size()!=0)
            `CHECK(s_ready,queue.size()==0 || m_ready)
            if(m_valid) begin
                `CHECK(m_data,queue[0])
                if(m_ready) queue.delete();
            end
            if(s_valid && s_ready) queue.push_back(s_data ^ model[0]);
        end
    end
endmodule
