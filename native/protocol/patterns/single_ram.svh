    task automatic exercise;
        for(int n=0;n<COUNT;n++) begin
            addr=$bits(addr)'(n%DEPTH);wdata=$bits(wdata)'(vector_at(n));
            we=1;tick();we=0;tick();
            repeat(bubbles(n)) tick();
        end
        tick();
    endtask
