    task automatic exercise;
        int wait_n,arrival;
        tick();
        ack=1; tick(); ack=0;
        for(int i=0;i<COUNT;i++) begin
            start=1; tick(); start=0;
            arrival=IS_RANDOM?int'(noise(i)%(DEADLINE+1)):i%(DEADLINE+1);
            wait_n=0;
            while(!success && !timeout) begin
                guard(wait_n);
                ack=wait_n==arrival;
                start=(IS_MIXED || IS_EXCEPTION) && wait_n==0 && req;
                tick(); wait_n++;
            end
            ack=0; start=0;
            if (!IS_CONTINUOUS && i[0]) repeat(GAP) tick();
        end
        repeat(2) tick();
        start=1; tick(); start=0;
    endtask
