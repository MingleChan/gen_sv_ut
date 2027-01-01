    task automatic exercise;
        for (int n=0;n<DEPTH;n++) begin
            be='1; waddr=$bits(waddr)'(n); wdata=0; re=0; tick();
        end
        for(int n=0;n<COUNT;n++) begin
            waddr=$bits(waddr)'((n/4)%DEPTH);
            raddr=(n%4==3)?$bits(raddr)'(noise(n)%DEPTH):$bits(raddr)'(waddr);
            re=1;
            case(n%4)
                0: begin be='1; wdata='1; end
                1: begin be=1; wdata=0; end
                2: begin be=~($bits(be)'(1)); wdata=0; end
                default: begin be=0; wdata=$bits(wdata)'(vector_at(n)); end
            endcase
            tick();
        end
        be=0;re=0;tick();
    endtask
