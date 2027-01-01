module pwm(
    input clk, rst_n,
    input [3:0] duty,
    input invert,
    output reg [2:0] phase,
    output wave
);
    // Sample the control pair only at the boundary of an eight-cycle frame.
    reg [3:0] threshold;
    reg polarity;
    always @(posedge clk) begin
        if (!rst_n) begin
            phase <= 0; threshold <= 0; polarity <= 0;
        end else begin
            phase <= phase+1'b1;
            if (phase==7) begin
                threshold <= duty;
                polarity <= invert;
            end
        end
    end
    assign wave = ({1'b0,phase}<threshold) ^ polarity;
endmodule
