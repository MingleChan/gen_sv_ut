    task automatic exercise;
        int clocks,idx;
        logic [$bits(rx_data)-1:0] reply;
        for(int i=0;i<COUNT;i++) begin
            tx_data=$bits(tx_data)'(vector_at(i));
            reply=$bits(rx_data)'(vector_at(i+1));
            start=1;tick();start=0;
            clocks=0;idx=$bits(rx_data)-1;
            while(!done) begin
                guard(clocks);
                if(!sclk && !cs_n && idx>=0) begin miso=reply[idx]; idx--; end
                tick();clocks++;
            end
            tick();repeat(bubbles(i)) tick();
        end
    endtask
