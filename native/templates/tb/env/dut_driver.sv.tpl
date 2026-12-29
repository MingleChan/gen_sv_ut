// [文件功能]: 模块 @@TOP_MODULE@@ 的总线驱动器 (dut_driver)，实现闭环数据驱动线程。
//            每笔事务驱动完成后通过 item_done_ev 通知激励发生器释放下一笔请求。
// [经典用法]: 顺序运行数据驱动线程；支持仿真中途异步复位安全中止与恢复。
// [使用指南]: 1. 已自动填充输入信号驱动，请核对 drive_payload() / drive_idle() 赋值体；
//            2. 若协议包含多拍突发帧头/帧尾握手（如 AXI WLAST/TLAST），可扩展 drive_one_txn()。
`ifndef @@TOP_MODULE_UPPER@@_DUT_DRIVER_SV
`define @@TOP_MODULE_UPPER@@_DUT_DRIVER_SV

class dut_driver;
    string               name;
    dut_vif_t            vif;
    dut_logger           log;
    mailbox #(dut_txn)   req_mbx;

    // Handshake completion & reset abort notification events back to Stimulus
    event                item_done_ev;
    event                reset_abort_ev;

    int unsigned         driven_cnt = 0;

@@IF ELASTIC@@    longint unsigned p08_next_seq = 0;
    longint unsigned p08_returned_cnt = 0;
    longint unsigned p08_accepted_cnt = 0;
    bit p08_accepted = 0;
@@ENDIF@@    function new(
        string             name    = "dut_driver",
        dut_vif_t          vif     = null,
        mailbox #(dut_txn) req_mbx = null,
        dut_logger         log     = null
    );
        this.name    = name;
        this.vif     = vif;
        this.req_mbx = req_mbx;
        this.log     = log;
    endfunction

    // Reset cleanup invoked by dut_env::on_reset()
    virtual function void on_reset();
        dut_txn dummy;
        while (req_mbx != null && req_mbx.try_get(dummy)) begin end
@@IF ELASTIC@@        p08_next_seq = 0;
        p08_accepted = 0;
@@ENDIF@@        -> reset_abort_ev;
        log.info(name, "Driver state and pending request queue cleared on reset.");
    endfunction

@@IF P12@@    bit p12_running=0;
    // The explicit reviewed burst has exclusive AW/W/B ownership.
    task automatic p12_send_aw(logic [@@P12_ID_WIDTH@@-1:0] id_bits,
                               logic [@@P12_ADDR_WIDTH@@-1:0] addr,
                               logic [7:0] len,output bit ok);
        dut_txn txn=new();
        txn.@@P06_REQ_ID@@=id_bits;txn.@@P12_AW_ADDR@@=addr;txn.@@P12_AW_LEN@@=len;
        txn.@@P12_AW_SIZE@@=3'd@@P12_SIZE@@;txn.@@P12_AW_BURST@@=2'b01;
        drive_one_txn(txn);
        ok=p08_accepted;
        if(ok)begin driven_cnt++;p08_accepted_cnt++;p08_next_seq++;end
        p08_returned_cnt++;
    endtask

    task automatic p12_send_w(logic [@@P12_DATA_WIDTH@@-1:0] data,
                              logic [@@P12_STRB_WIDTH@@-1:0] strb,logic last,output bit ok);
        int unsigned elapsed=0, activation=0;
        bit offered=0;
        ok=0;
        vif.p12_w_cb.ut_p12_w_epoch<=vif.ut_epoch;
        vif.p12_w_cb.ut_p12_w_data<=data;
        vif.p12_w_cb.ut_p12_w_strb<=strb;
        vif.p12_w_cb.ut_p12_w_last<=last;
        vif.p12_w_cb.ut_p12_w_valid<=1'b1;
        forever begin
            @(vif.mon_cb);
            if(vif.is_reset_active())return;
            if(vif.mon_cb.@@P12_W_V@@===1'b1)begin
                if(offered)elapsed++;else offered=1;
                if(vif.mon_cb.@@P12_W_R@@===1'b1)begin
                    ok=1;vif.p12_w_cb.ut_p12_w_valid<=1'b0;return;
                end
                if(elapsed>@@P12_WAIT_W_READY@@)begin
                    vif.p12_w_cb.ut_p12_w_valid<=1'b0;return;
                end
            end else if(offered||++activation>2)begin
                vif.p12_w_cb.ut_p12_w_valid<=1'b0;return;
            end
        end
    endtask

    task automatic p12_wait_b(int unsigned stall,output bit ok);
        int unsigned waited=0;
        ok=0;
        while(vif.mon_cb.@@P08_RSP_V@@!==1'b1)begin
            if(vif.is_reset_active()||waited++>@@P08_WAIT_AVAILABLE@@)return;
            @(vif.mon_cb);
        end
        repeat(stall)begin @(vif.mon_cb);if(vif.is_reset_active())return;end
        vif.drv_cb.@@P08_RSP_R@@<=1'b1;
        waited=0;
        forever begin
            @(vif.mon_cb);
            if(vif.is_reset_active())return;
            if(vif.mon_cb.@@P08_RSP_V@@===1'b1&&vif.mon_cb.@@P08_RSP_R@@===1'b1)begin
                ok=1;vif.drv_cb.@@P08_RSP_R@@<=1'b0;return;
            end
            if(waited++>@@P08_WAIT_CONSUME@@)begin vif.drv_cb.@@P08_RSP_R@@<=1'b0;return;end
        end
    endtask

    virtual task run_burst_plan();
        bit ok;
        if(p12_running)$fatal(1,"S12 reviewed plan already owns AW/W/B");
        p12_running=1;
        @(vif.mon_cb);drive_idle();
        vif.drv_cb.@@P08_RSP_R@@<=1'b0;
        vif.p12_w_cb.ut_p12_w_epoch<=vif.ut_epoch;
        vif.p12_w_cb.ut_p12_w_valid<=1'b0;
@@P12_PLAN_BODY@@        p12_running=0;
    endtask

@@ENDIF@@    virtual task run();
@@IF P12@@        $fatal(1,"S12 requires reviewed burst plan; generic driver unavailable");
        return;
@@ENDIF@@        // Align onto mon_cb (#1step sampled inputs ready, drv_cb output #0 Re-NBA pending)
        @(vif.mon_cb);
        drive_idle();
@@IFNOT ELASTIC@@        drive_data_loop();
@@ENDIF@@@@IF ELASTIC@@        fork
            drive_data_loop();
            p08_response_sink();
        join
@@ENDIF@@    endtask

    // Closed-Loop Data Driver Thread (One Beat Per Transaction)
    virtual task drive_data_loop();
        dut_txn txn;
        forever begin
            // Wait for next transaction; if none immediately queued, hold bus idle
            // and re-align onto mon_cb edge after req_mbx.get() unblocks
            if (!req_mbx.try_get(txn)) begin
                drive_idle();
                req_mbx.get(txn);
                @(vif.mon_cb);
            end

            // Optional inter-transaction bubble cycles before asserting valid
            repeat (txn.idle_cycles) begin
                drive_idle();
                @(vif.mon_cb);
            end

            drive_one_txn(txn);
@@IFNOT ELASTIC@@            driven_cnt++;
            `DUT_LOG_DBG(log, name, $sformatf("Handshake completed for %s", txn.sprint()));
@@ENDIF@@@@IF ELASTIC@@            if (p08_accepted) begin
                driven_cnt++;
                p08_accepted_cnt++;
                p08_next_seq++;
                `DUT_LOG_DBG(log, name, $sformatf("Elastic request ACCEPTED %s", txn.sprint()));
            end
            p08_returned_cnt++;
@@ENDIF@@
            // Notify Stimulus Generator that bus accepted this txn (closed-loop release)
            -> item_done_ev;
            // Yield 1 delta cycle so back-to-back burst stimulus can enqueue next txn cleanly
            #0;
        end
    endtask

    virtual task drive_one_txn(dut_txn txn);
@@IFNOT ELASTIC@@        drive_payload(txn);
        @(vif.mon_cb);
@@ENDIF@@@@IF ELASTIC@@        int unsigned elapsed = 0;
        int unsigned activation_wait = 0;
        bit offered = 0;
        p08_accepted = 0;
@@IF P09_ENABLED@@        if(vif.p09_phase_ready!==1'b1||vif.p09_failed) begin
            log.error(name,"P09 data not configured or control failure; request not driven");
            return;
        end
@@ENDIF@@@@IF P08_WIRE_TAGGED@@        if (vif.ut_epoch > @@P08_EPOCH_MAX@@ || p08_next_seq > @@P08_SEQ_MAX@@)
            $fatal(1, "P08: request tag range exceeded; refusing to wrap");
@@ENDIF@@        drive_payload(txn);
        forever begin
            @(vif.mon_cb);
            if (vif.is_reset_active()) return;
            if (vif.mon_cb.@@P08_REQ_V@@ === 1'b1) begin
                // Start the wait on the first physical OFFER, not the
                // software enqueue or a deferred clocking block write.
                if (offered) elapsed++;
                else offered=1;
                if (vif.mon_cb.@@P08_REQ_R@@ === 1'b1) begin
                    p08_accepted = 1;
                    // Release on the accepting clocking edge itself. Leaving
                    // this for the next data-loop iteration can keep the old
                    // valid asserted through another DUT edge, duplicating
                    // an otherwise correctly counted handshake.
                    drive_idle();
                    return;
                end
                if (elapsed > @@P08_WAIT_READY@@) begin
                    // The monitor independently identifies this first
                    // illegal physical edge. A late ACCEPT above still
                    // counts as a real handshake, but is also a timeout.
                    drive_idle();
                    return;
                end
            end else if (offered || ++activation_wait>2) begin
                log.error(name,"P08 physical request valid was not maintained");
                drive_idle();
                return;
            end
        end
@@ENDIF@@    endtask

@@IF ELASTIC@@    // One owner of response-ready, independent of the request stream. A
    // specified stall is measured from first actual valid to consume.
    virtual task p08_response_sink();
        int unsigned stall = 0;
        int unsigned remaining = 0;
        bit waiting = 0;
        void'($value$plusargs("SVUT_RSP_STALL=%d",stall));
        if (stall > 1000000) $fatal(1, "P08 response stall exceeds bound");
        vif.drv_cb.@@P08_RSP_R@@ <= (stall==0);
        forever begin
            @(vif.mon_cb);
            if (stall==0) vif.drv_cb.@@P08_RSP_R@@ <= 1'b1;
            else if (vif.mon_cb.@@P08_RSP_R@@ === 1'b1 && vif.mon_cb.@@P08_RSP_V@@ === 1'b1) begin
                waiting=0;
                remaining=0;
                vif.drv_cb.@@P08_RSP_R@@ <= 1'b0;
            end else if (!waiting && vif.mon_cb.@@P08_RSP_V@@ === 1'b1) begin
                waiting=1;
                remaining=stall-1;
                if (remaining==0) vif.drv_cb.@@P08_RSP_R@@ <= 1'b1;
            end else if (waiting && remaining!=0) begin
                remaining--;
                if (remaining==0) vif.drv_cb.@@P08_RSP_R@@ <= 1'b1;
            end
        end
    endtask

@@ENDIF@@    // Protocol Delegation (Configured Centrally in dut_protocol.sv)
    virtual task drive_payload(dut_txn txn);
@@DRV_DRIVE_PAYLOAD_BODY@@
    endtask

    virtual task drive_idle();
        // TODO [可选]: 空闲拍默认将所有输入置零；若有低有效空闲控制信号请在此覆盖
@@DRV_DRIVE_IDLE_BODY@@
    endtask

endclass : dut_driver

`endif // @@TOP_MODULE_UPPER@@_DUT_DRIVER_SV
