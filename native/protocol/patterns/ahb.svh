    task automatic exercise;
        int age, word_n;
        bit accepted;
        for(int n=0;n<COUNT;n++) begin
            hready=1;hsel=1;htrans=2'b10;hwrite=WRITE_ONLY || (!READ_ONLY && !n[0]);
            word_n=(READ_ONLY || WRITE_ONLY) ? n : n/2;
            hsize=3'($clog2($bits(hwdata)/8));hburst=0;
            haddr=$bits(haddr)'(BASE_ADDR+word_n*($bits(hwdata)/8));tick();
            hsel=0;htrans=0;hwdata=$bits(hwdata)'(vector_at(word_n));age=0;
            do begin
                guard(age);
                #1;hready=hreadyout;
                @(posedge clk);accepted=hready;#1;age++;
            end while(!accepted);
            repeat(bubbles(n)) tick();
        end
    endtask
