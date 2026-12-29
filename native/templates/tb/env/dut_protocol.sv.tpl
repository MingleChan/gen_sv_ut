// [文件功能]: 模块 @@TOP_MODULE@@ 的集中式协议适配文件 (dut_protocol)，统一收口控制信号默认值、
//            输入/输出有效握手判定条件与**声明式指令表**（一张表集中配置全部指令的数值维度）。
// [经典用法]: 用户只需修改本文件与 dut_rm.sv 即可完成协议适配，无需改动 dut_if / dut_driver /
//            dut_monitor / dut_stim_lib 等底层组件（信号约定：drv_cb 只写，mon_cb 只读）。
// [使用指南]: 1. 纯组合逻辑或无物理 valid 握手的单指令模块保持默认实现即可直接运行；
//            2. 含自定义握手引脚的模块，按下方 [必改] 钩子填入实际端口名；
//            3. 混合多类指令时只需两步：填一张指令表（钩子 1）+ 各指令 vld 包首判定（钩子 2），
//               再在 TC 的 build() 中用 env.add_rm(rm, '{"kind"}) 一行声明 kind→RM 对应。
`ifndef @@TOP_MODULE_UPPER@@_DUT_PROTOCOL_SV
`define @@TOP_MODULE_UPPER@@_DUT_PROTOCOL_SV

class dut_protocol;

@@IF ELASTIC@@    // P08 generated protocol: @@P08_MODE@@. A response is associated with a
    // physical request accepting edge, not with a fixed out_lat prediction.
    static function string elastic_mode(); return "@@P08_MODE@@"; endfunction
    static function string request_valid_port(); return "@@P08_REQ_V@@"; endfunction
    static function string request_ready_port(); return "@@P08_REQ_R@@"; endfunction
    static function string response_valid_port(); return "@@P08_RSP_V@@"; endfunction
    static function string response_ready_port(); return "@@P08_RSP_R@@"; endfunction

@@ENDIF@@    // 1. 声明式指令表：一行一条指令，集中全部数值维度【多指令时必改】
    //      name       : 指令类型名（= RM 期望/monitor 实际的 scb 比对通道名）
    //      in_beats   : N 采样窗口拍数（含 vld 首拍；1 = 单拍指令；0 = 跟随 dut_rm_multicycle 构造拍数）
    //      out_lat    : 每个输出拍各自的延迟列表 —— 第 b 个元素 = 包首拍 -> 该 ACT 输出拍的延迟拍数；
    //                   列表长度即单指令输出拍数 B（RM 逐拍发射 B 份期望，与 monitor 位置窗口逐拍对齐）；
    //                   多拍输出允许间距不等（如 '{2, 5} 表示第 2 个输出比第 1 个晚 3 拍）
    typedef struct {
        string       name;
        int unsigned in_beats;
        int unsigned out_lat[$];  // 每输出拍延迟列表，length() = B
    } instr_cfg_t;

    static function void get_instruction_table(ref instr_cfg_t tbl[$]);
        // TODO [必改]: 配置声明式指令表 tbl（指令名 name / 输入拍数 in_beats / 各输出拍延迟列表 out_lat，如 '{"A", 1, '{1}}）
        //   1) comb 类      : N=1, out_lat='{0}          当拍输出           -> TC 中配 dut_rm_comb
        //   2) pipe 类      : N=1, out_lat='{M}          包首后 M 拍单输出   -> TC 中配 dut_rm_pipe
        //   3) multicycle 类: N=K 拼包拍数, out_lat 单值或多值多拍输出      -> TC 中配 dut_rm_multicycle
        // tbl = '{
        //     // name          N   out_lat
        //     '{"comb_add",    1,  '{0}},      // comb 样例: 单拍输入, 当拍输出
        //     '{"pipe_mac",    1,  '{2}},      // pipe 样例: 单拍输入, 包首后 2 拍输出 1 拍
        //     '{"pkt_sum",     4,  '{3}},      // multicycle 样例: 4 拍拼包, 包首后 3 拍输出 1 拍
        //     '{"pkt_multi",   3,  '{2, 5}}    // multicycle 多拍输出样例: 3 拍拼包, 两输出拍分别在包首后 2/5 拍
        // };
        // (对应 TC: env.add_rm(comb_rm, '{"comb_add"}); env.add_rm(pipe_rm, '{"pipe_mac"}); ...)
        tbl = '{ '{"default", 0, '{0}} };  // 单指令默认: N=0 跟随 multicycle 构造拍数, 当拍输出
    endfunction

    // 2. 指令类型判定（各指令看各的 vld 端口；同拍允许多个 kind 同时成立）【多指令时必改】
    static function bit is_kind_head(string kind, dut_txn beat);
        // TODO [必改]: 配置各指令包首拍判定条件（默认按有效输入拍触发 default）
        // case (kind)
        //     "A": return (beat.a_vld_i === 1'b1);
        //     "B": return (beat.b_vld_i === 1'b1);
        //     default: return 1'b0;
        // endcase
        return kind == "default" && beat.beat_valid;
    endfunction

    // 3. 控制信号默认工作态规整（自动作用于随机、定向、边界、翻转等全部激励）
    // 可选物理输出检查：在下方 protocol0 用户区内加入一行（端口改为实际的单比特输出）：
    // `define @@TOP_MODULE_UPPER@@_SVUT_OUT_VALID valid_o
    // 这是编译期绑定，无需调用 apply_ctrl_defaults。未定义时不引用任何 valid 端口。
    static function void apply_ctrl_defaults(dut_txn txn);
@@IF ELASTIC@@@@P08_CTRL_DEFAULTS@@
@@ENDIF@@        // USER_CODE_BEGIN: protocol0
        // TODO [可选]: 若输入端口含 valid / en 等全局固定控制信号，可在此设置默认工作电平（也可在各用例 customize_txn() 中按用例覆盖）
        // 参考写法:
        // txn.valid_i     = 1'b1;
        // USER_CODE_END: protocol0
    endfunction

    // 4. 输入侧有效握手判定（仅在数据真正被 DUT 接收的有效拍返回 1'b1）
    static function bit is_in_handshake(dut_vif_t vif);
        // TODO [必改]: 若有输入有效/握手信号，请在默认 ut_slot_active 条件后以 && 追加（如 && (vif.mon_cb.valid_i === 1'b1)）
        return (vif.mon_cb.ut_slot_active === 1'b1);
    endfunction

    // 5. 输出侧有效握手判定（auto_out_fire 由 monitor 按 kind 输出位置窗口自动 OR 计算得出）
    static function bit is_out_handshake(dut_vif_t vif, bit auto_out_fire);
        // TODO [可选]: 默认由指令表 out_lat 自动推导 auto_out_fire；若 DUT 有物理输出 valid 信号且需额外门控可改为 auto_out_fire && (vif.mon_cb.valid_o === 1'b1)
        return auto_out_fire;
    endfunction

    // 物理 valid 独立于 is_out_handshake；包括无到期窗口的空拍和排空拍。
    // 只绑定一个普通标识符。名称和四态读值共用同一绑定，避免日志与实际引脚不符。
    static function string physical_valid_field();
`ifdef @@TOP_MODULE_UPPER@@_SVUT_OUT_VALID
`define @@TOP_MODULE_UPPER@@_SVUT_PORT_NAME(port) `"port`"
        return `@@TOP_MODULE_UPPER@@_SVUT_PORT_NAME(`@@TOP_MODULE_UPPER@@_SVUT_OUT_VALID);
`undef @@TOP_MODULE_UPPER@@_SVUT_PORT_NAME
`else
        return "";
`endif
    endfunction

    static function logic physical_out_valid(dut_vif_t vif);
`ifdef @@TOP_MODULE_UPPER@@_SVUT_OUT_VALID
        if ($bits(vif.mon_cb.`@@TOP_MODULE_UPPER@@_SVUT_OUT_VALID) != 1)
            $fatal(1, "Physical valid binding requires a single bit");
        return vif.mon_cb.`@@TOP_MODULE_UPPER@@_SVUT_OUT_VALID;
`undef @@TOP_MODULE_UPPER@@_SVUT_OUT_VALID
`else
        return 1'b0;
`endif
    endfunction

    // 6. 派生访问器（由指令表自动推导，monitor / RM 内部调用，一般无需修改）
    // 指令名列表（表驱动；空表兜底为单指令 "default"）
    static function void get_instruction_kinds(ref string kinds[$]);
        instr_cfg_t tbl[$];
        get_instruction_table(tbl);
        kinds.delete();
        if (tbl.size() == 0) begin
            kinds.push_back("default");
        end else begin
            foreach (tbl[i]) kinds.push_back(tbl[i].name);
        end
    endfunction

    // 指定 kind 的表项（无命中时兜底为单指令默认行为；out_lat 空列表归一化为 '{0} 单拍当拍输出）
    // 调用方直接取 .in_beats（N 采样窗口拍数）或 .out_lat（每输出拍延迟列表，length() = B）
    static function instr_cfg_t get_instr_cfg(string kind);
        static instr_cfg_t cache[string];
        instr_cfg_t tbl[$];
        if (!cache.exists(kind)) begin
            get_instruction_table(tbl);
            foreach (tbl[i]) begin
                if (!tbl[i].out_lat.size()) tbl[i].out_lat = '{0};
                cache[tbl[i].name] = tbl[i];
            end
            if (!cache.exists(kind)) cache[kind] = '{kind, 0, '{0}};
        end
        return cache[kind];
    endfunction

    // 返回该包首拍所属的指令 kind（遍历指令表按 vld 判定，无命中返回 ""）
    static function string get_beat_kind(dut_txn beat);
        static string kinds[$];
        if (!kinds.size()) get_instruction_kinds(kinds);
        foreach (kinds[i]) begin
            if (is_kind_head(kinds[i], beat)) return kinds[i];
        end
        return "";
    endfunction

endclass : dut_protocol

`endif // @@TOP_MODULE_UPPER@@_DUT_PROTOCOL_SV
