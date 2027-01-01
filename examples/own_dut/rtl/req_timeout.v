module req_timeout(
    input clk, rst_n,
    input start, ack,
    output req, success, timeout
);
    // Four response slots. ACK wins on the deadline. A completion can
    // accept a new start without inserting a mandatory idle cycle.
    localparam [1:0] IDLE = 0, WAIT_ACK = 1, OK = 2, EXPIRED = 3;
    reg [1:0] state, age;
    // Name the active-high reset so Verilator can recognize the FSM guard.
    wire reset = !rst_n;
    assign req = state==WAIT_ACK;
    assign success = state==OK;
    assign timeout = state==EXPIRED;
    always @(posedge clk) begin
        if (reset) state <= IDLE;
        else begin
            case (state)
                IDLE:    if (start) state <= WAIT_ACK;
                         else state <= IDLE;
                WAIT_ACK: if (ack) state <= OK;
                          else if (age==3) state <= EXPIRED;
                          else state <= WAIT_ACK;
                OK:      if (start) state <= WAIT_ACK;
                         else state <= IDLE;
                EXPIRED: if (start) state <= WAIT_ACK;
                         else state <= IDLE;
            endcase
        end
    end
    always @(posedge clk) begin
        if (reset || !req) age <= 0;
        else age <= age+1'b1;
    end
endmodule
