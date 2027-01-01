module uart_tx(
    input clk, rst_n,
    input start, baud_tick,
    input [7:0] data,
    output reg tx, busy, done
);
    // 8N1. Launch drives the start bit. A baud tick ends each bit.
    reg [7:0] shifter;
    reg [3:0] bit_no;
    always @(posedge clk) begin
        if (!rst_n) begin
            tx <= 1; busy <= 0; done <= 0; shifter <= 0; bit_no <= 0;
        end else begin
            done <= 0;
            if (!busy) begin
                if (start) begin
                    tx <= 0; shifter <= data; busy <= 1; bit_no <= 0;
                end
            end else if (baud_tick) begin
                bit_no <= bit_no+1'b1;
                if (bit_no<8) begin
                    tx <= shifter[0]; shifter <= {1'b0,shifter[7:1]};
                end else begin
                    tx <= 1;
                    if (bit_no==9) begin busy <= 0; done <= 1; end
                end
            end
        end
    end
endmodule
