    // Write edges are at 5 + 10*n ns. Read edges at 8 + 16*n never
    // coincide, so a two-domain reference can sample both independently.
    initial begin
        rclk=0;
        forever #8 rclk=~rclk;
    end
    task automatic exercise;
        int sent, received, idle;
        sent=0; received=0;
        pop=1; repeat(3) @(posedge rclk); #1; pop=0;
        @(posedge clk); #1;
        for(int i=0;i<DEPTH+3;i++) begin
            push=1; din=$bits(din)'(vector_at(i));
            @(posedge clk);
            if(!full) sent++;
            #1;
        end
        push=0;
        if(sent!=DEPTH) $fatal(1,"FIFO capacity expected=%0d got=%0d",DEPTH,sent);
        // Suspend the producer periodically, including a full drain.
        fork
            begin
                int age;
                age=0;
                while(sent<COUNT+DEPTH) begin
                    if(sent%17==0)repeat(3) tick();
                    push=1; din=$bits(din)'(vector_at(sent));
                    @(posedge clk);
                    if(!full) begin sent++; age=0; end
                    else begin age++; guard(age); end
                    #1; push=0;
                end
            end
            begin
                idle=0;
                while(received<COUNT+DEPTH) begin
                    @(negedge rclk); #1; pop=1;
                    @(posedge rclk);
                    if(!empty) begin received++; idle=0; end
                    else begin idle++; guard(idle); end
                    #1; pop=0;
                end
            end
        join
        repeat(4) @(posedge rclk);
        if(!empty) $fatal(1,"FIFO extra word expected=0 got=1");
        #1; tick();
    endtask
