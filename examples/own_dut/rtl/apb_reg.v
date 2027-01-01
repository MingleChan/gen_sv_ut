module apb_reg(
    input clk, rst_n,
    input psel, penable, pwrite,
    input [1:0] paddr,
    input [7:0] pwdata,
    output pready, pslverr,
    output [7:0] prdata
);
    // APB3, byte addresses 0 and 1. Each access inserts one wait state.
    reg waited;
    reg [7:0] r0, r1;
    assign pready = psel && penable && waited;
    assign pslverr = pready && paddr[1];
    assign prdata = paddr[1] ? 8'b0 : (paddr[0] ? r1 : r0);
    always @(posedge clk) begin
        if (!rst_n) begin
            waited <= 0; r0 <= 0; r1 <= 0;
        end else begin
            waited <= psel && penable && !waited;
            if (pready && pwrite && !pslverr) begin
                if (paddr[0]) r1 <= pwdata;
                else r0 <= pwdata;
            end
        end
    end
endmodule
