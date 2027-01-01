    integer wr;
    always @(posedge clk)
        if (!rst_n) wr<=0;
        else if (push && (!full || pop)) wr<=(wr+1)%DEPTH;
