module svut_rm(
    input clk, rst_n,
    input cyc, stb, we,
    input [1:0] addr, sel,
    input [15:0] dat_w,
    input ack, err,
    input [15:0] dat_r
);
    integer checks=0;
    logic [15:0] mirror;
    bit pending;
    always @(posedge clk) begin
        if(!rst_n) begin mirror=0;pending=0;end
        else begin
            `CHECK(ack,pending && cyc && stb && addr<2)
            `CHECK(err,pending && cyc && stb && addr>=2)
            `CHECK(dat_r,mirror)
            if(ack && we)
                for(int k=0;k<16;k++)
                    if(sel[k/8]) mirror[k]=(addr==0)?dat_w[k]:(mirror[k] && !dat_w[k]);
            pending=cyc && stb && !pending;
        end
    end
endmodule
