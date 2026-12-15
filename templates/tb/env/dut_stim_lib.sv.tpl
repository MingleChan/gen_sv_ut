// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的激励发生器基类及扩展激励库 (dut_stim_lib)，
//            包含纯随机激励与 3 种工程常用激励子类：定向、边界值、翻转/Walking-1。
// [经典用法]: 在测试用例 run_stim() 中例化任一激励类并调用 start()；所有激励类均严格遵循
//            +TXN_NUM=<int> 数量配置，并与 Driver 形成闭环握手及中途异步复位自动恢复。
// [使用指南]: 可在子类中重写 create_txn() 添加 inline randomize() with {...} 定制业务流量；
//            TC 用例可通过重写 base_test::customize_txn() 按用例定制每笔 txn 的控制信号。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_STIM_LIB_SV
`define @@TOP_MODULE_UPPER@@_DUT_STIM_LIB_SV

typedef class base_test;

// -----------------------------------------------------------------------------
// Base Stimulus Generator (Closed-Loop Handshake + Mid-Sim Reset Resilient)
// -----------------------------------------------------------------------------
class dut_stim_base;
    string             name;
    int unsigned       txn_num = 100;
    dut_vif_t          vif;
    dut_driver         drv;
    mailbox #(dut_txn) req_mbx;
    dut_logger         log;
    int unsigned       sent_cnt = 0;
    base_test          parent_tc; // Bound by base_test::start_stim(); enables per-TC txn customization

    function new(string name = "dut_stim_base");
        this.name = name;
    endfunction

    // Per-TC transaction customization applied after every create_txn()
    // (delegates to base_test::customize_txn once bound; falls back to protocol defaults)
    protected function void apply_txn_customization(dut_txn txn);
        if (parent_tc != null) parent_tc.customize_txn(txn);
        else dut_protocol::apply_ctrl_defaults(txn);
    endfunction

    virtual function void bind_channels(
        dut_vif_t          vif,
        dut_driver         drv,
        mailbox #(dut_txn) req_mbx,
        dut_logger         log,
        int unsigned       txn_num
    );
        this.vif     = vif;
        this.drv     = drv;
        this.req_mbx = req_mbx;
        this.log     = log;
        this.txn_num = txn_num;
    endfunction

    // Send one transaction and block until Driver completes valid bus handshake
    // (Automatically recovers on mid-sim reset)
    virtual task send_txn(dut_txn txn);
        bit              aborted_by_rst;
        longint unsigned req_epoch;
        while (vif.is_reset_active()) begin
            vif.wait_reset_release();
        end

        aborted_by_rst = 1'b0;
        req_epoch      = vif.ut_epoch;
        req_mbx.put(txn);

        // Isolate disable fork inside a guard process so sibling threads (e.g. env.run()) are never killed!
        fork
            begin : wait_handshake_or_rst
                fork
                    begin
                        @(drv.item_done_ev);
                    end
                    begin
                        // Level-sensitive epoch check avoids missing zero-width reset pulses across delta cycles
                        wait (vif.ut_epoch != req_epoch);
                        aborted_by_rst = 1'b1;
                    end
                join_any
                disable fork;
            end
        join

        if (aborted_by_rst) begin
            log.warn(name, $sformatf("txn_id=%0d aborted by mid-sim async reset; waiting for release...", txn.txn_id));
            vif.wait_reset_release();
        end else begin
            sent_cnt++;
        end
    endtask

    virtual function dut_txn create_txn(int unsigned step_idx);
        dut_txn txn = new();
        if (!txn.randomize()) begin
            log.fatal(name, $sformatf("Randomization failed at step_idx=%0d", step_idx));
        end
        apply_txn_customization(txn);
        return txn;
    endfunction

    virtual task start();
        dut_txn txn;
        log.info(name, $sformatf("Starting stimulus '%s' with txn_num=%0d", name, txn_num));
        for (int unsigned i = 0; i < txn_num; i++) begin
            txn = create_txn(i);
            send_txn(txn);
        end
        log.info(name, $sformatf("Completed stimulus '%s' (valid handshakes=%0d)", name, sent_cnt));
    endtask

endclass : dut_stim_base

// -----------------------------------------------------------------------------
// Baseline Constrained-Random Stimulus
// -----------------------------------------------------------------------------
class random_stim extends dut_stim_base;
    function new(string name = "random_stim");
        super.new(name);
    endfunction
endclass : random_stim

// -----------------------------------------------------------------------------
// 1. Directed Stimulus (Deterministic Stepped Sequence)
// -----------------------------------------------------------------------------
class directed_stim extends dut_stim_base;
    function new(string name = "directed_stim");
        super.new(name);
    endfunction

    virtual function dut_txn create_txn(int unsigned step_idx);
        dut_txn txn = super.create_txn(step_idx);
        txn.idle_cycles = 0;
        // TODO [可选]: 可在此处覆盖定向测试向量表或特定寄存器配置序列
@@STIM_DIRECTED_BODY@@
        apply_txn_customization(txn);
        return txn;
    endfunction
endclass : directed_stim

// -----------------------------------------------------------------------------
// 2. Boundary Stimulus (All-0 / All-1 / Min+1 / Max-1 / Signed MinNeg & MaxPos)
// -----------------------------------------------------------------------------
// Specialize once per width, independent of the number of fields.
class dut_pattern #(int W = 1);
    typedef logic [W-1:0] word_t;
    static function word_t boundary(bit [2:0] sel, word_t original);
        case (sel)
            0: return '0;
            1: return '1;
            2: return W'(1);
            3: return '1 - W'(1);
            4: return W'(1) << (W-1);
            5: return ~(W'(1) << (W-1));
            default: return original;
        endcase
    endfunction

    static function word_t toggle(int unsigned step);
        word_t mask = W'(1) << ((step >> 1) % W);
        return step[0] ? ~mask : mask;
    endfunction
endclass

class boundary_stim extends dut_stim_base;
    function new(string name = "boundary_stim");
        super.new(name);
    endfunction

    virtual function dut_txn create_txn(int unsigned step_idx);
        dut_txn      txn = super.create_txn(step_idx);
        bit [2:0]    corner_sel;
        // Weighted corner selection: 0=All-0, 1=All-1(-1), 2=One(+1), 3=Max-1, 4=MSB(MinNeg), 5=~MSB(MaxPos), 6..7=Random
        void'(std::randomize(corner_sel) with {
            corner_sel dist { 3'd0 := 16, 3'd1 := 16, 3'd2 := 14,
                              3'd3 := 14, 3'd4 := 14, 3'd5 := 14, [3'd6:3'd7] := 12 };
        });
        txn.idle_cycles = (step_idx % 5 == 0) ? 1 : 0;
@@STIM_BOUNDARY_BODY@@
        apply_txn_customization(txn);
        return txn;
    endfunction
endclass : boundary_stim

// -----------------------------------------------------------------------------
// 3. Toggle / Walking-1 Stimulus (Rapid Bit-Toggle Coverage Closure)
// -----------------------------------------------------------------------------
class toggle_stim extends dut_stim_base;
    function new(string name = "toggle_stim");
        super.new(name);
    endfunction

    virtual function dut_txn create_txn(int unsigned step_idx);
        dut_txn txn = super.create_txn(step_idx);
        txn.idle_cycles = 0;
@@STIM_TOGGLE_BODY@@
        apply_txn_customization(txn);
        return txn;
    endfunction
endclass : toggle_stim

`endif // @@TOP_MODULE_UPPER@@_DUT_STIM_LIB_SV
