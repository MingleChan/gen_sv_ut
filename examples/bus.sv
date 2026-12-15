interface link_if;
    logic [7:0] data;
    logic valid, ready;
    modport sink(input data, valid, output ready);
endinterface

module bus(input logic clk, rst_n, link_if.sink link, output logic [7:0] dout);
    assign link.ready = 1'b1;
    assign dout = link.data;
endmodule
