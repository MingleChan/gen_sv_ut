    task automatic exercise;
        bit_valid=1;
        if(IS_MIXED || IS_EXCEPTION) begin
            repeat($bits(data)-1) tick();
            abort_frame=1; tick(); abort_frame=0;
        end
        for(int n=0;n<COUNT;n++) begin
            for(int b=$bits(data)-1;b>=0;b--) begin
                bit_valid=1; din=1'((IS_MIXED?n:noise(n))>>b); tick();
            end
            bit_valid=0; repeat(bubbles(n)) tick();
        end
        bit_valid=0;repeat(2) tick();
    endtask
