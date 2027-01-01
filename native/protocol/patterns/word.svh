    // Insert a single accepted transfer, then hold, retire, or cancel it.
    task automatic send_word(input logic [$bits(s_data)-1:0] value, input int hold_cycles, input int cancel);
        int age;
        bit accepted, retired;
        age=0; retired=0;
        s_valid=1; s_data=value; m_ready=(hold_cycles==0 && cancel==0);
`ifdef SVUT_axis
        s_keep='1;
`endif
`ifdef SVUT_frame
        s_last=1;
`endif
        do begin
            guard(age);
            @(posedge clk); accepted=s_ready; retired=m_valid && m_ready; #1; age++;
        end while(!accepted);
        s_valid=0;
        repeat(hold_cycles) tick();
`ifdef SVUT_flush
        if(cancel==1) begin
            flush=1; tick(); flush=0;
        end else
`endif
        if(cancel==2) begin
            rst_n=0; repeat(3) tick(); rst_n=1; tick();
        end else begin
            m_ready=1; age=0;
            while(!retired) begin
                guard(age);
                @(posedge clk); retired=m_valid; #1; age++;
            end
        end
        m_ready=1;
        tick();
    endtask
