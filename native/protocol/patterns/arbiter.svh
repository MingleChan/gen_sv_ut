    task automatic exercise;
        logic [$bits(req)-1:0] held;
        held=0;
        for(int n=0;n<COUNT;n++) begin
            ready=downstream_ready(n);
            req=held | ((n%16<8)?'1:$bits(req)'(noise(n)));
            @(posedge clk);
            held=ready?(req & ~grant):req;
            #1;
        end
        ready=1;
        repeat ($bits(req)) begin
            req=held; @(posedge clk); held=held & ~grant; #1;
        end
        req=0; tick();
    endtask
