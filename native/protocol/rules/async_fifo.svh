    integer writes, reads;
    always @(posedge clk)
        if (!rst_n) writes<=0;
        else if (push && !full) writes<=writes+1;
    always @(posedge rclk)
        if (!rst_n) reads<=0;
        else if (pop && !empty) reads<=reads+1;
