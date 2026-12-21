// F1: visible candidate order, role distinctions and named edge cases.
module studio_v2_ports #(parameter W = 16) (
    input logic clk,
    input logic rst_n,
    input logic ready_i,
    input logic req_vld_i,
    input logic invalid_i,
    input logic inValid,
    input logic opcode_i,
    input logic VALID0,
    input logic myvldx,
    input logic vld2_i,
    input logic signed [W-1:0] data_i,
    input logic [7:0] issue_queue_request_trace_tag_i,
    output logic valid_o,
    inout wire pad_vld
);
    assign valid_o = req_vld_i && ready_i;
endmodule
