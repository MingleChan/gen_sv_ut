    task automatic exercise;
        for(int n=0;n<COUNT;n++) begin
            valid=0; repeat(bubbles(n)) tick();
            valid=1;
            {a,b,addend}=$bits({a,b,addend})'(vector_at(n));
            tick();
        end
        valid=0; repeat(4) tick();
    endtask
