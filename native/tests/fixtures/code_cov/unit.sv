// A common physical RTL file instantiated at two independent hierarchy paths.
module c05_unit(
    input logic clk, rst_n, sel, step,
    output logic y,
    output logic [1:0] state_o
);
    typedef enum logic [1:0] {IDLE=2'd0, WORK=2'd1, DONE=2'd2} state_t;
    state_t state, state_next;
    always_comb begin
        state_next=state;
        case (state)
            IDLE: if (step) state_next=WORK;
            WORK: if (step) state_next=DONE;
            DONE: if (!step) state_next=IDLE;
            default: state_next=IDLE;
        endcase
    end
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) state<=IDLE;
        else state<=state_next;
    end
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) y<=1'b0;
        else begin
            if (sel) y<=1'b1; else y<=1'b0; // C05_BRANCH
        end
    end
    assign state_o=state;
endmodule
