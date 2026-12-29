# UX02：旧 V2.1 手工探针的实测、边界和既有自动草稿差异

**本目录不把未注册手工探针列入 CTest 通过数。** 主候选 c9fa860f8363d81da5f61e057de86ca8831f6c79 的 9 个定向及 64 个注册回归结果另有正式报告；以下手工试验原样保留失败。Debian 13，Qt 6.8.2 offscreen；非物理显示器、非目标 Windows/EL7 实机或商业 EDA。

## 1. 首次探针错误及真实重跑

第一次执行指定 Qt offscreen，但默认逻辑屏通常只有 800×800；该 V2.1 探针强制窗口位于 (30,32)、尺寸 1320×780。窗口 grab 会捕获超出模拟屏幕的区域，不能证明其上右侧控件可点。原 S2 未输出 required/available，S3 的操作按钮、S5/S6a 的右侧表单不能 widgetAt 命中；S6a 删除本身已经观察到 4 行→3 行。原始日志 current-default/original-800-screen.log 保留（exit 2）。

不改软件、不改任何验收断言，用相同版本 v21_workflows 可执行文件，将 Qt offscreen 屏幕配置为实际逻辑 1920×1080、DPR 1。重跑日志 matching-1920-screen.log、9张原帧截图同目录：S2 两个过滤器文字均需56px、可用61px；S3 三页面删除保护与实际可点、S5 只读及实际下拉、S6a/S6b 同名增删和明确恢复、S7 非模态审阅、S8无重复输出、S9 原始身份、S10 无重复页面，**默认流程的 S1–S10 这些具体断言全部通过**。但最后严格的 S0 仍失败（exit 1），整个手工探针不得称通过。

源 native/tests/v21_workflows.cpp 保留 widgetAt 命中与 S0 全文件 SHA 相等断言，修正普通 offscreen 的虚拟屏配置，额外记录真实屏幕及 S0 改变文件的诊断。显式提供了其他 Qt 平台或显示配置时不覆盖。此版本的源码诊断变动不冒充新的被测产品。

## 2. S0 差异和原版继承性证据

strict-inventory-diff.log 记录同一候选实际 S0 仅 A、B 的 ut_gui_config.json 字节变化；C 和所有其他文件（包含受管 RTL/SV、Make、状态）未变。A 是最简用户草稿：自动暂存规范化增加 DUT/source metadata、版本和 gui.run 默认空字段，指令、采样条件、激励、用例不变。B 已托管工程：用鼠标/键盘删后恢复同名用例，撤销回 clean，留下 gui.draft 缺省→true 和六项新增 file_stats；文件内容哈希不变，实际用户业务配置相同。严格“所有文件原字节不变”仍为 FAIL。

独立恢复**准确旧版 036e99d4c9c92e133cd784620f70bd04abe78dff 的已交付 EL7 Linux 包**，包 SHA-256 f47ae672025e44b73c8b6187dae7487f91d3a7a49d6ae3f17b3dda6cbb1aee01、其中 Studio SHA-256 ac9e3f6c1cd7b0914a510e1205dffd018d18fce59070ee8635a9975156dbb682，用配套 Qt6.5.3 在同设备测试。old-A/、old-B/ 的独立 QtTest 观察器加载真实旧二进制（不链接或调用产品 handler），CLI仅准备完全相同公开 demo_alu 两种工程数据，新设置启动应用。从实际测试用例页选择 add_carry，真实键盘Delete，实际“新增用例”录入 TC_ADD_CARRY。A 无原文件时直接重建；B 明确点击恢复原受管文件选项，确认 ADD 和原覆盖值，然后两次真实 Ctrl+Z 至原 cleanIndex=0。实际退出0表示该操作序列完成，不表示 S0 全文件不变。等待550ms拍摄截图并取实际原始字节清单。两份旧工程完整 before/after inventory 都严格只有 ./ut_gui_config.json 变化，且和当前候选同类：A 规范化默认字段，B draft 缺省→true、file_stats 13→19，业务字段与受管源码 SHA 均不变。因此这两类 S0 差异确属已存在的自动草稿行为，而非 UX02 引入的 SV/Make 业务回写。**不据此宣称标记语义合理**；B clean 后提示待回写需后续状态管理修复，禁止直接删除真实旧草稿来使测试通过。

receipts.json 是从四份真实前后配置读取的 SHA、结构变化摘要、业务字段比较，以及旧版全文件路径差异；完整旧版 before/after inventory、原日志、实际截图同时保留。

## 3. 额外、独立 stage-specific 旧手工探针

与默认流程不同，V2.1 的 SVUT_V21_STAGE 可以运行更深的单项手工脚本。这些不在 64 项注册回归中，也不因默认 S1–S10 通过而自动通过：

| 独立阶段 | 实际结果 | 边界 |
|---|---|---|
| S2、S6a、S9、S10、final-tour | exit0 | 列宽312保留十次刷新与跨页/跨尺寸、草稿注册身份/原始 seed 和九页面鼠标可达。 |
| S1 | exit2 | 主导航及多处分割器通过，但 workspaceContentSplit 的-60拖动实际只有-26（右侧达到340上限）、Instructions中 configSurfaceBody 不可见、historyCards 拖动零变化，最后重启步骤未走完。需区分新的响应式约束、未展开面板与实际拖动问题；归后续布局复核，不能说 resize 全面验收。 |
| S3 | exit1 | ADD保护、单项删除、部分批量影响/取消、undo及混合保护通过，但过滤后的批量删除行数、redo行数、全文件字节检查失败；尚未核清是过滤视图、自动暂存还是核心批删。 |
| S6b | exit1 | 原受管名字/恢复、undo/redo、改绑定明确选择、取消审阅字节不变通过；最后“确认写入后 sibling 字节及 include 唯一”失败，需专项查实际写入目标与原身份。未降级该断言。 |
| S7 | exit2 | 实际非模态审阅、正常离开回到同文件、轮询后差异保留、草稿修改使确认失效、undo不复活旧确认、显式取消零写入均通过，后续步骤未完成。 |
| S8 | exit1 | 空执行页仍实际显示空结果/诊断及终端（S8-config 实机图），对应 UX03 待重构；随后真实点击启动、实际进程、原 seed、输出、失败留证及停止按钮状态全部通过。 |
| S9-regression | exit1 | 旧测试用不具备可信资格的 V1 mock 日志直接硬编码5项 PASS。当前实机图观察到3用例/6任务、0通过/6未通过，并展示未核验/失败；保护 E01 零假通过及现有可信度约束，**不能回退为5 PASS**。跨进程旧计数断言仍未通过，需使用冻结 v3 三维判定和可信原始样本进行相应可重复回归。 |

各 stages/ 保留实际日志、退出码、实机截图，receipts.json 含原始日志 SHA（若日志有本机工作目录，公开副本只替换该前缀）。没有隐藏慢试次或把环境/旧契约不匹配判为通过。

## 复跑方法

当前手工测试：使用已构建的准确提交，设置 QT_QPA_PLATFORM=offscreen:configfile=/absolute/offscreen.json 和 SVUT_TEST_SHA=c9fa860，调用 /absolute/v21_workflows /absolute/svut /repo/examples/demo_alu.sv /new/temporary/evidence。设置 SVUT_V21_STAGE 分别重跑另一个独立阶段，使用新输出目录。

旧版：准确包解压后用配套 Qt 6.5.3 SDK、运行库及 offscreen plugin（Linux EL7 build ABI -D_GLIBCXX_USE_CXX11_ABI=0）。在独立临时目录 OLD_V21_BASE 中用旧 CLI svut -f demo_alu.sv -o "$OLD_V21_BASE/project"，复制本目录 public-fixture-draft.json 为工程 ut_gui_config.json。B 另调用该 CLI sync "$OLD_V21_BASE/project" 保存 JSON，再 patch "$OLD_V21_BASE/project" <该JSON> --apply。先保存工程逐文件 SHA-256 清单；独立编译 old-A/probe.cpp 或 old-B/probe.cpp 为 -fPIC -shared QtTest 库、匹配旧Qt的 C++ ABI。以 OLD_V21_BASE、独立 HOME/XDG、匹配 Qt LD_LIBRARY_PATH/QT_PLUGIN_PATH 和 QT_QPA_PLATFORM=offscreen:configfile=/absolute/offscreen.json 启动 LD_PRELOAD=/absolute/probe.so /old/bin/svut-studio "$OLD_V21_BASE/project"，完成后再取全工程 SHA 清单。仅在公开合成样本上运行；严禁用正式工程。
