    localparam logic signed [$bits(y)-1:0] SAT_MIN={1'b1,{($bits(y)-1){1'b0}}};
    localparam logic signed [$bits(y)-1:0] SAT_MAX=~SAT_MIN;
