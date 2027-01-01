module svut_rm(
    input clk, rst_n,
    input bit_valid, din, abort_frame,
    input valid,
    input [7:0] data
);
    integer checks=0;
    integer next_bit;
    logic [7:0] assembling,complete;
    bit finished;
    always @(posedge clk) begin
        if(!rst_n) begin next_bit=7;finished=0;complete=0;end
        else begin
            `CHECK(valid,finished)
            `CHECK(data,complete)
            finished=0;
            if(abort_frame) next_bit=7;
            else if(bit_valid) begin
                assembling[next_bit]=din;
                next_bit--;
                if(next_bit<0) begin next_bit=7;complete=assembling;finished=1;end
            end
        end
    end
endmodule
