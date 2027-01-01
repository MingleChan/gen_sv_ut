    task automatic exercise;
        int age;
        for(int n=0;n<COUNT;n++) begin
            start=1;data=$bits(data)'(vector_at(n));tick();start=0;
            age=0;
            while(!done) begin
                guard(age);
                start=IS_EXCEPTION && busy && age==1;tick();age++;
            end
            start=0;repeat(bubbles(n)) tick();
        end
        tick();
    endtask
