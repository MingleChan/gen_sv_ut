# 场景编辑器测试

## S08 离屏复测

[测试程序](../../../native/tests/scenario_editor.cpp) 的第一个参数是可执行文件 svut，第二个参数是仓库根目录。程序启动 Qt 离屏对话框，通过实际控件、剪贴板和 Qt 文件选择器读写临时目录，使用传入的 CLI 另行编译。

### 独立构建与取证

以下命令适用于本次 Linux 工作区。使用已构建的 CLI，测试程序单独用 g++ 构建。

```bash
cd /workspace/gen_sv_ut
source /tmp/svenv
export PKG_CONFIG_PATH=/tmp/qt/usr/lib/x86_64-linux-gnu/pkgconfig
out=$(mktemp -d)
g++ -std=c++20 -Wall -Wextra -Wpedantic -fPIC -Inative \
    native/core/scenario.cpp native/gui/scenario_editor.cpp native/tests/scenario_editor.cpp \
    $(pkg-config --define-variable=prefix=/tmp/qt/usr --cflags --libs Qt6Widgets Qt6Test) \
    -o "$out/scenario_editor_test"
QT_QPA_PLATFORM=offscreen SVUT_EDITOR_MEMH="$out/editor.memh" SVUT_EDITOR_SHOT="$out/editor.png" \
    "$out/scenario_editor_test" /tmp/build/svut "$PWD"
cmp "$out/editor.memh" examples/scenarios/demo_alu.memh
```

两个环境变量都可省略。`SVUT_EDITOR_MEMH` 指向尚不存在的文件，测试从 GUI 实际导出路径复制 25 拍结果。`SVUT_EDITOR_SHOT` 指向预览截图路径，建议使用 PNG。父目录需已存在。测试失败或超时返回非零。离屏插件可能打印 `propagateSizeHints` 提示。

### 用例和断言

|操作|期望|
|---|---|
|空 root 启动，再打开仓库 demo_alu.stim|模态对话框属于传入的 owner，默认和加载后均有 25 拍。预览、导出、单独运行 CLI 及黄金文件逐字节一致|
|增删中间行、撤销两次，连续粘贴两个批次|逐次恢复行序和文本，撤销第二次粘贴保留第一批，重做恢复第二批|
|在第 4 行前粘贴注释、越界值和空拍|旧预览立即清空，禁止导出，校验定位第 5 行。撤销后自动恢复 25 拍，重做再次报错|
|修改 a、清空 valid、新增 opcode 和 repeat|应用前原文不变。应用后保留原字段顺序、制表符和中文注释，出现两笔 XOR 和一个空拍。一次撤销恢复整行|
|字段值夹带注释、非法 reset、重复键、未知键、缺值、清空唯一字段|拒绝夹带内容，语义错误可定位，无法拆分的原文不丢失。清空唯一字段保留空行|
|中文空格路径保存、重开及 CRLF 往返|语句和注释保留，打开新文档清空撤销历史。既有 MEMH 不被覆盖|
|W=65，seed 为 2 的 64 次方减 1|6 拍预览和导出与 CLI 一致。种子再加一拒绝编译|
|NUL、非法 UTF-8、超过 1 MiB、关闭时取消放弃|读取失败保留原文本和结果，取消关闭保留草稿|

### 独立回放

使用上一步导出的文件和仓库中的真实 demo_alu 夹具。

```bash
iverilog -g2012 -s scenario_tb -Pscenario_tb.W=16 -o "$out/alu.vvp" \
    examples/demo_alu.sv examples/scenarios/scenario_tb.sv
vvp "$out/alu.vvp" "+MEM=$out/editor.memh" +N=25
```

主窗口集成另查验证菜单 `scenarioEditor`，确认关闭编辑器后原工程页面、草稿、撤销历史和工程文件均保持不变。
