module div_timer(
    input clk, rst_n,
    input load, enable, periodic,
    input [3:0] preset,
    output reg [3:0] count,
    output reg done
);
    reg half;
    reg [3:0] reload;
    always @(posedge clk) begin
        if (!rst_n) begin
            count <= 0; reload <= 0; half <= 0; done <= 0;
        end else begin
            done <= 0;
            if (load) begin
                reload <= preset; count <= preset; half <= 0;
            end else if (enable && count!=0) begin
                half <= !half;
                if (half) begin
                    count <= count - 1'b1;
                    if (count==1) begin
                        done <= 1;
                        if (periodic) count <= reload;
                    end
                end
            end
        end
    end
endmodule
