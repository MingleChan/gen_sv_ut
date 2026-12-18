#include "core/rm_template.hpp"
#include "core/workbench/detail.hpp"

namespace svut::wb {
// The three bodies match the editable defaults in gui/patcher.py. These are
// native string constants, including the comments shown in the RM editor.
string default_code(const string& fn, const string& kind) {
    const string name = kind.empty() ? "-" : kind;
    if (fn=="calc_multicycle") return R"sv(// 指令 ')sv" + name + R"sv(' 的多拍黄金计算: win[] 为凑满的输入窗口(win[0] 为包首拍), out_beat_idx 为第几个输出拍
virtual function void calc_multicycle(string kind, const ref dut_txn win[$],
                                      int unsigned out_beat_idx, output dut_txn exp_txn);
    exp_txn = init_exp_from_in(win[0]);
    // TODO [必改]: 在此填入期望输出, 例如: exp_txn.sum_o = win[0].a_i + win[1].a_i;
    // 注意: 对于需要校验的输出信号, 需将对应的 check 信号置 1, 例如: exp_txn.check_sum_o = 1'b1;
endfunction)sv";
    if (fn=="calc_pipe_expected") return R"sv(// 指令 ')sv" + name + R"sv(' 的单拍多输出黄金计算: out_beat_idx (0..B-1) 对应指令表 out_lat 的第几个输出拍
virtual function void calc_pipe_expected(dut_txn in_txn, int unsigned out_beat_idx, ref dut_txn exp_txn);
    exp_txn = init_exp_from_in(in_txn);
    // TODO [必改]: 按 out_beat_idx 分别填入各输出拍的期望输出
    // 注意: 对于需要校验的输出信号, 需将对应的 check 信号置 1, 例如: exp_txn.check_result_o = 1'b1;
    case (out_beat_idx)
        0: begin
            // 第 1 个输出拍的期望输出与 check 置 1
        end
        default: begin
            // 后续输出拍的期望输出与 check 置 1
        end
    endcase
endfunction)sv";
    return R"sv(// 指令 ')sv" + name + R"sv(' 的单笔黄金计算: 由输入事务 in_txn 计算期望输出 exp_txn
virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);
    exp_txn = init_exp_from_in(in_txn);
    // TODO [必改]: 在此填入期望输出, 例如: exp_txn.result_o = in_txn.a_i + in_txn.b_i;
    // 注意: 对于需要校验的输出信号, 需将对应的 check 信号置 1, 例如: exp_txn.check_result_o = 1'b1;
endfunction)sv";
}
} // namespace svut::wb

namespace svut {
std::string rm_template(const std::string& instructions, const std::string& testcase) {
    const auto row=wb::J::parse(testcase);
    const auto kind=wb::val(row,"kind");
    const auto meta=row.value("meta",wb::J::object());
    auto fn=wb::val(meta,"rm_fn");
    if (fn.empty()) {
        const auto models=wb::models(wb::J::parse(instructions),false);
        if (!kind.empty() && !models.contains(kind)) wb::fail("Invalid instruction: "+kind);
        fn=kind.empty()?wb::Model{}.fn:models.at(kind).fn;
    }
    return wb::default_code(fn,kind);
}
}
