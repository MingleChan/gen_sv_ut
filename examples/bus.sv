interface link_if;
    logic [7:0] data;
    logic parity;
    modport sink(input data, output parity);
endinterface

module bus(input logic clk, rst_n, link_if.sink link, output logic [7:0] dout);
    assign link.parity = ^link.data;
    assign dout = link.data;
endmodule
