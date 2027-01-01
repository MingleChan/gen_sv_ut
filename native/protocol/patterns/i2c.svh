    // Open drain, external pull-up. sda_oe=1 means the target pulls SDA low.
    bit released;
    task automatic half_period(input bit high,release_line);
        scl=high; released=release_line;
        repeat (GAP+2) begin
            sda_i=released && !sda_oe; tick();
        end
    endtask
    task automatic send_byte(input logic [7:0] val, output bit nack);
        for (int b=7;b>=0;b--) begin
            half_period(0,val[b]);half_period(1,val[b]);
        end
        half_period(0,1);half_period(1,1);nack=sda_i;
    endtask
    task automatic exercise;
        bit nack;
        half_period(1,1);
        for(int i=0;i<COUNT;i++) begin
            half_period(1,0);
            send_byte({7'(IS_EXCEPTION?ADDRESS^1:ADDRESS),i[0]},nack);
            if(!nack && !i[0]) send_byte(8'(vector_at(i/2)),nack);
            else if(!nack) begin
                repeat(8) begin half_period(0,1);half_period(1,1);end
                half_period(0,1);half_period(1,1);
            end
            half_period(0,0);half_period(1,0);half_period(1,1);
        end
    endtask
