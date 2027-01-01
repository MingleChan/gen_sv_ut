    task automatic exercise;
        for (int i=0;i<COUNT;i++) begin
            pin=1'(vector_at(i)); tick();
            repeat(bubbles(i)) tick();
        end
        pin=0; repeat(4) tick();
    endtask
