// =============================================================================
// [文件功能]: 去 case 化的轻量级用例注册表与运行时调度管理器 (dut_test_mgr)，配合抽象创建器
//            dut_test_creator、模板注册代理 dut_test_registry#(T) 与宏 `DUT_REGISTER_TEST
//            实现纯 SV 用例自注册、+TC=<name> 动态查找创建以及 +TXN_NUM=<int> 参数注入。
// [经典用法]: tb_top 仅调用 dut_test_mgr::run_test(dut_if_inst)；后续扩展任意数量的新 TC 时，
//            无需修改 tb_top.sv 或本文件，彻底消除冗长的 case-when 分支维护成本。
// [使用指南]: 框架核心调度组件，无需用户手动修改；传入未注册 +TC 名称时将自动打印可用用例列表。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_TEST_MGR_SV
`define @@TOP_MODULE_UPPER@@_DUT_TEST_MGR_SV

// Abstract Creator Interface
virtual class dut_test_creator;
    pure virtual function base_test create(string name);
endclass : dut_test_creator

// Central Testcase Manager & Plusarg Dispatcher
class dut_test_mgr;
    static dut_test_creator registry[string];

    static function bit register_test(string tc_name, dut_test_creator creator);
        registry[tc_name] = creator;
        return 1'b1;
    endfunction

    static function void print_registered_tests();
        $display("------------------------------------------------------------------------");
        $display("  Available Registered Testcases (%0d total):", registry.num());
        foreach (registry[tc_key]) begin
            $display("    - +TC=%s", tc_key);
        end
        $display("------------------------------------------------------------------------");
    endfunction

    static task automatic run_test(dut_vif_t vif, output bit pass_flag);
        string       tc_name     = "tc_sanity";
        int unsigned txn_num     = 100;
        int          txn_num_arg = 0;
        base_test    tc_inst;

        if ($value$plusargs("TC=%s", tc_name)) begin
            $display("[TEST_MGR] Selected testcase from command line: +TC=%s", tc_name);
        end else begin
            $display("[TEST_MGR] No +TC specified, defaulting to: %s", tc_name);
        end

        if ($value$plusargs("TXN_NUM=%d", txn_num_arg) && txn_num_arg > 0) begin
            txn_num = txn_num_arg;
            $display("[TEST_MGR] Runtime stimulus count override: +TXN_NUM=%0d", txn_num);
        end else begin
            $display("[TEST_MGR] Using default stimulus count: TXN_NUM=%0d", txn_num);
        end

        $display("[TEST_MGR] Runtime config: +TC=%s +TXN_NUM=%0d%s",
                 tc_name, txn_num, $test$plusargs("BYPASS_SCB") ? " +BYPASS_SCB" : "");

        if (!registry.exists(tc_name)) begin
            $error("[TEST_MGR] Unknown testcase '%s'! Not found in registry.", tc_name);
            print_registered_tests();
            pass_flag = 1'b0;
            return;
        end

        tc_inst = registry[tc_name].create(tc_name);
        tc_inst.configure(vif, txn_num);
        tc_inst.execute(pass_flag);
    endtask

endclass : dut_test_mgr

// Parameterized Auto-Registration Proxy
class dut_test_registry #(type T = base_test) extends dut_test_creator;
    local string type_name;

    function new(string type_name = "");
        this.type_name = type_name;
    endfunction

    virtual function base_test create(string name);
        T obj = new(name);
        return obj;
    endfunction

    static function dut_test_registry#(T) register_me(string tc_name);
        dut_test_registry#(T) proxy = new(tc_name);
        void'(dut_test_mgr::register_test(tc_name, proxy));
        return proxy;
    endfunction
endclass : dut_test_registry

// Self-Registration Macro for Testcase Classes
`define DUT_REGISTER_TEST(TC_TYPE) \
    typedef dut_test_registry#(TC_TYPE) type_id; \
    static local type_id m_reg_proxy = type_id::register_me(`"TC_TYPE`"); \
    virtual function string get_type_name(); \
        return `"TC_TYPE`"; \
    endfunction

`endif // @@TOP_MODULE_UPPER@@_DUT_TEST_MGR_SV
