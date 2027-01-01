    task automatic exercise;
        int waiting, word_n;
        bit accepted;
        for(int n=0;n<COUNT;n++) begin
            cyc=1;stb=1;we=WRITE_ONLY || (!READ_ONLY && !n[0]);
            word_n=(READ_ONLY || WRITE_ONLY) ? n : n/2;
            addr=$bits(addr)'(BASE_ADDR+word_n);sel=$bits(sel)'(n/8);
            dat_w=$bits(dat_w)'(vector_at(word_n+n/8));
            waiting=0;
            do begin
                guard(waiting);
                @(posedge clk);accepted=ack || err; #1; waiting++;
            end while(!accepted);
            cyc=0;stb=0;tick();repeat(bubbles(n)) tick();
        end
        if(IS_EXCEPTION || IS_MIXED) begin
            cyc=1;stb=1;we=WRITE_ONLY;tick();cyc=0;stb=0;
        end
        repeat(2) tick();
    endtask
