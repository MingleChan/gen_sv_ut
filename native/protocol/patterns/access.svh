    task automatic bus_access(input bit wr, input logic [$bits(paddr)-1:0] location,
                              input logic [$bits(pwdata)-1:0] value, input int lanes);
        int age;
        bit accepted;
        paddr=location; pwdata=value; pwrite=wr; psel=1; penable=0;
`ifdef SVUT_apb4
        pstrb=wr?$bits(pstrb)'(lanes):'0;
`endif
        tick(); penable=1; age=0;
        do begin
            guard(age);
            @(posedge clk); accepted=pready; #1; age++;
        end while(!accepted);
        penable=0; psel=0; tick();
    endtask
