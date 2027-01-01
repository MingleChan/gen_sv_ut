    logic full;
    always @(posedge clk)
        if (!rst_n || flush) full<=0;
        else if ((in_valid && in_ready) != (out_valid && out_ready)) full<=in_valid && in_ready;
