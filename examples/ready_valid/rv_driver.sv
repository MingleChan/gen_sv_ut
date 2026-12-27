`timescale 1ns/1ps
// Single producer. Call send() serially, either before an edge or immediately
// after the previous call. NBA updates keep the accepted word on the edge.
module rv_driver #(parameter integer WIDTH = 8) (
    input wire clk, rst_n, ready,
    output logic valid = 0,
    output logic [WIDTH-1:0] payload = '0
);
    task automatic send(input logic [WIDTH-1:0] word, output bit accepted);
        accepted = 0;
        if (rst_n === 1'b1) begin
            valid <= 1;
            payload <= word;
            @(posedge clk or negedge rst_n);
            while (rst_n === 1'b1 && !(valid === 1'b1 && ready === 1'b1))
                @(posedge clk or negedge rst_n);
            accepted = rst_n === 1'b1 && valid === 1'b1 && ready === 1'b1;
            valid <= 0;
            payload <= '0;
        end
    endtask
endmodule

// Sample violation at posedge clk. Include tags in payload when they are on
// the wire. cancel releases the previously held word, not a new stalled word.
module rv_stability #(parameter integer WIDTH = 8) (
    input wire clk, rst_n, cancel, valid, ready,
    input wire [WIDTH-1:0] payload,
    output wire violation
);
    logic holding;
    logic [WIDTH-1:0] saved;
    assign violation = (rst_n === 1'b1) && holding && !cancel &&
                       ((valid !== 1'b1) || payload !== saved);
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) holding <= 0;
        else begin
            holding <= valid === 1'b1 && ready !== 1'b1;
            saved <= payload;
        end
    end
endmodule
