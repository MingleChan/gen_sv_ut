    // Exercise the control bus independently, then commit a selected CSR
    // before allowing data traffic. Only the sweep may probe error addresses.
    task automatic exercise;
        int age;
        bit accepted;
        configure_bus();
        program_csr();
        if (IS_MIXED || IS_EXCEPTION) begin
            // Cancel a real in-flight word at reset. Reconfigure before the
            // next epoch; pre-reset work must never leak into its responses.
            s_valid=1; s_data='1; m_ready=0; age=0;
            do begin
                guard(age);
                @(posedge clk); accepted=s_ready; #1; age++;
            end while(!accepted);
            s_valid=0; rst_n=0; repeat(3) tick();
            rst_n=1; tick();
            program_csr();
        end
        stream_data();
    endtask
