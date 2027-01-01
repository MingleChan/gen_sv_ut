    task automatic program_csr(input logic [1023:0] value);
        bit aw_done, w_done, accepted;
        int age;
        // Exercise full writes, a byte update and readback at the same
        // address. AW and W remain independent even for a single CSR.
        for(int step=0;step<3;step++) begin
            awaddr=$bits(awaddr)'(BASE_ADDR); awvalid=1;
            // The masked write must change byte zero and preserve the other lanes.
            wdata=$bits(wdata)'(step==0 ? ~value : step==1 ? (value ^ 1024'hff) : (value ^ ~1024'hff)); wvalid=1;
            wstrb=step==2?1:'1;
            bready=1; age=0;
            while(awvalid || wvalid) begin
                guard(age);
                @(posedge clk);
                aw_done=awready && awvalid; w_done=wready && wvalid;
                #1; age++;
                if(aw_done) awvalid=0;
                if(w_done) wvalid=0;
            end
            do begin
                guard(age);
                @(posedge clk); accepted=bvalid;
                if(accepted && bresp!=0) $fatal(1,"CSR write response error at %h",awaddr);
                #1; age++;
            end while(!accepted);
            araddr=awaddr; arvalid=1; rready=1; age=0;
            do begin
                guard(age);
                @(posedge clk); accepted=arready; #1; age++;
            end while(!accepted);
            arvalid=0;
            do begin
                guard(age);
                @(posedge clk); accepted=rvalid;
                if(accepted && rresp!=0) $fatal(1,"CSR read response error at %h",araddr);
                #1; age++;
            end while(!accepted);
        end
        // Deliberately change the idle address with VALID low. A target
        // must not respond to or act on an unaccepted offer.
        awaddr='1; araddr='1; tick();
        awaddr='0; araddr='0; tick();
        if(bvalid || rvalid) $fatal(1,"unexpected response during idle");
    endtask
