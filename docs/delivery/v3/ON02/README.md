# ON02 · 自有 RTL 表格检查

本功能复用提前交付的表格编译器和输入窗口。使用新工作台时可先看 [导入、检查和修复示例](../../../V3_QUICKSTART.md)。验收记录见 [真实 DUT](../evidence/ON02/ON02-01/acceptance.md) 和 [无效输入](../evidence/ON02/ON02-02/acceptance.md)。

## 从 Studio 试用

1. 在已有的统一工程中打开 **用例与检查 › 测试用例 › 输入与期望**。工程要求真实时钟、复位、一位输入有效和一位输出有效，使用固定延迟。若从示例开始，选择 [top.f](../../../../native/tests/fixtures/on02/top.f)，顶层填 sat_add13，时钟 clk 上升沿，复位 rst_n 低有效。
2. 确认输入有效 in_valid、输出有效 out_valid、延迟 2 拍。从第一行输入的第一格粘贴下面四列。依次是 in_valid、a、b 和 result 的独立期望。

~~~text
1	1	2	3
1	4095	1	4095
1	-4096	-1	-4096
1	-3	2	-1
~~~

3. 核对掩码 0x1fff，点 **预览 → 运行检查**。预览只准备当前表格，**保存** 才会把此工程的单份表格写到 svut.table.json。关闭后重新进入即可恢复。文件发生并发变化时拒绝覆盖。
4. 正常版应检 4、已检 4，结果为 LIMITED 冒烟通过。测试在临时副本中把饱和改为回绕，首错是事务 2、拍 3、result，期望 4095，实际 -4096。原始十六进制是 0fff 与 1000。第 3 笔也应出现差异。

## 约定与边界

- 第一行对应输入拍 0。采样沿之后等非阻塞赋值更新，输入拍加延迟得到比较拍。最后一次到期后再观察两拍。输入有效为 0 时照常驱动输入数据，期望留空。
- 数据列按位宽解读，S 表示有符号，U 表示无符号。十进制不得越界，0x 表示原始位模式。掩码按输出固定，置 1 的位参与比较，禁止全零。数据之外单独检查有效信号时序。所有数据输出都要给出期望，空检查不授予通过。
- 单表最多 1024 拍、128 个非时钟复位端口、16384 个单元格，端口宽度为 1–256 位。比较延迟 0–1024 拍。沿用 E04 单域 Icarus 12.0 和参数、来源、依赖核验。暂不支持弹性握手、外设适配、inout 和多时钟。未运行正式类测试台、SVA 或商用覆盖率，不能用于正式签核。
- 同一接口允许复用独立输入表。端口、位宽、有符号性或参数变化须重审。无效旧文件会阻止载入，先保留副本并移出工程根目录再新建。每次运行另核对工程和表格摘要，不沿用旧结果。
- 入口归属“用例与检查”，复用 check.table 和同一表格窗口。全局摘要与原件复核见 [ON04](../ON04/README.md)，历史父子记录和热复测见 [ON05](../ON05/README.md)。下文的早期定向数据保留当时的测试范围。

## 复现

从仓库根目录执行，确保 PATH 包含 iverilog 和 vvp，Qt 有 Widgets、Concurrent 与 Test。

~~~bash
cmake -S . -B build-on02 -DSVUT_GUI=ON -DSVUT_CLASS_BENCH=OFF
cmake --build build-on02 --target svut_studio table_check_ui_test -j2
ctest --test-dir build-on02 -R '^table_check_(contract|ui)$' -V --no-tests=error
~~~

已保存表格也可以在命令行复现。以下 PROJECT 代表工程根目录，EMPTY_DIR 须为工程外已存在的空目录。

~~~bash
svut backend table-layout PROJECT
svut backend quick PROJECT --profile table --table PROJECT/svut.table.json --evidence EMPTY_DIR
~~~

table-layout 返回接口摘要和列定义。表格文件采用 svut.table.v1，输入有效为字符串 0 或 1。命令行和 GUI 经同一表格校验与轻跑后端。证据目录保存生成的检查台、日志、旁证和波形。

## 回归范围

- table_check_contract 用双层 .f 创建工程，真实编译和仿真正常、回绕、漏发、错拍、空拍、掩码内外未知值等场景。另测空表、无有效拍、越界、缺期望、全零掩码和接口变更。验证独立审计不会升级资格。
- table_check_ui 从命令行创建测试工程，通过 Qt 点击导航和可见控件，粘贴独立预期，保存、重开、预览、运行。检查首错与越界修改后旧结果失效。可设 SVUT_ON02_SCREENSHOTS 指向已存在的输出目录保存两张界面截图。
- 这两项测试不替代完整图形导入、真实设计师计时、商用工具现场验收或整个 v3 回归。

## 本次定向实测

被测提交 `990052ef6dba3f4079f339fb158c376fae0a2ded`。Debian 13、GCC 14.2、Qt 6.8.2 offscreen、Icarus Verilog 12.0。GUI 构建使用临时预编译头加速，未改变仓库默认编译设置。17 项定向 CTest 全部通过，另在关闭 GUI 的配置下核对测试登记通过。没有执行全部 CTest 或现场验收。

[17 项定向测试结果](../evidence/ON02/ctest.txt) · [正常与故障观测摘录](../evidence/ON02/ON02-01/observations.txt) · [负例测试输出](../evidence/ON02/ON02-02/observations.txt)

![正常版四笔通过](../evidence/ON02/ON02-01/on02-normal.png)

![回绕版第二笔首错](../evidence/ON02/ON02-01/on02-fault.png)
