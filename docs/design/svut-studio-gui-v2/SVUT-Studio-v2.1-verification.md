# V2.1 验收记录

实施起点：`1a5abfd699248727f06bebbd32c0242a92bc08de`。相对审计的
`d1f1abe` 只有 V2.1 计划文档，应用源码未变。

## S0：基线与复现

环境：Linux Debian 13、GCC 14、Qt 6.8.2、offscreen、中文字体、DPR 1。
测试启动桌面程序所用的真实 Qt Window；不是 Windows 桌面或 EL7 X11。
本环境 Xvfb 启动报无法建立监听 socket。真实 UVS/UVD 未测。

使用公开的 `examples/demo_alu.sv` 创建独立临时工程 A（草稿）、
B（确认写回并重新打开）、C（另有手写用例与外部约束）。
按工作区隔离设置、数据、PATH、工作目录；生成逐文件 SHA-256 清单。
无确认操作时断言三组清单均保持一致。基线和候选使用不同构建目录。

```sh
cmake -S . -B build-v21-base -DSVUT_GUI=ON -DBUILD_TESTING=ON
cmake --build build-v21-base --parallel 2
cmake --build build-v21-base --target v21_workflows
ctest --test-dir build-v21-base --output-on-failure
# offscreen 下，使用足以覆盖整个窗口的 1600x1000 DPR 1 画布。
# 也可以在真实桌面直接运行，窗口要完全可见。
SVUT_TEST_SHA=1a5abfd build-v21-base/v21_workflows \
  build-v21-base/gen_sv_ut examples/demo_alu.sv evidence/S0
```

Qt offscreen 画布配置：`QT_QPA_PLATFORM=offscreen:configfile=/path/to/screen.json`；
`screen.json` 内容为
`{"screens":[{"name":"SVUT Test Display","x":0,"y":0,"width":1600,"height":1000,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1.0}],"synchronousWindowSystemEvents":true}`。

实测：[失败记录](v2.1-evidence/S0-baseline.log)。复现工具退出 1；这是失败，
不是 CTest 的 WILL_FAIL 通过项。既有 CTest 首轮 29/30，`view_state` 的
右键后用途为“追踪标记”的断言失败；需在相同画布与字体下复核，不能删除。

|阶段|基线操作 / 结果|截图（名称前缀）|
|---|---|---|
|S1|检查导航与正文分界；无拖柄|待候选拖动对照|
|S2|鼠标点 DUT；两个下拉文字需 56 px，文本区只有 51 px|S2-ports|
|S3|分别点选指令、激励、TC；删除按钮未命中可见区域|S4-instructions / S5-stimulus|
|S4|鼠标进入指令；页面没有使用新名称|S4-instructions|
|S5|选已配置激励；取值列可直接编辑；点击信号文字区不开弹层|S5-stimulus|
|S6a/S6b|A/B 各选中 add_carry、按 Delete、点新增、输入 TC_ADD_CARRY；均被“工程中已存在同名的已注册用例”拒绝|S6a-A-draft / S6b-B-managed|
|S7|点击顶部审阅；激活模态窗口，不能在保留计划时离开|S7-review|
|S8|鼠标进入运行页；仍有第二份实时输出容器|S8-run|
|S9|读 v1 单跑记录后点历史；用例数、原 seed、通过数显示为 —|S9-history|
|S10|还能从导航进入独立同步提示页|待 S10 清理对比|

这些是基线检查，不是 S1–S10 的最终验收。各阶段仍需按计划扩展反例与
行级签收，尤其是身份 JSON 不变、受管重建事务、待审阅过期、历史完整归并。

## S1：工作区分栏

Linux Qt 6.8.2 offscreen，实拍并用鼠标事件拖动。导航 192→268，
正文 1121→1045；在 800×560 收起后回到 1320×780 恢复 268。
切页、F5、换工程、关闭后新建窗口仍保持。其他实测见
[几何日志](v2.1-evidence/S1-layout.log)：概览、DUT、指令、激励、用例、
历史、审阅和运行队列/结果分别验证了拖前拖后尺寸；模拟运行不代表真实 EDA。
复用 `v21_workflows`，设置 `SVUT_V21_STAGE=S1`，并相同环境运行
`simulation_gui_test examples/increment.sv`。

既有 CTest 同样 29/30，剩余失败与基线相同，为 DUT 本机标注断言。
尚未实测 Windows/EL7 桌面、真实 UVS/UVD；分组重启/宽窄全部组合仍待集成覆盖。

## S2：表格列宽和 DUT 筛选

采用有界测量，适用工作表和独立的条件候选、用例覆盖、审阅、运行队列、
结果、核对、失败拍和历史视图。列宽自动分配与手动宽度独立；保留旧设置。
运行历史刷新保持当前 runId；旧“指令选择”标注可由“操作码”筛选。

[列宽与文字度量](v2.1-evidence/S2-columns.log)记录中文 100/125/150% 间
三种窗口尺寸。真实拖动列 234 → 312，连续十次刷新、切页、窄宽相互独立。
800 逻辑像素宽时搜索框 768。修复测试隔离后，`view_state` 实测通过：
旧测试只改 IniFormat，生产使用 NativeFormat，导致原用例在只读主目录报
AccessError；新版使用临时设置目录，以真实表头拖动保留原持久化断言。
Windows / EL7 实机未测。每张表的长值、万行及原生 DPI 签收需在集成时复核。

## S3：删除入口和对象保护

[实际 Qt 操作结果](v2.1-evidence/S3-deletion.log)。可见删除按钮、行菜单、
表格 Delete 使用同一判定；受保护对象和引用禁止删。测试通过鼠标删除无引用
指令，Delete 删除激励，按过滤后的用例集合预览、取消、确认、撤销和重做。
操作前后逐文件清单和 SHA-256 未变。截图 `S3-delete-impact-*.png` 为
实际 Qt 界面。尚需在桌面验收覆盖长名称、各表右键菜单及窄窗口组合。

## S4：指令、采样及 RM

基线先红：在采样框按回车误改了待处理首拍；从用例去 RM 后指令表仍有多余
“查看 RM”列。修复后，工程采样与各指令首拍分别应用及取消，旧版本或指令
身份不匹配时拒绝应用；撤销移除指令时，独立保留草稿供复制或明确丢弃。
候选信号只读，真实双击插入。用例 RM 只读，权限允许时跳转直编，
返回只定位真实原用例。RM 基准包含工程、版本、来源和受影响用例。

[合并验收日志](v2.1-evidence/S4-instructions.log)。混合草稿/撤销由
`condition_isolation` 回归。Linux Qt 实拍用鼠标各切换 20 次：
1320×780 指令表 333×605，800×560 指令表 754×170，选中两行、
当前行、滚动和草稿保持。核对实际条件/RM 截图，宽窗同屏显示首拍及
全局采样，窄窗右侧可独立滚动，不改变指令表。31 项 CTest 通过；
Windows / EL7 原生验收及真实 UVS/UVD 未测。

## S5：激励列表与单一编辑面板

[布局与用例日志](v2.1-evidence/S5-stimulus.log)。基线真实 Qt 的 2 行/50 行
列表分别只占 129/264 px；非法 65536 无待处理保护，合法草稿切行时左右指向
不同对象。候选版本宽窗列表 548 px，两个卡片底均为 y=728；窄窗拖动 60 px，
大表鼠标可选最后一行。文本区、箭头各三次展开，用户可以留在原行；
检查实际高亮与右侧对象一致，非法输入和失败版本不被丢弃或写入。
去掉旧表内修改入口，保留明确批量预览。测试验证 1 位 10% 预览为 90/10，
取消不改 SV。已将桌面旧表内编辑断言迁至实际右侧编辑并保留撤销和回写保护。

## S6a：只读身份表纯净性

[先红后绿日志](v2.1-evidence/S6a-identity.log)：基线仅浏览用例就改变身份
JSON。修复后，切页、预览、取消、删除后以 TC_ADD_CARRY 重新创建都保持
磁盘身份原样；纯草稿不具备运行资格。真实同名手写注册仍拒绝。
实际 Qt 使用按钮和表格鼠标操作，全量输入工程文件清单与字节摘要不变。
此结果只签收纯草稿与只读路径，不等同于 S6b 受管文件可重建。

## S6b：受管用例恢复与重建

[先红后绿与联调日志](v2.1-evidence/S6b-managed.log)。在受管 ALU 工程中
鼠标执行删除 → 同名重新添加，明确选择恢复或按表单重建；恢复包含原关联、
自定义及 RM，撤销/重做保留同次删除约定。换绑 XOR 时检查目标 RM，展示
共享影响和可展开的完整差异。取消审阅逐文件一致，确认后只有一条 include，
相邻用例字节未改。重开可定位实际注册；再删除、保存、换工程后重开可按
明确确认恢复原定义，不会把一次改名当成删除授权。

核心覆盖真实手写注释、重复 include、同名不同类、不同原始字节与失效
身份的拒绝，以及注入同路径替换提交失败；恢复完整文件集合、文件字节和
时间戳。新产生的目录 mtime 不作字节恢复断言。保护以当前盘面为准，表单
JSON 不授权。现场窗口未测，本次未迁移 v5。
