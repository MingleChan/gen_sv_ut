    task automatic program_csr;
        bit accepted;
        int age;
        for (int step=0;step<2;step++) begin
            paddr=$bits(paddr)'(BASE_ADDR);
            psel=1; penable=0; pwrite=(step==0);
            pwdata=$bits(pwdata)'(vector_at(3));
            tick(); penable=1; age=0;
            do begin
                guard(age);
                @(posedge clk); accepted=pready;
                if(accepted && pslverr) $fatal(1,"CSR access failed at %h",paddr);
                #1; age++;
            end while(!accepted);
            psel=0; penable=0; tick();
        end
    endtask
