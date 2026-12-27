# 时序预览测试记录

## P01

[无参数测试](../../../native/tests/timing_preview.cpp) 使用 QApplication、Qt Widgets 和 Qt Test，启动前设置 `QT_QPA_PLATFORM=offscreen`。与 `svut_desktop`、`Qt6::Test` 链接即可。逐拍期望直接写在用例中，每个点核对接受文字、窗口位置、输出索引列表、NBA 示例列表和过早标记，再用方向键核对当前拍及无障碍描述。没有从待测逻辑生成期望。

### 手写轨迹

每格依次给出输入、计划输出、沿后 NBA 示例。首、首尾表示默认接受并开窗，自定首表示只假定开窗。空格位用 · 表示，不推断无效电平。数字为从 0 起的配置索引。整格 — 表示三项全空，未列的拍标为 /。

|用例|N 与延迟|T0|T1|T2|T3|T4|T5|T6|
|---|---|---|---|---|---|---|---|---|
|COMB|1，0|首尾 / 0 / ·|—|—|/|/|/|/|
|PIPE|1，2|首尾 / · / ·|· / · / 0|· / 0 / ·|—|/|/|/|
|MULTI|3，2 4|首 / · / ·|中 / · / 0|尾 / 0 / ·|· / · / 1|· / 1 / ·|—|—|
|ONE_TO_MANY|1，2, 4|首尾 / · / ·|· / · / 0|· / 0 / ·|· / · / 1|· / 1 / ·|—|/|
|REORDER|1，4 2,2|首尾 / · / ·|· / · / 1+2|· / 1+2 / ·|· / · / 0|· / 0 / ·|—|/|
|CUSTOM|3，0 1 2|自定首 / 0 / 1|中 / 1 / 2|尾 / 2 / ·|—|/|/|/|
|LEGACY|0，2|首 / · / ·|· / · / 0|· / 0 / ·|—|/|/|/|
|DEFAULT|均空|首尾 / 0 / ·|—|/|/|/|/|/|

CUSTOM 的条件为 `beat.start`，T0、T1 均早于尾拍，T2 解除警告。MULTI 额外核对 T6 为空，防止第二个延迟被累加。REORDER 防止排序重编号或同拍去重。

### 独立复跑

在仓库根目录使用本机工具。下列命令只在新临时目录落出二进制及可选截图。独立链接时丢弃 studio.cpp 中未引用的其他页面代码。

```bash
source /tmp/svenv
out=$(mktemp -d /tmp/svut-p01.XXXXXX)
qt=/tmp/qt/usr/include/x86_64-linux-gnu/qt6
g++ -std=c++20 -fPIC -ffunction-sections -fdata-sections -Wall -Wextra -Wpedantic \
  -DQT_WIDGETS_LIB -DQT_GUI_LIB -DQT_CORE_LIB -Inative -I/tmp/qt/usr/include \
  -I"$qt" -I"$qt/QtWidgets" -I"$qt/QtGui" -I"$qt/QtCore" -I"$qt/QtTest" \
  native/gui/studio.cpp native/tests/timing_preview.cpp -Wl,--gc-sections \
  -L/tmp/qt/usr/lib/x86_64-linux-gnu -lQt6Widgets -lQt6Gui -lQt6Test -lQt6Core \
  -o "$out/timing_preview"
"$out/timing_preview"
for scale in 1 1.25 1.5; do
  QT_SCALE_FACTOR=$scale SVUT_TIMING_SHOTS="$out/缩放 $scale" "$out/timing_preview"
done
```

### 实测

Linux、GCC 14.2.0、Qt 6.8.2。无截图及三个缩放率均退出 0，每轮八组依次通过 3、4、7、6、6、4、4、2 个点，共 36 点，末行 `P01 boundaries and navigation OK`。未设置 `SVUT_TIMING_SHOTS` 时只抓取内存图。设置后创建目录并写入 comb、pipe、multi、narrow、early、limit 六张同名 PNG，重复使用目录会覆盖同名图。以已有可执行文件作为目录时首张保存检查失败，退出 1。

- 负例分别把 `-1`、`+2`、`1.5`、`x`、`2147483648` 用作输入拍数和第二项延迟。十例均出现对应错误，无残留首拍、计划输出或 NBA。空选择清空轨迹。
- 在临时编译输入中仅将 PIPE 配置的延迟由 2 改成 1，保持手写期望。程序退出 1，报告 `Mismatch "PIPE" T 0`，预期 NBA 为空，实际为 #0。该反例未写回仓库。
- 最大值案例用 End、右键到 T2147483647，左移得到 T2147483646 尾拍和 #0 的 NBA 示例。还覆盖 Home、翻页、点击、拖动不改配置和焦点。人工查看 720×185 浅色和 320×135 深色图。初版窄图只显示四列，调整后 T0 至 T4 同屏，选择 T4 后点击首列能回到 T0。

### 两拍 RTL 抽查

临时 Icarus 12.0 测试台实例化原始 [demo_alu.sv](../../../examples/demo_alu.sv)，默认 W=16。时钟周期 10 ns，先复位一拍，下降沿解除复位，T0 送 valid=1、opcode=0、3+4，随后下降沿置 valid 和数据为零。以 1 ps 精度在各上升沿前后各 1 ps 检查 `valid_o/result_o`，仿真退出 0。

|采样|T0|T1|T2|T3|
|---|---|---|---|---|
|沿前|0/0|0/0|1/7|0/0|
|沿后|0/0|1/7|0/0|0/0|

这项抽查只核对示例 RTL 的寄存更新，未执行 clocking block、完整类台或任意用户工程。独立 Qt 测试不依赖 Icarus。

### 主审返工 · 延迟分隔符

新增七个边界输入。用原组件运行新增断言，首例 `,2 4` 未显示“多输出 2 / 4”，退出 1。修复后用同一测试对象重新链接，离屏运行输出 `P01 latency separators OK`，退出 0。

|输入（转义符表示实际空白）|实测|
|---|---|
|`,2 4`、`2 4,`、`,,2, ,\t4,, `|T0 无输出，T2 为 #0，T4 为 #1|
|`,`、`,,,`、` \t, ,\n,`|说明显示输出延迟 0，T0 仅一个 #0，没有 NBA 示例，T1 无输出|
|`,2,,x,`|报输出延迟错误，T2 无残留输出|
