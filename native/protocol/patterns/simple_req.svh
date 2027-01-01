    task automatic exercise;
        bit hit;
        int age;
        for(int n=0;n<COUNT;n++) begin
            req=1;age=0;
            do begin
                guard(age);@(posedge clk);hit=ack;#1;age++;
            end while(!hit && !(IS_EXCEPTION && age==DEADLINE));
            req=0;tick();repeat(bubbles(n)) tick();
        end
    endtask
