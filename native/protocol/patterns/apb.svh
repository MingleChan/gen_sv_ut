    task automatic exercise;
        int waiting, word_n;
        bit accepted;
        for(int n=0;n<COUNT;n++) begin
            psel=1;penable=0;pwrite=WRITE_ONLY || (!READ_ONLY && n[0]);
            word_n=(READ_ONLY || WRITE_ONLY) ? n : n/2;
            paddr=$bits(paddr)'(BASE_ADDR+(IS_RANDOM?noise(word_n):word_n)*($bits(pwdata)/8));
            pwdata=$bits(pwdata)'(vector_at(word_n));
`ifdef SVUT_apb4
            // Cycle independently of the low address bits. An even
            // strobe period can deny a given CSR its upper bytes forever.
            pstrb='0;
            if (pwrite) begin
                if (word_n%5==0) pstrb='1;
                else pstrb=$bits(pstrb)'(1)<<((word_n%5-1)%$bits(pstrb));
            end
`endif
            tick();penable=1;waiting=0;
            do begin
                guard(waiting);
                @(posedge clk); accepted=pready; #1; waiting++;
            end while(!accepted);
            penable=0;psel=0; repeat(bubbles(n)) tick();
        end
        tick();
    endtask
