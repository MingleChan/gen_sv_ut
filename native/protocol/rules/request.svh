    localparam [1:0] IDLE=0,WAIT_ACK=1,OK=2,EXPIRED=3;
    wire [1:0] state=req?WAIT_ACK:success?OK:timeout?EXPIRED:IDLE;
    integer age;
    always @(posedge clk) if (!rst_n || !req) age<=0; else age<=age+1;
