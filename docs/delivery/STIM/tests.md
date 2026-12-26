# STIM 测试记录

基线 `05fe9f5`，Linux x86_64，GCC 14.2.0，Python 3.12.14，集成程序 `/tmp/build/svut` 版本 0.1.0-dev。Icarus Verilog 与 vvp 均为 12.0，pyslang 12.3.0。使用共享构建的子命令验收，无独立 main。回归用标准库 unittest，各例在临时目录执行，子进程限时 20 秒。以下命令均从同一环境执行。

```sh
cd /workspace/gen_sv_ut
source /tmp/svenv
g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -Inative -fsyntax-only native/core/scenario.cpp
python3 native/tests/scenario_test.py /tmp/build/svut S01 S02 S03
python3 native/tests/scenario_test.py /tmp/build/svut S04
```

实测语法检查退出 0。前组 11 项 OK，后组 4 项 OK。省略编号可一次运行全部。按编号单跑只需把脚本最后的参数改为对应编号。未运行全量构建或全项目 CTest。

## S01　位宽和模式

命令 `python3 native/tests/scenario_test.py /tmp/build/svut S01`，对应首组的 2 项。

|用例|输入与期望|实际证据|
|---|---|---|
|test_all_widths|遍历 W=1..256。以 Python 任意精度整数独立生成零、全 1、signed 两端、两种交替、每个 walking 位置及一次回绕，按位移拼字比较|通过，32896 个不同宽度与位置组合及 256 次回绕，共 33920 行逐字节一致|
|test_invalid_patterns_widths|0、257、负数、小数、超 32 位宽度和 walk2、signed、altz 均应退出 2，无输出|8 项输入全部拒绝，错误模式含 unknown pattern|

限制为 CLI 通过编译器调用模式函数。最终集成回归没有直接传入超范围的 C++ position，CLI walking 自动回绕。

## S02　编译、计数和随机

命令 `python3 native/tests/scenario_test.py /tmp/build/svut S02`，对应首组的 6 项。

|用例|期望|实测|
|---|---|---|
|test_timing|W=3，CRLF、注释、重复、行内和独立 idle、无效非零载荷、复位与有效同拍，逐拍值应与手算一致|通过，13 拍十进制整字为 256、256、221、0、0、221、0、0、1、0、0、384、184|
|test_random|W=256，最大 64 位 seed，换字段顺序不改变数据，换 seed 为 0 应改变样本。以 72 次 64 位采样交叉核对 opcode 和双输入顺序，插入 idle 不推进随机流|通过，8 个不同的宽字均与重组结果相符，插入气泡后为 16 拍|
|test_bad_fields|错键、重键、缺值、非法控制位或进制、负数、表达式、超长操作数、空输入、NUL 等应退出 2|通过，23 个错误行均指向 line 3，另 5 个空或非法文件被拒绝，无产物|
|test_arguments|帮助成功，漏路径、空选项、重复选项、超范围 seed、未知选项和多余位置参数拒绝|通过，帮助含 Usage，12 条非法命令退出 2|
|test_cycle_budget|W=256 恰好 65536 拍应成功，单项超限、重复乘空拍超限、跨行累加超限和整数溢出拒绝|通过，8519680 字节与预期全零向量相同，6 条越界用例退出 2|
|test_input_budget|1 MiB 文件和 4096 字节有效语句恰好通过，分别再增 1 字节应失败|通过，合法输出 200000001，错误分别含 1 MiB 和 4096|

资源测试覆盖逻辑上限，未测系统内存耗尽、异常终止和多平台随机序列。

## S03　格式与文件行为

命令 `python3 native/tests/scenario_test.py /tmp/build/svut S03`，对应首组的 3 项。手动复现如下，保留 d 供 S04 使用。

```sh
d=$(mktemp -d)
/tmp/build/svut scenario examples/scenarios/demo_alu.stim -o "$d/replay.memh" --width 16 --seed 1
cmp examples/scenarios/demo_alu.memh "$d/replay.memh"
sha256sum "$d/replay.memh"
```

|用例|期望|实测|
|---|---|---|
|test_literal_boundaries|16 种宽度含 1、3、64、65、255、256，十进制、十六进制、二进制最大值正确，最大值加一即使在 valid=0 也须拒绝|通过，32 行与整数移位打包一致，48 个越界字面量退出 2|
|test_example|默认和显式 W=16、seed=1 两次编译与样例一致|通过，CLI 输出 cycles=25 width=16 seed=1，cmp 退出 0|
|test_file_failures|缺输入、源文件同名、输出已存在、目标目录、父目录缺失应退出 1|通过，5 例返回 1，原输入与已有输出内容保持不变|

样例 SHA-256 为 `b8f004f461fd51ea6602c28b0a13094d0393936ab3d9aa4b5e9c9e6d3511a59d`。未注入磁盘写满或 close 失败。

## S04　示例实仿和反例

命令 `python3 native/tests/scenario_test.py /tmp/build/svut S04`。单次实仿复用 S03 输出。

```sh
iverilog -g2012 -Wall -s scenario_tb -o "$d/replay.vvp" examples/demo_alu.sv examples/scenarios/scenario_tb.sv
vvp "$d/replay.vvp" "+MEM=$d/replay.memh" +N=25
```

|用例|期望|实测|
|---|---|---|
|test_real_alu|1、3、16、65、256 位真实 DUT 均应按样例完成，复位优先、连续有效、气泡、末拍排空|5 次 vvp 均退出 0，除 W 外统计与下方原始行一致|
|test_empty_pipeline_and_drain|单拍 reset、单拍无效且非零、单拍溢出加法分别应核对 0、0、1 笔|通过，分别统计 1 个复位、1 个气泡、1 个有效且 checked=1|
|test_bad_memh|缺 +MEM、文件不存在、空文件、未知位、短行、长行、非零填充、拍数不符须失败|8 例 vvp 均退出 1，命中相应原因|
|test_fault_detection|临时副本注入复位错误、提前有效、气泡粘连、进位丢失、XOR 改 OR，须由仿真检出|5 个副本均编译成功，运行均退出 1，无 PASS。原始 DUT 未改动|

实仿证据按上述顺序摘录如下。

```text
PASS W=16 cycles=25 reset=3 valid=14 bubble=8 flushed=1 checked=13
reset mismatch beat=1
valid mismatch beat=3 got=1 expected=0
valid mismatch beat=6 got=1 expected=0
data mismatch beat=4 got=00000 expected=10000
data mismatch beat=25 got=05bff expected=059bf
```

另作静态检查，以下输出为 `12.3.0 0`，仅代表编译诊断数。上表运行结果来自 Icarus 和 vvp。

```sh
python3 - <<'PY'
import pyslang as p
c = p.ast.Compilation()
c.addSyntaxTree(p.syntax.SyntaxTree.fromFiles(['examples/demo_alu.sv', 'examples/scenarios/scenario_tb.sv']))
print(p.__version__, len(c.getAllDiagnostics()))
PY
```

限制为 Icarus 12.0 的五种宽度和指定 DUT。未实测商用仿真器、所有宽度的 RTL 或其他模板生成的完整验证环境。
