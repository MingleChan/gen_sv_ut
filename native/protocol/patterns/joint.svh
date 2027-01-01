    // Drain a known word through the configured datapath before changing the
    // CSR again. Holding READY low also exercises the configured stall path.
    task automatic probe_config(input logic [1023:0] value);
        bit accepted;
        int age;
        program_csr(value);
        m_ready=0; s_valid=1; s_data=$bits(s_data)'(8'h39); age=0;
        do begin
            guard(age);
            @(posedge clk); accepted=s_ready; #1; age++;
        end while(!accepted);
        s_valid=0;
        repeat(STALL) tick();
        m_ready=1; age=0;
        do begin
            guard(age);
            @(posedge clk); accepted=m_valid; #1; age++;
        end while(!accepted);
        tick();
    endtask

    task automatic exercise;
        int age;
        bit accepted;
        logic [1023:0] setting;
        configure_bus();
        if (IS_MIXED || IS_EXCEPTION) begin
            program_csr(vector_at(3));
            s_valid=1; s_data='1; m_ready=0; age=0;
            do begin
                guard(age);
                @(posedge clk); accepted=s_ready; #1; age++;
            end while(!accepted);
            s_valid=0; rst_n=0; repeat(3) tick();
            rst_n=1; tick();
        end
        for(int epoch=0; epoch<5; epoch++) begin
            case(epoch)
                0: setting='0;
                1: setting='1;
                2: setting=1;
                3: setting={128{8'h96}};
                default: setting={128{8'haa}};
            endcase
            probe_config(setting);
        end
        stream_data();
    endtask
