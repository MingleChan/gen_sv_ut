"""Small protocol peers and independent passive checks for non-demo signatures.

The fixture body is RTL, the second string is inside a passive svut_rm module.
Ports come from the catalog. No clock, stimulus, property or harness is supplied.
"""
from pathlib import Path

PEERS = {
    "axis": ("""
    reg valid;
    reg [36:0] held;
    assign s_ready=!valid || m_ready;
    assign m_valid=valid;
    assign {m_last,m_keep,m_data}=held;
    always @(posedge clk) begin
        if(!rst_n) valid<=0;
        else if(s_ready) begin
            valid<=s_valid;
            if(s_valid) held<={s_last,s_keep,s_data};
        end
    end
""", """
    logic [36:0] q[$];
    always @(posedge clk)
        if(!rst_n) q.delete();
        else begin
            `CHECK(s_ready, q.size()==0 || m_ready)
            `CHECK(m_valid, q.size()!=0)
            if(m_valid) begin
                `CHECK({m_last,m_keep,m_data}, q[0])
                if(m_ready) void'(q.pop_front());
            end
            if(s_valid && s_ready) q.push_back({s_last,s_keep,s_data});
        end
"""),
    "axis_sink": ("""
    reg accepting;
    assign s_ready=accepting;
    always @(posedge clk) if(!rst_n) accepting<=0; else accepting<=!accepting;
""", """
    bit waiting,available;
    logic [36:0] previous;
    always @(posedge clk)
        if(!rst_n) begin waiting=0;available=0;end
        else begin
            `CHECK(s_ready,available)
            available=!available;
            if(waiting) begin
                `CHECK(s_valid && s_ready, 1'b1)
                `CHECK({s_last,s_keep,s_data}, previous)
            end
            waiting=s_valid && !s_ready;
            previous={s_last,s_keep,s_data};
        end
"""),
    "axis_source": ("""
    reg [31:0] count;
    assign m_valid=rst_n;
    assign m_data=count;
    assign m_last=&count[1:0];
    assign m_keep=4'hf;
    always @(posedge clk) if(!rst_n) count<=0; else if(m_ready) count<=count+1;
""", """
    integer next_word;
    always @(posedge clk)
        if(!rst_n) next_word=0;
        else begin
            `CHECK(m_valid,1\'b1)
            `CHECK(m_keep,4\'hf)
            `CHECK(m_data, next_word)
            `CHECK(m_last, next_word%4==3)
            if(m_ready) next_word++;
        end
"""),
    "apb4": ("""
    reg [31:0] value;
    reg waited;
    assign pready=psel && penable && (waited || !paddr[2]);
    always @(posedge clk)
        if(!rst_n) waited<=0;
        else waited<=psel && penable && !pready;
    assign pslverr=0;
    assign prdata=value;
    integer j;
    always @(posedge clk) begin
        if(!rst_n) value<=0;
        else if(psel && penable && pready && pwrite)
            for(j=0;j<4;j=j+1) if(pstrb[j]) value[8*j+:8]<=pwdata[8*j+:8];
    end
""", """
    bit delayed;
    always @(posedge clk)
        if(!rst_n) delayed=0;
        else begin
            if(psel && penable) begin
                `CHECK(pready,!paddr[2] || delayed)
                if(pready) `CHECK(pslverr,1'b0)
            end
            delayed=psel && penable && !pready;
        end
    logic [31:0] expected, mask;
    always @(posedge clk)
        if(!rst_n) expected=0;
        else if(psel && penable && pready) begin
            mask={{8{pstrb[3]}},{8{pstrb[2]}},{8{pstrb[1]}},{8{pstrb[0]}}};
            if(pwrite) expected=(expected & ~mask) | (pwdata & mask);
            else `CHECK(prdata, expected)
        end
"""),
    "ahb_lite": ("""
    reg delay, write_pending;
    reg [31:0] cell_value;
    assign hrdata=cell_value;
    assign hresp=0;
    assign hreadyout=!delay;
    always @(posedge clk)
        if(!rst_n) begin delay<=0; write_pending<=0; cell_value<=0; end
        else begin
            delay<=hsel && htrans[1] && hready;
            if(hready) begin
                if(write_pending) cell_value<=hwdata;
                write_pending<=hsel && htrans[1] && hwrite;
            end
        end
""", """
    bit wait_cycle;
    always @(posedge clk)
        if(!rst_n) wait_cycle=0;
        else begin
            `CHECK(hreadyout,!wait_cycle)
            `CHECK(hresp,1'b0)
            wait_cycle=hsel && htrans[1] && hready;
        end
    bit pending, wr;
    logic [31:0] latest;
    always @(posedge clk)
        if(!rst_n) begin pending=0; latest=0; end
        else if(hready) begin
            if(pending) begin
                if(wr) latest=hwdata;
                else `CHECK(hrdata,latest)
            end
            pending=hsel && htrans[1]; wr=hwrite;
        end
"""),
    "sram": ("""
    reg [31:0] mem[0:3], rd;
    assign rdata=rd;
    always @(posedge clk)
        if(we) mem[addr[1:0]]<=wdata;
        else rd<=mem[addr[1:0]];
""", """
    logic [31:0] expected;
    bit pending;
    always @(posedge clk)
        if(!rst_n) pending=0;
        else begin
            if(pending) `CHECK(rdata,expected)
            pending=!we;
            if(we) expected=wdata;
        end
"""),
    "req_ack": ("""
    reg response;
    assign ack=response;
    always @(posedge clk)
        if(!rst_n) response<=0; else response<=req && !response;
""", """
    bit pending;
    always @(posedge clk)
        if(!rst_n) pending=0;
        else begin
            `CHECK(ack,pending)
            pending=req && !ack;
        end
"""),
    "start_done": ("""
    reg running, complete;
    reg [31:0] value;
    assign busy=running;
    assign done=complete;
    assign result=value;
    always @(posedge clk)
        if(!rst_n) begin running<=0; complete<=0; end
        else begin
            running<=start && !running;
            complete<=running;
            if(start && !running) value<=data+1;
        end
""", """
    logic [31:0] expected;
    bit requested, due;
    always @(posedge clk)
        if(!rst_n) begin requested=0; due=0; end
        else begin
            `CHECK(busy,requested)
            `CHECK(done,due)
            if(due) `CHECK(result,expected)
            due=requested;
            requested=start && !busy;
            if(requested) expected=data+1;
        end
"""),
    "i2c_target": ("""
    // Acknowledge address 0x50. A single read returns 0xa5, MSB first.
    reg prev_clk, prev_data, selected, reading, drive;
    reg [4:0] bits_seen;
    reg [6:0] address;
    localparam [7:0] BYTE=8'ha5;
    assign sda_oe=drive;
    always @(posedge clk) begin
        prev_clk<=scl;
        prev_data<=sda_i;
        if(!rst_n || (prev_clk && scl && prev_data && !sda_i)) begin
            bits_seen<=0; selected<=0; drive<=0; address<=0; reading<=0;
        end else if(!prev_clk && scl) begin
            bits_seen<=bits_seen+1'b1;
            if(bits_seen<7) address<={address[5:0],sda_i};
            if(bits_seen==7) begin selected<=address==7'h50; reading<=sda_i; end
        end else if(prev_clk && !scl) begin
            if(reading && bits_seen>=9 && bits_seen<=16)
                drive<=selected && !BYTE[16-bits_seen];
            else drive<=selected && (bits_seen==8 || (bits_seen==17 && !reading));
        end
    end
""", """
    bit last_scl,last_sda,reading,owned;
    localparam [7:0] READ_BYTE=8\'ha5;
    integer idx;
    logic [7:0] value;
    always @(posedge clk) begin
        if(rst_n) `CHECK(sda_oe,owned)
        if(!rst_n || (last_scl && scl && last_sda && !sda_i)) begin idx=0;owned=0;end
        else if(last_scl && !scl) begin
            owned=(idx==8)||(idx==17 && !reading);
            if(reading && idx>=9 && idx<=16) owned=!READ_BYTE[16-idx];
        end
        else if(!last_scl && scl) begin
            idx++;
            if(idx==8) reading=sda_i;
            if(idx==9) `CHECK(sda_i,1'b0)
            if(idx>=10 && idx<=17) value={value[6:0],sda_i};
            if(idx==18) begin
                `CHECK(sda_i,reading)
                if(reading) `CHECK(value,8'ha5)
            end
        end
        last_scl=scl; last_sda=sda_i;
    end
"""),
}


def sources(dest: Path, roles, kind):
    widths = {}
    for bits, names in ((32, "rdata wdata hwdata hrdata data result paddr pwdata prdata haddr addr m_data s_data"),
                        (4, "pstrb m_keep s_keep"), (2, "htrans"), (3, "hsize hburst")):
        for name in names.split():
            widths[name] = bits
    body, checker = PEERS[kind]
    pins = [(direction, (f"[{widths[k]-1}:0] " if k in widths else "") + k) for k, direction in roles.items()]
    rtl = dest / (kind + ".v")
    rm = dest / (kind + ".sv")
    rtl.write_text("module peer(\n    " + ",\n    ".join(d + " " + p for d, p in pins) + "\n);" + body + "endmodule\n")
    rm.write_text("module svut_rm(\n    " + ",\n    ".join("input " + p for d, p in pins) +
                  "\n);\n    integer checks=0;\n" + checker + "endmodule\n")
    return rtl, rm
