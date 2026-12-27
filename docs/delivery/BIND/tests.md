# BIND 测试记录

本轮在 Debian 13 x86_64、GCC 14.2.0、Python 3.12.14 下运行。使用临时原生入口，仅把 bind 参数交给新函数。测试建工程时由该入口转交已有 `/tmp/build/svut`。未改项目 main、CMake 或构建配置。

### 复现本次测试的命令

```bash
cd /workspace/gen_sv_ut
source /tmp/svenv
d=$(mktemp -d)
cat > "$d/main.cpp" <<'CPP'
#include "core/bind.hpp"
#include <unistd.h>
int main(int argc,char** argv) {
    if (argc>1 && std::string(argv[1])=="bind")
        return svut::bind_cli({argv+1,argv+argc});
    execv("/tmp/build/svut",argv);
    return 127;
}
CPP
g++ -std=c++20 -I native -Wall -Wextra -Wpedantic -Werror "$d/main.cpp" native/core/bind.cpp -o "$d/svut"
python3 -B native/tests/bind_test.py "$d/svut"
```

严格告警编译成功。完整回归实测 `Ran 10 tests`、`OK`。其中 I02 四组，I03 五组，公共参数和坏状态一组。集成后 [bind_test.py](../../../native/tests/bind_test.py) 可直接接受包含 bind 子命令的 svut 路径，本轮未把临时分发结果算作正式 CLI 接入验收。

[回归夹具](../../../native/tests/bind_test.py) 先生成包含 27 个端口的 dual 工程，输出目录含中文与空格，随后将临时源 RTL 换成非 SV 文本。所有 bind 调用依然只依据状态文件。每次调用前后比较临时目录内容、文件 SHA-256 和纳秒修改时间，成功与失败路径均未发现写入。另用小型 JSON 快照覆盖生成样例以外的命名与无效输入。测试本身的手工配置和夹具文件均位于临时目录。

## I02 时钟复位确认

```bash
python3 -B native/tests/bind_test.py "$d/svut" -k i02
```

分组实测 4 组全部通过。以下逐例列出期望和结果。

| 测试 | 期望 | 实测 |
|---|---|---|
| multiple_clocks | 同时有 clk_a、clk_b，生成时的选择不得消除歧义 | 候选顺序 clk_a、clk_b，来源 state、name。status=ambiguous，selected=null，requires_confirmation=true。debug_clk 为两位，out_clk 为输出，均未进入候选 |
| multiple_clocks 复位 | rst_n 提示低有效并说明来源 | reset 为 suggested，polarity=low，polarity_source=name。时钟候选 edge=posedge，edge_source=template_default |
| timing_sources | 非惯用时钟名、两个复位、无物理引脚和同名跨角色 | tick 仅由状态提示。reset 为 high/default，rst_ni 为 low/name，两项并存不选。未知宽度 clk 与 inout rst_n 均为 missing。clk_rst 双角色均为 ambiguous |
| save_restore | 指定 clk_b 下降沿，rst_n 反向覆盖为高有效，保存后重读 | 两项均为 confirmed，来源 user。完整报告与 bindings 子对象均可复读，未传覆盖时恢复原歧义。手选 start 未填沿时沿来源仍为 template_default |
| reject | 不能绑定不存在、输出、多位、未知宽度和双向端口 | absent、out_clk、debug_clk、opaque、pad 均退出 2，标准输出为空 |
| reject 配置 | 非法沿/极性、同一端口两用、版本或模块不符、空对象类型、拼错键、重复键、坏 JSON 均应拒绝 | 10 项均退出 2，有 bind 错误诊断，未输出伪成功报告 |

公共组 test_bad_args_or_state 还验证了缺少工程、缺少覆盖参数、未知选项、缺文件和缺目录。空状态、重复 dut 键、非数组端口、方向矛盾均被拒绝。帮助正常返回 0。

### 保存与恢复证据

另在一份临时 dual 工程中按 [设计文档](design.md) 的示例填写覆盖，手工测试使用的 JSON 省略可选 schema 和 module。以下变量 demo 和 manual.json 是本次临时工程与覆盖文件。

```bash
"$d/svut" bind "$d/demo" > "$d/unconfirmed.json"
"$d/svut" bind "$d/demo" --bindings "$d/unconfirmed.json" > "$d/again.json"
cmp "$d/unconfirmed.json" "$d/again.json"
"$d/svut" bind "$d/demo" --bindings "$d/manual.json" > "$d/confirmed.json"
"$d/svut" bind "$d/demo" --bindings "$d/confirmed.json" > "$d/replayed.json"
cmp "$d/confirmed.json" "$d/replayed.json"
```

两次 cmp 均退出 0。已确认报告和重放报告的 SHA-256 同为 `6108dc40d7a6e4c524c39ae4612545e653119fbf6e2fd8f6268ba3042fa7cc79`。原状态文件前后均为 `312d2090ca0fa12588138ff8c4798583c5cba824f8ac5afc4ee43baca51ca0b4`，覆盖文件前后均为 `6d41cbca96860acab8eafed6689a7502eba1b1951cf9013fa4fb1d0fad52b2f5`。这些摘要对应本次文件字节，新工程的路径和创建时间可能不同。

## I03 信号用途分组

```bash
python3 -B native/tests/bind_test.py "$d/svut" -k i03
```

分组实测 5 组全部通过。

| 测试 | 期望 | 实测 |
|---|---|---|
| grouping 两路 | a 输入流、b 输出流独立，ready 方向相反 | a 组为 a_valid_i、a_ready_o、a_opcode_i、a_data_i。b 组为 b_valid_o、b_ready_i、b_payload_o，未混入输出侧 b_opcode_o |
| grouping 方向 | 同向 ready、反向数据、逻辑方向冲突、伪匹配和宽 valid 不自动绑定 | c_ready_i、c_data_o、in_valid、out_valid、invalid_i、d_valid_i 等保留 unknown 且无通道。c 组 ready 为 null |
| grouping 宽度 | 保留所有端口，已知值可计算，未知值不降为一位 | 27 个端口均保留。参数 W 得到 17 位，多维打包为 32 位，int 为 32 位。mystery、opaque、scratch 均为 null/unresolved，opaque 保留 input foo_t opaque |
| names_and_ranges | AXI Stream、驼峰、控制词优先和数字通道；大范围、重复握手不武断选择 | s_axis 与 m_axis 独立，data_valid 被识别为 valid，0 和 1 各配自身 ready。升序范围 16 位，byte 为 8 位，超大宽度与自定义类型为 null。rd_valid 与 rd_vld 冲突，rd_ready 也未绑定 |
| stream_directions | 编号流和通用双向流不混组 | 精确得到 s0、s1、in、out、input、output 六组。data_a_i 和 data_b_i 归通用输入，result_o 归通用输出 |
| override | 手工分组及撤销可恢复，未识别类型保留 | start、grant、code、opaque 组成 user0，来源 user。opaque 仍为 null。a_ready_o 撤销后 a 组 ready 为空，重新加载 bindings 得到相同结果 |
| reject | 未知端口、非法角色、inout、总线或未知宽度握手、输出 opcode、同向 ready、坏通道、重复 valid、覆盖位宽、时钟和流角色冲突 | 11 项均退出 2，未写工程及覆盖文件 |

本轮验证聚焦状态分析，未做 RTL 语法、波形、时序或商业工具验收。
