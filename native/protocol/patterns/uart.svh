    task automatic exercise;
        int clocks;
        for (int i=0;i<COUNT;i++) begin
            data=$bits(data)'(vector_at(i));start=1; tick(); start=0; clocks=0;
            while(!done) begin
                guard(clocks);
                baud_tick=clocks%(GAP+1)==GAP;
                start=busy && (IS_EXCEPTION || IS_MIXED) && clocks==3;
                tick(); clocks++;
            end
            start=0;baud_tick=0;tick();
        end
    endtask
