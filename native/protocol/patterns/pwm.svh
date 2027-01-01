    task automatic exercise;
        for(int n=0;n<COUNT;n++) begin
            duty=$bits(duty)'(n); invert=n%32>=16;
            repeat(3) tick();
            duty=~duty; tick();
            duty=~duty; repeat(4) tick();
        end
    endtask
