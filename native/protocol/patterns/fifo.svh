    task automatic exercise;
        int limit;
        limit=DEPTH*5+4;
        for(int n=0;n<limit+COUNT;n++) begin
            din=$bits(din)'(vector_at(n));
            if(n==0) {push,pop}=2'b01;
            else if(n==1) {push,pop}=2'b11;
            else if(n<DEPTH+3) {push,pop}=2'b10;
            else if(n<DEPTH*3+3) {push,pop}=2'b11;
            else if(n<limit) {push,pop}=2'b01;
            else {push,pop}=2'(noise(n));
            tick();
        end
        push=0;pop=1;repeat(DEPTH+1) tick();
        pop=0;tick();
    endtask
