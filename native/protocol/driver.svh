    // All fields are driven after NBA and stable through the sampling edge.
    task automatic tick;
        @(posedge clk); #1;
    endtask
    function automatic int unsigned noise(input int index_n);
        int unsigned v;
        v=SEED ^ (32'h9e3779b9 * (index_n+1));
        v=(v^(v>>16))*32'h7feb352d;
        v=(v^(v>>15))*32'h846ca68b;
        return v^(v>>16);
    endfunction
    function automatic logic [1023:0] vector_at(input int n);
        logic [1023:0] bits_v;
        if (!IS_RANDOM) begin
            case (n % (IS_BOUNDARY ? 4:32))
                0: return '0;
                1: return '1;
                2: return {128{8'h55}};
                3: return {128{8'haa}};
                default: ;
            endcase
        end
        for (int i=0;i<32;i++) bits_v[32*i+:32]=noise(n*32+i);
        return bits_v;
    endfunction
    function automatic int bubbles(input int n);
        if (IS_CONTINUOUS || GAP==0) return 0;
        if (IS_RANDOM) return int'(noise(n)%(GAP+1));
        if (IS_EXCEPTION) return GAP;
        return (n%5==3)?GAP:0;
    endfunction
    function automatic bit downstream_ready(input int n);
        if (IS_CONTINUOUS || STALL==0) return 1;
        if (IS_EXCEPTION) return n%(STALL+1)==STALL;
        if (IS_RANDOM) return (n%(STALL+1)==STALL) || (noise(n)%4!=0);
        return n%(STALL+5)>=STALL;
    endfunction
    task automatic guard(input int elapsed);
        if(elapsed>=TIMEOUT) $fatal(1,"protocol timeout at %t after %0d cycles",$time,elapsed);
    endtask
