    task automatic exercise;
        int received,age,cycle_n;
        age=0;received=0;cycle_n=0;
        while(received<COUNT) begin
            guard(age);m_ready=downstream_ready(cycle_n);
            @(posedge clk);
            if(m_ready && m_valid) begin received++;age=0;end
            else age++;
            #1;cycle_n++;
        end
    endtask
