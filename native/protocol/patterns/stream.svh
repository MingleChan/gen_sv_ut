`ifdef SVUT_fallthrough
    `define OFFER in_valid
    `define ACCEPT in_ready
    `define WORD in_data
    `define TAKE out_ready
`else
    `define OFFER s_valid
    `define ACCEPT s_ready
    `define WORD s_data
    `define TAKE m_ready
`endif
    task automatic exercise;
        int sent, gap_left, elapsed, cycle_n, frame_len, left, packet;
        bit accepted, send_beat;
`ifdef SVUT_ready_valid
        int received;
        received=0;
`endif
        sent=0;gap_left=0;elapsed=0;cycle_n=0;packet=0;
        frame_len=1;left=1;
        while(sent<COUNT || left!=frame_len) begin
            send_beat=gap_left==0;
            `OFFER=send_beat;
            `WORD=$bits(`WORD)'(vector_at(sent));
`ifndef SVUT_axis_sink
            `TAKE=downstream_ready(cycle_n);
`endif
`ifdef SVUT_axis_width
            s_last=left==1;
`elsif SVUT_axis
            s_last=left==1;
            s_keep=(s_last && packet[0])?1:'1;
`elsif SVUT_axis_sink
            s_last=left==1;
            s_keep=(s_last && packet[0])?1:'1;
`endif
            @(posedge clk);
            accepted=`OFFER && `ACCEPT;
`ifdef SVUT_ready_valid
            if (m_valid && m_ready) received++;
`endif
            #1;
            if(accepted) begin
                sent++;left--;elapsed=0;
                if(left==0) begin
                    gap_left=bubbles(packet); packet++;
                    frame_len=1+(IS_RANDOM?int'(noise(packet)%BURST):packet%BURST);
                    left=frame_len;
                end
            end else if(send_beat) begin elapsed++; guard(elapsed); end
            else gap_left--;
            cycle_n++;
        end
        `OFFER=0;
`ifndef SVUT_axis_sink
        `TAKE=1;
`endif
`ifdef SVUT_ready_valid
        // Do not reset away an undelivered word, or assume a pipeline depth.
        elapsed=0;
        while (received < sent) begin
            guard(elapsed);
            @(posedge clk);
            if (m_valid && m_ready) begin received++; elapsed=0; end
            else elapsed++;
            #1;
        end
`endif
        repeat(4) tick();
`ifdef SVUT_fallthrough
        if (IS_EXCEPTION || IS_MIXED) begin
            in_valid=1;out_ready=0;tick();
            in_valid=0;flush=1;tick();
            flush=0;out_ready=1;tick();
        end
`endif
    endtask
    `undef OFFER
    `undef ACCEPT
    `undef WORD
    `undef TAKE
