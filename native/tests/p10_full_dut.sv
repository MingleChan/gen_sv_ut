// P10 physical client: data request writes then reads its external SRAM,
// completes a level Req/Ack transaction and transfers to a downstream Sink.
// Independent RM in the test derives expected masked result from requests;
// the DUT does not share helper functions or expected byte logic.
module p10_full_dut(
    input logic clk,rst_n,
    input logic req_valid,rsp_ready,
    input logic [2:0] req_addr,
    input logic [15:0] req_wdata,
    input logic [1:0] req_mask,
    output logic req_ready,rsp_valid,
    output logic [15:0] rsp_data,
    output logic [2:0] ram_addr,
    output logic ram_read,ram_write,
    output logic [15:0] ram_wdata,
    output logic [1:0] ram_mask,
    input logic [15:0] ram_rdata,
    output logic aux_req,aux_cancel,
    input logic aux_ack,
    output logic out_valid,
    output logic [15:0] out_data,
    input logic out_ready
);
    typedef enum logic[3:0]{IDLE,WRITE_MEM,READ_MEM,GET_MEM,AUX_WAIT,AUX_RELEASE,OFFER,RSP} state_t;
    state_t state=IDLE;
    logic [2:0] address;
    logic [15:0] data;
    logic [1:0] mask;
    logic [15:0] result_data;
    logic corrupt_toggle=0;
    bit mutate_mask=0,mutate_address=0,mutate_req=0,mutate_sink=0;
    initial begin
        mutate_mask=$test$plusargs("MASK_MUTATE");
        mutate_address=$test$plusargs("BAD_ADDRESS");
        mutate_req=$test$plusargs("BAD_REQ");
        mutate_sink=$test$plusargs("BAD_SINK");
    end
    assign req_ready=state==IDLE;
    assign rsp_valid=state==RSP;
    assign rsp_data=result_data;
    assign ram_addr=mutate_address?3'd5:address;
    assign ram_read=state==READ_MEM;
    assign ram_write=state==WRITE_MEM;
    assign ram_wdata=data;
    assign ram_mask=mutate_mask?{mask[0],mask[1]}:mask;
    assign aux_req=state==AUX_WAIT;
    assign aux_cancel=0;
    assign out_valid=state==OFFER;
    assign out_data=mutate_sink?{result_data[15:1],result_data[0]^corrupt_toggle}:result_data;
    always @(posedge clk or negedge rst_n) begin
        if(!rst_n)begin state<=IDLE;address<=0;data<=0;mask<=0;result_data<=0;corrupt_toggle<=0;end
        else case(state)
            IDLE:if(req_valid&&req_ready)begin address<=req_addr;data<=req_wdata;mask<=req_mask;state<=WRITE_MEM;end
            WRITE_MEM:state<=READ_MEM;
            READ_MEM:state<=GET_MEM;
            GET_MEM:begin result_data<=ram_rdata;state<=AUX_WAIT;end
            AUX_WAIT:if(aux_ack||mutate_req)state<=AUX_RELEASE;
            AUX_RELEASE:if(!aux_ack)state<=OFFER;
            OFFER:if(out_ready)begin state<=RSP;corrupt_toggle<=0;end
                  else if(mutate_sink)corrupt_toggle<=~corrupt_toggle;
            RSP:if(rsp_ready)state<=IDLE;
            default:state<=IDLE;
        endcase
    end
endmodule
