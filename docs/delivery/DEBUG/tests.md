# DEBUG 测试记录

Linux x86_64，GCC 14.2，Qt 6.8.2，`QT_QPA_PLATFORM=offscreen`，共享构建目录 `/tmp/build`。按集成方授权仅构建以下两个目标及其依赖。

```sh
cd /workspace/gen_sv_ut
source /tmp/svenv
cmake --build /tmp/build --target run_output_test simulation_replay_test -j2
ctest --test-dir /tmp/build -R "run_output|simulation_replay|failure_diagnosis" --output-on-failure
```

首次集成退回的原因是 updateReplay 的局部布尔量 selected 遮蔽同名成员函数。已将局部量更名为 rowSelected，调用显式写为 this->selected()。检查 Diagnostics 和 RunRecord 的函数与局部声明未再发现同名冲突。更正后第一轮三项通过，4.80 秒。编入新增回归后再构建，两目标均成功，最终三项通过，4.76 秒。CMake 配置曾提示 XKB 缺失和 CMP0156 弃用，未影响离屏测试。下列实测摘自该轮 `/tmp/build/Testing/Temporary/LastTest.log`，此文件会随其他测试更新。

## D01　桌面首错定位

单跑命令 `ctest --test-dir /tmp/build -R '^run_output$' --output-on-failure`。用例位于 `native/tests/run_output.cpp`，实际执行 Qt 控件的 feed、finish、行选择及上下文提取。

|用例|期望|实测|
|---|---|---|
|拆包与 CRLF|跨两次读取的 SKIP 对应 ADD、17、42、carry_o、1、0|首行默认选中，显示漏检与周期 42，原文完整，种子 0007 保留|
|SKIP 切 EXTRA|通道和事务缺失，周期 91，实际 zx，不得残留上一笔|通过，无 #17、carry_o 或先前输入|
|其余四类|DIFF、UNKNOWN、MISSING、VALID_X 中文对应正确，CYCLE 缺失，ACT=Xz|四例均保留 Xz 并显示未采集|
|协议隔离|旧快照、字段统计及后续另一端口 DIFF 不粘连|仅 2 个事件和 1 行传统差异，后者无旧通道及快照|
|损坏行|前缀、尾空格、附带伪 DIFF、坏枚举、坏事务、坏数值及越界周期|七例均无伪字段，带格式无效原因|
|容量与旧格式|2000 行旧差异后保留新首错；原 ANSI、筛选和大日志行为兼容|列表仍为 2000 行且保留 SKIP，原回归通过|

证据为 `D01 six issue types, selection, malformed events and row limit passed`，run_output 通过，1.30 秒。未测真实桌面平台的视觉布局或超宽总线逐位显示。

## D02　历史失败上下文

单跑命令 `ctest --test-dir /tmp/build -R 'simulation_replay|failure_diagnosis' --output-on-failure`。新增 `native/tests/simulation_replay.cpp` 中的 issueReplay，由原有 --diagnosis 路径调用。

|用例|期望|实测|
|---|---|---|
|原日志与旧快照|007 默认定位第 4 行 V1，另选旧差异可见 lhs=99，选源码不带 V1|原文逐字匹配，周期 42 与旧端口 result_o 分离|
|原始与调试往返|同 seed 不同目录，EXTRA 周期 91 仅调试目录有波形，重开恢复|上下文相等，原始行提示波形未找到，调试行仅给同目录路径，返回后恢复原文|
|缺失隔离文件|008 存在同名平铺日志也应拒绝|无路径、无诊断行，给出缺失原因|
|冲突与重开|009 两个事件不拼接，选第 2 行后恢复|有冲突提示，先为 91 后为 42，恢复后上下文一致|
|切换 PASS|010 即使存在陈旧失败文件也应移除旧证据|树、上下文、证据文本及高亮均清空|
|格式错误与超长行|011 和 012 不能提取字段|分别说明格式无效、超限，均 0 行|
|内容变化|007 原日志替换后与原指纹不一致|显示指纹冲突，无新事件周期|
|原有全流程|原种子重试、回放目录、旧版日志及波形入口保持可用|simulation_replay 通过，3.07 秒，failure_diagnosis 通过，0.39 秒|

证据为 `D02 original/replay, restore, digest, waveform, conflicts and PASS isolation passed`。测试使用临时日志、模拟的 EDA 命令和波形占位文件。未运行真实 EDA 或解析波形内容，未修改独立持久历史窗口。

### D02 主审追加回归

完整 GUI 测试首次发现缺日志提示不兼容，恢复“未找到”和“缺失”后又定位到 simulation_gui 第 189 行。旧入口允许读取外部变更后的当前文本，指纹冲突时也必须保留此能力。改为显示冲突说明和受限长度的磁盘文本，不生成原运行的诊断行。旧日志对话框仍可查看 sample=99，原始 sample=37 不被替换成新事件。simulation_gui 增加冲突提示断言，与 simulation_replay 的无误归因断言同时通过。见 [完整回归](../evidence/batch-regression.log)。
