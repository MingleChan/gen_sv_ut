    task automatic program_csr(input logic [1023:0] value);
        bit accepted;
        int age;
        int transactions;
        transactions=2;
`ifdef SVUT_apb4
        if ($bits(pstrb)>1) transactions=3;
`endif
        for (int step=0;step<transactions;step++) begin
            paddr=$bits(paddr)'(BASE_ADDR);
            psel=1; penable=0; pwrite=(step+1<transactions);
            pwdata=$bits(pwdata)'(value);
`ifdef SVUT_apb4
            pstrb=pwrite?'1:'0;
            if (transactions==3 && pwrite) begin
                // Change the low byte while all deselected lanes carry
                // the opposite data. Readback must preserve those lanes.
                pstrb=step==0?'1:1;
                pwdata=$bits(pwdata)'(value ^ (step==0?1024'hff:~1024'hff));
            end
`endif
            tick(); penable=1; age=0;
            do begin
                guard(age);
                @(posedge clk); accepted=pready;
                if(accepted && pslverr) $fatal(1,"CSR access failed at %h",paddr);
                #1; age++;
            end while(!accepted);
            psel=0; penable=0; tick();
        end
`ifdef SVUT_apb4
        if (transactions==3) begin
            paddr='1; tick(); paddr='0; tick();
        end
`endif
    endtask
