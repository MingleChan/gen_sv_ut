`include "limits.svh"
// Test-only DUT. In transaction i is compared after NBA at edge i+2.
module sat_add13 #(parameter integer REVIEW_TAG = 0) (
    input logic clk, rst_n, in_valid,
    input logic signed [12:0] a, b,
    output logic out_valid,
    output logic signed [12:0] result
);
    logic signed [13:0] sum;
    logic signed [12:0] saturated;
    logic v0, v1;
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            v0 <= 0;
            v1 <= 0;
            out_valid <= 0;
            sum <= 0;
            saturated <= 0;
            result <= 0;
        end else begin
            v0 <= in_valid;
            v1 <= v0;
            out_valid <= v1;
            sum <= $signed({a[12],a}) + $signed({b[12],b});
            saturated <= sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum;
            result <= saturated;
        end
    end
endmodule

// atomic editor save 10
